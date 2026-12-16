#pragma once

#include "GUI_Utils.hpp"

#include <string>
#include <vector>

class wxCheckBox;
class wxChoice;
class wxSpinCtrlDouble;
class wxStaticText;

namespace Slic3r::GUI {

class Plater;

// Built-in Multi-Patch Z-Offset Calibration Dialog (Calibration -> Z-Offset, FEAT-3).
class CalibZOffsetDialog : public DPIDialog
{
public:
    CalibZOffsetDialog(wxWindow *parent, Plater *plater);

    void refresh_baseline_info();

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    void update_patch_preview();
    void on_generate_plate();
    void on_apply_to_bed_type();
    void on_apply_to_plate();

    Plater *m_plater = nullptr;

    wxSpinCtrlDouble *m_start_z_spin        = nullptr;
    wxSpinCtrlDouble *m_end_z_spin          = nullptr;
    wxSpinCtrlDouble *m_step_z_spin         = nullptr;
    wxSpinCtrlDouble *m_patch_size_spin     = nullptr;
    wxCheckBox       *m_label_tab_check     = nullptr;
    wxCheckBox       *m_allow_floor_check   = nullptr;
    wxStaticText     *m_baseline_label      = nullptr;
    wxStaticText     *m_preview_label       = nullptr;
    wxStaticText     *m_safety_warning      = nullptr;

    wxChoice         *m_winner_choice       = nullptr;
    wxSpinCtrlDouble *m_winner_spin         = nullptr;
    std::vector<double> m_current_deltas;
    bool                m_updating_winner   = false;
};

} // namespace Slic3r::GUI
