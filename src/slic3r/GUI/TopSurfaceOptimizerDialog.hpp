#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

class wxWindow;

namespace Slic3r { namespace GUI {

class Plater;

struct TopSurfaceTileSpec {
    int    id         = 1;
    int    batch      = 1;
    double line_width = 0.40;
    double flow_ratio = 0.98;
    double speed      = 80.0;
};

// Separate calibration helper dialog implementing the Box-Behnken Response Surface
// Methodology -> Bayesian Optimization (Gaussian Process) workflow for optimizing
// top surface quality across Line Width, Flow Ratio, and Speed.
class TopSurfaceOptimizerDialog : public WebViewHostDialog
{
public:
    TopSurfaceOptimizerDialog(wxWindow *parent, Plater *plater);
    ~TopSurfaceOptimizerDialog() override = default;

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    nlohmann::json build_init_payload() const;
    nlohmann::json load_saved_session() const;
    void           save_session_to_disk(const nlohmann::json &session) const;
    void           handle_generate_plate(const nlohmann::json &payload);
    void           handle_apply_settings(const nlohmann::json &payload);

    Plater *m_plater { nullptr };
};

}} // namespace Slic3r::GUI
