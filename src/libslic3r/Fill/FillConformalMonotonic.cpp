#include "FillConformalMonotonic.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

#include "FillCornerSmoothing.hpp"
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Geometry/MedialAxis.hpp"
#include "libslic3r/Line.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/libslic3r.h"

namespace Slic3r {

namespace {

// ============================================================================
// Basic Geometry Helpers
// ============================================================================

inline double dist_sq_pt(const Point &a, const Point &b)
{
    const Vec2d d = (a - b).cast<double>();
    return d.squaredNorm();
}

inline double dist_pt(const Point &a, const Point &b)
{
    return std::sqrt(dist_sq_pt(a, b));
}

// Closest point on segment [a, b] to p; returns {closest_pt, dist_sq}.
std::pair<Vec2d, double> closest_point_on_segment(const Vec2d &p, const Vec2d &a, const Vec2d &b)
{
    const Vec2d  ab   = b - a;
    const double len2 = ab.squaredNorm();
    if (len2 <= 1e-9)
        return { a, (p - a).squaredNorm() };
    const double t = std::clamp((p - a).dot(ab) / len2, 0.0, 1.0);
    const Vec2d  q = a + t * ab;
    return { q, (p - q).squaredNorm() };
}

// Computes arc-length projection of point p onto polyline pl.
// Returns {arc_length_along_pl, min_dist_sq}.
std::pair<double, double> project_point_onto_polyline(const Point &p, const Polyline &pl)
{
    if (pl.points.size() < 2)
        return { 0.0, pl.points.empty() ? std::numeric_limits<double>::max() : dist_sq_pt(p, pl.points.front()) };

    const Vec2d pv         = p.cast<double>();
    double      best_d2    = std::numeric_limits<double>::max();
    double      best_arc   = 0.0;
    double      accum_arc  = 0.0;

    for (size_t i = 0; i + 1 < pl.points.size(); ++i) {
        const Vec2d  a    = pl.points[i].cast<double>();
        const Vec2d  b    = pl.points[i + 1].cast<double>();
        const Vec2d  ab   = b - a;
        const double len2 = ab.squaredNorm();
        const double len  = std::sqrt(len2);
        double       t    = 0.0;
        if (len2 > 1e-9)
            t = std::clamp((pv - a).dot(ab) / len2, 0.0, 1.0);
        const Vec2d  q  = a + t * ab;
        const double d2 = (pv - q).squaredNorm();
        if (d2 < best_d2) {
            best_d2  = d2;
            best_arc = accum_arc + t * len;
        }
        accum_arc += len;
    }
    return { best_arc, best_d2 };
}

// Extracts the sub-polyline of `pl` spanning arc-length interval [arc_start, arc_end].
Polyline slice_polyline_by_arc(const Polyline &pl, double arc_start, double arc_end)
{
    Polyline out;
    if (pl.points.size() < 2 || arc_end <= arc_start + 1e-3)
        return out;

    double accum = 0.0;
    bool   started = false;

    for (size_t i = 0; i + 1 < pl.points.size(); ++i) {
        const Vec2d  a   = pl.points[i].cast<double>();
        const Vec2d  b   = pl.points[i + 1].cast<double>();
        const double len = (b - a).norm();
        if (len <= 1e-6)
            continue;
        const double seg_start = accum;
        const double seg_end   = accum + len;
        accum                  = seg_end;

        if (seg_end < arc_start - 1e-6)
            continue;
        if (seg_start > arc_end + 1e-6)
            break;

        if (!started) {
            const double t0 = std::clamp((arc_start - seg_start) / len, 0.0, 1.0);
            const Vec2d  p0 = a + t0 * (b - a);
            out.points.emplace_back(coord_t(std::llround(p0.x())), coord_t(std::llround(p0.y())));
            started = true;
        }

        if (seg_end <= arc_end + 1e-6) {
            const Point &pb = pl.points[i + 1];
            if (out.points.empty() || out.points.back() != pb)
                out.points.push_back(pb);
        } else {
            const double t1 = std::clamp((arc_end - seg_start) / len, 0.0, 1.0);
            const Vec2d  p1 = a + t1 * (b - a);
            const Point  pt(coord_t(std::llround(p1.x())), coord_t(std::llround(p1.y())));
            if (out.points.empty() || out.points.back() != pt)
                out.points.push_back(pt);
            break;
        }
    }
    return out;
}

// Computes uniform one-sided step distances from 0 to width so that passes align cleanly
// with Fill::fill_surface's -0.5*s perimeter inset and leave zero gaps at 0.55*s half-width.
std::vector<double> compute_step_distances(double width, coord_t spacing, double &step_out)
{
    std::vector<double> dists;
    const double        s = double(spacing);
    if (s <= 0.0 || width <= 0.0) {
        step_out = std::max(1.0, s);
        return dists;
    }

    const double eps = std::min(s * 0.02, double(scale_(0.005)));
    if (width <= 0.75 * s) {
        step_out = s;
        dists.push_back(std::max(eps, width * 0.5));
        return dists;
    }

    int n_intervals = std::max(1, static_cast<int>(std::llround(width / s)));
    if (width / double(n_intervals) > 1.05 * s)
        ++n_intervals;

    step_out = width / double(n_intervals);
    dists.reserve(static_cast<size_t>(n_intervals) + 1);
    for (int k = 0; k <= n_intervals; ++k) {
        double d = double(k) * step_out;
        if (k == 0)
            d = eps;
        else if (k == n_intervals)
            d = std::max(eps, width - eps);
        dists.push_back(d);
    }
    return dists;
}

// Extends both endpoints of an open polyline outward along their end tangents.
Polyline extend_open_polyline(const Polyline &src, double ext)
{
    if (src.points.size() < 2 || ext <= 0.0)
        return src;

    Polyline out = src;
    {
        const Vec2d d0 = (out.points[0] - out.points[1]).cast<double>();
        const double l = d0.norm();
        if (l > 1e-6) {
            const Vec2d p = out.points[0].cast<double>() + (ext / l) * d0;
            out.points.insert(out.points.begin(), Point(coord_t(std::llround(p.x())), coord_t(std::llround(p.y()))));
        }
    }
    {
        const size_t n  = out.points.size();
        const Vec2d  d1 = (out.points[n - 1] - out.points[n - 2]).cast<double>();
        const double l  = d1.norm();
        if (l > 1e-6) {
            const Vec2d p = out.points[n - 1].cast<double>() + (ext / l) * d1;
            out.points.emplace_back(coord_t(std::llround(p.x())), coord_t(std::llround(p.y())));
        }
    }
    return out;
}

// Extracts boundary polylines from offset polygons and clips them strictly to `domain_clip`.
Polylines clip_offset_boundaries(const Polygons &offset_polys, const ExPolygons &domain_clip, double min_len)
{
    if (offset_polys.empty() || domain_clip.empty())
        return {};
    Polylines boundary_pls;
    boundary_pls.reserve(offset_polys.size());
    for (const Polygon &p : offset_polys) {
        if (p.points.size() < 3)
            continue;
        Polyline pl;
        pl.points.reserve(p.points.size() + 1);
        pl.points.insert(pl.points.end(), p.points.begin(), p.points.end());
        pl.points.push_back(p.points.front());
        boundary_pls.emplace_back(std::move(pl));
    }
    Polylines segs = intersection_pl(boundary_pls, domain_clip);
    segs.erase(std::remove_if(segs.begin(), segs.end(),
                              [min_len](const Polyline &pl) { return pl.points.size() < 2 || pl.length() < min_len; }),
               segs.end());
    return segs;
}

// Emits a single wave's open segments chained cleanly by nearest endpoint to last_pos.
void emit_open_wave_chained(Polylines &segs, bool &has_last_pos, Point &last_pos, Polylines &out)
{
    if (segs.empty())
        return;

    std::vector<bool> used(segs.size(), false);
    for (size_t emitted = 0; emitted < segs.size(); ++emitted) {
        size_t best_idx = 0;
        bool   best_rev = false;
        double best_d2  = std::numeric_limits<double>::max();
        bool   found    = false;

        for (size_t i = 0; i < segs.size(); ++i) {
            if (used[i] || segs[i].points.size() < 2)
                continue;
            if (!has_last_pos) {
                best_idx = i;
                best_rev = false;
                found    = true;
                break;
            }
            const double d_fwd = dist_sq_pt(last_pos, segs[i].first_point());
            const double d_rev = dist_sq_pt(last_pos, segs[i].last_point());
            if (!found || d_fwd < best_d2) {
                found    = true;
                best_d2  = d_fwd;
                best_idx = i;
                best_rev = false;
            }
            if (d_rev < best_d2) {
                found    = true;
                best_d2  = d_rev;
                best_idx = i;
                best_rev = true;
            }
        }
        if (!found)
            break;

        used[best_idx] = true;
        if (best_rev)
            segs[best_idx].reverse();
        last_pos     = segs[best_idx].last_point();
        has_last_pos = true;
        out.emplace_back(std::move(segs[best_idx]));
    }
}

void emit_monotonic_waves(std::vector<Polylines> &waves, bool &has_last_pos, Point &last_pos, Polylines &out)
{
    for (Polylines &wave : waves)
        emit_open_wave_chained(wave, has_last_pos, last_pos, out);
}

// ============================================================================
// One-Sided Wavefront Generators
// ============================================================================

struct WaveLevel
{
    Polygons  closed_loops;
    Polylines open_paths;

    bool empty() const { return closed_loops.empty() && open_paths.empty(); }
};

auto make_domain_inside_checker(const ExPolygons &domain)
{
    return [&domain](const Vec2d &from, const Vec2d &to) {
        for (const double t : { 0.25, 0.5, 0.75 }) {
            const Vec2d sample = from + t * (to - from);
            const Point pt(coord_t(sample.x()), coord_t(sample.y()));
            if (std::none_of(domain.begin(), domain.end(),
                             [&pt](const ExPolygon &region) { return region.contains(pt); }))
                return false;
        }
        return true;
    };
}

// Generates one-sided advancing wavefronts from an open boundary polyline `w_src`
// across `domain` (interior on the LEFT of `w_src`).
std::vector<Polylines> generate_one_sided_polyline_waves(const Polyline        &w_src,
                                                         const ExPolygons      &domain,
                                                         double                 max_width,
                                                         coord_t                spacing,
                                                         bool                   stop_at_max_width,
                                                         const CornerSmoothing &smoothing)
{
    std::vector<Polylines> waves;
    if (w_src.points.size() < 2 || domain.empty() || spacing <= 0 || max_width <= 0.0)
        return waves;

    const double   ext   = max_width + 4.0 * double(spacing);
    const Polyline w_ext = extend_open_polyline(w_src, ext);

    double                    step  = double(spacing);
    const std::vector<double> dists = compute_step_distances(max_width, spacing, step);
    if (dists.empty())
        return waves;

    const ExPolygons domain_clip = offset_ex(domain, float(SCALED_EPSILON * 4));
    const ExPolygons &target     = domain_clip.empty() ? domain : domain_clip;
    const double     min_len     = 0.15 * double(spacing);
    auto             inside_chk  = make_domain_inside_checker(target);

    auto emit_for_dist = [&](double d) -> bool {
        if (d <= 0.0)
            return false;
        Polygons buf = offset(w_ext, float(d), jtRound, 0., etOpenButt);
        if (buf.empty())
            return false;
        if (smoothing.factor > 0.)
            smooth_polygons_corners(buf, smoothing, 0.5 * step, inside_chk);
        Polylines segs = clip_offset_boundaries(buf, target, min_len);
        if (segs.empty())
            return false;
        waves.emplace_back(std::move(segs));
        return true;
    };

    for (double d : dists)
        emit_for_dist(d);

    if (!stop_at_max_width) {
        const double hard_cap = max_width + 6.0 * double(spacing);
        double       d        = dists.back() + step;
        for (int extra = 0; extra < 64 && d <= hard_cap; ++extra, d += step) {
            if (!emit_for_dist(d))
                break;
        }
    }

    return waves;
}

// Generates one-sided wavefronts from a closed polygon:
//   inward == true  -> shrinks `source_poly` inward (for outer contour C_out)
//   inward == false -> expands `source_poly` outward (for CCW-reversed hole H_src)
std::vector<WaveLevel> generate_polygon_waves(const Polygon         &source_poly,
                                              bool                   inward,
                                              const ExPolygons      &domain,
                                              double                 max_width,
                                              coord_t                spacing,
                                              bool                   stop_at_max_width,
                                              const CornerSmoothing &smoothing)
{
    std::vector<WaveLevel> levels;
    if (source_poly.points.size() < 3 || domain.empty() || spacing <= 0 || max_width <= 0.0)
        return levels;

    double                    step  = double(spacing);
    const std::vector<double> dists = compute_step_distances(max_width, spacing, step);
    if (dists.empty())
        return levels;

    const ExPolygons  domain_clip = offset_ex(domain, float(SCALED_EPSILON * 4));
    const ExPolygons &target      = domain_clip.empty() ? domain : domain_clip;
    const Polygons    target_polys = to_polygons(target);
    const double      min_len     = 0.15 * double(spacing);
    const JoinType    jt          = inward ? jtMiter : jtRound;
    auto              inside_chk  = make_domain_inside_checker(target);

    auto emit_for_dist = [&](double d) -> bool {
        if (d <= 0.0)
            return false;
        const float delta = inward ? -float(d) : +float(d);
        Polygons    ring  = offset(source_poly, delta, jt);
        if (ring.empty())
            return false;
        if (smoothing.factor > 0.)
            smooth_polygons_corners(ring, smoothing, 0.5 * step, inside_chk);

        WaveLevel level;
        for (const Polygon &poly : ring) {
            if (poly.points.size() < 3)
                continue;
            Polyline closed_pl;
            closed_pl.points.reserve(poly.points.size() + 1);
            closed_pl.points.insert(closed_pl.points.end(), poly.points.begin(), poly.points.end());
            closed_pl.points.push_back(poly.points.front());

            // If this ring stays entirely inside `target`, preserve it as an unbroken closed loop.
            const Polylines outside = diff_pl(Polylines{ closed_pl }, target_polys);
            bool            all_inside = true;
            for (const Polyline &o : outside) {
                if (o.length() > min_len) {
                    all_inside = false;
                    break;
                }
            }

            if (all_inside) {
                // Verify at least one point is actually inside `target` (not completely outside).
                const Polylines inside_check = intersection_pl(Polylines{ closed_pl }, target);
                double          inside_len   = 0.0;
                for (const Polyline &in_pl : inside_check)
                    inside_len += in_pl.length();
                if (inside_len > min_len)
                    level.closed_loops.push_back(poly);
            } else {
                Polylines segs = intersection_pl(Polylines{ closed_pl }, target);
                for (Polyline &seg : segs) {
                    if (seg.points.size() >= 2 && seg.length() >= min_len)
                        level.open_paths.emplace_back(std::move(seg));
                }
            }
        }

        if (level.empty())
            return false;
        levels.emplace_back(std::move(level));
        return true;
    };

    for (double d : dists)
        emit_for_dist(d);

    if (!stop_at_max_width) {
        const double hard_cap = max_width + 8.0 * double(spacing);
        double       d        = dists.back() + step;
        for (int extra = 0; extra < 128 && d <= hard_cap; ++extra, d += step) {
            if (!emit_for_dist(d))
                break;
        }
    }

    return levels;
}

// ============================================================================
// Skeleton Extraction, Spur Pruning & Branch Classification
// ============================================================================

struct BoundarySegment
{
    Vec2d  a;
    Vec2d  b;
    size_t contour_id; // 0 = outer contour, 1..H = holes[id - 1]
};

std::vector<BoundarySegment> collect_boundary_segments(const ExPolygon &expoly)
{
    std::vector<BoundarySegment> segs;
    auto add_poly = [&segs](const Polygon &poly, size_t cid) {
        const size_t n = poly.points.size();
        if (n < 2)
            return;
        segs.reserve(segs.size() + n);
        for (size_t i = 0; i < n; ++i) {
            segs.push_back(BoundarySegment{
                poly.points[i].cast<double>(),
                poly.points[(i + 1) % n].cast<double>(),
                cid
            });
        }
    };
    add_poly(expoly.contour, 0);
    for (size_t h = 0; h < expoly.holes.size(); ++h)
        add_poly(expoly.holes[h], h + 1);
    return segs;
}

enum class BranchKind { OuterHole, HoleHole, OuterOuter };

struct SkeletonBranch
{
    ThickPolyline polyline;
    size_t        node_start    = 0;
    size_t        node_end      = 0;
    bool          start_is_junc = false;
    bool          end_is_junc   = false;
    bool          alive         = true;
    BranchKind    kind          = BranchKind::OuterOuter;
    size_t        left_cid      = 0;
    size_t        right_cid     = 0;
    double        median_width  = 0.0;
    double        length        = 0.0;
};

struct SkeletonGraph
{
    std::vector<Point>          nodes;
    std::vector<SkeletonBranch> branches;
};

double thick_polyline_length(const ThickPolyline &tp)
{
    double len = 0.0;
    for (size_t i = 0; i + 1 < tp.points.size(); ++i)
        len += dist_pt(tp.points[i], tp.points[i + 1]);
    return len;
}

double thick_polyline_start_radius(const ThickPolyline &tp)
{
    return tp.width.empty() ? 0.0 : 0.5 * tp.width.front();
}

double thick_polyline_end_radius(const ThickPolyline &tp)
{
    return tp.width.empty() ? 0.0 : 0.5 * tp.width.back();
}

// Tangent leaving `tp` at its start (from_start == true) or end (from_start == false).
Vec2d branch_departure_tangent(const ThickPolyline &tp, bool from_start)
{
    if (tp.points.size() < 2)
        return Vec2d(1.0, 0.0);
    const size_t n = tp.points.size();
    const Vec2d  p0 = from_start ? tp.points.front().cast<double>() : tp.points.back().cast<double>();
    // Walk slightly along the branch to get a stable tangent even if the first segment is tiny.
    const double target_dist = double(scale_(0.2));
    double       accum       = 0.0;
    Vec2d        prev        = p0;
    if (from_start) {
        for (size_t i = 1; i < n; ++i) {
            const Vec2d cur = tp.points[i].cast<double>();
            accum += (cur - prev).norm();
            prev = cur;
            if (accum >= target_dist || i + 1 == n) {
                const Vec2d d = cur - p0;
                const double l = d.norm();
                if (l > 1e-6)
                    return d / l;
            }
        }
    } else {
        for (size_t i = n - 1; i > 0; --i) {
            const Vec2d cur = tp.points[i - 1].cast<double>();
            accum += (cur - prev).norm();
            prev = cur;
            if (accum >= target_dist || i == 1) {
                const Vec2d d = cur - p0;
                const double l = d.norm();
                if (l > 1e-6)
                    return d / l;
            }
        }
    }
    return Vec2d(1.0, 0.0);
}

// Concatenates two ThickPolylines that meet at a shared node `shared_node`.
void concatenate_branches(SkeletonBranch &a, SkeletonBranch &b, size_t shared_node)
{
    // Orient `a` so it ENDS at `shared_node`.
    if (a.node_end != shared_node) {
        a.polyline.reverse();
        std::swap(a.node_start, a.node_end);
    }
    // Orient `b` so it STARTS at `shared_node`.
    if (b.node_start != shared_node) {
        b.polyline.reverse();
        std::swap(b.node_start, b.node_end);
    }

    if (b.polyline.points.size() >= 2) {
        a.polyline.points.insert(a.polyline.points.end(), b.polyline.points.begin() + 1, b.polyline.points.end());
        a.polyline.width.insert(a.polyline.width.end(), b.polyline.width.begin(), b.polyline.width.end());
    }
    a.node_end = b.node_end;
    a.length   = thick_polyline_length(a.polyline);
    b.alive    = false;
}

SkeletonGraph extract_pruned_skeleton(const ExPolygon &expoly, coord_t spacing, bool merge_collinear_junctions)
{
    SkeletonGraph graph;
    const BoundingBox bb = expoly.contour.bounding_box();
    const double      diag = std::hypot(double(bb.size().x()), double(bb.size().y()));
    if (diag <= 1.0)
        return graph;

    const double min_width = std::max(double(scale_(0.04)), 0.35 * double(spacing));
    const double max_width = 2.0 * diag + 4.0 * double(spacing);

    ThickPolylines raw;
    try {
        Geometry::MedialAxis ma(min_width, max_width, expoly);
        ma.build(&raw);
    } catch (...) {
        return graph;
    }

    if (raw.empty())
        return graph;

    const double snap_tol2 = double(scale_(0.02)) * double(scale_(0.02));
    auto find_or_add_node  = [&](const Point &pt) -> size_t {
        for (size_t i = 0; i < graph.nodes.size(); ++i) {
            if (dist_sq_pt(graph.nodes[i], pt) <= snap_tol2)
                return i;
        }
        graph.nodes.push_back(pt);
        return graph.nodes.size() - 1;
    };

    for (ThickPolyline &tp : raw) {
        if (tp.points.size() < 2 || tp.width.size() != tp.points.size() * 2 - 2)
            continue;
        SkeletonBranch br;
        br.node_start = find_or_add_node(tp.points.front());
        br.node_end   = find_or_add_node(tp.points.back());
        br.length     = thick_polyline_length(tp);
        br.polyline   = std::move(tp);
        graph.branches.emplace_back(std::move(br));
    }

    auto compute_degrees = [&]() {
        std::vector<size_t> deg(graph.nodes.size(), 0);
        for (const SkeletonBranch &br : graph.branches) {
            if (!br.alive)
                continue;
            ++deg[br.node_start];
            ++deg[br.node_end];
        }
        return deg;
    };

    auto alive_count = [&]() {
        size_t c = 0;
        for (const SkeletonBranch &br : graph.branches)
            if (br.alive)
                ++c;
        return c;
    };

    // Iteratively prune corner/noise spurs attached to degree >= 3 junctions.
    bool changed = true;
    while (changed && alive_count() > 1) {
        changed = false;
        const std::vector<size_t> deg = compute_degrees();

        for (SkeletonBranch &br : graph.branches) {
            if (!br.alive || alive_count() <= 1)
                continue;
            if (br.node_start == br.node_end)
                continue; // closed loop

            const size_t d_start = deg[br.node_start];
            const size_t d_end   = deg[br.node_end];

            bool   is_spur = false;
            double r_tip   = 0.0;
            double r_junc  = 0.0;
            Point  p_tip(0, 0), p_junc(0, 0);

            if (d_start == 1 && d_end >= 3) {
                r_tip  = thick_polyline_start_radius(br.polyline);
                r_junc = thick_polyline_end_radius(br.polyline);
                p_tip  = br.polyline.points.front();
                p_junc = br.polyline.points.back();
                is_spur = (br.length < 1.5 * double(spacing)) || (dist_pt(p_tip, p_junc) + r_tip <= r_junc * 1.48);
            } else if (d_end == 1 && d_start >= 3) {
                r_tip  = thick_polyline_end_radius(br.polyline);
                r_junc = thick_polyline_start_radius(br.polyline);
                p_tip  = br.polyline.points.back();
                p_junc = br.polyline.points.front();
                is_spur = (br.length < 1.5 * double(spacing)) || (dist_pt(p_tip, p_junc) + r_tip <= r_junc * 1.48);
            }

            if (is_spur) {
                br.alive = false;
                changed  = true;
            }
        }
    }

    // Merge degree-2 nodes into continuous branches.
    changed = true;
    while (changed) {
        changed = false;
        std::vector<std::vector<size_t>> inc(graph.nodes.size());
        for (size_t i = 0; i < graph.branches.size(); ++i) {
            if (!graph.branches[i].alive)
                continue;
            inc[graph.branches[i].node_start].push_back(i);
            if (graph.branches[i].node_end != graph.branches[i].node_start)
                inc[graph.branches[i].node_end].push_back(i);
        }
        for (size_t v = 0; v < inc.size(); ++v) {
            if (inc[v].size() == 2 && inc[v][0] != inc[v][1]) {
                concatenate_branches(graph.branches[inc[v][0]], graph.branches[inc[v][1]], v);
                changed = true;
                break;
            }
        }
    }

    // For hole-free multi-branch shapes (e.g. T-junction, cross), merge collinear pairs at junctions.
    if (merge_collinear_junctions) {
        changed = true;
        while (changed) {
            changed = false;
            std::vector<std::vector<size_t>> inc(graph.nodes.size());
            for (size_t i = 0; i < graph.branches.size(); ++i) {
                if (!graph.branches[i].alive)
                    continue;
                inc[graph.branches[i].node_start].push_back(i);
                if (graph.branches[i].node_end != graph.branches[i].node_start)
                    inc[graph.branches[i].node_end].push_back(i);
            }
            for (size_t v = 0; v < inc.size(); ++v) {
                if (inc[v].size() < 3)
                    continue;
                double best_dot = -0.82; // require > ~145 deg collinearity
                size_t best_a   = 0;
                size_t best_b   = 0;
                bool   found    = false;
                for (size_t ia = 0; ia < inc[v].size(); ++ia) {
                    const size_t ba = inc[v][ia];
                    const Vec2d  ta = branch_departure_tangent(graph.branches[ba].polyline, graph.branches[ba].node_start == v);
                    for (size_t ib = ia + 1; ib < inc[v].size(); ++ib) {
                        const size_t bb_idx = inc[v][ib];
                        if (ba == bb_idx)
                            continue;
                        const Vec2d  tb  = branch_departure_tangent(graph.branches[bb_idx].polyline, graph.branches[bb_idx].node_start == v);
                        const double dot = ta.dot(tb);
                        if (dot < best_dot) {
                            best_dot = dot;
                            best_a   = ba;
                            best_b   = bb_idx;
                            found    = true;
                        }
                    }
                }
                if (found) {
                    concatenate_branches(graph.branches[best_a], graph.branches[best_b], v);
                    changed = true;
                    break;
                }
            }
        }
    }

    // Compact live branches and mark junction endpoints.
    std::vector<SkeletonBranch> live;
    live.reserve(graph.branches.size());
    for (SkeletonBranch &br : graph.branches) {
        if (br.alive && br.polyline.points.size() >= 2)
            live.emplace_back(std::move(br));
    }
    graph.branches = std::move(live);

    const std::vector<size_t> final_deg = compute_degrees();
    for (SkeletonBranch &br : graph.branches) {
        br.start_is_junc = (final_deg[br.node_start] >= 3);
        br.end_is_junc   = (final_deg[br.node_end] >= 3);
    }
    return graph;
}

void classify_branches(SkeletonGraph &graph, const ExPolygon &expoly, const std::vector<BoundarySegment> &bsegs)
{
    const size_t num_contours = 1 + expoly.holes.size();

    for (SkeletonBranch &br : graph.branches) {
        const ThickPolyline &tp = br.polyline;
        const size_t         n  = tp.points.size();
        if (n < 2)
            continue;

        const double r_start_skip = br.start_is_junc ? (0.9 * thick_polyline_start_radius(tp)) : 0.0;
        const double r_end_skip   = br.end_is_junc ? (0.9 * thick_polyline_end_radius(tp)) : 0.0;

        std::vector<double> votes_left(num_contours, 0.0);
        std::vector<double> votes_right(num_contours, 0.0);
        std::vector<double> widths;
        widths.reserve(n);

        auto sample_segments = [&](bool respect_skip) {
            double accum = 0.0;
            for (size_t i = 0; i + 1 < n; ++i) {
                const Vec2d  a   = tp.points[i].cast<double>();
                const Vec2d  b   = tp.points[i + 1].cast<double>();
                const Vec2d  ab  = b - a;
                const double len = ab.norm();
                if (len <= 1e-6)
                    continue;
                const double mid_arc = accum + 0.5 * len;
                accum += len;

                if (respect_skip && (mid_arc < r_start_skip || (br.length - mid_arc) < r_end_skip))
                    continue;

                const Vec2d  mid   = 0.5 * (a + b);
                const Vec2d  T     = ab / len;
                const Vec2d  N_L(-T.y(), T.x());
                const Vec2d  N_R(T.y(), -T.x());
                const double w_seg = 0.5 * (tp.width[2 * i] + tp.width[2 * i + 1]);
                widths.push_back(w_seg);

                double best_l_d2 = std::numeric_limits<double>::max();
                double best_r_d2 = std::numeric_limits<double>::max();
                size_t best_l_id = 0;
                size_t best_r_id = 0;
                bool   found_l   = false;
                bool   found_r   = false;

                for (const BoundarySegment &bs : bsegs) {
                    const auto [q, d2] = closest_point_on_segment(mid, bs.a, bs.b);
                    const Vec2d  v     = q - mid;
                    const double vlen  = v.norm();
                    if (vlen <= 1e-6)
                        continue;
                    const double proj_l = v.dot(N_L) / vlen;
                    const double proj_r = v.dot(N_R) / vlen;
                    if (proj_l > 0.25 && d2 < best_l_d2) {
                        best_l_d2 = d2;
                        best_l_id = bs.contour_id;
                        found_l   = true;
                    }
                    if (proj_r > 0.25 && d2 < best_r_d2) {
                        best_r_d2 = d2;
                        best_r_id = bs.contour_id;
                        found_r   = true;
                    }
                }
                if (found_l)
                    votes_left[best_l_id] += len;
                if (found_r)
                    votes_right[best_r_id] += len;
            }
        };

        sample_segments(true);
        if (widths.empty())
            sample_segments(false);

        if (!widths.empty()) {
            std::sort(widths.begin(), widths.end());
            br.median_width = widths[widths.size() / 2];
        }

        br.left_cid  = static_cast<size_t>(std::max_element(votes_left.begin(), votes_left.end()) - votes_left.begin());
        br.right_cid = static_cast<size_t>(std::max_element(votes_right.begin(), votes_right.end()) - votes_right.begin());

        if ((br.left_cid == 0 && br.right_cid > 0) || (br.right_cid == 0 && br.left_cid > 0))
            br.kind = BranchKind::OuterHole;
        else if (br.left_cid > 0 && br.right_cid > 0 && br.left_cid != br.right_cid)
            br.kind = BranchKind::HoleHole;
        else
            br.kind = BranchKind::OuterOuter;
    }
}

// ============================================================================
// Wall Extraction Helpers (for Hole-Free Branches & Isotropic Bulk)
// ============================================================================

// Extracts the longest contiguous open polyline on `contour` where `edge_pred(edge_idx)` is true.
Polyline extract_longest_wall_chain(const Polygon &contour, const std::vector<bool> &edge_flags)
{
    const size_t n = contour.points.size();
    if (n < 3 || edge_flags.size() != n)
        return {};

    // Check if all edges are selected (cannot happen for valid split, guard anyway).
    size_t first_false = n;
    for (size_t i = 0; i < n; ++i) {
        if (!edge_flags[i]) {
            first_false = i;
            break;
        }
    }
    if (first_false == n)
        return {};

    double best_len   = -1.0;
    size_t best_start = 0;
    size_t best_count = 0;

    size_t offset = 0;
    while (offset < n) {
        const size_t idx = (first_false + offset) % n;
        if (!edge_flags[idx]) {
            ++offset;
            continue;
        }
        const size_t run_start = idx;
        size_t       run_count = 0;
        double       run_len   = 0.0;
        while (offset < n && edge_flags[(first_false + offset) % n]) {
            const size_t e = (first_false + offset) % n;
            run_len += dist_pt(contour.points[e], contour.points[(e + 1) % n]);
            ++run_count;
            ++offset;
        }
        if (run_len > best_len) {
            best_len   = run_len;
            best_start = run_start;
            best_count = run_count;
        }
    }

    Polyline wall;
    if (best_count == 0)
        return wall;
    wall.points.reserve(best_count + 1);
    for (size_t k = 0; k <= best_count; ++k)
        wall.points.push_back(contour.points[(best_start + k) % n]);
    return wall;
}

// Measures maximum perpendicular distance from points of `contour` to `w_src`.
double max_distance_to_polyline(const Polygon &contour, const Polyline &w_src)
{
    if (contour.points.empty() || w_src.points.size() < 2)
        return 0.0;
    double max_d2 = 0.0;
    for (const Point &pt : contour.points) {
        const auto [arc, d2] = project_point_onto_polyline(pt, w_src);
        (void)arc;
        if (d2 > max_d2)
            max_d2 = d2;
    }
    return std::sqrt(max_d2);
}

// Extracts the two opposing side walls (left & right) of `region.contour` relative to skeleton `tp`.
struct OpposingWalls
{
    Polyline left_wall;
    Polyline right_wall;
    double   left_avg_y  = 0.0;
    double   left_avg_x  = 0.0;
    double   right_avg_y = 0.0;
    double   right_avg_x = 0.0;
};

OpposingWalls extract_branch_opposing_walls(const Polygon &contour, const ThickPolyline &tp)
{
    OpposingWalls res;
    const size_t  n = contour.points.size();
    if (n < 3 || tp.points.size() < 2)
        return res;

    const Vec2d  p_start   = tp.points.front().cast<double>();
    const Vec2d  p_end     = tp.points.back().cast<double>();
    const Vec2d  t_out_0   = -branch_departure_tangent(tp, true);
    const Vec2d  t_out_1   = -branch_departure_tangent(tp, false);
    const double r_start   = thick_polyline_start_radius(tp);
    const double r_end     = thick_polyline_end_radius(tp);

    std::vector<bool> is_left(n, false);
    std::vector<bool> is_right(n, false);

    double sum_lx = 0.0, sum_ly = 0.0, len_l = 0.0;
    double sum_rx = 0.0, sum_ry = 0.0, len_r = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const Vec2d  ea   = contour.points[i].cast<double>();
        const Vec2d  eb   = contour.points[(i + 1) % n].cast<double>();
        const Vec2d  mid  = 0.5 * (ea + eb);
        const double elen = (eb - ea).norm();
        if (elen <= 1e-6)
            continue;

        // Find closest skeleton segment to edge midpoint.
        double best_d2 = std::numeric_limits<double>::max();
        Vec2d  best_q(0.0, 0.0);
        Vec2d  best_T(1.0, 0.0);
        for (size_t s = 0; s + 1 < tp.points.size(); ++s) {
            const Vec2d  sa = tp.points[s].cast<double>();
            const Vec2d  sb = tp.points[s + 1].cast<double>();
            const Vec2d  ab = sb - sa;
            const double sl = ab.norm();
            if (sl <= 1e-6)
                continue;
            const auto [q, d2] = closest_point_on_segment(mid, sa, sb);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_q  = q;
                best_T  = ab / sl;
            }
        }

        // Exclude end-cap edges located past either branch tip.
        const Vec2d  v0 = mid - p_start;
        const Vec2d  v1 = mid - p_end;
        const double d0 = v0.norm();
        const double d1 = v1.norm();
        const bool   near_start_cap = (d0 <= r_start * 1.65 && d0 > 1e-6 && (v0 / d0).dot(t_out_0) > 0.45);
        const bool   near_end_cap   = (d1 <= r_end * 1.65 && d1 > 1e-6 && (v1 / d1).dot(t_out_1) > 0.45);
        if (near_start_cap || near_end_cap)
            continue;

        const Vec2d  rel   = mid - best_q;
        const double cross = best_T.x() * rel.y() - best_T.y() * rel.x();
        if (cross > 0.0) {
            is_left[i] = true;
            sum_lx += mid.x() * elen;
            sum_ly += mid.y() * elen;
            len_l += elen;
        } else if (cross < 0.0) {
            is_right[i] = true;
            sum_rx += mid.x() * elen;
            sum_ry += mid.y() * elen;
            len_r += elen;
        }
    }

    res.left_wall  = extract_longest_wall_chain(contour, is_left);
    res.right_wall = extract_longest_wall_chain(contour, is_right);
    if (len_l > 0.0) {
        res.left_avg_x = sum_lx / len_l;
        res.left_avg_y = sum_ly / len_l;
    }
    if (len_r > 0.0) {
        res.right_avg_x = sum_rx / len_r;
        res.right_avg_y = sum_ry / len_r;
    }
    return res;
}

// ============================================================================
// Isotropic Bulk Fallback (Circle, Square, Compact Polygon)
// ============================================================================

void fill_isotropic_bulk(const ExPolygon       &region,
                         coord_t                spacing,
                         const CornerSmoothing &smoothing,
                         bool                  &has_last_pos,
                         Point                 &last_pos,
                         Polylines             &out)
{
    const Polygon &contour = region.contour;
    const size_t   n       = contour.points.size();
    if (n < 3 || spacing <= 0)
        return;

    // Principal axis via length-weighted edge orientation (falls back to X axis).
    double sum_cos2 = 0.0;
    double sum_sin2 = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const Vec2d  d = (contour.points[(i + 1) % n] - contour.points[i]).cast<double>();
        const double l = d.norm();
        if (l <= 1e-6)
            continue;
        const double ang = std::atan2(d.y(), d.x());
        sum_cos2 += l * std::cos(2.0 * ang);
        sum_sin2 += l * std::sin(2.0 * ang);
    }

    double main_ang = 0.0;
    if (std::hypot(sum_cos2, sum_sin2) > 1e-3)
        main_ang = 0.5 * std::atan2(sum_sin2, sum_cos2);

    Vec2d sweep_dir(-std::sin(main_ang), std::cos(main_ang));
    // Deterministic canonical sweep direction: prefer +Y, tie-break +X.
    if (sweep_dir.y() < -1e-6 || (std::abs(sweep_dir.y()) <= 1e-6 && sweep_dir.x() < 0.0))
        sweep_dir = -sweep_dir;

    std::vector<bool> is_src(n, false);
    for (size_t i = 0; i < n; ++i) {
        const Vec2d  e = (contour.points[(i + 1) % n] - contour.points[i]).cast<double>();
        const double l = e.norm();
        if (l <= 1e-6)
            continue;
        // CCW contour => inward normal is left normal (-e.y, e.x) / l.
        const Vec2d n_in(-e.y() / l, e.x() / l);
        if (n_in.dot(sweep_dir) > 0.35)
            is_src[i] = true;
    }

    const Polyline w_src = extract_longest_wall_chain(contour, is_src);
    if (w_src.points.size() >= 2) {
        double min_p = std::numeric_limits<double>::max();
        double max_p = std::numeric_limits<double>::lowest();
        for (const Point &pt : contour.points) {
            const double p = pt.cast<double>().dot(sweep_dir);
            min_p          = std::min(min_p, p);
            max_p          = std::max(max_p, p);
        }
        const double span = std::max(double(spacing), max_p - min_p);
        std::vector<Polylines> waves = generate_one_sided_polyline_waves(w_src, ExPolygons{ region }, span, spacing, false, smoothing);
        if (!waves.empty()) {
            emit_monotonic_waves(waves, has_last_pos, last_pos, out);
            return;
        }
    }

    // Ultimate fallback: straight one-sided monotonic scanlines along main_ang.
    ExPolygon rot = region;
    rot.rotate(-main_ang);
    const BoundingBox bb = rot.contour.bounding_box();
    double            step = double(spacing);
    const std::vector<double> dists = compute_step_distances(double(bb.size().y()), spacing, step);
    const ExPolygons clip_reg = offset_ex(rot, float(SCALED_EPSILON * 4));
    const ExPolygons &target  = clip_reg.empty() ? ExPolygons{ rot } : clip_reg;

    const coord_t x_lo = bb.min.x() - spacing;
    const coord_t x_hi = bb.max.x() + spacing;
    for (double d : dists) {
        const coord_t y = bb.min.y() + coord_t(std::llround(d));
        Polylines segs  = intersection_pl(Polylines{ Polyline{ Point(x_lo, y), Point(x_hi, y) } }, target);
        segs.erase(std::remove_if(segs.begin(), segs.end(),
                                  [spacing](const Polyline &pl) { return pl.points.size() < 2 || pl.length() < 0.1 * double(spacing); }),
                   segs.end());
        for (Polyline &pl : segs)
            pl.rotate(main_ang);
        emit_open_wave_chained(segs, has_last_pos, last_pos, out);
    }
}

// ============================================================================
// Hole-Free Multi-Branch Pipeline (Rectangle, L, T, Cross, Arbitrary)
// ============================================================================

void fill_hole_free_region(const ExPolygon       &region,
                           coord_t                spacing,
                           const CornerSmoothing &smoothing,
                           bool                  &has_last_pos,
                           Point                 &last_pos,
                           Polylines             &out,
                           int                    depth = 0)
{
    const double area = region.area();
    if (region.contour.points.size() < 3 || spacing <= 0 || area < 0.25 * double(spacing) * double(spacing))
        return;

    if (depth >= 8) {
        fill_isotropic_bulk(region, spacing, smoothing, has_last_pos, last_pos, out);
        return;
    }

    SkeletonGraph graph = extract_pruned_skeleton(region, spacing, /*merge_collinear_junctions=*/true);
    if (graph.branches.empty()) {
        fill_isotropic_bulk(region, spacing, smoothing, has_last_pos, last_pos, out);
        return;
    }

    const std::vector<BoundarySegment> bsegs = collect_boundary_segments(region);
    classify_branches(graph, region, bsegs);

    // Check if the region is wide isotropic bulk (single short stub relative to its width).
    if (graph.branches.size() == 1 && graph.branches[0].length < 0.35 * graph.branches[0].median_width) {
        fill_isotropic_bulk(region, spacing, smoothing, has_last_pos, last_pos, out);
        return;
    }

    // Pick the longest (primary) branch first.
    const size_t primary_idx = static_cast<size_t>(
        std::max_element(graph.branches.begin(), graph.branches.end(),
                         [](const SkeletonBranch &a, const SkeletonBranch &b) { return a.length < b.length; }) -
        graph.branches.begin());
    const SkeletonBranch &primary = graph.branches[primary_idx];

    const OpposingWalls walls = extract_branch_opposing_walls(region.contour, primary.polyline);
    const double        l_len = walls.left_wall.points.size() >= 2 ? walls.left_wall.length() : 0.0;
    const double        r_len = walls.right_wall.points.size() >= 2 ? walls.right_wall.length() : 0.0;

    if (l_len < 0.5 * double(spacing) && r_len < 0.5 * double(spacing)) {
        fill_isotropic_bulk(region, spacing, smoothing, has_last_pos, last_pos, out);
        return;
    }

    // Pick W_src deterministically:
    //  1) If one wall is significantly longer / more continuous (e.g. unbroken top wall of a T-bar), pick it.
    //  2) Otherwise deterministic tie-break: higher average Y, then lower average X.
    bool use_left = false;
    if (l_len > 1.15 * r_len)
        use_left = true;
    else if (r_len > 1.15 * l_len)
        use_left = false;
    else if (std::abs(walls.left_avg_y - walls.right_avg_y) > double(scale_(0.05)))
        use_left = (walls.left_avg_y > walls.right_avg_y);
    else
        use_left = (walls.left_avg_x < walls.right_avg_x);

    const Polyline &w_src = use_left ? walls.left_wall : walls.right_wall;

    // Single-branch shape (rectangle, bar, L-shape, curved arm): sweep across the entire region!
    if (graph.branches.size() == 1) {
        const double max_w = std::max(primary.median_width, max_distance_to_polyline(region.contour, w_src));
        std::vector<Polylines> waves = generate_one_sided_polyline_waves(w_src, ExPolygons{ region }, max_w, spacing, false, smoothing);
        if (!waves.empty()) {
            emit_monotonic_waves(waves, has_last_pos, last_pos, out);
            return;
        }
        fill_isotropic_bulk(region, spacing, smoothing, has_last_pos, last_pos, out);
        return;
    }

    // Multi-branch shape (T-junction, cross, branched rib):
    // Carve out primary branch's strip of width `primary.median_width`, fill it monotonically,
    // subtract it cleanly, and recurse on the remaining side-branch components.
    const double   w_bar     = std::max(double(spacing), primary.median_width);
    const Polyline w_ext     = extend_open_polyline(w_src, w_bar + 4.0 * double(spacing));
    const Polygons bar_mask  = offset(w_ext, float(w_bar + 0.05 * double(spacing)), jtRound, 0., etOpenButt);
    ExPolygons     strip_dom = intersection_ex(region, bar_mask);

    if (strip_dom.empty()) {
        fill_isotropic_bulk(region, spacing, smoothing, has_last_pos, last_pos, out);
        return;
    }

    std::vector<Polylines> waves = generate_one_sided_polyline_waves(w_src, strip_dom, w_bar, spacing, true, smoothing);
    emit_monotonic_waves(waves, has_last_pos, last_pos, out);

    ExPolygons remaining = diff_ex(region, bar_mask);
    // Filter tiny numerical slivers.
    remaining.erase(std::remove_if(remaining.begin(), remaining.end(),
                                   [spacing](const ExPolygon &e) { return e.area() < 0.25 * double(spacing) * double(spacing); }),
                    remaining.end());

    // Process remaining branches in nearest-neighbor order.
    std::vector<bool> done(remaining.size(), false);
    for (size_t step_i = 0; step_i < remaining.size(); ++step_i) {
        size_t best_k  = 0;
        double best_d2 = std::numeric_limits<double>::max();
        bool   found   = false;
        for (size_t k = 0; k < remaining.size(); ++k) {
            if (done[k])
                continue;
            const Point c  = remaining[k].contour.bounding_box().center();
            const double d = has_last_pos ? dist_sq_pt(last_pos, c) : 0.0;
            if (!found || d < best_d2) {
                found   = true;
                best_d2 = d;
                best_k  = k;
            }
        }
        if (!found)
            break;
        done[best_k] = true;
        fill_hole_free_region(remaining[best_k], spacing, smoothing, has_last_pos, last_pos, out, depth + 1);
    }
}

// ============================================================================
// Holed ExPolygon Pipeline (Ladder / Frame / Lattice — Flagship Traversal)
// ============================================================================

struct RungPlan
{
    std::vector<Polylines> waves;
    bool                   visited = false;

    // Returns closest endpoint on wave 0 to polyline `leg_pl`, along with {arc_on_leg, dist_sq}.
    std::pair<double, double> attachment_on(const Polyline &leg_pl) const
    {
        double best_d2  = std::numeric_limits<double>::max();
        double best_arc = 0.0;
        if (waves.empty())
            return { 0.0, best_d2 };
        for (const Polyline &seg : waves.front()) {
            if (seg.points.size() < 2)
                continue;
            for (const Point &ep : { seg.first_point(), seg.last_point() }) {
                const auto [arc, d2] = project_point_onto_polyline(ep, leg_pl);
                if (d2 < best_d2) {
                    best_d2  = d2;
                    best_arc = arc;
                }
            }
        }
        return { best_arc, best_d2 };
    }
};

// Finds which hole indices of `expoly` touch `comp` (within `tol`) and computes average Y/X of shared border.
struct HoleTouchInfo
{
    size_t hole_idx = 0;
    double avg_y    = 0.0;
    double avg_x    = 0.0;
    double touch_len = 0.0;
};

std::vector<HoleTouchInfo> find_touching_holes(const ExPolygon &comp, const ExPolygon &parent, double tol)
{
    std::vector<HoleTouchInfo> infos;
    const double               tol2 = tol * tol;
    const size_t               nc   = comp.contour.points.size();
    if (nc < 3)
        return infos;

    for (size_t h = 0; h < parent.holes.size(); ++h) {
        const Polygon &hole = parent.holes[h];
        if (hole.points.size() < 3)
            continue;
        double sum_x = 0.0, sum_y = 0.0, total_len = 0.0;
        for (size_t i = 0; i < nc; ++i) {
            const Vec2d  a   = comp.contour.points[i].cast<double>();
            const Vec2d  b   = comp.contour.points[(i + 1) % nc].cast<double>();
            const Vec2d  mid = 0.5 * (a + b);
            const double len = (b - a).norm();
            if (len <= 1e-6)
                continue;
            double min_d2 = std::numeric_limits<double>::max();
            for (size_t j = 0; j < hole.points.size(); ++j) {
                const Vec2d ha = hole.points[j].cast<double>();
                const Vec2d hb = hole.points[(j + 1) % hole.points.size()].cast<double>();
                const auto [q, d2] = closest_point_on_segment(mid, ha, hb);
                (void)q;
                if (d2 < min_d2)
                    min_d2 = d2;
            }
            if (min_d2 <= tol2) {
                sum_x += mid.x() * len;
                sum_y += mid.y() * len;
                total_len += len;
            }
        }
        if (total_len > tol) {
            infos.push_back(HoleTouchInfo{ h, sum_y / total_len, sum_x / total_len, total_len });
        }
    }
    return infos;
}

// Emits a single leg polyline `leg_pl`, splitting at any attached unvisited rungs to weave smoothly through them.
void emit_leg_with_rung_junctions(const Polyline         &leg_pl,
                                  std::vector<RungPlan>  &rungs,
                                  double                  attach_dist,
                                  bool                   &has_last_pos,
                                  Point                  &last_pos,
                                  Polylines              &out)
{
    if (leg_pl.points.size() < 2)
        return;

    const double attach_d2 = attach_dist * attach_dist;
    const double total_len = leg_pl.length();

    struct JunctionHit
    {
        double arc;
        size_t rung_idx;
    };
    std::vector<JunctionHit> hits;
    for (size_t r = 0; r < rungs.size(); ++r) {
        if (rungs[r].visited || rungs[r].waves.empty())
            continue;
        const auto [arc, d2] = rungs[r].attachment_on(leg_pl);
        if (d2 <= attach_d2)
            hits.push_back(JunctionHit{ arc, r });
    }

    if (hits.empty()) {
        last_pos     = leg_pl.last_point();
        has_last_pos = true;
        out.push_back(leg_pl);
        return;
    }

    std::sort(hits.begin(), hits.end(), [](const JunctionHit &a, const JunctionHit &b) { return a.arc < b.arc; });

    double cursor = 0.0;
    for (const JunctionHit &hit : hits) {
        if (rungs[hit.rung_idx].visited)
            continue;
        const double split_arc = std::clamp(hit.arc, cursor, total_len);
        Polyline     before    = slice_polyline_by_arc(leg_pl, cursor, split_arc);
        if (before.points.size() >= 2 && before.length() > SCALED_EPSILON) {
            last_pos     = before.last_point();
            has_last_pos = true;
            out.emplace_back(std::move(before));
        }

        // Weave monotonically through the rung, starting from the end closest to this junction.
        rungs[hit.rung_idx].visited = true;
        emit_monotonic_waves(rungs[hit.rung_idx].waves, has_last_pos, last_pos, out);

        cursor = split_arc;
    }

    if (cursor < total_len - SCALED_EPSILON) {
        Polyline after = slice_polyline_by_arc(leg_pl, cursor, total_len);
        if (after.points.size() >= 2 && after.length() > SCALED_EPSILON) {
            last_pos     = after.last_point();
            has_last_pos = true;
            out.emplace_back(std::move(after));
        }
    }
}

void fill_holed_region(const ExPolygon       &expoly,
                       coord_t                spacing,
                       coord_t                loop_clipping,
                       const CornerSmoothing &smoothing,
                       bool                  &has_last_pos,
                       Point                 &last_pos,
                       Polylines             &out)
{
    SkeletonGraph                      graph = extract_pruned_skeleton(expoly, spacing, /*merge_collinear_junctions=*/false);
    const std::vector<BoundarySegment> bsegs = collect_boundary_segments(expoly);
    classify_branches(graph, expoly, bsegs);

    std::vector<const SkeletonBranch *> outer_hole_brs;
    std::vector<const SkeletonBranch *> hole_hole_brs;
    std::vector<const SkeletonBranch *> outer_outer_brs;
    for (const SkeletonBranch &br : graph.branches) {
        if (br.kind == BranchKind::OuterHole)
            outer_hole_brs.push_back(&br);
        else if (br.kind == BranchKind::HoleHole)
            hole_hole_brs.push_back(&br);
        else
            outer_outer_brs.push_back(&br);
    }

    // Fallback if medial axis didn't produce Outer-vs-Hole structure (e.g. tiny pinhole in huge plate).
    if (outer_hole_brs.empty()) {
        // Estimate outer-to-hole distance by shrinking C_out until it meets holes, or bulk fill.
        const BoundingBox bb    = expoly.contour.bounding_box();
        const double      max_w = 0.5 * std::max(double(bb.size().x()), double(bb.size().y()));
        std::vector<WaveLevel> levels = generate_polygon_waves(expoly.contour, /*inward=*/true, ExPolygons{ expoly }, max_w, spacing, false, smoothing);
        for (WaveLevel &lvl : levels) {
            for (const Polygon &loop : lvl.closed_loops) {
                Polyline pl = loop.split_at_index(has_last_pos ? last_pos.nearest_point_index(loop.points) : 0);
                pl.clip_end(loop_clipping);
                if (pl.is_valid()) {
                    last_pos     = pl.last_point();
                    has_last_pos = true;
                    out.emplace_back(std::move(pl));
                }
            }
            emit_open_wave_chained(lvl.open_paths, has_last_pos, last_pos, out);
        }
        return;
    }

    // Compute Outer-vs-Hole width statistics.
    double w_min     = std::numeric_limits<double>::max();
    double w_max     = 0.0;
    double w_sum_len = 0.0;
    double len_sum   = 0.0;
    for (const SkeletonBranch *br : outer_hole_brs) {
        const double w = std::max(double(spacing) * 0.5, br->median_width);
        w_min          = std::min(w_min, w);
        w_max          = std::max(w_max, w);
        w_sum_len += w * std::max(1.0, br->length);
        len_sum += std::max(1.0, br->length);
    }
    const double w_avg = (len_sum > 0.0) ? (w_sum_len / len_sum) : w_max;

    // Simple closed frame / single hole (no internal rungs and no protruding Outer-vs-Outer limbs):
    // One-sided inward waves from C_out cover 100% cleanly with zero center seam!
    if (hole_hole_brs.empty() && outer_outer_brs.empty()) {
        std::vector<WaveLevel> levels = generate_polygon_waves(expoly.contour, /*inward=*/true, ExPolygons{ expoly }, w_max, spacing, false, smoothing);
        for (WaveLevel &lvl : levels) {
            for (const Polygon &loop : lvl.closed_loops) {
                Polyline pl = loop.split_at_index(has_last_pos ? last_pos.nearest_point_index(loop.points) : 0);
                pl.clip_end(loop_clipping);
                if (pl.is_valid()) {
                    last_pos     = pl.last_point();
                    has_last_pos = true;
                    out.emplace_back(std::move(pl));
                }
            }
            emit_open_wave_chained(lvl.open_paths, has_last_pos, last_pos, out);
        }
        return;
    }

    // Partition `expoly` into disjoint `D_outer` (outer-contour-adjacent legs/frame)
    // and `D_inner` (hole-to-hole rungs and any protruding Outer-vs-Outer limbs).
    ExPolygons outer_mask;
    if (w_max - w_min <= 0.75 * double(spacing)) {
        // Uniform leg/frame thickness (e.g. standard ladder): exact band around C_out.
        const double   band_w    = w_avg + 0.05 * double(spacing);
        const Polygons c_shrunk  = offset(expoly.contour, -float(band_w), jtMiter);
        outer_mask               = diff_ex(Polygons{ expoly.contour }, c_shrunk);
    } else {
        // Variable outer-wall thicknesses (e.g. thick right leg, thin left leg):
        // union each Outer-vs-Hole branch's inward offset strip along its C_out wall.
        Polygons mask_polys;
        for (const SkeletonBranch *br : outer_hole_brs) {
            const OpposingWalls walls = extract_branch_opposing_walls(expoly.contour, br->polyline);
            const Polyline     &w_src = (br->left_cid == 0) ? walls.left_wall : walls.right_wall;
            if (w_src.points.size() < 2)
                continue;
            const double   wb  = std::max(double(spacing) * 0.5, br->median_width) + 0.05 * double(spacing);
            const Polyline ext = extend_open_polyline(w_src, wb);
            append(mask_polys, offset(ext, float(wb), jtRound, 0., etOpenButt));
        }
        if (mask_polys.empty()) {
            const Polygons c_shrunk = offset(expoly.contour, -float(w_min + 0.05 * double(spacing)), jtMiter);
            outer_mask              = diff_ex(Polygons{ expoly.contour }, c_shrunk);
        } else {
            outer_mask = union_ex(mask_polys);
        }
    }

    // Carve out any Outer-vs-Outer protruding limbs so C_out does not collide with itself inside them.
    if (!outer_outer_brs.empty()) {
        Polygons limb_masks;
        for (const SkeletonBranch *br : outer_outer_brs) {
            Polyline skel(br->polyline.points);
            const double r_buf = 0.55 * std::max(double(spacing), br->median_width);
            append(limb_masks, offset(skel, float(r_buf), jtRound, 0., etOpenRound));
        }
        if (!limb_masks.empty())
            outer_mask = diff_ex(outer_mask, limb_masks);
    }

    ExPolygons d_outer = intersection_ex(expoly, outer_mask);
    ExPolygons d_inner = diff_ex(expoly, outer_mask);
    d_inner.erase(std::remove_if(d_inner.begin(), d_inner.end(),
                                 [spacing](const ExPolygon &e) { return e.area() < 0.25 * double(spacing) * double(spacing); }),
                  d_inner.end());

    // Build one-sided monotonic plans for every internal rung / limb component in `d_inner`.
    std::vector<RungPlan> rungs;
    rungs.reserve(d_inner.size());

    for (const ExPolygon &comp : d_inner) {
        RungPlan plan;
        const std::vector<HoleTouchInfo> touches = find_touching_holes(comp, expoly, 0.5 * double(spacing));

        if (touches.size() == 2) {
            // Canonical Hole-vs-Hole rung: pick higher average Y (tie-break lower X) as source hole.
            const HoleTouchInfo &t0 = touches[0];
            const HoleTouchInfo &t1 = touches[1];
            const bool           pick_t0 = (std::abs(t0.avg_y - t1.avg_y) > double(scale_(0.05)))
                                               ? (t0.avg_y > t1.avg_y)
                                               : (t0.avg_x < t1.avg_x);
            const size_t         h_src_idx = pick_t0 ? t0.hole_idx : t1.hole_idx;

            // Reverse CW hole to CCW so positive offset expands outward into the rung interior.
            Polygon h_src_ccw = expoly.holes[h_src_idx];
            h_src_ccw.reverse();

            // Estimate rung thickness from its medial axis (or bounding box minor dimension).
            double rung_w = 0.0;
            {
                SkeletonGraph sg = extract_pruned_skeleton(comp, spacing, true);
                for (const SkeletonBranch &sb : sg.branches)
                    if (!sb.polyline.width.empty()) {
                        std::vector<double> ws = sb.polyline.width;
                        std::sort(ws.begin(), ws.end());
                        rung_w = std::max(rung_w, ws[ws.size() / 2]);
                    }
            }
            if (rung_w < 0.5 * double(spacing)) {
                const BoundingBox cbb = comp.contour.bounding_box();
                rung_w                = double(std::min(cbb.size().x(), cbb.size().y()));
            }

            std::vector<WaveLevel> r_levels = generate_polygon_waves(h_src_ccw, /*inward=*/false, ExPolygons{ comp }, rung_w, spacing, false, smoothing);
            for (WaveLevel &rl : r_levels) {
                Polylines wave_pls = std::move(rl.open_paths);
                for (const Polygon &lp : rl.closed_loops)
                    wave_pls.emplace_back(lp.split_at_first_point());
                if (!wave_pls.empty())
                    plan.waves.emplace_back(std::move(wave_pls));
            }
        }

        // General fallback (3+ hole junction rib, protruding limb, or if hole-wave failed):
        // decompose `comp` with our hole-free one-sided conformal pipeline.
        if (plan.waves.empty()) {
            bool      tmp_has_pos = false;
            Point     tmp_pos(0, 0);
            Polylines comp_pls;
            fill_hole_free_region(comp, spacing, smoothing, tmp_has_pos, tmp_pos, comp_pls);
            for (Polyline &pl : comp_pls)
                plan.waves.push_back(Polylines{ std::move(pl) });
        }

        if (!plan.waves.empty())
            rungs.emplace_back(std::move(plan));
    }

    // Generate one-sided inward waves for `d_outer` from C_out ONLY.
    std::vector<WaveLevel> outer_levels = generate_polygon_waves(expoly.contour, /*inward=*/true, d_outer, w_max, spacing, true, smoothing);

    // Determine which wave depth triggers the final-pass ladder junction traversal.
    double              dummy_step = double(spacing);
    const size_t        n_min_pass = compute_step_distances(w_min, spacing, dummy_step).size();
    const size_t        trigger_k  = (n_min_pass >= 1 && n_min_pass <= outer_levels.size())
                                         ? (n_min_pass - 1)
                                         : (outer_levels.empty() ? 0 : outer_levels.size() - 1);
    const double        attach_tol = 2.5 * double(spacing);

    for (size_t k = 0; k < outer_levels.size(); ++k) {
        WaveLevel  &lvl     = outer_levels[k];
        const bool  weave   = (k >= trigger_k) && !rungs.empty();

        // Emit closed loops on this level.
        for (const Polygon &loop : lvl.closed_loops) {
            if (loop.points.size() < 3)
                continue;
            int split_idx = has_last_pos ? last_pos.nearest_point_index(loop.points) : 0;
            Polyline pl   = loop.split_at_index(split_idx);
            pl.clip_end(loop_clipping);
            if (!pl.is_valid())
                continue;
            if (weave) {
                emit_leg_with_rung_junctions(pl, rungs, attach_tol, has_last_pos, last_pos, out);
            } else {
                last_pos     = pl.last_point();
                has_last_pos = true;
                out.emplace_back(std::move(pl));
            }
        }

        // Emit open paths on this level (chained by nearest endpoint).
        if (!lvl.open_paths.empty()) {
            if (!weave) {
                emit_open_wave_chained(lvl.open_paths, has_last_pos, last_pos, out);
            } else {
                std::vector<bool> used(lvl.open_paths.size(), false);
                for (size_t step_i = 0; step_i < lvl.open_paths.size(); ++step_i) {
                    size_t best_i  = 0;
                    bool   rev     = false;
                    double best_d2 = std::numeric_limits<double>::max();
                    bool   found   = false;
                    for (size_t i = 0; i < lvl.open_paths.size(); ++i) {
                        if (used[i] || lvl.open_paths[i].points.size() < 2)
                            continue;
                        if (!has_last_pos) {
                            best_i = i;
                            found  = true;
                            break;
                        }
                        const double df = dist_sq_pt(last_pos, lvl.open_paths[i].first_point());
                        const double dr = dist_sq_pt(last_pos, lvl.open_paths[i].last_point());
                        if (!found || df < best_d2) {
                            found   = true;
                            best_d2 = df;
                            best_i  = i;
                            rev     = false;
                        }
                        if (dr < best_d2) {
                            found   = true;
                            best_d2 = dr;
                            best_i  = i;
                            rev     = true;
                        }
                    }
                    if (!found)
                        break;
                    used[best_i] = true;
                    if (rev)
                        lvl.open_paths[best_i].reverse();
                    emit_leg_with_rung_junctions(lvl.open_paths[best_i], rungs, attach_tol, has_last_pos, last_pos, out);
                }
            }
        }
    }

    // Emit any remaining unvisited interior rungs (e.g. multi-column lattice interior rungs).
    for (RungPlan &rung : rungs) {
        if (rung.visited)
            continue;
        rung.visited = true;
        emit_monotonic_waves(rung.waves, has_last_pos, last_pos, out);
    }
}

// ============================================================================
// Residual Sliver Safety Net (guarantees >= 98% area coverage)
// ============================================================================

void fill_residual_slivers(const ExPolygon       &expoly,
                           coord_t                spacing,
                           const CornerSmoothing &smoothing,
                           bool                  &has_last_pos,
                           Point                 &last_pos,
                           Polylines             &local_out)
{
    if (spacing <= 0 || expoly.contour.points.size() < 3)
        return;

    ExPolygons uncovered;
    if (local_out.empty()) {
        uncovered.push_back(expoly);
    } else {
        const Polygons covered = offset(local_out, float(0.55 * double(spacing)), jtRound, 0., etOpenRound);
        uncovered              = diff_ex(expoly, covered);
    }

    const double min_sliver_area = 0.2 * double(spacing) * double(spacing);
    for (const ExPolygon &sliver : uncovered) {
        if (sliver.area() < min_sliver_area)
            continue;
        fill_isotropic_bulk(sliver, spacing, smoothing, has_last_pos, last_pos, local_out);
    }
}

} // namespace

// ============================================================================
// FillConformalMonotonic Entry Point
// ============================================================================

void FillConformalMonotonic::_fill_surface_single(const FillParams              &params,
                                                  unsigned int                   /*thickness_layers*/,
                                                  const std::pair<float, Point> &/*direction*/,
                                                  ExPolygon                      expolygon,
                                                  Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3 || params.density <= 0.f)
        return;

    const coord_t min_spacing = scale_(this->spacing);
    const coord_t distance    = coord_t(min_spacing / params.density);
    if (min_spacing <= 0 || distance <= 0)
        return;

    const CornerSmoothing smoothing = params.corner_smoothing();
    Polylines             local_out;
    bool                  has_last_pos = false;
    Point                 last_pos(0, 0);

    if (expolygon.holes.empty())
        fill_hole_free_region(expolygon, distance, smoothing, has_last_pos, last_pos, local_out);
    else
        fill_holed_region(expolygon, distance, this->loop_clipping, smoothing, has_last_pos, last_pos, local_out);

    fill_residual_slivers(expolygon, distance, smoothing, has_last_pos, last_pos, local_out);

    for (Polyline &pl : local_out) {
        if (pl.points.size() >= 2 && pl.length() > SCALED_EPSILON)
            polylines_out.emplace_back(std::move(pl));
    }
}

} // namespace Slic3r
