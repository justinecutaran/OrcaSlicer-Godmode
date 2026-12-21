#include "PreviewCaliperMath.hpp"

#include <algorithm>
#include <cmath>

namespace Slic3r {

WallToWallSpanResult compute_wall_to_wall_span(const ToolpathProbeSample &a, const ToolpathProbeSample &b)
{
    WallToWallSpanResult r;
    if (!a.valid || !b.valid)
        return r;

    r.valid        = true;
    r.dx_mm        = b.pos_mm.x() - a.pos_mm.x();
    r.dy_mm        = b.pos_mm.y() - a.pos_mm.y();
    r.dz_mm        = b.pos_mm.z() - a.pos_mm.z();
    r.center_xy_mm = std::hypot(r.dx_mm, r.dy_mm);
    r.center_3d_mm = std::sqrt(r.dx_mm * r.dx_mm + r.dy_mm * r.dy_mm + r.dz_mm * r.dz_mm);

    const double half_sum = 0.5 * (std::max(0.0, a.width_mm) + std::max(0.0, b.width_mm));
    r.outer_xy_mm = r.center_xy_mm + half_sum;
    r.inner_xy_mm = std::max(0.0, r.center_xy_mm - half_sum);

    // Check if the two clicked segments are parallel in XY (within ~15 deg, |cos| >= 0.9659)
    const Vec2d ta(a.seg_end_mm.x() - a.seg_start_mm.x(), a.seg_end_mm.y() - a.seg_start_mm.y());
    const Vec2d tb(b.seg_end_mm.x() - b.seg_start_mm.x(), b.seg_end_mm.y() - b.seg_start_mm.y());
    const double la = ta.norm();
    const double lb = tb.norm();
    if (la > 1e-4 && lb > 1e-4) {
        const Vec2d ua = ta / la;
        const Vec2d ub = tb / lb;
        if (std::abs(ua.dot(ub)) >= 0.9659) {
            const Vec2d normal_a(-ua.y(), ua.x());
            const Vec2d delta_xy(r.dx_mm, r.dy_mm);
            r.has_parallel_perp = true;
            r.perp_center_mm    = std::abs(delta_xy.dot(normal_a));
            r.perp_outer_mm     = r.perp_center_mm + half_sum;
            r.perp_inner_mm     = std::max(0.0, r.perp_center_mm - half_sum);
        }
    }

    return r;
}

LayerABDiffMetrics compute_layer_ab_diff(const LayerEnvelopeSummary &ref_a, const LayerEnvelopeSummary &cur_b)
{
    LayerABDiffMetrics d;
    if (!ref_a.valid || !cur_b.valid)
        return d;

    d.valid           = true;
    d.delta_span_x_mm = cur_b.span_x() - ref_a.span_x();
    d.delta_span_y_mm = cur_b.span_y() - ref_a.span_y();
    d.delta_min_x_mm  = cur_b.min_x - ref_a.min_x;
    d.delta_max_x_mm  = cur_b.max_x - ref_a.max_x;
    d.delta_min_y_mm  = cur_b.min_y - ref_a.min_y;
    d.delta_max_y_mm  = cur_b.max_y - ref_a.max_y;
    return d;
}

} // namespace Slic3r
