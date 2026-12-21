#pragma once

#include "../Point.hpp"
#include <cstdint>
#include <utility>
#include <vector>

namespace Slic3r {

struct ToolpathProbeSample
{
    bool     valid { false };
    Vec3d    pos_mm { Vec3d::Zero() };
    Vec3d    seg_start_mm { Vec3d::Zero() };
    Vec3d    seg_end_mm { Vec3d::Zero() };
    double   width_mm { 0.0 };
    double   height_mm { 0.0 };
    double   mm3_per_mm { 0.0 };
    double   feedrate_mm_s { 0.0 };
    double   actual_feedrate_mm_s { 0.0 };
    double   fan_pct { 0.0 };
    double   temp_c { 0.0 };
    double   pressure_advance { 0.0 };
    double   accel_mm_s2 { 0.0 };
    uint32_t layer_id { 0 };
    uint32_t gcode_id { 0 };
    int      role_id { 0 };
};

struct WallToWallSpanResult
{
    bool   valid { false };
    double dx_mm { 0.0 };
    double dy_mm { 0.0 };
    double dz_mm { 0.0 };
    double center_xy_mm { 0.0 };
    double center_3d_mm { 0.0 };
    double outer_xy_mm { 0.0 }; // Outside caliper jaws across external walls: center + 0.5*(wA + wB)
    double inner_xy_mm { 0.0 }; // Inside caliper jaws across internal hole/gap: max(0, center - 0.5*(wA + wB))
    bool   has_parallel_perp { false };
    double perp_center_mm { 0.0 };
    double perp_outer_mm { 0.0 };
    double perp_inner_mm { 0.0 };
};

struct LayerEnvelopeSummary
{
    bool   valid { false };
    double min_x { 0.0 }; // Outer bead edge min X (centerline - 0.5 * width)
    double max_x { 0.0 }; // Outer bead edge max X (centerline + 0.5 * width)
    double min_y { 0.0 };
    double max_y { 0.0 };
    double z_mm { 0.0 };
    int    segment_count { 0 };
    std::vector<std::pair<Vec3f, Vec3f>> outer_wall_segments;

    double span_x() const { return valid ? (max_x - min_x) : 0.0; }
    double span_y() const { return valid ? (max_y - min_y) : 0.0; }
};

struct LayerABDiffMetrics
{
    bool   valid { false };
    double delta_span_x_mm { 0.0 }; // B.span_x - A.span_x
    double delta_span_y_mm { 0.0 }; // B.span_y - A.span_y
    double delta_min_x_mm { 0.0 };  // B.min_x - A.min_x
    double delta_max_x_mm { 0.0 };  // B.max_x - A.max_x
    double delta_min_y_mm { 0.0 };  // B.min_y - A.min_y
    double delta_max_y_mm { 0.0 };  // B.max_y - A.max_y
};

// Computes center-to-center, outer-to-outer, inner-to-inner, and parallel-wall perpendicular spans between two probed segments.
WallToWallSpanResult compute_wall_to_wall_span(const ToolpathProbeSample &a, const ToolpathProbeSample &b);

// Computes physical outer-edge XY deltas between Reference Layer A and Target Layer B.
LayerABDiffMetrics compute_layer_ab_diff(const LayerEnvelopeSummary &ref_a, const LayerEnvelopeSummary &cur_b);

} // namespace Slic3r
