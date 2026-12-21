#pragma once

#include "GCodeProcessor.hpp"
#include "../ShrinkageAudit.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {

class Print;

enum class PreFlightSeverity : uint8_t
{
    Info     = 0,
    Warning  = 1,
    Critical = 2
};

enum class PreFlightFixAction : uint8_t
{
    None                     = 0,
    EnableBrimAndZDynamics   = 1,
    EnableZDynamicsOnly      = 2,
    EnableOuterBrim          = 3,
    RemoveLegacyPostProcess  = 4,
    OpenSliceAudit           = 5,
    EnableArachneThinWalls   = 6
};

struct PreFlightIssue
{
    PreFlightSeverity  severity         = PreFlightSeverity::Info;
    std::string        code;
    std::string        category;
    std::string        title;
    std::string        detail;
    double             z_mm             = 0.0;
    int                layer_1based     = 0;
    PreFlightFixAction fix_action       = PreFlightFixAction::None;
    std::string        fix_button_label;
};

struct PreFlightReport
{
    bool                        analyzed              = false;
    int                         critical_count        = 0;
    int                         warning_count         = 0;
    int                         info_count            = 0;
    double                      max_com_height_mm     = 0.0;
    double                      min_y_base_span_mm    = 0.0;
    double                      worst_tipover_index   = 0.0;
    double                      worst_flow_jump_ratio = 1.0;
    std::vector<PreFlightIssue> issues;
};

PreFlightReport evaluate_preflight_guard(
    const GCodeProcessorResult      &gcode_result,
    const Print                     *print       = nullptr,
    const EffectiveSliceAuditReport *slice_audit = nullptr);

} // namespace Slic3r
