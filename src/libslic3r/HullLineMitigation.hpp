#pragma once

#include <cstddef>
#include <vector>

namespace Slic3r {

struct HullLineTransitionBand
{
    std::vector<double> layer_factor;  // [0, 1] smoothing weight per layer
    std::vector<bool>   is_floor_side; // true on solid-floor layers at/below the step, false on thin-wall layers above
};

// Detects abrupt cross-sectional area drops (e.g. solid floor transitioning to hollow thin walls)
// and computes smooth raised-cosine [0, 1] mitigation weights across `transition_layers` spanning each step.
HullLineTransitionBand compute_hull_line_transitions(
    const std::vector<double> &layer_areas_mm2,
    double                     area_drop_threshold_pct,
    int                        transition_layers);

// Smooth outer-wall speed multiplier in [min_speed_pct/100, 1.0] for a layer with `factor` in [0, 1].
double hull_line_outer_wall_speed_multiplier(double factor, double speed_cap_pct);

// Maximum allowed fan speed percentage (0..100) for a transition layer (returns 100.0 when inactive or fan_cap_pct >= 100).
double hull_line_max_fan_pct(double factor, double fan_cap_pct, double base_fan_pct);

} // namespace Slic3r
