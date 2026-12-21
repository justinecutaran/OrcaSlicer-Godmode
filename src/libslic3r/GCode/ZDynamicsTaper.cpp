#include "ZDynamicsTaper.hpp"

#include "../BoundingBox.hpp"
#include "../Layer.hpp"
#include "../Point.hpp"
#include "../Print.hpp"
#include "../PrintConfig.hpp"

#include <algorithm>
#include <cmath>

namespace Slic3r {

namespace {

double smoothstep01(double t)
{
    const double u = std::clamp(t, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

} // namespace

ZDynamicsMultipliers evaluate_z_dynamics_curve(
    bool   enabled,
    bool   auto_aspect,
    double z_mm,
    double object_height_mm,
    double base_y_span_mm,
    double z_start_mm,
    double z_end_mm,
    double min_accel_pct,
    double min_outer_wall_speed_pct,
    double min_travel_accel_pct)
{
    ZDynamicsMultipliers out;
    if (!enabled)
        return out;

    const double safe_y_span = std::max(1.0, base_y_span_mm);
    const double ar_y        = std::max(0.0, object_height_mm) / safe_y_span;
    out.aspect_ratio_y       = ar_y;

    double aspect_weight = 1.0;
    double eff_z_start   = std::max(0.5, z_start_mm);
    if (auto_aspect) {
        // Squat parts (AR_y <= 1.2) experience negligible bedslinger Y wobble -> 0% taper.
        // Slender parts (AR_y >= 3.0) receive 100% taper, and very slender columns (AR_y > 3.5) start tapering earlier.
        aspect_weight = smoothstep01((ar_y - 1.2) / (3.0 - 1.2));
        if (aspect_weight <= 1e-6)
            return out;
        if (ar_y > 3.5)
            eff_z_start = std::max(12.0, eff_z_start * (3.5 / ar_y));
    }

    const double eff_z_end = std::max(eff_z_start + 2.0, z_end_mm);
    if (z_mm <= eff_z_start + 1e-6)
        return out;

    const double k = smoothstep01((z_mm - eff_z_start) / (eff_z_end - eff_z_start)) * aspect_weight;
    if (k <= 1e-6)
        return out;

    const double min_acc = std::clamp(min_accel_pct / 100.0, 0.05, 1.0);
    const double min_spd = std::clamp(min_outer_wall_speed_pct / 100.0, 0.05, 1.0);
    const double min_trv = std::clamp(min_travel_accel_pct / 100.0, 0.05, 1.0);

    out.active                = true;
    out.accel_mult            = 1.0 - k * (1.0 - min_acc);
    out.outer_wall_speed_mult = 1.0 - k * (1.0 - min_spd);
    out.travel_accel_mult     = 1.0 - k * (1.0 - min_trv);
    return out;
}

ZDynamicsMultipliers evaluate_object_z_dynamics(const PrintObject &object, double print_z)
{
    const PrintObjectConfig &cfg = object.config();
    if (!cfg.enable_z_height_dynamics.value || object.layers().empty())
        return {};

    const double obj_h = object.layers().back()->print_z;
    double base_y_span = 20.0;
    const Layer *first_layer = object.layers().front();
    if (first_layer && !first_layer->lslices.empty()) {
        const BoundingBox bb = get_extents(first_layer->lslices);
        if (bb.defined)
            base_y_span = std::max(1.0, unscale<double>(bb.size().y()));
    }

    return evaluate_z_dynamics_curve(
        cfg.enable_z_height_dynamics.value,
        cfg.z_dynamics_auto_aspect.value,
        print_z,
        obj_h,
        base_y_span,
        cfg.z_dynamics_start_height.value,
        cfg.z_dynamics_end_height.value,
        cfg.z_dynamics_min_accel_pct.value,
        cfg.z_dynamics_min_outer_wall_speed_pct.value,
        cfg.z_dynamics_min_travel_accel_pct.value);
}

ZDynamicsMultipliers evaluate_layer_z_dynamics(const Layer *layer)
{
    if (!layer || !layer->object() || layer->id() == 0)
        return {};
    return evaluate_object_z_dynamics(*layer->object(), layer->print_z);
}

} // namespace Slic3r
