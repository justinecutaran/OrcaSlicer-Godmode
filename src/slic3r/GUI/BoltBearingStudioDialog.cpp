#include "BoltBearingStudioDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/SmallHoleCompensation.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

namespace {

boost::filesystem::path session_file_path()
{
    return boost::filesystem::path(Slic3r::data_dir()) / "bolt_bearing_clearance_session.json";
}

double round_to(double v, int digits)
{
    const double p = std::pow(10.0, digits);
    return std::round(v * p) / p;
}

bool read_nullable_float(const DynamicPrintConfig &cfg, const char *key, double &out_val)
{
    if (const auto *opt = cfg.opt<ConfigOptionFloatsNullable>(key); opt && !opt->values.empty() && !opt->is_nil(0) && std::isfinite(opt->values.front())) {
        out_val = opt->values.front();
        return true;
    }
    return false;
}

} // namespace

BoltBearingStudioDialog::BoltBearingStudioDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Bolt & Bearing Clearance Studio"))
    , m_plater(plater)
{
    create_webview("web/dialog/BoltBearingClearance/index.html",
                   _L("Bolt & Bearing Clearance Studio"),
                   wxSize(1380, 910),
                   wxSize(1000, 680));
}

BoltBearingStudioDialog::~BoltBearingStudioDialog()
{
    if (m_alive)
        m_alive->store(false);
}

nlohmann::json BoltBearingStudioDialog::localized_strings() const
{
    return {
        {"title", _u8L("Bolt & Bearing Clearance Studio")}
    };
}

nlohmann::json BoltBearingStudioDialog::load_saved_session() const
{
    try {
        const boost::filesystem::path path = session_file_path();
        if (!boost::filesystem::exists(path))
            return nullptr;
        boost::nowide::ifstream ifs(path.string(), std::ios::binary);
        if (!ifs.is_open())
            return nullptr;
        return nlohmann::json::parse(ifs);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "BoltBearingStudioDialog: could not read saved session: " << ex.what();
        return nullptr;
    }
}

void BoltBearingStudioDialog::save_session_to_disk(const nlohmann::json &session) const
{
    try {
        const boost::filesystem::path path = session_file_path();
        boost::filesystem::create_directories(path.parent_path());
        boost::nowide::ofstream ofs(path.string(), std::ios::binary | std::ios::trunc);
        if (ofs.is_open())
            ofs << session.dump(2);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "BoltBearingStudioDialog: could not save session: " << ex.what();
    }
}

nlohmann::json BoltBearingStudioDialog::build_features_json() const
{
    nlohmann::json arr = nlohmann::json::array();
    for (const BoltBearingFeatureSpec &f : standard_bolt_bearing_features()) {
        arr.push_back({
            {"id",       f.id},
            {"code",     f.code},
            {"label",    f.label},
            {"category", f.category},
            {"nominal",  round_to(f.nominal_mm, 3)},
            {"cx",       round_to(f.center_x_mm, 2)},
            {"cy",       round_to(f.center_y_mm, 2)},
            {"isHex",    f.is_hex}
        });
    }
    return arr;
}

nlohmann::json BoltBearingStudioDialog::build_preset_snapshot() const
{
    std::string filament_name = "Active Filament";
    std::string process_name  = "Active Process";

    double proc_hole = 0.0, proc_boost = 0.08, d_min = 2.0, d_max = 12.0;
    bool   proc_enabled = false, use_annealed = false;
    double fil_hole_std = 0.0, fil_hole_ann = 0.0;
    double fil_boost_std = 0.0, fil_boost_ann = 0.0;
    bool   has_fil_hole_std = false, has_fil_hole_ann = false;
    bool   has_fil_boost_std = false, has_fil_boost_ann = false;

    if (PresetBundle *pb = wxGetApp().preset_bundle) {
        if (pb->filaments.size() > 0) {
            const Preset &fp = pb->filaments.get_edited_preset();
            filament_name     = fp.name;
            has_fil_hole_std  = read_nullable_float(fp.config, "filament_xy_hole_compensation", fil_hole_std);
            has_fil_hole_ann  = read_nullable_float(fp.config, "filament_annealed_xy_hole_compensation", fil_hole_ann);
            has_fil_boost_std = read_nullable_float(fp.config, "filament_small_hole_boost", fil_boost_std);
            has_fil_boost_ann = read_nullable_float(fp.config, "filament_annealed_small_hole_boost", fil_boost_ann);
        }
        const Preset &prp = pb->prints.get_edited_preset();
        process_name = prp.name;
        if (const auto *opt = prp.config.opt<ConfigOptionFloat>("xy_hole_compensation"))
            proc_hole = opt->value;
        if (const auto *opt = prp.config.opt<ConfigOptionBool>("enable_small_hole_compensation"))
            proc_enabled = opt->value;
        if (const auto *opt = prp.config.opt<ConfigOptionFloat>("small_hole_compensation_boost"))
            proc_boost = opt->value;
        if (const auto *opt = prp.config.opt<ConfigOptionFloat>("small_hole_min_diameter"))
            d_min = opt->value;
        if (const auto *opt = prp.config.opt<ConfigOptionFloat>("small_hole_max_diameter"))
            d_max = opt->value;
        if (const auto *opt = prp.config.opt<ConfigOptionBool>("use_annealed_shrinkage"))
            use_annealed = opt->value;
    }

    const double eff_hole_std  = has_fil_hole_std  ? fil_hole_std  : proc_hole;
    const double eff_hole_ann  = has_fil_hole_ann  ? fil_hole_ann  : eff_hole_std;
    const double eff_boost_std = has_fil_boost_std ? fil_boost_std : (proc_enabled ? proc_boost : 0.0);
    const double eff_boost_ann = has_fil_boost_ann ? fil_boost_ann : eff_boost_std;

    return {
        {"filamentName", filament_name},
        {"processName",  process_name},
        {"useAnnealed",  use_annealed},
        {"minDiam",      round_to(d_min, 2)},
        {"maxDiam",      round_to(d_max, 2)},
        {"effHoleStd",   round_to(eff_hole_std, 4)},
        {"effHoleAnn",   round_to(eff_hole_ann, 4)},
        {"effBoostStd",  round_to(eff_boost_std, 4)},
        {"effBoostAnn",  round_to(eff_boost_ann, 4)}
    };
}

nlohmann::json BoltBearingStudioDialog::build_init_payload() const
{
    return {
        {"cmd",      "init"},
        {"darkMode", wxGetApp().dark_mode()},
        {"features", build_features_json()},
        {"presets",  build_preset_snapshot()},
        {"session",  load_saved_session()}
    };
}

void BoltBearingStudioDialog::handle_generate_plate(const nlohmann::json &payload)
{
    if (!m_plater)
        return;

    const double thickness_mm     = std::clamp(payload.value("thicknessMm", 6.0), 2.0, 20.0);
    const bool   include_bearings = payload.value("includeBearings", true);
    const bool   clear_plate      = payload.value("clearPlate", true);
    const auto   alive            = m_alive;
    Plater      *plater           = m_plater;

    wxGetApp().CallAfter([this, alive, plater, thickness_mm, include_bearings, clear_plate]() {
        if (!alive || !alive->load() || !plater)
            return;
        std::string err;
        const bool ok = plater->calib_bolt_bearing_plate(thickness_mm, include_bearings, clear_plate, &err);
        call_web_handler({
            {"cmd",     "plate_result"},
            {"ok",      ok},
            {"presets", build_preset_snapshot()},
            {"message", ok
                ? "Placed Bolt & Bearing Clearance Gauge Block on build plate. Slice and print!"
                : ("Could not generate gauge plate: " + err)}
        }, wxT("HandleBoltBearingCalib"));
    });
}

void BoltBearingStudioDialog::handle_fit_curve(const nlohmann::json &payload)
{
    const double d_min     = std::clamp(payload.value("minDiam", 2.0), 0.5, 30.0);
    const double d_max     = std::clamp(payload.value("maxDiam", 12.0), d_min + 0.5, 100.0);
    const double prev_hole = payload.value("prevHole", 0.0);
    const double prev_bst  = payload.value("prevBoost", 0.0);

    std::vector<HoleFitObservation> obs;
    if (payload.contains("observations") && payload["observations"].is_array()) {
        for (const auto &item : payload["observations"]) {
            if (!item.is_object())
                continue;
            HoleFitObservation o;
            o.nominal_diameter_mm  = item.value("nominal", 0.0);
            o.measured_diameter_mm = item.value("measured", 0.0);
            o.weight               = item.value("weight", 1.0);
            obs.push_back(o);
        }
    }

    const SmallHoleCurveFitResult fit = fit_small_hole_compensation_curve(obs, d_min, d_max, prev_hole, prev_bst);
    call_web_handler({
        {"cmd",          "fit_result"},
        {"valid",        fit.valid},
        {"newHoleComp",  round_to(fit.new_xy_hole_compensation_mm, 4)},
        {"newBoost",     round_to(fit.new_small_hole_boost_mm, 4)},
        {"deltaBase",    round_to(fit.delta_base_mm, 4)},
        {"deltaBoost",   round_to(fit.delta_boost_mm, 4)},
        {"rmse",         round_to(fit.rmse_mm, 4)}
    }, wxT("HandleBoltBearingCalib"));
}

void BoltBearingStudioDialog::handle_apply_process_curve(const nlohmann::json &payload)
{
    if (!wxGetApp().preset_bundle)
        return;

    const double hole_comp = std::clamp(round_to(payload.value("holeComp", 0.0), 3), -2.0, 2.0);
    const double boost     = std::clamp(round_to(payload.value("boost", 0.0), 3), -2.0, 2.0);
    const double d_min     = std::clamp(round_to(payload.value("minDiam", 2.0), 2), 0.5, 30.0);
    const double d_max     = std::clamp(round_to(payload.value("maxDiam", 12.0), 2), d_min + 0.5, 100.0);
    const auto   alive     = m_alive;

    wxGetApp().CallAfter([this, alive, hole_comp, boost, d_min, d_max]() {
        if (!alive || !alive->load())
            return;
        PresetBundle *bundle = wxGetApp().preset_bundle;
        if (!bundle)
            return;
        DynamicPrintConfig &cfg = bundle->prints.get_edited_preset().config;
        cfg.set_key_value("xy_hole_compensation", new ConfigOptionFloat(hole_comp));
        cfg.set_key_value("enable_small_hole_compensation", new ConfigOptionBool(std::abs(boost) > 1e-4));
        cfg.set_key_value("small_hole_compensation_boost", new ConfigOptionFloat(boost));
        cfg.set_key_value("small_hole_min_diameter", new ConfigOptionFloat(d_min));
        cfg.set_key_value("small_hole_max_diameter", new ConfigOptionFloat(d_max));

        if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_PRINT)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        char msg[224];
        std::snprintf(msg, sizeof(msg),
            "Applied Process Hole Curve -> Base Hole %+.3f mm, Small-Hole Boost %+.3f mm (Ø%.1f->%.1f mm). Remember to save your Process preset!",
            hole_comp, boost, d_min, d_max);
        call_web_handler({
            {"cmd",     "notify"},
            {"presets", build_preset_snapshot()},
            {"message", std::string(msg)}
        }, wxT("HandleBoltBearingCalib"));
    });
}

void BoltBearingStudioDialog::handle_apply_filament_curve(const nlohmann::json &payload, bool annealed)
{
    PresetBundle *pb = wxGetApp().preset_bundle;
    if (!pb || pb->filaments.size() == 0)
        return;

    const double hole_comp = std::clamp(round_to(payload.value("holeComp", 0.0), 3), -2.0, 2.0);
    const double boost     = std::clamp(round_to(payload.value("boost", 0.0), 3), -2.0, 2.0);
    const double d_min     = std::clamp(round_to(payload.value("minDiam", 2.0), 2), 0.5, 30.0);
    const double d_max     = std::clamp(round_to(payload.value("maxDiam", 12.0), 2), d_min + 0.5, 100.0);
    const auto   alive     = m_alive;

    wxGetApp().CallAfter([this, alive, annealed, hole_comp, boost, d_min, d_max]() {
        if (!alive || !alive->load())
            return;
        PresetBundle *bundle = wxGetApp().preset_bundle;
        if (!bundle || bundle->filaments.size() == 0)
            return;

        DynamicPrintConfig &fcfg = bundle->filaments.get_edited_preset().config;
        if (annealed) {
            fcfg.set_key_value("filament_annealed_xy_hole_compensation", new ConfigOptionFloatsNullable{ hole_comp });
            fcfg.set_key_value("filament_annealed_small_hole_boost", new ConfigOptionFloatsNullable{ boost });
        } else {
            fcfg.set_key_value("filament_xy_hole_compensation", new ConfigOptionFloatsNullable{ hole_comp });
            fcfg.set_key_value("filament_small_hole_boost", new ConfigOptionFloatsNullable{ boost });
        }

        // Sync min/max diameter breakpoints on Process so the filament curve uses the calibrated range.
        DynamicPrintConfig &pcfg = bundle->prints.get_edited_preset().config;
        pcfg.set_key_value("small_hole_min_diameter", new ConfigOptionFloat(d_min));
        pcfg.set_key_value("small_hole_max_diameter", new ConfigOptionFloat(d_max));

        if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_FILAMENT)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (Tab *ptab = wxGetApp().get_tab(Preset::TYPE_PRINT)) {
            ptab->load_current_preset();
            ptab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        char msg[240];
        std::snprintf(msg, sizeof(msg),
            "Applied %s Filament Hole Curve -> Base Hole %+.3f mm, Small-Hole Boost %+.3f mm (Ø%.1f->%.1f mm). Remember to save your Filament preset!",
            annealed ? "Annealed" : "Standard", hole_comp, boost, d_min, d_max);
        call_web_handler({
            {"cmd",     "notify"},
            {"presets", build_preset_snapshot()},
            {"message", std::string(msg)}
        }, wxT("HandleBoltBearingCalib"));
    });
}

void BoltBearingStudioDialog::on_script_message(const nlohmann::json &payload)
{
    if (handle_common_script_command(payload, wxID_CANCEL))
        return;

    std::string cmd = payload.value("command", "");
    if (cmd.empty())
        cmd = payload.value("cmd", "");

    if (cmd == "ready") {
        call_web_handler(build_init_payload(), wxT("HandleBoltBearingCalib"));
    } else if (cmd == "refresh_presets") {
        call_web_handler({
            {"cmd",     "presets"},
            {"presets", build_preset_snapshot()}
        }, wxT("HandleBoltBearingCalib"));
    } else if (cmd == "save_session") {
        if (payload.contains("session"))
            save_session_to_disk(payload["session"]);
    } else if (cmd == "generate_plate") {
        handle_generate_plate(payload);
    } else if (cmd == "fit_curve") {
        handle_fit_curve(payload);
    } else if (cmd == "apply_process_curve") {
        handle_apply_process_curve(payload);
    } else if (cmd == "apply_filament_std") {
        handle_apply_filament_curve(payload, false);
    } else if (cmd == "apply_filament_ann") {
        handle_apply_filament_curve(payload, true);
    } else if (cmd == "close") {
        const auto alive = m_alive;
        wxGetApp().CallAfter([this, alive]() {
            if (!alive || !alive->load())
                return;
            if (IsModal())
                EndModal(wxID_CANCEL);
            else
                Close();
        });
    }
}

}} // namespace Slic3r::GUI
