#include "OverhangGeometry.hpp"

#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../Polygon.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Slic3r {

namespace {

// Walk along a polyline from segment `seg_idx` midpoint by `half_window` mm in `dir` (-1 backward, +1 forward).
// For closed loops (points.front() == points.back()), wraps seamlessly across the seam.
Vec2d walk_from_midpoint(
    const std::vector<Vec2d>  &pts,
    const std::vector<double> &seg_lens,
    size_t                     seg_idx,
    bool                       looped,
    int                        dir,
    double                     half_window)
{
    const size_t seg_count = pts.size() - 1;
    // Start at midpoint of segment seg_idx (halfway to either endpoint).
    double remaining = half_window;
    const double half_seg = 0.5 * seg_lens[seg_idx];
    if (remaining <= half_seg && seg_lens[seg_idx] > 1e-9) {
        const double t = 0.5 + double(dir) * (remaining / seg_lens[seg_idx]);
        return pts[seg_idx] + t * (pts[seg_idx + 1] - pts[seg_idx]);
    }

    remaining -= half_seg;
    size_t cur_seg = seg_idx;
    size_t steps   = 0;

    while (steps < seg_count) {
        if (dir < 0) {
            if (cur_seg == 0) {
                if (!looped)
                    return pts.front();
                cur_seg = seg_count - 1;
            } else {
                --cur_seg;
            }
        } else {
            if (cur_seg + 1 >= seg_count) {
                if (!looped)
                    return pts.back();
                cur_seg = 0;
            } else {
                ++cur_seg;
            }
        }
        ++steps;

        const double len = seg_lens[cur_seg];
        if (remaining <= len && len > 1e-9) {
            if (dir < 0) {
                // Walking backward from pts[cur_seg + 1] toward pts[cur_seg].
                const double t = remaining / len;
                return pts[cur_seg + 1] + t * (pts[cur_seg] - pts[cur_seg + 1]);
            } else {
                // Walking forward from pts[cur_seg] toward pts[cur_seg + 1].
                const double t = remaining / len;
                return pts[cur_seg] + t * (pts[cur_seg + 1] - pts[cur_seg]);
            }
        }
        remaining -= len;
    }

    return dir < 0 ? pts.front() : pts.back();
}

// Classify a single segment's curvature & concavity given its midpoint and walked neighbors.
OverhangGeometryType classify_arc_point(
    const Vec2d                                 &p_back,
    const Vec2d                                 &p_mid,
    const Vec2d                                 &p_front,
    const AABBTreeLines::LinesDistancer<Linef3> &prev_boundaries,
    double                                       min_kappa)
{
    const Vec2d v1 = p_mid - p_back;
    const Vec2d v2 = p_front - p_mid;
    const Vec2d v3 = p_front - p_back;

    const double a = v1.norm();
    const double b = v2.norm();
    const double c = v3.norm();
    if (a < 1e-5 || b < 1e-5 || c < 1e-5)
        return OverhangGeometryType::Straight;

    // Exact Menger circumcircle curvature: kappa = 2 * |cross(v1, v2)| / (a * b * c).
    const double cross2 = std::abs(v1.x() * v2.y() - v1.y() * v2.x());
    const double kappa  = (2.0 * cross2) / (a * b * c);
    if (!std::isfinite(kappa) || kappa < min_kappa)
        return OverhangGeometryType::Straight;

    // Physical filament tension pull direction: u2 - u1 points strictly toward the
    // circumcircle center and is 100% invariant to polyline reversal.
    const Vec2d pull = (v2 / b) - (v1 / a);
    const double pull_len = pull.norm();
    if (pull_len < 1e-6)
        return OverhangGeometryType::Straight;

    const Vec2d pull_dir = pull / pull_len;

    // Probe signed distance to lower-layer boundaries along +/- pull_dir.
    // Convention: negative = inside lower layer, positive = outside (air).
    // If d(mid + eps * pull_dir) > d(mid - eps * pull_dir), filament tension pulls
    // away from the lower layer into open air => Concave. Otherwise => Convex.
    constexpr double probe_eps = 0.05; // mm
    const Vec3d p_plus(p_mid.x() + probe_eps * pull_dir.x(), p_mid.y() + probe_eps * pull_dir.y(), 0.0);
    const Vec3d p_minus(p_mid.x() - probe_eps * pull_dir.x(), p_mid.y() - probe_eps * pull_dir.y(), 0.0);

    const double d_plus  = prev_boundaries.distance_from_lines<true>(p_plus);
    const double d_minus = prev_boundaries.distance_from_lines<true>(p_minus);
    if (!std::isfinite(d_plus) || !std::isfinite(d_minus))
        return OverhangGeometryType::Straight;

    const double grad = d_plus - d_minus;
    if (std::abs(grad) <= 1e-5)
        return OverhangGeometryType::Straight;

    return (grad > 0.0) ? OverhangGeometryType::Concave : OverhangGeometryType::Convex;
}

std::vector<Linef3> polygon_to_unscaled_linesf3(const ExPolygons &expolys)
{
    std::vector<Linef3> lines;
    size_t total = 0;
    for (const ExPolygon &ep : expolys) {
        total += ep.contour.points.size();
        for (const Polygon &h : ep.holes)
            total += h.points.size();
    }
    lines.reserve(total);
    auto append_poly = [&lines](const Polygon &poly) {
        if (poly.points.size() < 2)
            return;
        for (size_t i = 0; i < poly.points.size(); ++i) {
            const Point &a = poly.points[i];
            const Point &b = poly.points[(i + 1) % poly.points.size()];
            lines.emplace_back(Vec3d(unscale<double>(a.x()), unscale<double>(a.y()), 0.0),
                               Vec3d(unscale<double>(b.x()), unscale<double>(b.y()), 0.0));
        }
    };
    for (const ExPolygon &ep : expolys) {
        append_poly(ep.contour);
        for (const Polygon &h : ep.holes)
            append_poly(h);
    }
    return lines;
}

} // namespace

std::vector<OverhangGeometryType> classify_polyline_overhang_geometry(
    const std::vector<Vec2d>                    &points_mm,
    const std::vector<float>                    &seg_overlaps,
    bool                                         is_overhang_perimeter,
    const AABBTreeLines::LinesDistancer<Linef3> &prev_boundaries,
    double                                       min_overhang_pct,
    double                                       max_radius_mm)
{
    const size_t n = points_mm.size();
    if (n < 2)
        return std::vector<OverhangGeometryType>(n, OverhangGeometryType::None);

    const size_t seg_count = n - 1;
    std::vector<double> seg_lens(seg_count, 0.0);
    double total_len = 0.0;
    for (size_t i = 0; i < seg_count; ++i) {
        seg_lens[i] = (points_mm[i + 1] - points_mm[i]).norm();
        total_len += seg_lens[i];
    }

    const bool   looped       = (points_mm.front() - points_mm.back()).squaredNorm() < 1e-10;
    const double clamped_pct  = std::clamp(min_overhang_pct, 0.0, 100.0);
    const double min_kappa    = 1.0 / std::max(max_radius_mm, 0.5);
    const double half_window  = std::min(1.5, 0.25 * total_len);
    const bool   has_prev     = !prev_boundaries.get_lines().empty();

    std::vector<OverhangGeometryType> result(n, OverhangGeometryType::None);

    for (size_t i = 0; i < seg_count; ++i) {
        const float  overlap      = (i < seg_overlaps.size()) ? seg_overlaps[i] : 1.0f;
        const double overhang_pct = (1.0 - std::clamp<double>(overlap, 0.0, 1.0)) * 100.0;
        if (!is_overhang_perimeter && overhang_pct + 1e-3 < clamped_pct) {
            result[i] = OverhangGeometryType::None;
            continue;
        }

        if (!has_prev || total_len < 0.2 || half_window < 1e-3) {
            result[i] = OverhangGeometryType::Straight;
            continue;
        }

        const Vec2d p_mid   = 0.5 * (points_mm[i] + points_mm[i + 1]);
        const Vec2d p_back  = walk_from_midpoint(points_mm, seg_lens, i, looped, -1, half_window);
        const Vec2d p_front = walk_from_midpoint(points_mm, seg_lens, i, looped, +1, half_window);
        result[i] = classify_arc_point(p_back, p_mid, p_front, prev_boundaries, min_kappa);
    }

    result.back() = result[seg_count - 1];
    return result;
}

std::vector<OverhangGeometryType> classify_polyline_wall_geometry(
    const std::vector<Vec2d>                    &points_mm,
    const AABBTreeLines::LinesDistancer<Linef3> &curr_boundaries,
    double                                       max_radius_mm)
{
    const size_t n = points_mm.size();
    if (n < 2)
        return std::vector<OverhangGeometryType>(n, OverhangGeometryType::Straight);

    const size_t seg_count = n - 1;
    std::vector<double> seg_lens(seg_count, 0.0);
    double total_len = 0.0;
    for (size_t i = 0; i < seg_count; ++i) {
        seg_lens[i] = (points_mm[i + 1] - points_mm[i]).norm();
        total_len += seg_lens[i];
    }

    const bool   looped      = (points_mm.front() - points_mm.back()).squaredNorm() < 1e-10;
    const double min_kappa   = 1.0 / std::max(max_radius_mm, 0.5);
    const double half_window = std::min(1.5, 0.25 * total_len);
    const bool   has_bounds  = !curr_boundaries.get_lines().empty();

    std::vector<OverhangGeometryType> result(n, OverhangGeometryType::Straight);
    if (!has_bounds || total_len < 0.2 || half_window < 1e-3)
        return result;

    for (size_t i = 0; i < seg_count; ++i) {
        const Vec2d p_mid   = 0.5 * (points_mm[i] + points_mm[i + 1]);
        const Vec2d p_back  = walk_from_midpoint(points_mm, seg_lens, i, looped, -1, half_window);
        const Vec2d p_front = walk_from_midpoint(points_mm, seg_lens, i, looped, +1, half_window);
        result[i] = classify_arc_point(p_back, p_mid, p_front, curr_boundaries, min_kappa);
    }

    result.back() = result[seg_count - 1];
    return result;
}

bool island_has_concave_overhang(
    const ExPolygon  &island,
    const ExPolygons *lower_slices,
    double            min_overhang_mm,
    double            max_radius_mm)
{
    if (lower_slices == nullptr || lower_slices->empty() || island.contour.points.size() < 3)
        return false;

    const double threshold_mm = std::max(0.0, min_overhang_mm);
    const float  expand_scaled = scaled<float>(threshold_mm);
    const BoundingBox island_bb = get_extents(island).inflated(coord_t(expand_scaled) + scaled<coord_t>(1.0));

    ExPolygons nearby_lower;
    for (const ExPolygon &low : *lower_slices) {
        if (get_extents(low).overlap(island_bb))
            nearby_lower.push_back(low);
    }
    if (nearby_lower.empty())
        return false;

    // Fast reject: if no part of the island overhangs the lower layer past threshold, bail out immediately.
    ExPolygons supported = (expand_scaled > float(SCALED_EPSILON))
        ? offset_ex(nearby_lower, expand_scaled)
        : nearby_lower;
    if (diff(ExPolygons{island}, supported).empty())
        return false;

    const AABBTreeLines::LinesDistancer<Linef3> prev_distancer(polygon_to_unscaled_linesf3(nearby_lower));
    if (prev_distancer.get_lines().empty())
        return false;

    const double min_kappa = 1.0 / std::max(max_radius_mm, 0.5);

    auto poly_has_concave = [&](const Polygon &poly) -> bool {
        if (poly.points.size() < 3)
            return false;
        const size_t m = poly.points.size();
        std::vector<Vec2d> pts;
        pts.reserve(m + 1);
        for (const Point &p : poly.points)
            pts.emplace_back(unscale<double>(p.x()), unscale<double>(p.y()));
        pts.push_back(pts.front());

        std::vector<double> seg_lens(m, 0.0);
        double total_len = 0.0;
        for (size_t i = 0; i < m; ++i) {
            seg_lens[i] = (pts[i + 1] - pts[i]).norm();
            total_len += seg_lens[i];
        }
        const double half_window = std::min(1.5, 0.25 * total_len);
        if (total_len < 0.2 || half_window < 1e-3)
            return false;

        for (size_t i = 0; i < m; ++i) {
            const Vec2d  p_mid = 0.5 * (pts[i] + pts[i + 1]);
            const double dist  = prev_distancer.distance_from_lines<true>(Vec3d(p_mid.x(), p_mid.y(), 0.0));
            // For an island boundary polygon (not yet inset by half wall width),
            // overhang distance outside lower_slices is simply positive `dist`.
            if (dist < threshold_mm - 1e-4)
                continue;

            const Vec2d p_back  = walk_from_midpoint(pts, seg_lens, i, true, -1, half_window);
            const Vec2d p_front = walk_from_midpoint(pts, seg_lens, i, true, +1, half_window);
            if (classify_arc_point(p_back, p_mid, p_front, prev_distancer, min_kappa) == OverhangGeometryType::Concave)
                return true;
        }
        return false;
    };

    // Check holes first (internal threads, bores) as the most common concave overhang case.
    for (const Polygon &hole : island.holes)
        if (poly_has_concave(hole))
            return true;

    return poly_has_concave(island.contour);
}

} // namespace Slic3r
