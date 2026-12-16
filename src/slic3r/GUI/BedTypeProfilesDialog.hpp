#pragma once

#include "GUI_Utils.hpp"
#include "libslic3r/PlateModifierHost.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <optional>
#include <string>
#include <vector>

class wxChoice;
class wxListCtrl;
class wxSpinCtrl;
class wxSpinCtrlDouble;
class wxStaticText;
class wxButton;

namespace Slic3r::GUI {

// Lookup active persistent BedTypeHardwareProfile from AppConfig for a PrintConfig.
std::optional<BedTypeHardwareProfile> lookup_active_bed_type_profile_for_config(
    const DynamicPrintConfig &cfg,
    bool                      plate_has_explicit_bed_type);

// List all custom physical plate profiles stored for `printer_key`.
std::vector<BedTypeHardwareProfile> list_custom_bed_type_profiles_for_printer(
    const std::string &printer_key);

// Save or remove a built-in / custom BedTypeHardwareProfile in AppConfig.
void save_bed_type_profile_to_app_config(
    const std::string            &printer_key,
    const BedTypeHardwareProfile &profile);

void delete_custom_bed_type_profile_from_app_config(
    const std::string &printer_key,
    const std::string &custom_name);

void set_active_custom_bed_type_in_app_config(
    const std::string &printer_key,
    const std::string &custom_name);

std::string get_active_custom_bed_type_from_app_config(
    const std::string &printer_key);

// Evaluate active printer's machine_start_gcode for `bt` and extract the last active G29.1 Z value.
double evaluate_start_gcode_g29_1_z(const DynamicPrintConfig &cfg, BedType bt);

// Build a concise human-readable Z-offset & G29.1 Z summary for tooltips / Plate Settings.
std::string format_bed_type_z_summary(
    const DynamicPrintConfig &cfg,
    BedType                   bt,
    bool                      plate_has_explicit_bed_type,
    double                    plate_z_override     = 0.0,
    bool                      has_plate_z_override = false);

// Dialog displaying & editing persistent per-(printer, BedType) Z-offset & thermal profiles
// plus custom aftermarket physical plates (e.g. CryoGrip Glacier / Frostbite).
class BedTypeProfilesDialog : public DPIDialog
{
public:
    BedTypeProfilesDialog(
        wxWindow                 *parent,
        const DynamicPrintConfig &printer_full_config,
        const std::vector<BedType> &supported_bed_types,
        BedType                   initial_bed_type,
        const std::string        &initial_custom_plate = {});

    bool did_modify_profiles() const { return m_modified; }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    struct RowEntry
    {
        BedTypeHardwareProfile profile;
        double                 base_g29_z = 0.0;
    };

    void load_rows(const std::vector<BedType> &supported_bed_types);
    void populate_list();
    void select_row(int row_idx);
    void update_row_text(int row_idx);
    void update_editor_from_selection();
    void apply_editor_to_selection();
    void update_live_preview_banner();
    void on_add_custom_plate();
    void on_delete_custom_plate();
    void on_reset_row();
    void persist_all_rows();

    DynamicPrintConfig     m_full_config;
    std::string            m_printer_key;
    bool                   m_is_bbl_printer = false;
    std::vector<BedType>   m_supported_bed_types;
    std::vector<RowEntry>  m_rows;
    std::vector<std::string> m_deleted_custom_names;
    int                    m_selected_row = -1;
    bool                   m_updating_ui  = false;
    bool                   m_modified     = false;

    wxListCtrl       *m_list             = nullptr;
    wxStaticText     *m_editor_title     = nullptr;
    wxChoice         *m_base_bt_choice   = nullptr;
    wxSpinCtrlDouble *m_z_spin           = nullptr;
    wxChoice         *m_z_mode_choice    = nullptr;
    wxSpinCtrl       *m_t_init_spin      = nullptr;
    wxSpinCtrl       *m_t_hold_spin      = nullptr;
    wxSpinCtrl       *m_t_other_spin     = nullptr;
    wxSpinCtrl       *m_t_delta_spin     = nullptr;
    wxStaticText     *m_preview_banner   = nullptr;
    wxButton         *m_delete_btn       = nullptr;
    wxButton         *m_reset_btn        = nullptr;
};

} // namespace Slic3r::GUI
