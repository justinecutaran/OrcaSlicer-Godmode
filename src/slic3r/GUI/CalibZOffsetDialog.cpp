#include "CalibZOffsetDialog.hpp"

#include "BedTypeProfilesDialog.hpp"
#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_ObjectList.hpp"
#include "I18N.hpp"
#include "PartPlate.hpp"
#include "Plater.hpp"
#include "format.hpp"
#include "libslic3r/PlateModifierHost.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/calib.hpp"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>

#include <cmath>
#include <cstdio>

namespace Slic3r::GUI {

namespace {
constexpr double kDefaultSafetyFloorMm = -0.20;
}

CalibZOffsetDialog::CalibZOffsetDialog(wxWindow *parent, Plater *plater)
    : DPIDialog(parent, wxID_ANY, _L("Z-Offset Multi-Patch Calibration"),
                wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_plater(plater)
{
    auto *root = new wxBoxSizer(wxVERTICAL);

    auto *intro = new wxStaticText(
        this, wxID_ANY,
        _L("Generates a single 1-layer multi-patch calibration plate printed By object from highest Z (+) down to lowest Z (-) "
           "so you can dial in first-layer squish safely in one 2–3 minute run and abort early if the closest patches scrape."));
    intro->Wrap(FromDIP(600));
    root->Add(intro, 0, wxEXPAND | wxALL, FromDIP(10));

    // Baseline status
    m_baseline_label = new wxStaticText(this, wxID_ANY, wxEmptyString);
    wxFont bold_font = m_baseline_label->GetFont();
    bold_font.MakeBold();
    m_baseline_label->SetFont(bold_font);
    root->Add(m_baseline_label, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // Parameters box
    auto *param_box = new wxStaticBoxSizer(wxVERTICAL, this, _L("Test Patch Parameters"));
    auto *grid      = new wxFlexGridSizer(4, FromDIP(8), FromDIP(12));
    grid->AddGrowableCol(1, 1);
    grid->AddGrowableCol(3, 1);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Start Z-offset (mm):")), 0, wxALIGN_CENTER_VERTICAL);
    m_start_z_spin = new wxSpinCtrlDouble(this, wxID_ANY, "-0.060", wxDefaultPosition, FromDIP(wxSize(110, -1)),
                                          wxSP_ARROW_KEYS, -0.50, 0.50, -0.06, 0.005);
    m_start_z_spin->SetDigits(3);
    grid->Add(m_start_z_spin, 0, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("End Z-offset (mm):")), 0, wxALIGN_CENTER_VERTICAL);
    m_end_z_spin = new wxSpinCtrlDouble(this, wxID_ANY, "0.060", wxDefaultPosition, FromDIP(wxSize(110, -1)),
                                        wxSP_ARROW_KEYS, -0.50, 0.50, 0.06, 0.005);
    m_end_z_spin->SetDigits(3);
    grid->Add(m_end_z_spin, 0, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Step size (mm):")), 0, wxALIGN_CENTER_VERTICAL);
    m_step_z_spin = new wxSpinCtrlDouble(this, wxID_ANY, "0.020", wxDefaultPosition, FromDIP(wxSize(110, -1)),
                                         wxSP_ARROW_KEYS, 0.005, 0.20, 0.02, 0.005);
    m_step_z_spin->SetDigits(3);
    grid->Add(m_step_z_spin, 0, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Patch size (mm):")), 0, wxALIGN_CENTER_VERTICAL);
    m_patch_size_spin = new wxSpinCtrlDouble(this, wxID_ANY, "35.0", wxDefaultPosition, FromDIP(wxSize(110, -1)),
                                             wxSP_ARROW_KEYS, 15.0, 80.0, 35.0, 5.0);
    m_patch_size_spin->SetDigits(1);
    grid->Add(m_patch_size_spin, 0, wxEXPAND);

    param_box->Add(grid, 0, wxEXPAND | wxALL, FromDIP(6));

    m_label_tab_check = new wxCheckBox(this, wxID_ANY, _L("Add 2-layer embossed value tab on top edge of each patch"));
    m_label_tab_check->SetValue(true);
    param_box->Add(m_label_tab_check, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    m_allow_floor_check = new wxCheckBox(
        this, wxID_ANY,
        _L("Override -0.200 mm hard safety floor (NOT recommended — nozzle may contact build plate)"));
    m_allow_floor_check->SetValue(false);
    param_box->Add(m_allow_floor_check, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));

    m_preview_label = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_preview_label->Wrap(FromDIP(580));
    param_box->Add(m_preview_label, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

    m_safety_warning = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_safety_warning->SetForegroundColour(wxColour(217, 119, 6));
    m_safety_warning->Wrap(FromDIP(580));
    param_box->Add(m_safety_warning, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

    auto *gen_btn = new wxButton(this, wxID_ANY, _L("Generate Calibration Plate (By Object)"));
    gen_btn->SetDefault();
    param_box->Add(gen_btn, 0, wxALIGN_RIGHT | wxALL, FromDIP(6));

    root->Add(param_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // Inline Visual Reading Guide
    auto *guide_box = new wxStaticBoxSizer(wxVERTICAL, this, _L("Visual Reading Guide"));
    auto *guide_txt = new wxStaticText(
        this, wxID_ANY,
        _L("• Too High (+):  Separated strands / visible gaps between lines, rough matte underside, easily splits apart.\n"
           "• Target (Best): Smooth, fused, glass-flat single sheet with invisible seam lines and crisp solid corners.\n"
           "• Too Low (-):   Wavy ripples, translucent squished ridges, plough marks, or audible nozzle scraping."));
    guide_txt->Wrap(FromDIP(580));
    guide_box->Add(guide_txt, 0, wxEXPAND | wxALL, FromDIP(6));
    root->Add(guide_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // 1-Click Apply Winning Offset box
    auto *apply_box = new wxStaticBoxSizer(wxVERTICAL, this, _L("Apply Winning Patch Offset"));
    auto *apply_row = new wxBoxSizer(wxHORIZONTAL);
    apply_row->Add(new wxStaticText(this, wxID_ANY, _L("Winning patch:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_winner_choice = new wxChoice(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(160, -1)));
    apply_row->Add(m_winner_choice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    apply_row->Add(new wxStaticText(this, wxID_ANY, _L("Or enter delta (mm):")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_winner_spin = new wxSpinCtrlDouble(this, wxID_ANY, "0.000", wxDefaultPosition, FromDIP(wxSize(100, -1)),
                                         wxSP_ARROW_KEYS, -1.0, 1.0, 0.0, 0.005);
    m_winner_spin->SetDigits(3);
    apply_row->Add(m_winner_spin, 0, wxALIGN_CENTER_VERTICAL);
    apply_box->Add(apply_row, 0, wxEXPAND | wxALL, FromDIP(6));

    auto *apply_btns = new wxBoxSizer(wxHORIZONTAL);
    auto *apply_bt_btn    = new wxButton(this, wxID_ANY, _L("Apply to Active Bed Type Profile (Persistent)"));
    auto *apply_plate_btn = new wxButton(this, wxID_ANY, _L("Apply to Active Plate Only (plate_z_offset)"));
    apply_btns->Add(apply_bt_btn, 0, wxRIGHT, FromDIP(8));
    apply_btns->Add(apply_plate_btn, 0);
    apply_box->Add(apply_btns, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

    root->Add(apply_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    auto *close_row = new wxBoxSizer(wxHORIZONTAL);
    close_row->AddStretchSpacer();
    auto *close_btn = new wxButton(this, wxID_CLOSE, _L("Close"));
    close_row->Add(close_btn, 0);
    root->Add(close_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // Bindings
    auto on_spin = [this](wxSpinDoubleEvent &) { update_patch_preview(); };
    auto on_chk  = [this](wxCommandEvent &) { update_patch_preview(); };
    m_start_z_spin->Bind(wxEVT_SPINCTRLDOUBLE, on_spin);
    m_end_z_spin->Bind(wxEVT_SPINCTRLDOUBLE, on_spin);
    m_step_z_spin->Bind(wxEVT_SPINCTRLDOUBLE, on_spin);
    m_patch_size_spin->Bind(wxEVT_SPINCTRLDOUBLE, on_spin);
    m_label_tab_check->Bind(wxEVT_CHECKBOX, on_chk);
    m_allow_floor_check->Bind(wxEVT_CHECKBOX, on_chk);

    m_winner_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) {
        if (m_updating_winner)
            return;
        const int sel = m_winner_choice->GetSelection();
        if (sel >= 0 && static_cast<size_t>(sel) < m_current_deltas.size()) {
            m_updating_winner = true;
            m_winner_spin->SetValue(m_current_deltas[sel]);
            m_updating_winner = false;
        }
    });

    gen_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_generate_plate(); });
    apply_bt_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_apply_to_bed_type(); });
    apply_plate_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_apply_to_plate(); });
    close_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Hide(); });

    refresh_baseline_info();
    update_patch_preview();

    wxGetApp().UpdateDlgDarkUI(this);
    SetSizerAndFit(root);
    CenterOnParent();
}

void CalibZOffsetDialog::on_dpi_changed(const wxRect &)
{
    Fit();
    Refresh();
}

void CalibZOffsetDialog::refresh_baseline_info()
{
    if (!wxGetApp().preset_bundle)
        return;
    const DynamicPrintConfig full_cfg = wxGetApp().preset_bundle->full_config();
    const BedType active_bt = full_cfg.has("curr_bed_type") ? full_cfg.opt_enum<BedType>("curr_bed_type") : btPEI;
    const std::string summary = format_bed_type_z_summary(full_cfg, active_bt, false);
    m_baseline_label->SetLabel(_L("Current Baseline: ") + from_u8(summary));
}

void CalibZOffsetDialog::update_patch_preview()
{
    refresh_baseline_info();

    const double start_z = m_start_z_spin->GetValue();
    const double end_z   = m_end_z_spin->GetValue();
    const double step_z  = m_step_z_spin->GetValue();
    const bool allow_below = m_allow_floor_check->GetValue();

    m_current_deltas = compute_z_offset_calib_steps(start_z, end_z, step_z);

    double baseline_z = 0.0;
    if (wxGetApp().preset_bundle) {
        const DynamicPrintConfig full_cfg = wxGetApp().preset_bundle->full_config();
        const BedType active_bt = full_cfg.has("curr_bed_type") ? full_cfg.opt_enum<BedType>("curr_bed_type") : btPEI;
        const bool is_bbl = wxGetApp().preset_bundle->is_bbl_vendor();
        const auto bed_profile = lookup_active_bed_type_profile_for_config(full_cfg, false);
        if (is_bbl) {
            const double start_g29 = evaluate_start_gcode_g29_1_z(full_cfg, active_bt);
            if (bed_profile.has_value()) {
                baseline_z = (bed_profile->z_offset_mode == BedTypeZOffsetMode::Override)
                                 ? bed_profile->z_offset_mm
                                 : (start_g29 + bed_profile->z_offset_mm);
            } else {
                baseline_z = start_g29;
            }
        } else {
            baseline_z = full_cfg.opt_float("z_offset") + (bed_profile.has_value() ? bed_profile->z_offset_mm : 0.0);
        }
    }

    std::string seq;
    int clamped_count = 0;
    m_updating_winner = true;
    m_winner_choice->Clear();
    char buf[64];
    for (size_t i = 0; i < m_current_deltas.size(); ++i) {
        bool was_clamped = false;
        const double total = clamp_z_offset_calib_total(
            baseline_z, m_current_deltas[i], kDefaultSafetyFloorMm, allow_below, &was_clamped);
        if (was_clamped)
            ++clamped_count;
        if (i > 0)
            seq += "  ->  ";
        std::snprintf(buf, sizeof(buf), "#%zu (%+.3f -> %.3f)", i + 1, m_current_deltas[i], total);
        seq += buf;

        std::snprintf(buf, sizeof(buf), "Patch #%zu (%+.3f mm)", i + 1, m_current_deltas[i]);
        m_winner_choice->Append(from_u8(buf));
    }
    if (!m_current_deltas.empty()) {
        const size_t mid = m_current_deltas.size() / 2;
        m_winner_choice->SetSelection(static_cast<int>(mid));
        m_winner_spin->SetValue(m_current_deltas[mid]);
    }
    m_updating_winner = false;

    m_preview_label->SetLabel(
        format_wxstr(_L("Print order (%1% patches, highest Z first -> lowest Z last):\n%2%"),
                     static_cast<int>(m_current_deltas.size()), from_u8(seq)));
    m_preview_label->Wrap(FromDIP(580));

    if (clamped_count > 0) {
        m_safety_warning->SetLabel(
            format_wxstr(_L("Safety guard active: %1% patch(es) would drop below %2% mm and will be clamped to %2% mm."),
                         clamped_count, wxString::Format("%.3f", kDefaultSafetyFloorMm)));
        m_safety_warning->Show();
    } else {
        m_safety_warning->SetLabel(wxEmptyString);
        m_safety_warning->Hide();
    }
    Layout();
    Fit();
}

void CalibZOffsetDialog::on_generate_plate()
{
    if (!m_plater)
        return;

    std::string err;
    const bool ok = m_plater->calib_z_offset_plate(
        m_start_z_spin->GetValue(),
        m_end_z_spin->GetValue(),
        m_step_z_spin->GetValue(),
        m_patch_size_spin->GetValue(),
        m_label_tab_check->GetValue(),
        kDefaultSafetyFloorMm,
        m_allow_floor_check->GetValue(),
        &err);
    if (!ok && !err.empty()) {
        wxMessageBox(from_u8(err), _L("Z-Offset Calibration"), wxOK | wxICON_WARNING, this);
    }
}

void CalibZOffsetDialog::on_apply_to_bed_type()
{
    if (!m_plater || !wxGetApp().preset_bundle)
        return;

    const double delta = m_winner_spin->GetValue();
    const DynamicPrintConfig full_cfg = wxGetApp().preset_bundle->full_config();
    const std::string pkey = BedTypeHardwareProfile::canonical_printer_key(full_cfg);
    const BedType active_bt = m_plater->sidebar().get_cur_select_bed_type();
    const std::string active_custom = m_plater->sidebar().get_cur_select_custom_plate();

    BedTypeHardwareProfile profile;
    if (auto existing = lookup_active_bed_type_profile_for_config(full_cfg, false); existing.has_value()) {
        profile = *existing;
    } else {
        profile.base_bed_type = active_bt;
        profile.is_custom     = !active_custom.empty();
        profile.name          = profile.is_custom ? active_custom : bed_type_display_label(active_bt);
    }
    profile.z_offset_mm = std::clamp(profile.z_offset_mm + delta, -2.0, 2.0);
    save_bed_type_profile_to_app_config(pkey, profile);
    m_plater->sidebar().refresh_bed_type_profiles_ui();
    update_patch_preview();

    wxMessageBox(
        format_wxstr(_L("Updated persistent Z-offset for %1% to %2% mm (applied delta %3% mm)."),
                     from_u8(profile.display_name()),
                     wxString::Format("%+.3f", profile.z_offset_mm),
                     wxString::Format("%+.3f", delta)),
        _L("Z-Offset Applied"), wxOK | wxICON_INFORMATION, this);
}

void CalibZOffsetDialog::on_apply_to_plate()
{
    if (!m_plater)
        return;

    PartPlate *plate = m_plater->get_partplate_list().get_curr_plate();
    if (!plate || !plate->config())
        return;

    const double delta = m_winner_spin->GetValue();
    const double cur_z = plate->config()->has("plate_z_offset") ? plate->config()->opt_float("plate_z_offset") : 0.0;
    const double next_z = std::clamp(cur_z + delta, -2.0, 2.0);
    plate->config()->set_key_value("plate_z_offset", new ConfigOptionFloat(next_z));
    plate->plate_host().config().set_key_value("plate_z_offset", new ConfigOptionFloat(next_z));
    plate->update_slice_result_valid_state(false);
    if (wxGetApp().obj_list())
        wxGetApp().obj_list()->update_and_show_object_settings_item();
    m_plater->update();

    wxMessageBox(
        format_wxstr(_L("Set active plate Z-offset compensation (plate_z_offset) to %1% mm."),
                     wxString::Format("%+.3f", next_z)),
        _L("Z-Offset Applied"), wxOK | wxICON_INFORMATION, this);
}

} // namespace Slic3r::GUI
