#include "SpiralFermat.hpp"

#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../Polygon.hpp"
#include "../Polyline.hpp"
#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace Slic3r {

std::vector<size_t> fermat_ring_order(size_t num_rings)
{
    std::vector<size_t> order;
    if (num_rings == 0)
        return order;
    order.reserve(num_rings);
    for (size_t i = 0; i < num_rings; i += 2)
        order.push_back(i);
    size_t last_odd = (num_rings % 2 == 0) ? (num_rings - 1) : (num_rings - 2);
    if (num_rings >= 2) {
        for (size_t i = last_odd; ; i -= 2) {
            order.push_back(i);
            if (i <= 1)
                break;
        }
    }
    return order;
}

namespace {

// Find the outermost intersection of a downward (-Y) ray starting at `origin` with `poly`.
// Returns true and sets `out_edge_idx` (edge i -> (i+1)%n) and `out_pt` if hit.
bool intersect_minus_y_ray_outermost(const Polygon &poly, const Point &origin, size_t &out_edge_idx, Point &out_pt)
{
    const size_t n = poly.points.size();
    if (n < 3)
        return false;

    const double ox = double(origin.x());
    const double oy = double(origin.y());
    double       best_t = -1.0;
    bool         found  = false;

    for (size_t i = 0; i < n; ++i) {
        const Point &a = poly.points[i];
        const Point &b = poly.points[(i + 1) % n];
        const double ax = double(a.x());
        const double ay = double(a.y());
        const double bx = double(b.x());
        const double by = double(b.y());

        const double dx = bx - ax;
        if (std::abs(dx) < 1e-9) {
            // Vertical edge collinear with x = ox
            if (std::abs(ax - ox) < 1.0) {
                for (double y_cand : { ay, by }) {
                    const double t = oy - y_cand;
                    if (t >= 0.0 && (!found || t > best_t)) {
                        found        = true;
                        best_t       = t;
                        out_edge_idx = i;
                        out_pt       = Point(origin.x(), coord_t(std::llround(y_cand)));
                    }
                }
            }
            continue;
        }

        const double u = (ox - ax) / dx;
        if (u < -1e-9 || u > 1.0 + 1e-9)
            continue;
        const double uc = std::clamp(u, 0.0, 1.0);
        const double y_hit = ay + uc * (by - ay);
        const double t = oy - y_hit;
        if (t >= -1e-6 && (!found || t > best_t)) {
            found        = true;
            best_t       = t;
            out_edge_idx = i;
            out_pt       = Point(origin.x(), coord_t(std::llround(y_hit)));
        }
    }
    return found;
}

// Project `query` onto the closest point along the closed boundary of `poly`.
void closest_point_on_polygon_boundary(const Polygon &poly, const Point &query, size_t &out_edge_idx, Point &out_pt)
{
    const size_t n = poly.points.size();
    out_edge_idx = 0;
    out_pt       = poly.points.front();

    const Vec2d q(double(query.x()), double(query.y()));
    double      best_dist2 = std::numeric_limits<double>::max();

    for (size_t i = 0; i < n; ++i) {
        const Vec2d a(double(poly.points[i].x()), double(poly.points[i].y()));
        const Vec2d b(double(poly.points[(i + 1) % n].x()), double(poly.points[(i + 1) % n].y()));
        const Vec2d ab = b - a;
        const double ab2 = ab.squaredNorm();
        double u = 0.0;
        if (ab2 > 1e-12)
            u = std::clamp((q - a).dot(ab) / ab2, 0.0, 1.0);
        const Vec2d proj = a + u * ab;
        const double d2 = (q - proj).squaredNorm();
        if (d2 < best_dist2) {
            best_dist2   = d2;
            out_edge_idx = i;
            out_pt       = Point(coord_t(std::llround(proj.x())), coord_t(std::llround(proj.y())));
        }
    }
}

// Re-index `poly` so that `cut_pt` on edge `edge_idx -> (edge_idx+1)%n` becomes vertex 0,
// avoiding zero-length / duplicate adjacent vertices.
Polygon rotate_and_cut_polygon(const Polygon &poly, size_t edge_idx, const Point &cut_pt)
{
    const size_t n = poly.points.size();
    Polygon out;
    out.points.reserve(n + 1);
    out.points.push_back(cut_pt);

    for (size_t k = 1; k <= n; ++k) {
        const Point &p = poly.points[(edge_idx + k) % n];
        if (p != out.points.back())
            out.points.push_back(p);
    }
    while (out.points.size() > 1 && out.points.back() == out.points.front())
        out.points.pop_back();
    return out;
}

struct RingArcData
{
    Polygon             ring;
    std::vector<double> cum_len; // size = ring.points.size() + 1; cum_len.back() == total perimeter
    double              total_len { 0.0 };
};

RingArcData build_ring_arc_data(Polygon ring)
{
    RingArcData data;
    data.ring = std::move(ring);
    const size_t n = data.ring.points.size();
    data.cum_len.resize(n + 1, 0.0);
    double acc = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const Point &a = data.ring.points[i];
        const Point &b = data.ring.points[(i + 1) % n];
        acc += (b - a).cast<double>().norm();
        data.cum_len[i + 1] = acc;
    }
    data.total_len = acc;
    return data;
}

Vec2d sample_ring_at_arc_length(const RingArcData &data, double s)
{
    const size_t n = data.ring.points.size();
    if (n == 0 || data.total_len <= 0.0)
        return Vec2d::Zero();
    if (s <= 0.0)
        return data.ring.points.front().cast<double>();
    if (s >= data.total_len)
        return data.ring.points.front().cast<double>();

    auto it = std::upper_bound(data.cum_len.begin(), data.cum_len.end(), s);
    size_t seg = (it == data.cum_len.begin()) ? 0 : size_t(std::distance(data.cum_len.begin(), it) - 1);
    if (seg >= n)
        seg = n - 1;

    const double s0 = data.cum_len[seg];
    const double s1 = data.cum_len[seg + 1];
    const double seg_len = s1 - s0;
    const double t = (seg_len > 1e-9) ? std::clamp((s - s0) / seg_len, 0.0, 1.0) : 0.0;
    const Vec2d a = data.ring.points[seg].cast<double>();
    const Vec2d b = data.ring.points[(seg + 1) % n].cast<double>();
    return a + t * (b - a);
}

// Extract polyline along `data.ring` from arc length 0 to `end_s` (0 < end_s <= data.total_len).
Polyline extract_ring_prefix(const RingArcData &data, double end_s)
{
    Polyline pl;
    const size_t n = data.ring.points.size();
    if (n < 3)
        return pl;

    end_s = std::clamp(end_s, 0.0, data.total_len);
    pl.points.reserve(n + 2);
    pl.points.push_back(data.ring.points.front());

    for (size_t i = 1; i < n; ++i) {
        if (data.cum_len[i] < end_s - double(SCALED_EPSILON)) {
            if (data.ring.points[i] != pl.points.back())
                pl.points.push_back(data.ring.points[i]);
        } else {
            break;
        }
    }

    const Vec2d end_v = sample_ring_at_arc_length(data, end_s);
    const Point end_pt(coord_t(std::llround(end_v.x())), coord_t(std::llround(end_v.y())));
    if (end_pt != pl.points.back())
        pl.points.push_back(end_pt);
    return pl;
}

ExtrusionPath make_path(const Polyline &pl, ExtrusionRole role, const Flow &flow)
{
    ExtrusionPath path(role, flow.mm3_per_mm(), flow.width(), flow.height());
    path.polyline = Polyline3(pl);
    path.set_reverse(); // non-reversible spiral segment
    return path;
}

} // namespace

ExtrusionMultiPath generate_fermat_spiral_layer(const ExPolygons &slices, const SpiralFermatParams &params)
{
    if (slices.empty() || params.target_walls <= 1)
        return {};

    const coord_t ext_width = params.ext_perimeter_flow.scaled_width();
    const coord_t ext_to_inner_step =
        (params.ext_perimeter_flow.scaled_spacing() + params.perimeter_flow.scaled_spacing()) / 2;
    const coord_t inner_step = params.perimeter_flow.scaled_spacing();
    if (ext_width <= 0 || inner_step <= 0 || ext_to_inner_step <= 0)
        return {};

    // 1. Extract outermost wall W_0 matching PerimeterGenerator::process_classic()
    ExPolygons cur_ex = offset_ex(slices, -0.5f * float(ext_width));
    if (cur_ex.empty())
        return {};
    if (cur_ex.size() > 1)
        keep_largest_contour_only(cur_ex);
    if (cur_ex.empty() || !cur_ex.front().holes.empty() || cur_ex.front().contour.points.size() < 3)
        return {};

    const double min_ring_len = 4.0 * double(inner_step);
    if (cur_ex.front().contour.length() < min_ring_len)
        return {};

    std::vector<Polygon> raw_rings;
    raw_rings.push_back(cur_ex.front().contour);

    // 2. Iteratively inset inner concentric rings W_1 .. W_{N_eff - 1}
    // Enforce strict single-loop invariant: stop immediately on empty, split (>1 island),
    // holes, or degenerate short perimeter.
    for (int j = 1; j < params.target_walls; ++j) {
        const coord_t step = (j == 1) ? ext_to_inner_step : inner_step;
        ExPolygons next_ex = offset_ex(cur_ex, -float(step));
        if (next_ex.size() != 1)
            break;
        if (!next_ex.front().holes.empty())
            break;
        const Polygon &contour = next_ex.front().contour;
        if (contour.points.size() < 3 || contour.length() < min_ring_len)
            break;
        raw_rings.push_back(contour);
        cur_ex = std::move(next_ex);
    }

    const size_t num_rings = raw_rings.size();
    if (num_rings < 2)
        return {};

    // 3. Normalize winding direction on all rings (consistent CCW or CW).
    const bool want_ccw = (params.wall_direction == WallDirection::CounterClockwise);
    for (Polygon &ring : raw_rings) {
        if (ring.is_counter_clockwise() != want_ccw)
            ring.reverse();
    }

    // 4. Stateless, TBB-safe deterministic ray anchor on W_0 and radial alignment on W_1..W_{N-1}.
    std::vector<RingArcData> rings;
    rings.reserve(num_rings);

    size_t w0_edge = 0;
    Point  w0_anchor(0, 0);
    bool   hit = intersect_minus_y_ray_outermost(raw_rings[0], params.anchor_origin, w0_edge, w0_anchor);
    if (!hit) {
        const Point c = raw_rings[0].centroid();
        hit = intersect_minus_y_ray_outermost(raw_rings[0], c, w0_edge, w0_anchor);
    }
    if (!hit) {
        const BoundingBox bb = get_extents(raw_rings[0]);
        closest_point_on_polygon_boundary(raw_rings[0], Point(params.anchor_origin.x(), bb.min.y()), w0_edge, w0_anchor);
    }

    rings.push_back(build_ring_arc_data(rotate_and_cut_polygon(raw_rings[0], w0_edge, w0_anchor)));
    if (rings.back().ring.points.size() < 3 || rings.back().total_len < min_ring_len)
        return {};

    for (size_t j = 1; j < num_rings; ++j) {
        size_t edge_idx = 0;
        Point  cut_pt(0, 0);
        closest_point_on_polygon_boundary(raw_rings[j], rings[j - 1].ring.points.front(), edge_idx, cut_pt);
        rings.push_back(build_ring_arc_data(rotate_and_cut_polygon(raw_rings[j], edge_idx, cut_pt)));
        if (rings.back().ring.points.size() < 3 || rings.back().total_len < min_ring_len)
            return {};
    }

    // 5. Build Fermat ring visit order and smooth C1 cosine S-curve transitions.
    const std::vector<size_t> order = fermat_ring_order(num_rings);
    const double blend_pref = std::max(double(scale_(0.5)), double(params.blend_length_scaled));

    ExtrusionMultiPath result;
    result.set_reverse(); // non-reversible spiral path
    result.paths.reserve(num_rings * 2);

    for (size_t r_idx = 0; r_idx < num_rings; ++r_idx) {
        const size_t j      = order[r_idx];
        const size_t next_j = order[(r_idx + 1) % num_rings];
        const RingArcData &cur_ring  = rings[j];
        const RingArcData &next_ring = rings[next_j];

        const double max_blend = 0.25 * std::min(cur_ring.total_len, next_ring.total_len);
        const double l_from    = std::min(blend_pref, 0.25 * cur_ring.total_len);
        const double l_from_c  = std::min(l_from, max_blend * (cur_ring.total_len / std::min(cur_ring.total_len, next_ring.total_len)));
        const double l_from_eff = std::clamp(l_from_c, double(2 * SCALED_EPSILON), 0.25 * cur_ring.total_len);
        const double l_to_eff   = std::clamp(l_from_eff * (next_ring.total_len / cur_ring.total_len),
                                             double(2 * SCALED_EPSILON), 0.25 * next_ring.total_len);

        // Ring body: [0 .. total_len - l_from_eff]
        Polyline body_pl = extract_ring_prefix(cur_ring, cur_ring.total_len - l_from_eff);
        if (body_pl.points.size() < 2)
            return {};

        // Enforce exact continuity with previous path's last point
        if (!result.paths.empty()) {
            const Point prev_end = result.paths.back().last_point();
            if (body_pl.points.front() != prev_end)
                body_pl.points.front() = prev_end;
        }

        const ExtrusionRole body_role = (j == 0) ? erExternalPerimeter : erPerimeter;
        const Flow         &body_flow = (j == 0) ? params.ext_perimeter_flow : params.perimeter_flow;
        result.paths.push_back(make_path(body_pl, body_role, body_flow));

        // Cosine S-curve transition: cur_ring[total_len - l_from_eff .. total_len] -> next_ring[total_len - l_to_eff .. total_len (=0)]
        const int num_samples = std::clamp(int(std::ceil(std::max(l_from_eff, l_to_eff) / double(scale_(0.5)))), 4, 24);
        Polyline blend_pl;
        blend_pl.points.reserve(size_t(num_samples) + 2);
        blend_pl.points.push_back(result.paths.back().last_point());

        const Point target_arrival = next_ring.ring.points.front();
        for (int m = 1; m <= num_samples; ++m) {
            Point pt;
            if (m == num_samples) {
                pt = target_arrival;
            } else {
                const double t = double(m) / double(num_samples);
                const double s = 0.5 * (1.0 - std::cos(PI * t));
                const Vec2d  p_from = sample_ring_at_arc_length(cur_ring, cur_ring.total_len - l_from_eff + t * l_from_eff);
                const Vec2d  p_to   = sample_ring_at_arc_length(next_ring, next_ring.total_len - l_to_eff + t * l_to_eff);
                const Vec2d  p_mix  = (1.0 - s) * p_from + s * p_to;
                pt = Point(coord_t(std::llround(p_mix.x())), coord_t(std::llround(p_mix.y())));
            }
            if ((pt - blend_pl.points.back()).cast<double>().norm() >= double(SCALED_EPSILON)) {
                blend_pl.points.push_back(pt);
            } else if (m == num_samples && blend_pl.points.back() != target_arrival) {
                // Force exact arrival at next_ring's start point (especially W_1 -> W_0[0]).
                if (blend_pl.points.size() >= 2)
                    blend_pl.points.back() = target_arrival;
                else
                    blend_pl.points.push_back(target_arrival);
            }
        }

        if (blend_pl.points.size() >= 2) {
            result.paths.push_back(make_path(blend_pl, erPerimeter, params.perimeter_flow));
        } else {
            // Degenerate zero-length blend: connect directly to target_arrival if distinct.
            if (result.paths.back().last_point() != target_arrival) {
                Polyline direct({ result.paths.back().last_point(), target_arrival });
                result.paths.push_back(make_path(direct, erPerimeter, params.perimeter_flow));
            }
        }
    }

    // Final sanity check: every consecutive pair shares exact junction point,
    // and the whole cycle closes back to W_0[0] for seamless layer-to-layer XY continuity.
    if (result.paths.size() < 2)
        return {};
    for (size_t i = 0; i + 1 < result.paths.size(); ++i) {
        if (result.paths[i].last_point() != result.paths[i + 1].first_point())
            return {};
    }
    return result;
}

ExtrusionMultiPath generate_fermat_spiral_layer(const SurfaceCollection &slices, const SpiralFermatParams &params)
{
    ExPolygons expolys;
    expolys.reserve(slices.surfaces.size());
    for (const Surface &s : slices.surfaces)
        expolys.push_back(s.expolygon);
    return generate_fermat_spiral_layer(expolys, params);
}

} // namespace Slic3r
