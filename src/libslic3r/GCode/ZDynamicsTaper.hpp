#pragma once

namespace Slic3r {

class Layer;
class PrintObject;
class PrintObjectConfig;

struct ZDynamicsMultipliers
{
    bool   active { false };
    double accel_mult { 1.0 };
    double outer_wall_speed_mult { 1.0 };
    double travel_accel_mult { 1.0 };
    double aspect_ratio_y { 0.0 };
};

// Pure math helper evaluating smoothstep Z-height dynamics multipliers from explicit geometry & config values.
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
    double min_travel_accel_pct);

// Evaluates Z-height dynamics multipliers for a specific PrintObject at print_z.
ZDynamicsMultipliers evaluate_object_z_dynamics(const PrintObject &object, double print_z);

// Evaluates Z-height dynamics multipliers for a Layer (returns inactive 1.0 multipliers if layer or object is null).
ZDynamicsMultipliers evaluate_layer_z_dynamics(const Layer *layer);

} // namespace Slic3r
