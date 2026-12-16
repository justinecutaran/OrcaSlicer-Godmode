#include "BedTypeProfilesDialog.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "Plater.hpp"
#include "format.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/PlaceholderParser.hpp"
#include "libslic3r/PresetBundle.hpp"

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/listctrl.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Slic3r::GUI {

std::optional<BedTypeHardwareProfile> lookup_active_bed_type_profile_for_config(
    const DynamicPrintConfig &cfg,
    bool                      plate_has_explicit_bed_type)
{
    AppConfig *app_cfg = wxGetApp().app_config;
    if (!app_cfg || !app_cfg->has_section(BedTypeHardwareProfile::kAppConfigSection))
        return std::nullopt;

    const std::string printer_key = BedTypeHardwareProfile::canonical_printer_key(cfg);
    const BedType active_bt = cfg.has("curr_bed_type") ? cfg.opt_enum<BedType>("curr_bed_type") : btDefault;
    return lookup_active_bed_type_profile(
        app_cfg->get_section(BedTypeHardwareProfile::kAppConfigSection),
        printer_key, active_bt, plate_has_explicit_bed_type);
}

std::vector<BedTypeHardwareProfile> list_custom_bed_type_profiles_for_printer(
    const std::string &printer_key)
{
    AppConfig *app_cfg = wxGetApp().app_config;
    if (!app_cfg || !app_cfg->has_section(BedTypeHardwareProfile::kAppConfigSection))
        return {};
    return list_custom_bed_type_profiles(
        app_cfg->get_section(BedTypeHardwareProfile::kAppConfigSection),
        printer_key);
}

void save_bed_type_profile_to_app_config(
    const std::string            &printer_key,
    const BedTypeHardwareProfile &profile)
{
    AppConfig *app_cfg = wxGetApp().app_config;
    if (!app_cfg || printer_key.empty())
        return;

    if (profile.is_custom) {
        if (profile.name.empty())
            return;
        app_cfg->set(BedTypeHardwareProfile::kAppConfigSection,
                     BedTypeHardwareProfile::custom_storage_key(printer_key, profile.name),
                     profile.serialize_fields());
    } else if (profile.base_bed_type > btDefault && profile.base_bed_type < btCount) {
        const std::string key = BedTypeHardwareProfile::builtin_storage_key(printer_key, profile.base_bed_type);
        if (profile.is_default())
            app_cfg->erase(BedTypeHardwareProfile::kAppConfigSection, key);
        else
            app_cfg->set(BedTypeHardwareProfile::kAppConfigSection, key, profile.serialize_fields());
    }
    app_cfg->save();
}

void delete_custom_bed_type_profile_from_app_config(
    const std::string &printer_key,
    const std::string &custom_name)
{
    AppConfig *app_cfg = wxGetApp().app_config;
    if (!app_cfg || printer_key.empty() || custom_name.empty())
        return;

    app_cfg->erase(BedTypeHardwareProfile::kAppConfigSection,
                   BedTypeHardwareProfile::custom_storage_key(printer_key, custom_name));
    if (get_active_custom_bed_type_from_app_config(printer_key) == custom_name)
        app_cfg->erase(BedTypeHardwareProfile::kAppConfigSection,
                       BedTypeHardwareProfile::active_custom_storage_key(printer_key));
    app_cfg->save();
}

void set_active_custom_bed_type_in_app_config(
    const std::string &printer_key,
    const std::string &custom_name)
{
    AppConfig *app_cfg = wxGetApp().app_config;
    if (!app_cfg || printer_key.empty())
        return;

    const std::string key = BedTypeHardwareProfile::active_custom_storage_key(printer_key);
    if (custom_name.empty())
        app_cfg->erase(BedTypeHardwareProfile::kAppConfigSection, key);
    else
        app_cfg->set(BedTypeHardwareProfile::kAppConfigSection, key, custom_name);
    app_cfg->save();
}

std::string get_active_custom_bed_type_from_app_config(
    const std::string &printer_key)
{
    AppConfig *app_cfg = wxGetApp().app_config;
    if (!app_cfg || printer_key.empty() || !app_cfg->has_section(BedTypeHardwareProfile::kAppConfigSection))
        return {};
    return app_cfg->get(BedTypeHardwareProfile::kAppConfigSection,
                        BedTypeHardwareProfile::active_custom_storage_key(printer_key));
}

double evaluate_start_gcode_g29_1_z(const DynamicPrintConfig &cfg, BedType bt)
{
    const auto *start_opt = cfg.opt<ConfigOptionString>("machine_start_gcode");
    if (!start_opt || start_opt->value.empty())
        return 0.0;

    DynamicPrintConfig eval_cfg = cfg;
    if (bt > btDefault && bt < btCount)
        eval_cfg.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(bt));

    try {
        PlaceholderParser parser;
        parser.apply_config(eval_cfg);
        const std::string evaluated = parser.process(start_opt->value, 0);
        return parse_last_g29_1_z_offset(evaluated);
    } catch (...) {
        // Fallback: parse raw start G-code if template contains export-only variables
        return parse_last_g29_1_z_offset(start_opt->value);
    }
}

std::string format_bed_type_z_summary(
    const DynamicPrintConfig &cfg,
    BedType                   bt,
    bool                      plate_has_explicit_bed_type,
    double                    plate_z_override,
    bool                      has_plate_z_override)
{
    const double base_z = evaluate_start_gcode_g29_1_z(cfg, bt);
    DynamicPrintConfig lookup_cfg = cfg;
    if (bt > btDefault && bt < btCount)
        lookup_cfg.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(bt));

    const auto profile = lookup_active_bed_type_profile_for_config(lookup_cfg, plate_has_explicit_bed_type);
    const bool is_bbl = wxGetApp().preset_bundle && wxGetApp().preset_bundle->is_bbl_vendor();

    char buf[256];
    if (has_plate_z_override && std::abs(plate_z_override) > EPSILON) {
        if (is_bbl) {
            std::snprintf(buf, sizeof(buf),
                          "Plate override %+.3f mm (Start G-code %+.3f -> Final G29.1 Z%.3f)",
                          plate_z_override, base_z, base_z + plate_z_override);
        } else {
            std::snprintf(buf, sizeof(buf), "Plate override %+.3f mm", plate_z_override);
        }
        return std::string(buf);
    }

    if (profile.has_value() &&
        (std::abs(profile->z_offset_mm) > EPSILON || profile->z_offset_mode == BedTypeZOffsetMode::Override)) {
        const double total_z = (profile->z_offset_mode == BedTypeZOffsetMode::Override)
                                   ? profile->z_offset_mm
                                   : (base_z + profile->z_offset_mm);
        if (is_bbl) {
            if (profile->z_offset_mode == BedTypeZOffsetMode::Override) {
                std::snprintf(buf, sizeof(buf),
                              "Inherited from %s: %+.3f mm Override (Start G-code %+.3f -> Final G29.1 Z%.3f)",
                              profile->display_name().c_str(), profile->z_offset_mm, base_z, total_z);
            } else {
                std::snprintf(buf, sizeof(buf),
                              "Inherited from %s: %+.3f mm (Start G-code %+.3f -> Final G29.1 Z%.3f)",
                              profile->display_name().c_str(), profile->z_offset_mm, base_z, total_z);
            }
        } else {
            std::snprintf(buf, sizeof(buf),
                          "Inherited from %s: %+.3f mm",
                          profile->display_name().c_str(), profile->z_offset_mm);
        }
        return std::string(buf);
    }

    if (is_bbl) {
        std::snprintf(buf, sizeof(buf),
                      "Inherited from %s: 0.000 mm (Start G-code G29.1 Z%.3f)",
                      bed_type_display_label(bt).c_str(), base_z);
    } else {
        std::snprintf(buf, sizeof(buf),
                      "Inherited from %s: 0.000 mm (no offset)",
                      bed_type_display_label(bt).c_str());
    }
    return std::string(buf);
}

BedTypeProfilesDialog::BedTypeProfilesDialog(
    wxWindow                   *parent,
    const DynamicPrintConfig   &printer_full_config,
    const std::vector<BedType> &supported_bed_types,
    BedType                     initial_bed_type,
    const std::string          &initial_custom_plate)
    : DPIDialog(parent, wxID_ANY, _L("Bed Plate Z-Offset & Thermal Profiles"),
                wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_full_config(printer_full_config)
    , m_printer_key(BedTypeHardwareProfile::canonical_printer_key(printer_full_config))
    , m_is_bbl_printer(wxGetApp().preset_bundle && wxGetApp().preset_bundle->is_bbl_vendor())
    , m_supported_bed_types(supported_bed_types)
{
    if (m_supported_bed_types.empty()) {
        for (int b = static_cast<int>(btPC); b < static_cast<int>(btCount); ++b)
            m_supported_bed_types.push_back(static_cast<BedType>(b));
    }

    load_rows(m_supported_bed_types);

    auto *root_sizer = new wxBoxSizer(wxVERTICAL);

    auto *header = new wxStaticText(
        this, wxID_ANY,
        format_wxstr(_L("Persistent physical build-plate profiles for printer: %1%\n"
                        "Values apply automatically across all new projects and plates whenever that Bed Type is selected. "
                        "Per-plate Objects -> Plate N settings override these defaults."),
                     from_u8(m_printer_key)));
    header->Wrap(FromDIP(680));
    root_sizer->Add(header, 0, wxEXPAND | wxALL, FromDIP(10));

    // Table of all Bed Types + Custom Plates
    m_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(700, 210)),
                            wxLC_REPORT | wxLC_SINGLE_SEL | wxBORDER_SUNKEN);
    m_list->InsertColumn(0, _L("Physical Plate / Bed Type"), wxLIST_FORMAT_LEFT, FromDIP(195));
    m_list->InsertColumn(1, _L("Z-Offset"),                  wxLIST_FORMAT_RIGHT, FromDIP(85));
    m_list->InsertColumn(2, _L("Z Mode"),                    wxLIST_FORMAT_LEFT, FromDIP(80));
    m_list->InsertColumn(3, m_is_bbl_printer ? _L("Final G29.1 Z") : _L("Effective Z"),
                         wxLIST_FORMAT_RIGHT, FromDIP(100));
    m_list->InsertColumn(4, _L("Hold Layers"),               wxLIST_FORMAT_RIGHT, FromDIP(80));
    m_list->InsertColumn(5, _L("Temp Override / Delta"),     wxLIST_FORMAT_LEFT, FromDIP(145));
    root_sizer->Add(m_list, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));

    // Table action bar
    auto *table_btns = new wxBoxSizer(wxHORIZONTAL);
    auto *add_btn    = new wxButton(this, wxID_ANY, _L("+ Add Custom Plate..."));
    m_delete_btn     = new wxButton(this, wxID_ANY, _L("Delete Custom Plate"));
    m_reset_btn      = new wxButton(this, wxID_ANY, _L("Reset Selected Row"));
    table_btns->Add(add_btn, 0, wxRIGHT, FromDIP(6));
    table_btns->Add(m_delete_btn, 0, wxRIGHT, FromDIP(6));
    table_btns->Add(m_reset_btn, 0);
    table_btns->AddStretchSpacer();
    root_sizer->Add(table_btns, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Selected-row editor box
    auto *edit_box   = new wxStaticBoxSizer(wxVERTICAL, this, _L("Selected Plate Settings"));
    m_editor_title   = new wxStaticText(this, wxID_ANY, wxEmptyString);
    wxFont bold_font = m_editor_title->GetFont();
    bold_font.MakeBold();
    m_editor_title->SetFont(bold_font);
    edit_box->Add(m_editor_title, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));

    auto *grid = new wxFlexGridSizer(4, FromDIP(8), FromDIP(12));
    grid->AddGrowableCol(1, 1);
    grid->AddGrowableCol(3, 1);

    // Row 1: Z-Offset & Z Mode
    grid->Add(new wxStaticText(this, wxID_ANY, _L("Z-Offset (mm):")), 0, wxALIGN_CENTER_VERTICAL);
    m_z_spin = new wxSpinCtrlDouble(this, wxID_ANY, "0.000", wxDefaultPosition, FromDIP(wxSize(120, -1)),
                                    wxSP_ARROW_KEYS, -2.0, 2.0, 0.0, 0.005);
    m_z_spin->SetDigits(3);
    grid->Add(m_z_spin, 0, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Z-Offset Mode:")), 0, wxALIGN_CENTER_VERTICAL);
    m_z_mode_choice = new wxChoice(this, wxID_ANY);
    m_z_mode_choice->Append(_L("Additive to start G-code G29.1"));
    m_z_mode_choice->Append(_L("Override start G-code G29.1"));
    grid->Add(m_z_mode_choice, 0, wxEXPAND);

    // Row 2: Initial Layer Temp & Hold Layers
    grid->Add(new wxStaticText(this, wxID_ANY, _L("Initial Layer Bed Temp (°C, 0=inherit):")), 0, wxALIGN_CENTER_VERTICAL);
    m_t_init_spin = new wxSpinCtrl(this, wxID_ANY, "0", wxDefaultPosition, FromDIP(wxSize(120, -1)),
                                   wxSP_ARROW_KEYS, 0, 150, 0);
    grid->Add(m_t_init_spin, 0, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Hold Initial Temp (layers):")), 0, wxALIGN_CENTER_VERTICAL);
    m_t_hold_spin = new wxSpinCtrl(this, wxID_ANY, "1", wxDefaultPosition, FromDIP(wxSize(120, -1)),
                                   wxSP_ARROW_KEYS, 1, 50, 1);
    grid->Add(m_t_hold_spin, 0, wxEXPAND);

    // Row 3: Other Layers Temp & Relative Delta
    grid->Add(new wxStaticText(this, wxID_ANY, _L("Other Layers Bed Temp (°C, 0=inherit):")), 0, wxALIGN_CENTER_VERTICAL);
    m_t_other_spin = new wxSpinCtrl(this, wxID_ANY, "0", wxDefaultPosition, FromDIP(wxSize(120, -1)),
                                    wxSP_ARROW_KEYS, 0, 150, 0);
    grid->Add(m_t_other_spin, 0, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Relative Bed Temp Delta (°C):")), 0, wxALIGN_CENTER_VERTICAL);
    m_t_delta_spin = new wxSpinCtrl(this, wxID_ANY, "0", wxDefaultPosition, FromDIP(wxSize(120, -1)),
                                    wxSP_ARROW_KEYS, -50, 50, 0);
    m_t_delta_spin->SetToolTip(_L("Optional offset applied to filament bed temperatures when explicit overrides are 0 (e.g. -15 °C for CryoGrip)."));
    grid->Add(m_t_delta_spin, 0, wxEXPAND);

    // Row 4: Base Bed Type (editable for custom plates only)
    grid->Add(new wxStaticText(this, wxID_ANY, _L("Base Firmware Bed Type:")), 0, wxALIGN_CENTER_VERTICAL);
    m_base_bt_choice = new wxChoice(this, wxID_ANY);
    for (BedType bt : m_supported_bed_types)
        m_base_bt_choice->Append(from_u8(bed_type_display_label(bt)));
    grid->Add(m_base_bt_choice, 0, wxEXPAND);
    grid->AddSpacer(0);
    grid->AddSpacer(0);

    edit_box->Add(grid, 0, wxEXPAND | wxALL, FromDIP(6));

    m_preview_banner = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_preview_banner->SetFont(bold_font);
    edit_box->Add(m_preview_banner, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM | wxTOP, FromDIP(6));

    root_sizer->Add(edit_box, 0, wxEXPAND | wxALL, FromDIP(10));

    // OK / Cancel buttons
    auto *dlg_btns = new wxBoxSizer(wxHORIZONTAL);
    dlg_btns->AddStretchSpacer();
    auto *save_btn   = new wxButton(this, wxID_OK, _L("Save & Apply"));
    auto *cancel_btn = new wxButton(this, wxID_CANCEL, _L("Cancel"));
    save_btn->SetDefault();
    dlg_btns->Add(save_btn, 0, wxRIGHT, FromDIP(8));
    dlg_btns->Add(cancel_btn, 0);
    root_sizer->Add(dlg_btns, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    // Event bindings
    m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) {
        if (!m_updating_ui)
            select_row(static_cast<int>(e.GetIndex()));
    });
    auto on_edit = [this](wxCommandEvent &) {
        if (!m_updating_ui)
            apply_editor_to_selection();
    };
    auto on_spin_d = [this](wxSpinDoubleEvent &) {
        if (!m_updating_ui)
            apply_editor_to_selection();
    };
    auto on_spin_i = [this](wxSpinEvent &) {
        if (!m_updating_ui)
            apply_editor_to_selection();
    };
    m_z_spin->Bind(wxEVT_SPINCTRLDOUBLE, on_spin_d);
    m_z_mode_choice->Bind(wxEVT_CHOICE, on_edit);
    m_t_init_spin->Bind(wxEVT_SPINCTRL, on_spin_i);
    m_t_hold_spin->Bind(wxEVT_SPINCTRL, on_spin_i);
    m_t_other_spin->Bind(wxEVT_SPINCTRL, on_spin_i);
    m_t_delta_spin->Bind(wxEVT_SPINCTRL, on_spin_i);
    m_base_bt_choice->Bind(wxEVT_CHOICE, on_edit);

    add_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_add_custom_plate(); });
    m_delete_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_delete_custom_plate(); });
    m_reset_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_reset_row(); });
    save_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        apply_editor_to_selection();
        persist_all_rows();
        EndModal(wxID_OK);
    });

    populate_list();

    // Pre-select the active custom plate or built-in bed type
    int initial_sel = 0;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (!initial_custom_plate.empty() && m_rows[i].profile.is_custom &&
            m_rows[i].profile.name == initial_custom_plate) {
            initial_sel = static_cast<int>(i);
            break;
        }
        if (initial_custom_plate.empty() && !m_rows[i].profile.is_custom &&
            m_rows[i].profile.base_bed_type == initial_bed_type) {
            initial_sel = static_cast<int>(i);
            break;
        }
    }
    if (!m_rows.empty()) {
        m_list->SetItemState(initial_sel, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED,
                             wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
        select_row(initial_sel);
    }

    wxGetApp().UpdateDlgDarkUI(this);
    SetSizerAndFit(root_sizer);
    CenterOnParent();
}

void BedTypeProfilesDialog::on_dpi_changed(const wxRect &suggested_rect)
{
    SetMinSize(FromDIP(wxSize(720, 480)));
    Fit();
    Refresh();
}

void BedTypeProfilesDialog::load_rows(const std::vector<BedType> &supported_bed_types)
{
    m_rows.clear();
    AppConfig *app_cfg = wxGetApp().app_config;
    const bool has_sec = app_cfg && app_cfg->has_section(BedTypeHardwareProfile::kAppConfigSection);
    const std::map<std::string, std::string> empty_sec;
    const auto &sec = has_sec ? app_cfg->get_section(BedTypeHardwareProfile::kAppConfigSection) : empty_sec;

    for (BedType bt : supported_bed_types) {
        RowEntry entry;
        entry.profile.base_bed_type = bt;
        entry.profile.name          = bed_type_display_label(bt);
        entry.profile.is_custom     = false;
        const std::string key       = BedTypeHardwareProfile::builtin_storage_key(m_printer_key, bt);
        if (auto it = sec.find(key); it != sec.end()) {
            if (auto parsed = BedTypeHardwareProfile::deserialize_fields(entry.profile.name, false, it->second)) {
                entry.profile               = *parsed;
                entry.profile.base_bed_type = bt;
            }
        }
        entry.base_g29_z = evaluate_start_gcode_g29_1_z(m_full_config, bt);
        m_rows.push_back(std::move(entry));
    }

    for (auto &custom_p : list_custom_bed_type_profiles(sec, m_printer_key)) {
        RowEntry entry;
        entry.base_g29_z = evaluate_start_gcode_g29_1_z(m_full_config, custom_p.base_bed_type);
        entry.profile    = std::move(custom_p);
        m_rows.push_back(std::move(entry));
    }
}

void BedTypeProfilesDialog::populate_list()
{
    m_updating_ui = true;
    m_list->DeleteAllItems();
    for (size_t i = 0; i < m_rows.size(); ++i) {
        m_list->InsertItem(static_cast<long>(i), wxEmptyString);
        update_row_text(static_cast<int>(i));
    }
    m_updating_ui = false;
}

void BedTypeProfilesDialog::update_row_text(int row_idx)
{
    if (row_idx < 0 || static_cast<size_t>(row_idx) >= m_rows.size())
        return;

    const auto &r = m_rows[row_idx];
    const auto &p = r.profile;

    std::string label = p.display_name();
    if (p.is_custom)
        label += " [Custom]";
    m_list->SetItem(row_idx, 0, from_u8(label));

    char buf[64];
    std::snprintf(buf, sizeof(buf), "%+.3f mm", p.z_offset_mm);
    m_list->SetItem(row_idx, 1, from_u8(buf));

    m_list->SetItem(row_idx, 2, p.z_offset_mode == BedTypeZOffsetMode::Override ? _L("Override") : _L("Additive"));

    const double final_z = m_is_bbl_printer
                               ? (p.z_offset_mode == BedTypeZOffsetMode::Override ? p.z_offset_mm : (r.base_g29_z + p.z_offset_mm))
                               : p.z_offset_mm;
    std::snprintf(buf, sizeof(buf), "%+.3f mm", final_z);
    m_list->SetItem(row_idx, 3, from_u8(buf));

    m_list->SetItem(row_idx, 4, wxString::Format("%d", p.bed_temp_initial_layers));

    std::string temp_str;
    if (p.bed_temp_initial_layer > 0 || p.bed_temp > 0) {
        std::snprintf(buf, sizeof(buf), "%d / %d °C", p.bed_temp_initial_layer, p.bed_temp);
        temp_str = buf;
    } else if (p.bed_temp_delta != 0) {
        std::snprintf(buf, sizeof(buf), "%+d °C delta", p.bed_temp_delta);
        temp_str = buf;
    } else {
        temp_str = "Inherit filament";
    }
    m_list->SetItem(row_idx, 5, from_u8(temp_str));
}

void BedTypeProfilesDialog::select_row(int row_idx)
{
    if (row_idx < 0 || static_cast<size_t>(row_idx) >= m_rows.size())
        return;
    m_selected_row = row_idx;
    update_editor_from_selection();
}

void BedTypeProfilesDialog::update_editor_from_selection()
{
    if (m_selected_row < 0 || static_cast<size_t>(m_selected_row) >= m_rows.size())
        return;

    m_updating_ui = true;
    const auto &p = m_rows[m_selected_row].profile;
    m_editor_title->SetLabel(from_u8(p.display_name() + (p.is_custom ? " (Custom Physical Plate)" : " (Built-in Bed Type)")));
    m_z_spin->SetValue(p.z_offset_mm);
    m_z_mode_choice->SetSelection(p.z_offset_mode == BedTypeZOffsetMode::Override ? 1 : 0);
    m_t_init_spin->SetValue(p.bed_temp_initial_layer);
    m_t_hold_spin->SetValue(p.bed_temp_initial_layers);
    m_t_other_spin->SetValue(p.bed_temp);
    m_t_delta_spin->SetValue(p.bed_temp_delta);

    int bt_idx = 0;
    for (size_t i = 0; i < m_supported_bed_types.size(); ++i) {
        if (m_supported_bed_types[i] == p.base_bed_type) {
            bt_idx = static_cast<int>(i);
            break;
        }
    }
    m_base_bt_choice->SetSelection(bt_idx);
    m_base_bt_choice->Enable(p.is_custom);
    m_delete_btn->Enable(p.is_custom);
    m_updating_ui = false;

    update_live_preview_banner();
}

void BedTypeProfilesDialog::apply_editor_to_selection()
{
    if (m_selected_row < 0 || static_cast<size_t>(m_selected_row) >= m_rows.size())
        return;

    auto &r = m_rows[m_selected_row];
    auto &p = r.profile;
    p.z_offset_mm             = std::clamp(m_z_spin->GetValue(), -2.0, 2.0);
    p.z_offset_mode           = (m_z_mode_choice->GetSelection() == 1) ? BedTypeZOffsetMode::Override : BedTypeZOffsetMode::Additive;
    p.bed_temp_initial_layer  = std::clamp(m_t_init_spin->GetValue(), 0, 150);
    p.bed_temp_initial_layers = std::clamp(m_t_hold_spin->GetValue(), 1, 50);
    p.bed_temp                = std::clamp(m_t_other_spin->GetValue(), 0, 150);
    p.bed_temp_delta          = std::clamp(m_t_delta_spin->GetValue(), -50, 50);
    if (p.is_custom) {
        const int sel = m_base_bt_choice->GetSelection();
        if (sel >= 0 && static_cast<size_t>(sel) < m_supported_bed_types.size()) {
            p.base_bed_type = m_supported_bed_types[sel];
            r.base_g29_z    = evaluate_start_gcode_g29_1_z(m_full_config, p.base_bed_type);
        }
    }

    m_modified = true;
    update_row_text(m_selected_row);
    update_live_preview_banner();
}

void BedTypeProfilesDialog::update_live_preview_banner()
{
    if (m_selected_row < 0 || static_cast<size_t>(m_selected_row) >= m_rows.size())
        return;

    const auto &r = m_rows[m_selected_row];
    const auto &p = r.profile;

    char buf[256];
    if (m_is_bbl_printer) {
        const double final_z = (p.z_offset_mode == BedTypeZOffsetMode::Override)
                                   ? p.z_offset_mm
                                   : (r.base_g29_z + p.z_offset_mm);
        if (p.z_offset_mode == BedTypeZOffsetMode::Override) {
            std::snprintf(buf, sizeof(buf),
                          "Start G-code baseline: %+.3f mm  |  Override: %+.3f mm  ->  Final emitted: G29.1 Z%.3f",
                          r.base_g29_z, p.z_offset_mm, final_z);
        } else if (std::abs(p.z_offset_mm) > EPSILON) {
            std::snprintf(buf, sizeof(buf),
                          "Start G-code baseline: %+.3f mm  +  Profile: %+.3f mm  ->  Final emitted: G29.1 Z%.3f",
                          r.base_g29_z, p.z_offset_mm, final_z);
        } else {
            std::snprintf(buf, sizeof(buf),
                          "Start G-code baseline: %+.3f mm  |  No extra offset  ->  Unchanged (G29.1 Z%.3f)",
                          r.base_g29_z, r.base_g29_z);
        }
    } else {
        std::snprintf(buf, sizeof(buf),
                      "Effective Z-offset shift applied to toolpaths: %+.3f mm (plus Printer Z-offset)",
                      p.z_offset_mm);
    }
    m_preview_banner->SetLabel(from_u8(buf));
}

void BedTypeProfilesDialog::on_add_custom_plate()
{
    wxTextEntryDialog dlg(this,
                          _L("Enter a name for the custom aftermarket build plate (e.g. CryoGrip Pro Glacier, CryoGrip Frostbite, G10 Garolite):"),
                          _L("Add Custom Physical Plate"),
                          "CryoGrip Pro Glacier");
    if (dlg.ShowModal() != wxID_OK)
        return;

    std::string cname = into_u8(dlg.GetValue());
    while (!cname.empty() && std::isspace(static_cast<unsigned char>(cname.front())))
        cname.erase(cname.begin());
    while (!cname.empty() && std::isspace(static_cast<unsigned char>(cname.back())))
        cname.pop_back();
    if (cname.empty())
        return;

    for (const auto &r : m_rows) {
        if (r.profile.is_custom && r.profile.name == cname) {
            wxMessageBox(_L("A custom plate with this name already exists for this printer."),
                         _L("Duplicate Plate Name"), wxOK | wxICON_WARNING, this);
            return;
        }
    }

    RowEntry entry;
    entry.profile.name          = cname;
    entry.profile.is_custom     = true;
    entry.profile.base_bed_type = m_supported_bed_types.empty() ? btPC : m_supported_bed_types.front();
    entry.base_g29_z            = evaluate_start_gcode_g29_1_z(m_full_config, entry.profile.base_bed_type);
    m_rows.push_back(std::move(entry));
    m_modified = true;

    populate_list();
    const int new_idx = static_cast<int>(m_rows.size()) - 1;
    m_list->SetItemState(new_idx, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED,
                         wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
    select_row(new_idx);
}

void BedTypeProfilesDialog::on_delete_custom_plate()
{
    if (m_selected_row < 0 || static_cast<size_t>(m_selected_row) >= m_rows.size())
        return;
    if (!m_rows[m_selected_row].profile.is_custom)
        return;

    m_deleted_custom_names.push_back(m_rows[m_selected_row].profile.name);
    m_rows.erase(m_rows.begin() + m_selected_row);
    m_modified = true;
    populate_list();

    if (!m_rows.empty()) {
        const int next = std::min(m_selected_row, static_cast<int>(m_rows.size()) - 1);
        m_list->SetItemState(next, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED,
                             wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
        select_row(next);
    }
}

void BedTypeProfilesDialog::on_reset_row()
{
    if (m_selected_row < 0 || static_cast<size_t>(m_selected_row) >= m_rows.size())
        return;

    auto &p = m_rows[m_selected_row].profile;
    p.z_offset_mm             = 0.0;
    p.z_offset_mode           = BedTypeZOffsetMode::Additive;
    p.bed_temp_initial_layer  = 0;
    p.bed_temp_initial_layers = 1;
    p.bed_temp                = 0;
    p.bed_temp_delta          = 0;
    m_modified = true;
    update_editor_from_selection();
    update_row_text(m_selected_row);
}

void BedTypeProfilesDialog::persist_all_rows()
{
    for (const std::string &del_name : m_deleted_custom_names)
        delete_custom_bed_type_profile_from_app_config(m_printer_key, del_name);
    for (const auto &r : m_rows)
        save_bed_type_profile_to_app_config(m_printer_key, r.profile);
}

} // namespace Slic3r::GUI
