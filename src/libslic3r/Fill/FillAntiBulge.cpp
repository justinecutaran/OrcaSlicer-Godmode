#include "FillAntiBulge.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

#include "FillCornerSmoothing.hpp"
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/libslic3r.h"

namespace Slic3r {

namespace {

// Keeps corner smoothing strictly inside the contracted fill region (matches FillConcentric).
auto make_inside_checker(const ExPolygons &contracted)
{
    return [&contracted](const Vec2d &from, const Vec2d &to) {
        for (const double t : { 0.25, 0.5, 0.75 }) {
            const Vec2d sample = from + t * (to - from);
            const Point point(coord_t(sample.x()), coord_t(sample.y()));
            if (std::none_of(contracted.begin(), contracted.end(),
                             [&point](const ExPolygon &region) { return region.contains(point); }))
                return false;
        }
        return true;
    };
}

void clip_and_compact_loops(Polylines &polylines_out, size_t first_idx, coord_t loop_clipping)
{
    size_t write_idx = first_idx;
    for (size_t i = first_idx; i < polylines_out.size(); ++i) {
        polylines_out[i].clip_end(loop_clipping);
        if (polylines_out[i].is_valid()) {
            if (write_idx < i)
                polylines_out[write_idx] = std::move(polylines_out[i]);
            ++write_idx;
        }
    }
    if (write_idx < polylines_out.size())
        polylines_out.erase(polylines_out.begin() + static_cast<std::ptrdiff_t>(write_idx), polylines_out.end());
}

// Emits a level of closed loops chained by nearest neighbor to last_pos.
void emit_depth_level_chained(const Polygons &level_loops, Point &last_pos, Polylines &polylines_out)
{
    if (level_loops.empty())
        return;

    std::vector<bool> used(level_loops.size(), false);
    for (size_t emitted = 0; emitted < level_loops.size(); ++emitted) {
        size_t best_poly   = 0;
        size_t best_pt_idx = 0;
        double best_dist2  = std::numeric_limits<double>::max();
        bool   found       = false;

        for (size_t p = 0; p < level_loops.size(); ++p) {
            if (used[p] || level_loops[p].points.size() < 2)
                continue;
            const size_t pt_idx = static_cast<size_t>(last_pos.nearest_point_index(level_loops[p].points));
            const Vec2d  diff   = (level_loops[p].points[pt_idx] - last_pos).cast<double>();
            const double d2     = diff.squaredNorm();
            if (!found || d2 < best_dist2) {
                found       = true;
                best_dist2  = d2;
                best_poly   = p;
                best_pt_idx = pt_idx;
            }
        }
        if (!found)
            break;

        used[best_poly] = true;
        polylines_out.emplace_back(level_loops[best_poly].split_at_index(static_cast<int>(best_pt_idx)));
        last_pos = polylines_out.back().last_point();
    }
}

} // namespace

// ============================================================================
// Variant 1: FillConcentricOutward
// ============================================================================
void FillConcentricOutward::_fill_surface_single(const FillParams              &params,
                                                 unsigned int                   /*thickness_layers*/,
                                                 const std::pair<float, Point> &/*direction*/,
                                                 ExPolygon                      expolygon,
                                                 Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3 || params.density <= 0.f)
        return;

    const int     multiline   = std::max(1, params.multiline);
    const coord_t min_spacing = scale_(this->spacing) * multiline;
    coord_t       distance    = coord_t(min_spacing / params.density);
    if (min_spacing <= 0 || distance <= 0)
        return;

    const BoundingBox bounding_box = expolygon.contour.bounding_box();
    if (params.density > 0.9999f && !params.dont_adjust && bounding_box.size().x() >= distance) {
        distance      = this->_adjust_solid_spacing(bounding_box.size().x(), distance);
        this->spacing = unscale<double>(distance);
    }

    const ExPolygons contracted = offset_ex(expolygon, -float(scale_(0.5 * (multiline - 1) * this->spacing)));
    if (contracted.empty())
        return;

    Polygons   loops = to_polygons(contracted);
    ExPolygons last{ contracted };
    while (!last.empty()) {
        last = offset2_ex(last, -float(distance + min_spacing / 2), +float(min_spacing / 2));
        append(loops, to_polygons(last));
    }

    smooth_polygons_corners(loops, params.corner_smoothing(), 0.5 * distance, make_inside_checker(contracted));

    // Chain outside-in, then ALWAYS reverse so innermost loops print first (outward).
    loops = union_pt_chained_outside_in(loops);
    std::reverse(loops.begin(), loops.end());

    const size_t first_idx = polylines_out.size();
    Point        last_pos(0, 0);
    for (const Polygon &loop : loops) {
        if (loop.points.size() < 2)
            continue;
        polylines_out.emplace_back(loop.split_at_index(last_pos.nearest_point_index(loop.points)));
        last_pos = polylines_out.back().last_point();
    }

    multiline_fill(polylines_out, params, this->spacing);
    clip_and_compact_loops(polylines_out, first_idx, this->loop_clipping);
}

// ============================================================================
// Variant 2: FillConcentricInterleaved
// ============================================================================
void FillConcentricInterleaved::_fill_surface_single(const FillParams              &params,
                                                     unsigned int                   /*thickness_layers*/,
                                                     const std::pair<float, Point> &/*direction*/,
                                                     ExPolygon                      expolygon,
                                                     Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3 || params.density <= 0.f)
        return;

    const int     multiline   = std::max(1, params.multiline);
    const coord_t min_spacing = scale_(this->spacing) * multiline;
    coord_t       distance    = coord_t(min_spacing / params.density);
    if (min_spacing <= 0 || distance <= 0)
        return;

    const BoundingBox bounding_box = expolygon.contour.bounding_box();
    if (params.density > 0.9999f && !params.dont_adjust && bounding_box.size().x() >= distance) {
        distance      = this->_adjust_solid_spacing(bounding_box.size().x(), distance);
        this->spacing = unscale<double>(distance);
    }

    const ExPolygons contracted = offset_ex(expolygon, -float(scale_(0.5 * (multiline - 1) * this->spacing)));
    if (contracted.empty())
        return;

    auto inside_checker = make_inside_checker(contracted);

    // Preserve explicit per-depth grouping: depth 0 = outermost, depth D-1 = innermost.
    std::vector<Polygons> rings_by_depth;
    {
        Polygons depth0 = to_polygons(contracted);
        if (!depth0.empty())
            rings_by_depth.emplace_back(std::move(depth0));
    }

    ExPolygons last{ contracted };
    while (!last.empty()) {
        last = offset2_ex(last, -float(distance + min_spacing / 2), +float(min_spacing / 2));
        if (!last.empty()) {
            Polygons level = to_polygons(last);
            if (!level.empty())
                rings_by_depth.emplace_back(std::move(level));
        }
    }

    if (rings_by_depth.empty())
        return;

    for (Polygons &level : rings_by_depth)
        smooth_polygons_corners(level, params.corner_smoothing(), 0.5 * distance, inside_checker);

    const size_t depth_count = rings_by_depth.size();
    const size_t first_idx   = polylines_out.size();
    Point        last_pos(0, 0);

    // Pass 1 (inward on even depths): d = 0, 2, 4, ...
    for (size_t d = 0; d < depth_count; d += 2)
        emit_depth_level_chained(rings_by_depth[d], last_pos, polylines_out);

    // Pass 2 (outward on odd depths): d = ..., 5, 3, 1
    if (depth_count >= 2) {
        const size_t start_odd = (depth_count % 2 == 0) ? (depth_count - 1) : (depth_count - 2);
        for (size_t d = start_odd; d >= 1; d -= 2) {
            emit_depth_level_chained(rings_by_depth[d], last_pos, polylines_out);
            if (d == 1)
                break;
        }
    }

    multiline_fill(polylines_out, params, this->spacing);
    clip_and_compact_loops(polylines_out, first_idx, this->loop_clipping);
}

// ============================================================================
// Variant 3: FillCornerWavefront
// ============================================================================
void FillCornerWavefront::_fill_surface_single(const FillParams              &params,
                                               unsigned int                   /*thickness_layers*/,
                                               const std::pair<float, Point> &direction,
                                               ExPolygon                      expolygon,
                                               Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3 || params.density <= 0.f)
        return;

    const coord_t min_spacing = scale_(this->spacing);
    const coord_t distance    = coord_t(min_spacing / params.density);
    if (min_spacing <= 0 || distance <= 0)
        return;

    const float rot = direction.first - float(M_PI / 2.0);
    expolygon.rotate(-rot);
    const BoundingBox bb = expolygon.contour.bounding_box();
    if (bb.size().x() <= 0 || bb.size().y() <= 0)
        return;

    // Anchor just outside bb.min so the first arc enters cleanly and every point
    // of expolygon lies strictly within the first quadrant relative to origin.
    const Point  origin(bb.min.x() - distance / 2, bb.min.y() - distance / 2);
    const double r_max         = std::hypot(double(bb.max.x() - origin.x()), double(bb.max.y() - origin.y())) + double(distance);
    const double max_chord_err = double(scale_(0.02));
    const double theta_min     = -0.05;
    const double theta_max     = 0.5 * M_PI + 0.05;
    const double theta_span    = theta_max - theta_min;

    // Tiny safety expansion prevents clipping drops on axis-aligned boundary grazes.
    const ExPolygons clip_region = offset_ex(expolygon, float(SCALED_EPSILON * 4));
    const ExPolygons &target     = clip_region.empty() ? ExPolygons{ expolygon } : clip_region;

    Polylines local_out;
    size_t    wave_idx = 0;

    for (int k = 1;; ++k) {
        const double r = double(k) * double(distance);
        if (r > r_max)
            break;

        const double dtheta = (r > max_chord_err) ? std::sqrt(8.0 * max_chord_err / r) : (theta_span / 32.0);
        const size_t n_seg  = std::clamp<size_t>(size_t(std::ceil(theta_span / std::max(dtheta, 1e-4))), 32, 4096);

        Polyline arc;
        arc.points.reserve(n_seg + 1);
        for (size_t i = 0; i <= n_seg; ++i) {
            const double theta = theta_min + theta_span * (double(i) / double(n_seg));
            const coord_t px   = origin.x() + coord_t(std::llround(r * std::cos(theta)));
            const coord_t py   = origin.y() + coord_t(std::llround(r * std::sin(theta)));
            arc.points.emplace_back(px, py);
        }

        Polylines segs = intersection_pl(Polylines{ arc }, target);
        segs.erase(std::remove_if(segs.begin(), segs.end(),
                                  [](const Polyline &pl) { return pl.points.size() < 2 || pl.length() <= SCALED_EPSILON; }),
                   segs.end());
        if (segs.empty())
            continue;

        restore_source_path_order(arc, segs);

        // Alternate CCW / CW serpentine across consecutive wavefronts to minimize travel hops.
        if ((wave_idx & 1u) != 0u) {
            std::reverse(segs.begin(), segs.end());
            for (Polyline &pl : segs)
                pl.reverse();
        }
        ++wave_idx;

        for (Polyline &pl : segs)
            local_out.emplace_back(std::move(pl));
    }

    for (Polyline &pl : local_out) {
        pl.rotate(rot);
        polylines_out.emplace_back(std::move(pl));
    }
}

// ============================================================================
// Variant 4: FillBilateralRectilinear
// ============================================================================
void FillBilateralRectilinear::_fill_surface_single(const FillParams              &params,
                                                    unsigned int                   /*thickness_layers*/,
                                                    const std::pair<float, Point> &direction,
                                                    ExPolygon                      expolygon,
                                                    Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3 || params.density <= 0.f)
        return;

    const coord_t min_spacing = scale_(this->spacing);
    coord_t       distance    = coord_t(min_spacing / params.density);
    if (min_spacing <= 0 || distance <= 0)
        return;

    const float rot = direction.first - float(M_PI / 2.0);
    expolygon.rotate(-rot);
    const BoundingBox bb = expolygon.contour.bounding_box();
    if (bb.size().x() <= 0 || bb.size().y() <= 0)
        return;

    if (params.density > 0.9999f && !params.dont_adjust && bb.size().y() >= distance) {
        distance      = this->_adjust_solid_spacing(bb.size().y(), distance);
        this->spacing = unscale<double>(distance);
    }

    std::vector<coord_t> row_ys;
    if (bb.size().y() < distance) {
        row_ys.push_back(bb.min.y() + bb.size().y() / 2);
    } else {
        for (coord_t y = bb.min.y(); y <= bb.max.y() + SCALED_EPSILON; y += distance)
            row_ys.push_back(y);
    }
    if (row_ys.empty())
        return;

    const coord_t x_lo = bb.min.x() - distance;
    const coord_t x_hi = bb.max.x() + distance;
    Polylines     scanlines;
    scanlines.reserve(row_ys.size());
    for (coord_t y : row_ys)
        scanlines.emplace_back(Points{ Point(x_lo, y), Point(x_hi, y) });

    // Tiny safety expansion keeps boundary-aligned top/bottom scanlines cleanly.
    const ExPolygons clip_region = offset_ex(expolygon, float(SCALED_EPSILON * 4));
    const ExPolygons &target     = clip_region.empty() ? ExPolygons{ expolygon } : clip_region;
    Polylines         clipped    = intersection_pl(scanlines, target);
    if (clipped.empty())
        return;

    // Bucket clipped segments by row index (all scanlines are strictly horizontal).
    std::vector<Polylines> buckets(row_ys.size());
    const coord_t          y0 = row_ys.front();
    for (Polyline &pl : clipped) {
        if (pl.points.size() < 2 || pl.length() <= SCALED_EPSILON)
            continue;
        if (pl.first_point().x() > pl.last_point().x())
            pl.reverse();
        const double    raw_idx = (row_ys.size() == 1) ? 0.0 : (double(pl.first_point().y() - y0) / double(distance));
        const ptrdiff_t idx     = std::clamp<ptrdiff_t>(static_cast<ptrdiff_t>(std::llround(raw_idx)),
                                                        0, static_cast<ptrdiff_t>(row_ys.size()) - 1);
        buckets[static_cast<size_t>(idx)].emplace_back(std::move(pl));
    }

    std::vector<Polylines> rows;
    rows.reserve(buckets.size());
    for (Polylines &bucket : buckets) {
        if (bucket.empty())
            continue;
        std::sort(bucket.begin(), bucket.end(),
                  [](const Polyline &a, const Polyline &b) { return a.first_point().x() < b.first_point().x(); });
        rows.emplace_back(std::move(bucket));
    }
    if (rows.empty())
        return;

    // Inside-out bilateral row order: mid, mid-1, mid+1, mid-2, mid+2, ...
    const size_t        n_rows = rows.size();
    const size_t        mid    = n_rows / 2;
    std::vector<size_t> order;
    order.reserve(n_rows);
    order.push_back(mid);
    for (size_t delta = 1; delta <= n_rows; ++delta) {
        if (mid >= delta)
            order.push_back(mid - delta);
        if (mid + delta < n_rows)
            order.push_back(mid + delta);
    }

    Polylines local_out;
    bool      has_last_pos = false;
    Point     last_pos(0, 0);

    for (size_t row_idx : order) {
        Polylines &row = rows[row_idx];
        if (has_last_pos) {
            const double d_left  = (row.front().first_point() - last_pos).cast<double>().squaredNorm();
            const double d_right = (row.back().last_point() - last_pos).cast<double>().squaredNorm();
            if (d_right < d_left) {
                std::reverse(row.begin(), row.end());
                for (Polyline &pl : row)
                    pl.reverse();
            }
        }
        for (Polyline &pl : row) {
            last_pos     = pl.last_point();
            has_last_pos = true;
            local_out.emplace_back(std::move(pl));
        }
    }

    for (Polyline &pl : local_out) {
        pl.rotate(rot);
        polylines_out.emplace_back(std::move(pl));
    }
}

} // namespace Slic3r
