#include "HullLineMitigation.hpp"

#include "libslic3r.h"
#include <algorithm>
#include <cmath>

namespace Slic3r {

HullLineTransitionBand compute_hull_line_transitions(
    const std::vector<double> &layer_areas_mm2,
    double                     area_drop_threshold_pct,
    int                        transition_layers)
{
    HullLineTransitionBand res;
    const size_t n = layer_areas_mm2.size();
    res.layer_factor.assign(n, 0.0);
    res.is_floor_side.assign(n, false);
    if (n < 3)
        return res;

    const double min_drop_ratio = std::clamp(area_drop_threshold_pct / 100.0, 0.05, 0.95);
    const int    span           = std::clamp(transition_layers, 2, 20);
    const int    half_below     = span / 2;
    const int    half_above     = std::max(1, span - half_below);

    // Detect junctions k -> k+1 (skip k=0 elephant-foot first layer if k=1 is also floor)
    for (size_t k = 1; k + 1 < n; ++k) {
        const double a_floor = layer_areas_mm2[k];
        const double a_wall  = layer_areas_mm2[k + 1];
        if (a_floor < 10.0 || a_wall < 0.5)
            continue;
        const double rel_drop = (a_floor - a_wall) / a_floor;
        if (rel_drop < min_drop_ratio)
            continue;

        // Scale peak intensity by severity of area drop (full 1.0 when drop >= 1.5 * threshold)
        const double peak = std::clamp(rel_drop / std::min(0.95, 1.5 * min_drop_ratio), 0.5, 1.0);

        // Floor side: [k - half_below + 1 .. k] (never touch layer 0 on bed so bed adhesion/elephant foot is unaffected)
        for (int d = 0; d < half_below; ++d) {
            const int lid = static_cast<int>(k) - d;
            if (lid <= 0)
                break;
            const double t = double(d) / double(std::max(1, half_below));
            const double w = peak * 0.5 * (1.0 + std::cos(PI * t));
            if (w > res.layer_factor[lid]) {
                res.layer_factor[lid]  = w;
                res.is_floor_side[lid] = true;
            }
        }

        // Thin-wall side above floor: [k + 1 .. k + half_above]
        for (int d = 0; d < half_above; ++d) {
            const size_t lid = k + 1 + static_cast<size_t>(d);
            if (lid >= n)
                break;
            const double t = double(d) / double(std::max(1, half_above));
            const double w = peak * 0.5 * (1.0 + std::cos(PI * t));
            if (w > res.layer_factor[lid]) {
                res.layer_factor[lid]  = w;
                res.is_floor_side[lid] = false;
            }
        }
    }

    return res;
}

double hull_line_outer_wall_speed_multiplier(double factor, double speed_cap_pct)
{
    if (factor <= 1e-6 || speed_cap_pct >= 99.99)
        return 1.0;
    const double floor_mult = std::clamp(speed_cap_pct / 100.0, 0.10, 1.0);
    return 1.0 - std::clamp(factor, 0.0, 1.0) * (1.0 - floor_mult);
}

double hull_line_max_fan_pct(double factor, double fan_cap_pct, double base_fan_pct)
{
    if (factor <= 1e-6 || fan_cap_pct >= 99.99)
        return 100.0;
    const double cap = std::clamp(fan_cap_pct, 0.0, 100.0);
    if (base_fan_pct <= cap)
        return base_fan_pct;
    return std::clamp(base_fan_pct - std::clamp(factor, 0.0, 1.0) * (base_fan_pct - cap), 0.0, 100.0);
}

} // namespace Slic3r
