#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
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

enum class BoSpecimenType {
    FlatTile,
    MultiSpanBridgeCoupon,
    CloneSelectedModel
};

struct BoBatchSpecimen {
    int                                                                 id    = 1;
    int                                                                 batch = 1;
    std::string                                                         label;
    std::vector<std::pair<std::string, std::pair<double, std::string>>> overrides;
};

struct BoBatchPlateRequest {
    BoSpecimenType               specimen_type { BoSpecimenType::FlatTile };
    std::string                  template_id   { "top_surface" };
    double                       tile_size     { 24.0 };
    double                       tile_height   { 2.0 };
    std::vector<double>          bridge_spans  { 5.0, 15.0, 30.0, 50.0 };
    double                       bridge_width  { 6.0 };
    double                       pillar_height { 6.0 };
    bool                         new_project   { true };
    std::vector<BoBatchSpecimen> specimens;
};

// Universal Bayesian Parameter Studio (evolved from TopSurfaceOptimizerDialog).
// Powered by libslic3r::BayesianOptimizer (ARD Matern-5/2 GP + Contextual BO +
// Kriging Believer batching) with backward compatibility for the 3-factor
// Top Surface Box-Behnken workflow and saved sessions.
class TopSurfaceOptimizerDialog : public WebViewHostDialog
{
public:
    TopSurfaceOptimizerDialog(wxWindow *parent, Plater *plater);
    ~TopSurfaceOptimizerDialog() override = default;

    // Push current OrcaSlicer active filament, process, layer height, nozzle,
    // and the filament's baked Bayesian calibration value sets to the WebView.
    void sync_active_context();

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    nlohmann::json build_init_payload() const;
    nlohmann::json build_active_context_payload() const;
    nlohmann::json load_saved_session() const;
    void           save_session_to_disk(const nlohmann::json &session) const;

    // Per-filament × process/layer-height calibration value sets
    void handle_save_value_set(const nlohmann::json &payload);
    void handle_delete_value_set(const nlohmann::json &payload);

    // Legacy 3-factor Top Surface handlers (backward compatibility)
    void handle_generate_plate(const nlohmann::json &payload);
    void handle_apply_settings(const nlohmann::json &payload);

    // Universal C++ Bayesian Optimization handlers
    void handle_bo_init_doe(const nlohmann::json &payload);
    void handle_bo_fit_and_suggest(const nlohmann::json &payload);
    void handle_bo_predict_grid(const nlohmann::json &payload);
    void handle_bo_derive_bridge_tiers(const nlohmann::json &payload);
    void handle_bo_apply_winner(const nlohmann::json &payload);
    void handle_bo_apply_bridge_tiers(const nlohmann::json &payload);
    void handle_bo_generate_plate(const nlohmann::json &payload);

    Plater *m_plater    { nullptr };
    bool    m_web_ready { false };
};

}} // namespace Slic3r::GUI
