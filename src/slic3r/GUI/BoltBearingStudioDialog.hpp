#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include <atomic>
#include <memory>
#include <nlohmann/json.hpp>

class wxWindow;

namespace Slic3r { namespace GUI {

class Plater;

// Interactive Bolt & Bearing Clearance Studio (M2-M8 tap/clearance + hex nut traps + 608/625/MR105 bearings).
// Generates a compact 1-plate procedural gauge block and fits the radius-dependent small-hole compensation
// curve (xy_hole_compensation + small_hole_compensation_boost) directly into Filament or Process presets.
class BoltBearingStudioDialog : public WebViewHostDialog
{
public:
    BoltBearingStudioDialog(wxWindow *parent, Plater *plater);
    ~BoltBearingStudioDialog() override;

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    Plater                            *m_plater { nullptr };
    std::shared_ptr<std::atomic<bool>> m_alive { std::make_shared<std::atomic<bool>>(true) };

    nlohmann::json build_init_payload() const;
    nlohmann::json build_preset_snapshot() const;
    nlohmann::json build_features_json() const;
    nlohmann::json load_saved_session() const;
    void           save_session_to_disk(const nlohmann::json &session) const;

    void handle_generate_plate(const nlohmann::json &payload);
    void handle_fit_curve(const nlohmann::json &payload);
    void handle_apply_process_curve(const nlohmann::json &payload);
    void handle_apply_filament_curve(const nlohmann::json &payload, bool annealed);
};

}} // namespace Slic3r::GUI
