#pragma once

#include "ExPolygon.hpp"

#include <cstdint>
#include <vector>

namespace Slic3r {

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

} // namespace Slic3r
