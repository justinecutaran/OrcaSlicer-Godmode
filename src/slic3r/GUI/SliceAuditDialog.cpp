#include "SliceAuditDialog.hpp"

#include "BedTypeProfilesDialog.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "PartPlate.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/ShrinkageAudit.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

namespace {

SliceAuditDialog *s_audit_dlg = nullptr;

double round_to(double v, int digits)
{
    const double p = std::pow(10.0, digits);
    return std::round(v * p) / p;
}

} // namespace

void SliceAuditDialog::open_inspector(wxWindow *parent, Plater *plater)
{
    if (!s_audit_dlg) {
        s_audit_dlg = new SliceAuditDialog(parent, plater);
        s_audit_dlg->Bind(wxEVT_CLOSE_WINDOW, [](wxCloseEvent &evt) {
            if (evt.CanVeto() && s_audit_dlg) {
                s_audit_dlg->Hide();
                evt.Veto();
            } else {
                s_audit_dlg = nullptr;
                evt.Skip();
            }
        });
    }
    s_audit_dlg->Show();
    s_audit_dlg->Raise();
    s_audit_dlg->refresh_audit();
}

SliceAuditDialog::SliceAuditDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Effective Slice Audit & Stacked-Compensation Inspector"))
    , m_plater(plater)
{
    create_webview("web/dialog/SliceAudit/index.html",
                   _L("Effective Slice Audit & Stacked-Compensation Inspector"),
                   wxSize(1240, 840),
                   wxSize(920, 620));
}

SliceAuditDialog::~SliceAuditDialog()
{
    if (m_alive)
        m_alive->store(false);
    if (s_audit_dlg == this)
        s_audit_dlg = nullptr;
}

nlohmann::json SliceAuditDialog::localized_strings() const
{
    return {
        {"title", _u8L("Effective Slice Audit & Stacked-Compensation Inspector")}
    };
}

void SliceAuditDialog::refresh_audit()
{
    call_web_handler(build_audit_payload(), wxT("HandleSliceAudit"));
}

nlohmann::json SliceAuditDialog::build_audit_payload() const
{
    PresetBundle *pb = wxGetApp().preset_bundle;
    if (!pb)
        return { {"cmd", "audit"}, {"darkMode", wxGetApp().dark_mode()}, {"valid", false} };

    DynamicPrintConfig full_cfg = pb->full_config();
    const DynamicPrintConfig *plate_host_cfg = nullptr;
    const DynamicPrintConfig *plate_hw_cfg   = nullptr;
    DynamicPrintConfig host_copy;
    bool plate_explicit_bt = false;
    BedType active_bt      = full_cfg.has("curr_bed_type") ? full_cfg.opt_enum<BedType>("curr_bed_type") : btDefault;

    if (m_plater) {
        if (PartPlate *plate = m_plater->get_partplate_list().get_curr_plate()) {
            plate_hw_cfg      = plate->config();
            plate_explicit_bt = (plate->get_bed_type() != BedType::btDefault);
            if (plate_explicit_bt)
                active_bt = plate->get_bed_type();
            if (!plate->plate_host().config().empty()) {
                host_copy      = plate->plate_host().config().get();
                plate_host_cfg = &host_copy;
                plate->plate_host().apply_to_config(full_cfg, *plate_hw_cfg);
            }
        }
    }

    const double g29_z     = evaluate_start_gcode_g29_1_z(full_cfg, active_bt);
    const auto bed_profile = lookup_active_bed_type_profile_for_config(full_cfg, plate_explicit_bt);
    const Model *model_ptr = m_plater ? &m_plater->model() : nullptr;

    const EffectiveSliceAuditReport rep = compute_effective_slice_audit(
        full_cfg, plate_host_cfg, plate_hw_cfg, bed_profile ? &*bed_profile : nullptr, g29_z, model_ptr);

    nlohmann::json warns = nlohmann::json::array();
    for (const SliceAuditWarning &w : rep.warnings) {
        warns.push_back({
            {"severity", static_cast<int>(w.severity)},
            {"code",     w.code},
            {"title",    w.title},
            {"detail",   w.detail}
        });
    }

    nlohmann::json plate_ovrs = nlohmann::json::array();
    for (const auto &[k, v] : rep.plate_overrides)
        plate_ovrs.push_back({ {"key", k}, {"value", v} });

    nlohmann::json objs = nlohmann::json::array();
    for (const SliceAuditObjectEntry &o : rep.objects) {
        nlohmann::json ov = nlohmann::json::array();
        for (const auto &[k, v] : o.explicit_overrides)
            ov.push_back({ {"key", k}, {"value", v} });
        objs.push_back({
            {"name",          o.name},
            {"annealed",      o.use_annealed},
            {"scaleX",        round_to(o.scale_x, 5)},
            {"scaleY",        round_to(o.scale_y, 5)},
            {"scaleZ",        round_to(o.scale_z, 5)},
            {"contour",       round_to(o.contour_comp_mm, 3)},
            {"hole",          round_to(o.hole_comp_mm, 3)},
            {"smallHoleBoost",round_to(o.small_hole_boost_mm, 3)},
            {"presetOverride",o.process_preset_override},
            {"overrides",     std::move(ov)}
        });
    }

    return {
        {"cmd",          "audit"},
        {"valid",        true},
        {"darkMode",     wxGetApp().dark_mode()},
        {"printerName",  pb->printers.get_edited_preset().name},
        {"filamentName", pb->filaments.size() > 0 ? pb->filaments.get_edited_preset().name : std::string("—")},
        {"processName",  pb->prints.get_edited_preset().name},
        {"printerShrinkX", round_to(rep.printer_shrink_x_pct, 4)},
        {"printerShrinkY", round_to(rep.printer_shrink_y_pct, 4)},
        {"printerSkew",    round_to(rep.printer_xy_skew_deg, 4)},
        {"filShrinkXY",    round_to(rep.filament_shrink_xy_pct, 4)},
        {"filShrinkX",     round_to(rep.filament_shrink_x_pct, 4)},
        {"filShrinkY",     round_to(rep.filament_shrink_y_pct, 4)},
        {"filShrinkZ",     round_to(rep.filament_shrink_z_pct, 4)},
        {"filAnnShrinkX",  round_to(rep.filament_ann_shrink_x_pct, 4)},
        {"filAnnShrinkY",  round_to(rep.filament_ann_shrink_y_pct, 4)},
        {"filAnnShrinkZ",  round_to(rep.filament_ann_shrink_z_pct, 4)},
        {"effScaleXStd",   round_to(rep.effective_scale_x_std, 5)},
        {"effScaleYStd",   round_to(rep.effective_scale_y_std, 5)},
        {"effScaleZStd",   round_to(rep.effective_scale_z_std, 5)},
        {"effScaleXAnn",   round_to(rep.effective_scale_x_ann, 5)},
        {"effScaleYAnn",   round_to(rep.effective_scale_y_ann, 5)},
        {"effScaleZAnn",   round_to(rep.effective_scale_z_ann, 5)},
        {"effTotalSkew",   round_to(rep.effective_total_skew_deg, 4)},
        {"procContour",    round_to(rep.process_contour_mm, 3)},
        {"procHole",       round_to(rep.process_hole_mm, 3)},
        {"elephantFoot",   round_to(rep.elephant_foot_mm, 3)},
        {"elephantLayers", rep.elephant_foot_layers},
        {"legacyPP", {
            {"detected", rep.legacy_post_process.detected},
            {"sx",       round_to(rep.legacy_post_process.sx, 5)},
            {"sy",       round_to(rep.legacy_post_process.sy, 5)},
            {"skew",     round_to(rep.legacy_post_process.skew_deg, 4)},
            {"raw",      rep.legacy_post_process.raw_entry}
        }},
        {"zStack", {
            {"printerZ",     round_to(rep.printer_z_offset_mm, 3)},
            {"startG29Z",    round_to(rep.start_gcode_g29_1_z_mm, 3)},
            {"bedProfile",   rep.bed_type_profile_label},
            {"bedProfileZ",  round_to(rep.bed_type_profile_z_mm, 3)},
            {"bedIsOverride",rep.bed_type_profile_is_override},
            {"hasPlateZ",    rep.has_plate_z_override},
            {"plateZ",       round_to(rep.plate_z_offset_mm, 3)},
            {"totalZ",       round_to(rep.total_effective_z_offset_mm, 3)}
        }},
        {"plateOverrides", std::move(plate_ovrs)},
        {"objects",        std::move(objs)},
        {"warnings",       std::move(warns)}
    };
}

void SliceAuditDialog::handle_remove_legacy_post_process()
{
    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive]() {
        if (!alive || !alive->load() || !wxGetApp().preset_bundle)
            return;
        DynamicPrintConfig &cfg = wxGetApp().preset_bundle->prints.get_edited_preset().config;
        if (const auto *pp_opt = cfg.opt<ConfigOptionStrings>("post_process")) {
            std::vector<std::string> cleaned = remove_legacy_xy_post_process_entries(pp_opt->values, nullptr);
            cfg.set_key_value("post_process", new ConfigOptionStrings(cleaned));
        }
        if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_PRINT)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});
        refresh_audit();
    });
}

void SliceAuditDialog::on_script_message(const nlohmann::json &payload)
{
    if (handle_common_script_command(payload, wxID_CANCEL))
        return;

    std::string cmd = payload.value("command", "");
    if (cmd.empty())
        cmd = payload.value("cmd", "");

    if (cmd == "ready" || cmd == "refresh") {
        refresh_audit();
    } else if (cmd == "remove_legacy_pp") {
        handle_remove_legacy_post_process();
    } else if (cmd == "close") {
        const auto alive = m_alive;
        wxGetApp().CallAfter([this, alive]() {
            if (!alive || !alive->load())
                return;
            Hide();
        });
    }
}

}} // namespace Slic3r::GUI
