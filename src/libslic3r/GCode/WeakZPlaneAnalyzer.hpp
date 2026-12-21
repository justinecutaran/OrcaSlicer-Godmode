#pragma once

#include "GCodeProcessor.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {

enum class WeakZReason : uint8_t
{
    Nominal           = 0,
    CrossSectionNeck  = 1,
    ColdWeldBonding   = 2,
    ThermalOverheat   = 3,
    AlignedSeamStack  = 4
};

struct WeakZLayerScore
{
    int         layer_1based     = 0;
    double      z_mm             = 0.0;
    double      area_mm2         = 0.0;
    double      layer_time_sec   = 0.0;
    double      avg_fan_pct      = 0.0;
    float       min_x            = 0.0f;
    float       max_x            = 0.0f;
    float       min_y            = 0.0f;
    float       max_y            = 0.0f;
    float       neck_risk        = 0.0f;
    float       cold_weld_risk   = 0.0f;
    float       overheat_risk    = 0.0f;
    float       seam_stack_risk  = 0.0f;
    float       combined_risk    = 0.0f;
    WeakZReason dominant_reason  = WeakZReason::Nominal;
};

struct WeakZBand
{
    int         start_layer_1based        = 0;
    int         end_layer_1based          = 0;
    double      z_low_mm                  = 0.0;
    double      z_high_mm                 = 0.0;
    float       peak_risk                 = 0.0f;
    WeakZReason dominant_reason           = WeakZReason::Nominal;
    std::string summary_label;
    std::string diagnosis;
    int         extra_wall_loops          = 2;
    bool        enable_stagger_perimeters = true;
    bool        enable_interlocking_solid = true;
    bool        randomize_seams           = false;
    double      outer_wall_speed_scale    = 1.0;
};

struct WeakZPlaneReport
{
    bool                         analyzed           = false;
    float                        max_risk           = 0.0f;
    int                          elevated_layers    = 0;
    std::vector<WeakZLayerScore> layers;
    std::vector<WeakZBand>       bands;
};

const char *weak_z_reason_label(WeakZReason reason);

WeakZPlaneReport analyze_weak_z_planes(const GCodeProcessorResult &gcode_result);

} // namespace Slic3r
