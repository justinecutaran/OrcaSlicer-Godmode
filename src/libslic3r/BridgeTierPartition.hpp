#pragma once

#include "ExPolygon.hpp"
#include "ExtrusionEntity.hpp"
#include "Flow.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {

class PrintRegionBridgeTierConfig;

struct BridgeTierPartitionParams {
    double short_max_mm      { 5.0 };
    double medium_max_mm     { 20.0 };
    double scan_spacing_mm   { 0.45 };
    double min_band_width_mm { 0.90 }; // >= 2 * spacing to avoid degenerate micro-slivers
    double hysteresis_mm     { 0.35 }; // avoids rapid oscillation on tapered/curved edges
};

struct TieredBridgeFragment {
    ExPolygon expolygon;
    int8_t    tier           { -1 };   // 0=Short, 1=Medium, 2=Long
    float     median_span_mm { 0.f };
};

// Partition an unsupported bridge ExPolygon into tier-tagged sub-ExPolygons
// along scanlines perpendicular to bridge_angle_rad (so strands run along bridge_angle_rad).
// When the entire bridge belongs to a single tier, returns the original ExPolygon untouched
// (zero clipping / zero geometry distortion).
std::vector<TieredBridgeFragment> partition_bridge_by_span_length(
    const ExPolygon                 &unsupported_bridge,
    double                           bridge_angle_rad,
    const BridgeTierPartitionParams &params);

// Single knot on a continuous span-length -> bridge-parameter curve.
// Positive values override the base bridge setting; <= 0 (or fan < 0) means inherit.
struct BridgeCurveKnot {
    double span_mm { 0.0 };
    double speed   { 0.0 }; // mm/s
    double flow    { 0.0 }; // ratio (e.g. 0.95)
    double density { 0.0 }; // percent (e.g. 110.0)
    double accel   { 0.0 }; // mm/s^2
    int    fan     { -1  }; // percent 0..100, < 0 = inherit
};

struct BridgeInterpolatedParams {
    double speed   { 0.0 };
    double flow    { 0.0 };
    double density { 0.0 };
    double accel   { 0.0 };
    int    fan     { -1  };
};

// Parse JSON array of {span, speed, flow, density, fan, accel} curve knots, sorted ascending by span.
// Never throws on malformed input (returns empty vector).
std::vector<BridgeCurveKnot> parse_bridge_length_curve(const std::string &curve_json);

// Resolve active continuous curve from PrintRegionBridgeTierConfig:
// uses bridge_length_curve if valid and non-empty, else synthesizes a 3-knot curve
// from Short / Medium / Long tier values.
std::vector<BridgeCurveKnot> resolve_bridge_length_curve(const PrintRegionBridgeTierConfig &cfg);

// Piecewise-linear evaluation of a sorted curve at `span_mm` (flat-clamped beyond outer knots).
BridgeInterpolatedParams eval_bridge_curve(const std::vector<BridgeCurveKnot> &knots, double span_mm);

struct InterpolatedBridgeFillSpec {
    double                       bridge_angle_rad    { 0.0 };
    ExtrusionRole                role                { erBridgeInfill };
    float                        nozzle_diameter     { 0.4f };
    Flow                         base_flow;
    double                       base_bridge_flow    { 1.0 };
    double                       base_bridge_density { 1.0 }; // fraction (e.g. 1.15 for 115%)
    float                        base_line_width     { 0.4f };
    bool                         thick_bridges       { false };
    std::vector<BridgeCurveKnot> knots;
};

// Generate variable-pitch serpentine bridge strands along `spec.bridge_angle_rad`,
// measuring each individual strand's exact unsupported span against `unsupported_bridges`
// and tagging each ExtrusionPath with its `bridge_span_mm` and interpolated flow/width/pitch.
// Never squeezes strands tighter than their interpolated pitch.
bool generate_interpolated_bridge_infill(
    const ExPolygon                  &expanded_bridge,
    const ExPolygons                 &unsupported_bridges,
    const InterpolatedBridgeFillSpec &spec,
    ExtrusionEntitiesPtr             &out_entities);

} // namespace Slic3r
