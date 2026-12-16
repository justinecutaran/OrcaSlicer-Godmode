#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include <nlohmann/json.hpp>

class wxWindow;

namespace Slic3r { namespace GUI {

class Plater;

// Interactive Dimensional Shrinkage Calibration Studio (CaliFlower 10-point XY & Skew +
// Dual Z-Towers 100mm/50mm). Generates calibration plates and writes standard filament,
// annealed filament, printer mechanical, and XY contour/hole compensation directly to
// active presets.
class ShrinkageCalibrationDialog : public WebViewHostDialog
{
public:
    ShrinkageCalibrationDialog(wxWindow *parent, Plater *plater);
    ~ShrinkageCalibrationDialog() override = default;

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    Plater *m_plater { nullptr };

    nlohmann::json build_init_payload() const;
    nlohmann::json build_preset_snapshot() const;
    nlohmann::json load_saved_session() const;
    void           save_session_to_disk(const nlohmann::json &session) const;

    void handle_generate_plate(const nlohmann::json &payload);
    void handle_apply_filament_shrinkage(const nlohmann::json &payload, bool annealed);
    void handle_apply_printer_shrinkage(const nlohmann::json &payload);
    void handle_apply_wall_compensation(const nlohmann::json &payload);
};

}} // namespace Slic3r::GUI
