#include "CustomPaintedSupport.hpp"

#include "../ClipperUtils.hpp"
#include "../ExtrusionEntity.hpp"
#include "../ExtrusionEntityCollection.hpp"
#include "../Flow.hpp"
#include "../Layer.hpp"
#include "../Model.hpp"
#include "../Print.hpp"
#include "../PrintConfig.hpp"
#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace Slic3r::FFFSupport {

namespace {

constexpr double kPi = 3.14159265358979323846;

Vec2d safe_unit_xy(const Vec2d &v, const Vec2d &fallback)
{
    const double n = v.norm();
    return (n > 1e-8) ? (v / n) : fallback;
}

Eigen::Matrix3d normal_matrix(const Eigen::Matrix3d &lin)
{
    if (std::abs(lin.determinant()) > 1e-12)
        return lin.inverse().transpose();
    return lin;
}

struct WorldSample {
    Vec3d pos;
    Vec3d normal;
};

struct WorldPolyline {
    std::vector<WorldSample> samples;
    bool                     closed { false };
};

// Transform entity polylines into PrintObject's slice frame (Z=0 at build plate, XY centered).
std::vector<WorldPolyline> transform_polylines_to_slice_frame(
    const PaintedSupportEntity &entity,
    const Transform3d          &trafo_centered,
    double                      z_base)
{
    const Eigen::Matrix3d norm_mat = normal_matrix(trafo_centered.linear());
    std::vector<WorldPolyline> out;
    out.reserve(entity.polylines.size());
    for (const PaintedSupportPolyline &pl : entity.polylines) {
        if (pl.samples.empty())
            continue;
        WorldPolyline wpl;
        wpl.closed = pl.closed;
        wpl.samples.reserve(pl.samples.size());
        for (const PaintedSupportSample &s : pl.samples) {
            WorldSample ws;
            ws.pos = trafo_centered * s.pos_obj.cast<double>();
            ws.pos.z() -= z_base;
            Vec3d n = norm_mat * s.normal_obj.cast<double>();
            const double nl = n.norm();
            ws.normal = (nl > 1e-8) ? (n / nl) : Vec3d(0.0, 0.0, -1.0);
            wpl.samples.push_back(ws);
        }
        out.emplace_back(std::move(wpl));
    }
    return out;
}

// Compute symmetric splay angles (in radians) for TriangularFin leg_count (1..6).
std::vector<double> compute_triangular_leg_angles_rad(const TriangularFinParams &p)
{
    const int n = std::clamp(p.leg_count, 1, 6);
    const double max_rad = std::clamp(double(p.leg_angle_deg), 0.0, 60.0) * (kPi / 180.0);
    std::vector<double> angles;
    if (n == 1) {
        angles.push_back(0.0);
    } else if (n == 2) {
        angles.push_back(-max_rad);
        if (p.include_center_leg)
            angles.push_back(0.0);
        angles.push_back(max_rad);
    } else {
        for (int i = 0; i < n; ++i) {
            const double t = -1.0 + 2.0 * double(i) / double(n - 1);
            angles.push_back(t * max_rad);
        }
        if (p.include_center_leg && (n % 2 == 0)) {
            angles.push_back(0.0);
            std::sort(angles.begin(), angles.end());
        }
    }
    return angles;
}

// Find the object slice polygons at print height z_mm.
Polygons object_polys_at_z(const PrintObject &object, double z_mm)
{
    const auto layers = object.layers();
    if (layers.empty())
        return {};
    for (const Layer *l : layers) {
        if (l && z_mm >= l->bottom_z() - 0.01 && z_mm <= l->print_z + 0.01)
            return to_polygons(l->lslices);
    }
    // Nearest layer if within half a layer height
    const Layer *best = nullptr;
    double best_d = std::numeric_limits<double>::max();
    for (const Layer *l : layers) {
        if (!l) continue;
        const double d = std::abs(l->print_z - z_mm);
        if (d < best_d) {
            best_d = d;
            best = l;
        }
    }
    if (best && best_d <= std::max(0.25, best->height))
        return to_polygons(best->lslices);
    return {};
}

// Union of all object slice polygons within [z_low, z_high] (used for !build_plate_only lower-surface landing).
Polygons object_polys_in_z_range(const PrintObject &object, double z_low, double z_high)
{
    Polygons accum;
    for (const Layer *l : object.layers()) {
        if (!l) continue;
        if (l->print_z >= z_low && l->bottom_z() <= z_high) {
            Polygons lp = to_polygons(l->lslices);
            polygons_append(accum, std::move(lp));
        }
    }
    return accum.empty() ? accum : union_(accum);
}

// Build a 2D offset polyline (in mm) along vertex-averaged outward horizontal normals.
std::vector<Vec2d> offset_polyline_2d_mm(const std::vector<Vec2d> &pts, bool closed, double offset_mm)
{
    if (pts.size() < 2 || std::abs(offset_mm) < 1e-6)
        return pts;

    const size_t n = pts.size();
    std::vector<Vec2d> out(n);

    auto seg_normal = [&](size_t i0, size_t i1) -> Vec2d {
        const Vec2d d = pts[i1] - pts[i0];
        const double len = d.norm();
        if (len < 1e-8)
            return Vec2d(0.0, 0.0);
        return Vec2d(-d.y() / len, d.x() / len);
    };

    for (size_t i = 0; i < n; ++i) {
        Vec2d n_prev(0.0, 0.0), n_next(0.0, 0.0);
        bool has_prev = false, has_next = false;
        if (i > 0) {
            n_prev = seg_normal(i - 1, i);
            has_prev = n_prev.squaredNorm() > 0.25;
        } else if (closed && n >= 3) {
            n_prev = seg_normal(n - 1, 0);
            has_prev = n_prev.squaredNorm() > 0.25;
        }
        if (i + 1 < n) {
            n_next = seg_normal(i, i + 1);
            has_next = n_next.squaredNorm() > 0.25;
        } else if (closed && n >= 3) {
            n_next = seg_normal(n - 1, 0);
            has_next = n_next.squaredNorm() > 0.25;
        }

        Vec2d n_avg(0.0, 0.0);
        double miter_scale = 1.0;
        if (has_prev && has_next) {
            n_avg = n_prev + n_next;
            const double nl = n_avg.norm();
            if (nl > 1e-6) {
                n_avg /= nl;
                const double cos_half = std::max(0.4, n_avg.dot(n_next));
                miter_scale = std::min(1.8, 1.0 / cos_half);
            } else {
                n_avg = n_next;
            }
        } else if (has_prev) {
            n_avg = n_prev;
        } else if (has_next) {
            n_avg = n_next;
        }

        out[i] = pts[i] + n_avg * (offset_mm * miter_scale);
    }
    return out;
}

// Convert 2D mm points into scaled Slic3r::Polyline (appending first point if closed).
Polyline to_scaled_polyline(const std::vector<Vec2d> &pts, bool closed)
{
    Polyline pl;
    pl.points.reserve(pts.size() + (closed ? 1 : 0));
    for (const Vec2d &p : pts)
        pl.points.emplace_back(Point::new_scale(p.x(), p.y()));
    if (closed && pl.points.size() >= 3 && pl.points.front() != pl.points.back())
        pl.points.push_back(pl.points.front());
    return pl;
}

// Extract active 2D sub-spans of a 3D WorldPolyline at height z_mm where z_mm <= z_top(s) - top_gap + eps.
struct ActiveSpan2D {
    std::vector<Vec2d>  pts;
    std::vector<double> z_top_eff; // local top Z crest (mm) at each point (for wave top taper)
    bool                closed { false };
};

std::vector<ActiveSpan2D> extract_active_spans_at_z(
    const WorldPolyline &wpl,
    double               z_mm,
    double               top_gap_mm,
    bool                 conformal_top)
{
    std::vector<ActiveSpan2D> spans;
    const size_t n = wpl.samples.size();
    if (n < 2)
        return spans;

    double min_z = std::numeric_limits<double>::max();
    for (const WorldSample &s : wpl.samples)
        min_z = std::min(min_z, s.pos.z());

    auto sample_top_eff = [&](const WorldSample &s) -> double {
        return (conformal_top ? s.pos.z() : min_z) - top_gap_mm;
    };

    const size_t seg_count = wpl.closed ? n : (n - 1);
    bool all_active = true;
    for (const WorldSample &s : wpl.samples) {
        if (z_mm > sample_top_eff(s) + 1e-4) {
            all_active = false;
            break;
        }
    }
    if (all_active) {
        ActiveSpan2D sp;
        sp.closed = wpl.closed;
        sp.pts.reserve(n);
        sp.z_top_eff.reserve(n);
        for (const WorldSample &s : wpl.samples) {
            sp.pts.emplace_back(s.pos.x(), s.pos.y());
            sp.z_top_eff.push_back(sample_top_eff(s));
        }
        spans.emplace_back(std::move(sp));
        return spans;
    }

    ActiveSpan2D cur;
    auto flush_cur = [&]() {
        if (cur.pts.size() >= 2)
            spans.emplace_back(std::move(cur));
        cur = ActiveSpan2D{};
    };

    for (size_t i = 0; i < seg_count; ++i) {
        const WorldSample &a = wpl.samples[i];
        const WorldSample &b = wpl.samples[(i + 1) % n];
        const double za = sample_top_eff(a);
        const double zb = sample_top_eff(b);
        const bool in_a = (z_mm <= za + 1e-4);
        const bool in_b = (z_mm <= zb + 1e-4);

        const Vec2d pa(a.pos.x(), a.pos.y());
        const Vec2d pb(b.pos.x(), b.pos.y());

        if (in_a && in_b) {
            if (cur.pts.empty()) {
                cur.pts.push_back(pa);
                cur.z_top_eff.push_back(za);
            }
            cur.pts.push_back(pb);
            cur.z_top_eff.push_back(zb);
        } else if (in_a && !in_b) {
            const double denom = za - zb;
            const double t = (std::abs(denom) > 1e-8) ? std::clamp((za - z_mm) / denom, 0.0, 1.0) : 0.0;
            const Vec2d pc = pa + (pb - pa) * t;
            if (cur.pts.empty()) {
                cur.pts.push_back(pa);
                cur.z_top_eff.push_back(za);
            }
            if ((pc - cur.pts.back()).norm() > 1e-4) {
                cur.pts.push_back(pc);
                cur.z_top_eff.push_back(z_mm);
            }
            flush_cur();
        } else if (!in_a && in_b) {
            const double denom = zb - za;
            const double t = (std::abs(denom) > 1e-8) ? std::clamp((z_mm - za) / denom, 0.0, 1.0) : 1.0;
            const Vec2d pc = pa + (pb - pa) * t;
            cur.pts.push_back(pc);
            cur.z_top_eff.push_back(z_mm);
            if ((pb - pc).norm() > 1e-4) {
                cur.pts.push_back(pb);
                cur.z_top_eff.push_back(zb);
            }
        }
    }
    flush_cur();
    return spans;
}

// Apply optional sine wave stabilization along an ActiveSpan2D, smoothly tapering amplitude
// down to 0 near the top contact crest (within `wave_taper_top_mm`).
ActiveSpan2D apply_wave_stabilization(
    const ActiveSpan2D &span,
    double              z_mm,
    double              wave_amp_mm,
    double              wave_wavelength_mm,
    double              wave_taper_top_mm)
{
    if (wave_amp_mm <= 1e-4 || wave_wavelength_mm <= 0.5 || span.pts.size() < 2)
        return span;

    ActiveSpan2D out;
    out.closed = span.closed;

    const double step_mm = std::max(0.35, std::min(1.0, wave_wavelength_mm / 10.0));
    double accum_s = 0.0;
    const size_t seg_count = span.closed ? span.pts.size() : (span.pts.size() - 1);

    for (size_t i = 0; i < seg_count; ++i) {
        const size_t j = (i + 1) % span.pts.size();
        const Vec2d a = span.pts[i];
        const Vec2d b = span.pts[j];
        const double za = span.z_top_eff[i];
        const double zb = span.z_top_eff[j];
        const Vec2d d = b - a;
        const double seg_len = d.norm();
        if (seg_len < 1e-5)
            continue;
        const Vec2d n_perp(-d.y() / seg_len, d.x() / seg_len);
        const int subdiv = std::max(1, int(std::ceil(seg_len / step_mm)));

        for (int k = 0; k < subdiv; ++k) {
            const double t = double(k) / double(subdiv);
            const double s_here = accum_s + t * seg_len;
            const double z_top = za + t * (zb - za);
            const double dist_to_top = std::max(0.0, z_top - z_mm);
            const double taper = (wave_taper_top_mm > 1e-4)
                ? std::clamp(dist_to_top / wave_taper_top_mm, 0.0, 1.0)
                : 1.0;
            const double disp = wave_amp_mm * taper * std::sin(2.0 * kPi * s_here / wave_wavelength_mm);
            out.pts.push_back(a + d * t + n_perp * disp);
            out.z_top_eff.push_back(z_top);
        }
        accum_s += seg_len;
    }
    if (!span.closed) {
        const double z_top = span.z_top_eff.back();
        const double dist_to_top = std::max(0.0, z_top - z_mm);
        const double taper = (wave_taper_top_mm > 1e-4)
            ? std::clamp(dist_to_top / wave_taper_top_mm, 0.0, 1.0)
            : 1.0;
        const Vec2d d = span.pts.back() - span.pts[span.pts.size() - 2];
        const double len = d.norm();
        const Vec2d n_perp = (len > 1e-6) ? Vec2d(-d.y() / len, d.x() / len) : Vec2d(0.0, 0.0);
        const double disp = wave_amp_mm * taper * std::sin(2.0 * kPi * accum_s / wave_wavelength_mm);
        out.pts.push_back(span.pts.back() + n_perp * disp);
        out.z_top_eff.push_back(z_top);
    }
    return out;
}

// 2D segment-overlap deduplication pass across all SolidLineWall strokes on a single layer.
// Prevents double-extrusion when neighboring selected faces or touching strokes share a common edge.
struct CandidateSolidStroke {
    std::vector<Vec2d> pts;
    bool               closed { false };
    int                line_count { 1 };
    double             line_width_mm { 0.42 };
    bool               alternate_dir { true };
    double             xy_clearance_mm { 0.35 };
    bool               build_plate_only { true };
    double             bottom_z_distance_mm { 0.20 };
    int                base_foot_layers { 0 };
    double             base_foot_width_mm { 0.0 };
};

struct DedupSegment {
    Vec2d  a;
    Vec2d  b;
    Vec2d  dir;
    double len { 0.0 };
    double lw  { 0.42 };
};

// Subtract overlapping intervals along segment (a->b) from any already-accepted nearly collinear
// segment within lateral tolerance `0.75 * max(lw, existing.lw)`.
std::vector<std::pair<Vec2d, Vec2d>> trim_against_accepted_segments(
    const Vec2d                     &a,
    const Vec2d                     &b,
    double                           lw,
    const std::vector<DedupSegment> &accepted)
{
    const Vec2d d = b - a;
    const double len = d.norm();
    if (len < 1e-5)
        return {};
    const Vec2d dir = d / len;
    const Vec2d perp(-dir.y(), dir.x());

    // Blocked intervals [t0, t1] in [0, len]
    std::vector<std::pair<double, double>> blocked;

    for (const DedupSegment &ex : accepted) {
        if (std::abs(dir.dot(ex.dir)) < 0.96)
            continue;
        const double lat_tol = 0.75 * std::max(lw, ex.lw);
        const double lat_a = std::abs((ex.a - a).dot(perp));
        const double lat_b = std::abs((ex.b - a).dot(perp));
        if (std::max(lat_a, lat_b) > lat_tol)
            continue;

        const double p0 = (ex.a - a).dot(dir);
        const double p1 = (ex.b - a).dot(dir);
        const double lo = std::max(0.0, std::min(p0, p1) - 0.1 * lat_tol);
        const double hi = std::min(len, std::max(p0, p1) + 0.1 * lat_tol);
        if (hi > lo + 1e-4)
            blocked.emplace_back(lo, hi);
    }

    if (blocked.empty())
        return { { a, b } };

    std::sort(blocked.begin(), blocked.end());
    std::vector<std::pair<double, double>> merged;
    for (const auto &iv : blocked) {
        if (merged.empty() || iv.first > merged.back().second + 1e-4)
            merged.push_back(iv);
        else
            merged.back().second = std::max(merged.back().second, iv.second);
    }

    std::vector<std::pair<Vec2d, Vec2d>> pieces;
    double cur = 0.0;
    for (const auto &iv : merged) {
        if (iv.first > cur + 0.05)
            pieces.emplace_back(a + dir * cur, a + dir * iv.first);
        cur = std::max(cur, iv.second);
    }
    if (len > cur + 0.05)
        pieces.emplace_back(a + dir * cur, b);
    return pieces;
}

std::vector<CandidateSolidStroke> deduplicate_solid_wall_layer_strokes(
    std::vector<CandidateSolidStroke> strokes)
{
    if (strokes.size() <= 1)
        return strokes;

    // Higher line_count gets priority so a shared seam preserves max(line_count_A, line_count_B).
    std::stable_sort(strokes.begin(), strokes.end(),
        [](const CandidateSolidStroke &a, const CandidateSolidStroke &b) {
            return a.line_count > b.line_count;
        });

    std::vector<DedupSegment> accepted;
    std::vector<CandidateSolidStroke> result;

    for (const CandidateSolidStroke &st : strokes) {
        if (st.pts.size() < 2)
            continue;
        const size_t seg_n = st.closed ? st.pts.size() : (st.pts.size() - 1);
        std::vector<Vec2d> cur_chain;
        bool intact = true;

        auto flush_chain = [&]() {
            if (cur_chain.size() >= 2) {
                CandidateSolidStroke out_st = st;
                out_st.pts    = std::move(cur_chain);
                out_st.closed = false;
                result.emplace_back(std::move(out_st));
            }
            cur_chain.clear();
        };

        for (size_t i = 0; i < seg_n; ++i) {
            const Vec2d a = st.pts[i];
            const Vec2d b = st.pts[(i + 1) % st.pts.size()];
            const auto pieces = trim_against_accepted_segments(a, b, st.line_width_mm, accepted);
            if (pieces.size() == 1 && (pieces[0].first - a).norm() < 1e-3 && (pieces[0].second - b).norm() < 1e-3) {
                if (cur_chain.empty())
                    cur_chain.push_back(a);
                cur_chain.push_back(b);
                DedupSegment ds;
                ds.a   = a;
                ds.b   = b;
                ds.len = (b - a).norm();
                ds.dir = (ds.len > 1e-8) ? ((b - a) / ds.len) : Vec2d(1.0, 0.0);
                ds.lw  = st.line_width_mm;
                accepted.push_back(ds);
            } else {
                intact = false;
                flush_chain();
                for (const auto &[pa, pb] : pieces) {
                    if ((pb - pa).norm() < 0.05)
                        continue;
                    CandidateSolidStroke piece_st = st;
                    piece_st.pts    = { pa, pb };
                    piece_st.closed = false;
                    result.emplace_back(std::move(piece_st));
                    DedupSegment ds;
                    ds.a   = pa;
                    ds.b   = pb;
                    ds.len = (pb - pa).norm();
                    ds.dir = (pb - pa) / ds.len;
                    ds.lw  = st.line_width_mm;
                    accepted.push_back(ds);
                }
            }
        }

        if (intact && st.closed && cur_chain.size() >= 3) {
            cur_chain.pop_back(); // restore closed flag representation
            CandidateSolidStroke out_st = st;
            out_st.pts    = std::move(cur_chain);
            out_st.closed = true;
            result.emplace_back(std::move(out_st));
        } else {
            flush_chain();
        }
    }

    return result;
}

// Emit direct continuous ExtrusionPath(s) for a 2D polyline (line_count == 1 emits one direct
// unbroken centerline ExtrusionPath; line_count >= 2 emits N parallel offset paths spaced by flow.spacing()).
void emit_direct_wall_extrusions(
    const std::vector<Vec2d> &centerline_mm,
    bool                      closed,
    int                       line_count,
    double                    line_width_mm,
    double                    layer_height_mm,
    double                    nozzle_diameter_mm,
    bool                      reverse_dir,
    const Polygons           &keepout_polys,
    ExtrusionEntityCollection &out_fills,
    Polygons                  &out_island_polys)
{
    if (centerline_mm.size() < 2)
        return;

    const Flow flow{ float(line_width_mm), float(layer_height_mm), float(nozzle_diameter_mm) };
    const double spacing = std::max(0.15, double(flow.spacing()));
    const double min_seg_len_scaled = scale_(1.5 * line_width_mm);
    const int n_lines = std::clamp(line_count, 1, 16);

    for (int k = 0; k < n_lines; ++k) {
        const double lat_off = (n_lines == 1)
            ? 0.0
            : ((double(k) - 0.5 * double(n_lines - 1)) * spacing);
        const std::vector<Vec2d> shifted = offset_polyline_2d_mm(centerline_mm, closed, lat_off);
        Polyline pl = to_scaled_polyline(shifted, closed);
        if (pl.points.size() < 2)
            continue;

        Polylines clipped = keepout_polys.empty() ? Polylines{ std::move(pl) } : diff_pl(Polylines{ std::move(pl) }, keepout_polys);
        for (Polyline &c : clipped) {
            if (c.points.size() < 2 || c.length() < min_seg_len_scaled)
                continue;
            if (reverse_dir && !(c.points.size() >= 3 && c.first_point() == c.last_point()))
                c.reverse();

            ExtrusionPath ep(erSupportMaterial, float(flow.mm3_per_mm()), float(flow.width()), float(layer_height_mm));
            ep.polyline = Polyline3(c);
            out_fills.entities.push_back(ep.clone());

            Polygons thick = offset(c, float(scale_(0.5 * flow.width())), jtRound, float(scale_(0.05)));
            polygons_append(out_island_polys, std::move(thick));
        }
    }
}

// Compute cumulative arc lengths along a WorldPolyline in XY (mm).
std::vector<double> polyline_arc_lengths_xy(const WorldPolyline &wpl)
{
    std::vector<double> s(wpl.samples.size(), 0.0);
    for (size_t i = 1; i < wpl.samples.size(); ++i) {
        const Vec2d d(wpl.samples[i].pos.x() - wpl.samples[i - 1].pos.x(),
                      wpl.samples[i].pos.y() - wpl.samples[i - 1].pos.y());
        s[i] = s[i - 1] + d.norm();
    }
    return s;
}

struct StationFrame {
    Vec3d pos;
    Vec2d tangent_xy;
    Vec2d normal_xy;
};

// Sample a WorldPolyline at arc-length distance `s_target` (in XY mm).
StationFrame sample_polyline_at_arc_length(const WorldPolyline &wpl, const std::vector<double> &arc_s, double s_target)
{
    StationFrame f;
    if (wpl.samples.empty()) {
        f.pos        = Vec3d::Zero();
        f.tangent_xy = Vec2d(1.0, 0.0);
        f.normal_xy  = Vec2d(0.0, 1.0);
        return f;
    }
    if (wpl.samples.size() == 1 || arc_s.back() < 1e-6) {
        f.pos = wpl.samples[0].pos;
        const Vec2d n_xy = safe_unit_xy(Vec2d(wpl.samples[0].normal.x(), wpl.samples[0].normal.y()), Vec2d(1.0, 0.0));
        f.normal_xy  = n_xy;
        f.tangent_xy = Vec2d(-n_xy.y(), n_xy.x());
        return f;
    }

    const double clamped = std::clamp(s_target, 0.0, arc_s.back());
    auto it = std::upper_bound(arc_s.begin(), arc_s.end(), clamped);
    size_t idx1 = (it == arc_s.end()) ? (arc_s.size() - 1) : size_t(it - arc_s.begin());
    if (idx1 == 0) idx1 = 1;
    const size_t idx0 = idx1 - 1;
    const double seg_len = std::max(1e-8, arc_s[idx1] - arc_s[idx0]);
    const double t = std::clamp((clamped - arc_s[idx0]) / seg_len, 0.0, 1.0);

    const WorldSample &a = wpl.samples[idx0];
    const WorldSample &b = wpl.samples[idx1];
    f.pos = a.pos + (b.pos - a.pos) * t;

    const Vec2d d(b.pos.x() - a.pos.x(), b.pos.y() - a.pos.y());
    f.tangent_xy = safe_unit_xy(d, Vec2d(1.0, 0.0));
    Vec2d n_perp(-f.tangent_xy.y(), f.tangent_xy.x());
    const Vec3d avg_n = a.normal + (b.normal - a.normal) * t;
    const Vec2d avg_n_xy(avg_n.x(), avg_n.y());
    if (avg_n_xy.norm() > 0.1 && n_perp.dot(avg_n_xy) < 0.0)
        n_perp = -n_perp;
    f.normal_xy = n_perp;
    return f;
}

// Compute station arc-length positions along a polyline of length L with pitch and margin.
std::vector<double> compute_station_positions(double total_len, double pitch_mm, double margin_mm, bool closed)
{
    std::vector<double> stations;
    if (total_len < 1e-4) {
        stations.push_back(0.0);
        return stations;
    }
    const double pitch = std::max(1.0, pitch_mm);
    if (closed) {
        const int count = std::max(1, int(std::floor(total_len / pitch)));
        const double step = total_len / double(count);
        for (int i = 0; i < count; ++i)
            stations.push_back(double(i) * step);
        return stations;
    }

    const double usable = total_len - 2.0 * std::max(0.0, margin_mm);
    if (usable <= 0.5 * pitch) {
        stations.push_back(0.5 * total_len);
        return stations;
    }
    const int count = std::max(2, int(std::floor(usable / pitch)) + 1);
    const double step = usable / double(count - 1);
    for (int i = 0; i < count; ++i)
        stations.push_back(std::max(0.0, margin_mm) + double(i) * step);
    return stations;
}

// Helper to append an oriented rectangular thin slab between two 3D line segments (bottom & top)
// into an indexed_triangle_set for fast 3D translucent viewport preview.
void append_preview_quad_prism(
    indexed_triangle_set &its,
    const Vec3d          &b0,
    const Vec3d          &b1,
    const Vec3d          &t0,
    const Vec3d          &t1,
    const Vec3d          &thick_dir,
    double                half_thick)
{
    const Vec3d off = thick_dir * std::max(0.12, half_thick);
    const int base = int(its.vertices.size());
    const Vec3d v[8] = {
        b0 - off, b1 - off, t1 - off, t0 - off,
        b0 + off, b1 + off, t1 + off, t0 + off
    };
    for (const Vec3d &p : v)
        its.vertices.emplace_back(float(p.x()), float(p.y()), float(p.z()));

    // Front (-off), Back (+off), Bottom, Top, Left, Right
    const int tris[12][3] = {
        { 0, 1, 2 }, { 0, 2, 3 },
        { 5, 4, 7 }, { 5, 7, 6 },
        { 4, 5, 1 }, { 4, 1, 0 },
        { 3, 2, 6 }, { 3, 6, 7 },
        { 4, 0, 3 }, { 4, 3, 7 },
        { 1, 5, 6 }, { 1, 6, 2 },
    };
    for (const auto &t : tris)
        its.indices.emplace_back(base + t[0], base + t[1], base + t[2]);
}

} // namespace

double compute_effective_snapped_top_z_gap(double requested_top_z_gap_mm, double layer_height_mm)
{
    const double lh = std::max(0.05, layer_height_mm);
    const double req = std::max(0.0, requested_top_z_gap_mm);
    if (req < EPSILON)
        return 0.0;
    const double snapped = std::ceil(req / lh - 1e-6) * lh;
    return std::max(lh, snapped);
}

std::vector<ZoneSupportLayers> generate_custom_painted_support_zones(
    PrintObject             &object,
    const PrintObjectConfig &support_config)
{
    std::vector<ZoneSupportLayers> out_zones;
    const ModelObject *mo = object.model_object();
    if (mo == nullptr || mo->painted_supports.empty() || object.layers().empty())
        return out_zones;

    // Collect only custom-geometry painted entities (Normal/Tree are handled by SupportZoneMask).
    std::vector<const PaintedSupportEntity*> custom_entities;
    for (const PaintedSupportEntity &e : mo->painted_supports) {
        if (e.kind == PaintedSupportKind::SolidLineWall ||
            e.kind == PaintedSupportKind::TriangularFin ||
            e.kind == PaintedSupportKind::WallGusset)
            custom_entities.push_back(&e);
    }
    if (custom_entities.empty())
        return out_zones;

    const Transform3d trafo_centered = object.trafo_centered();
    const SlicingParameters &sp = object.slicing_parameters();
    const double z_base = sp.object_print_z_min;
    const double first_lh = std::max(0.05, sp.first_print_layer_height);
    const double std_lh   = std::max(0.05, sp.layer_height);
    const double nozzle_d = std::max(0.15, object.print()->config().nozzle_diameter.get_at(0));
    const double default_lw = std::max(0.2, support_config.get_abs_value("support_line_width", nozzle_d));
    const double raft_top_z = sp.has_raft() ? sp.raft_contact_top_z : 0.0;

    // Pre-transform all custom entities into slice frame.
    struct PreparedEntity {
        const PaintedSupportEntity *entity { nullptr };
        std::vector<WorldPolyline>  wpls;
        double                      wall_bottom_z_slice { 0.0 };
        double                      max_target_z { 0.0 };
        double                      min_target_z { 0.0 };
        bool                        exact_top_z { true };
        double                      top_gap_mm { 0.20 };
        double                      lw_mm { 0.42 };
    };

    std::vector<PreparedEntity> prepared;
    prepared.reserve(custom_entities.size());
    double global_max_z = 0.0;
    std::vector<double> exact_crest_zs;

    for (const PaintedSupportEntity *e : custom_entities) {
        PreparedEntity pe;
        pe.entity = e;
        pe.wpls   = transform_polylines_to_slice_frame(*e, trafo_centered, z_base);
        if (pe.wpls.empty())
            continue;

        if (e->kind == PaintedSupportKind::SolidLineWall) {
            pe.exact_top_z = e->solid_wall.exact_top_z;
            pe.top_gap_mm  = std::max(0.0, double(e->solid_wall.top_z_distance_mm));
            pe.lw_mm       = (e->solid_wall.line_width_mm > 0.05f) ? double(e->solid_wall.line_width_mm) : default_lw;
        } else if (e->kind == PaintedSupportKind::TriangularFin) {
            pe.exact_top_z = e->tri_fin.exact_top_z;
            pe.top_gap_mm  = std::max(0.0, double(e->tri_fin.top_z_distance_mm));
            pe.lw_mm       = (e->tri_fin.line_width_mm > 0.05f) ? double(e->tri_fin.line_width_mm) : default_lw;
        } else {
            pe.exact_top_z = e->wall_gusset.exact_top_z;
            pe.top_gap_mm  = std::max(0.0, double(e->wall_gusset.top_z_distance_mm));
            pe.lw_mm       = (e->wall_gusset.line_width_mm > 0.05f) ? double(e->wall_gusset.line_width_mm) : default_lw;
            const Vec3d wb_pt = trafo_centered * Vec3d(0.0, 0.0, double(e->wall_bottom_z_obj));
            pe.wall_bottom_z_slice = std::max(raft_top_z, wb_pt.z() - z_base);
        }

        double max_z = 0.0;
        double min_z = std::numeric_limits<double>::max();
        for (const WorldPolyline &wpl : pe.wpls) {
            for (const WorldSample &s : wpl.samples) {
                const double zt = s.pos.z() - pe.top_gap_mm;
                max_z = std::max(max_z, zt);
                min_z = std::min(min_z, zt);
            }
        }
        if (max_z <= raft_top_z + 0.05)
            continue;

        pe.max_target_z = max_z;
        pe.min_target_z = std::max(raft_top_z, min_z);
        global_max_z = std::max(global_max_z, max_z);

        if (pe.exact_top_z) {
            // Collect exact target Z crests (deduplicated within 0.02 mm later).
            if (e->kind == PaintedSupportKind::SolidLineWall && !e->solid_wall.conformal_top) {
                exact_crest_zs.push_back(pe.min_target_z);
            } else {
                exact_crest_zs.push_back(max_z);
                if (std::abs(max_z - pe.min_target_z) > 0.05 && pe.min_target_z > raft_top_z + 0.05)
                    exact_crest_zs.push_back(pe.min_target_z);
            }
        }

        prepared.emplace_back(std::move(pe));
    }

    if (prepared.empty() || global_max_z <= raft_top_z + 0.05)
        return out_zones;

    // Build unified Z-layer schedule covering object layers up to global_max_z plus exact top crests.
    std::vector<double> layer_zs;
    for (const Layer *l : object.layers()) {
        if (!l) continue;
        if (l->print_z <= raft_top_z + EPSILON)
            continue;
        if (l->print_z <= global_max_z + 0.02)
            layer_zs.push_back(l->print_z);
    }
    if (layer_zs.empty()) {
        for (double z = raft_top_z + first_lh; z <= global_max_z + 0.02; z += std_lh)
            layer_zs.push_back(z);
    }

    // Insert exact top-contact Z heights when exact_top_z is requested and no existing layer is within 0.02 mm.
    for (double ez : exact_crest_zs) {
        if (ez <= raft_top_z + 0.05)
            continue;
        bool near_existing = false;
        for (double lz : layer_zs) {
            if (std::abs(lz - ez) <= 0.02) {
                near_existing = true;
                break;
            }
        }
        if (!near_existing)
            layer_zs.push_back(ez);
    }
    std::sort(layer_zs.begin(), layer_zs.end());
    layer_zs.erase(std::unique(layer_zs.begin(), layer_zs.end(),
        [](double a, double b) { return std::abs(a - b) <= 0.015; }), layer_zs.end());

    // Ensure layer steps don't create ultra-thin < 0.04 mm slivers right below an exact crest.
    std::vector<double> clean_zs;
    clean_zs.reserve(layer_zs.size());
    for (double z : layer_zs) {
        if (!clean_zs.empty() && (z - clean_zs.back()) < 0.04) {
            // Keep the higher exact crest if it replaced a regular grid step just below it.
            clean_zs.back() = z;
        } else {
            clean_zs.push_back(z);
        }
    }

    // Allocate one high-priority ZoneSupportLayers for all custom painted supports on this object.
    // Use a distinct synthetic high-priority override_id range (0x80000000 | entity_id) — wait:
    // merge_support_layer_zones() tags override_id > 0 onto ExtrusionEntityCollection::support_island_id,
    // so using 0x40000000u (non-colliding with SupportIslandOverride IDs 1..N) gives custom supports
    // priority over Zone 0 without invoking missing island configs!
    constexpr uint32_t kCustomPaintedZoneId = 0x40000000u;
    ZoneSupportLayers custom_zone;
    custom_zone.override_id = kCustomPaintedZoneId;

    // Temporarily swap out any existing support_layers so object.add_support_layer() allocates
    // SupportLayer instances cleanly with proper PrintObject ownership.
    SupportLayerPtrs saved_layers;
    saved_layers.swap(object.support_layers_mut());

    double prev_z = raft_top_z;
    for (size_t li = 0; li < clean_zs.size(); ++li) {
        const double z_mm = clean_zs[li];
        const double layer_h = std::clamp(z_mm - prev_z, 0.05, std::max(0.35, 1.5 * std_lh));
        prev_z = z_mm;

        const Polygons obj_polys_here = object_polys_at_z(object, z_mm);
        ExtrusionEntityCollection fills;
        Polygons island_polys;

        // 1. Collect all SolidLineWall strokes at this Z for global cross-stroke deduplication!
        std::vector<CandidateSolidStroke> solid_candidates;

        for (const PreparedEntity &pe : prepared) {
            if (pe.entity->kind != PaintedSupportKind::SolidLineWall)
                continue;
            const SolidLineWallParams &sw = pe.entity->solid_wall;
            const double eff_top_gap = sw.exact_top_z
                ? double(sw.top_z_distance_mm)
                : compute_effective_snapped_top_z_gap(double(sw.top_z_distance_mm), std_lh);
            if (z_mm > pe.max_target_z + 0.02)
                continue;

            for (const WorldPolyline &wpl : pe.wpls) {
                std::vector<ActiveSpan2D> spans = extract_active_spans_at_z(wpl, z_mm, eff_top_gap, sw.conformal_top);
                for (ActiveSpan2D &sp : spans) {
                    if (sp.pts.size() < 2)
                        continue;

                    // Optional edge XY offset
                    if (std::abs(sw.edge_xy_offset_mm) > 1e-4)
                        sp.pts = offset_polyline_2d_mm(sp.pts, sp.closed, double(sw.edge_xy_offset_mm));

                    // Optional straight-wall wave stabilization tapering to 0 near top crest
                    if (sw.wave_amplitude_mm > 1e-4f)
                        sp = apply_wave_stabilization(sp, z_mm, double(sw.wave_amplitude_mm), double(sw.wave_wavelength_mm), double(sw.wave_taper_top_mm));

                    // Optional end return wings (90 deg channel flanks on open endpoints)
                    if (!sp.closed && sw.end_return_length_mm > 0.1f && sp.pts.size() >= 2) {
                        const double ret = double(sw.end_return_length_mm);
                        const Vec2d d0 = safe_unit_xy(sp.pts[1] - sp.pts[0], Vec2d(1.0, 0.0));
                        const Vec2d n0(-d0.y(), d0.x());
                        const Vec2d d1 = safe_unit_xy(sp.pts.back() - sp.pts[sp.pts.size() - 2], Vec2d(1.0, 0.0));
                        const Vec2d n1(-d1.y(), d1.x());
                        sp.pts.insert(sp.pts.begin(), sp.pts.front() + n0 * ret);
                        sp.pts.push_back(sp.pts.back() + n1 * ret);
                    }

                    CandidateSolidStroke cs;
                    cs.pts                 = std::move(sp.pts);
                    cs.closed              = sp.closed;
                    cs.line_count          = std::clamp(sw.line_count, 1, 10);
                    cs.line_width_mm       = pe.lw_mm;
                    cs.alternate_dir       = sw.alternate_layer_direction;
                    cs.xy_clearance_mm     = std::max(0.0, double(sw.xy_clearance_mm));
                    cs.build_plate_only    = sw.build_plate_only;
                    cs.bottom_z_distance_mm = std::max(0.0, double(sw.bottom_z_distance_mm));
                    cs.base_foot_layers    = std::max(0, sw.base_foot_layers);
                    cs.base_foot_width_mm  = std::max(0.0, double(sw.base_foot_width_mm));
                    solid_candidates.emplace_back(std::move(cs));

                    // Optional perpendicular stiffener micro-ribs along the wall
                    if (sw.stiffener_rib_spacing_mm >= 2.0f && sw.stiffener_rib_length_mm >= 0.4f) {
                        const auto &pts = solid_candidates.back().pts;
                        double total_len = 0.0;
                        std::vector<double> cum(pts.size(), 0.0);
                        for (size_t i = 1; i < pts.size(); ++i) {
                            total_len += (pts[i] - pts[i - 1]).norm();
                            cum[i] = total_len;
                        }
                        const auto stations = compute_station_positions(total_len, double(sw.stiffener_rib_spacing_mm), 2.0, false);
                        for (double st_s : stations) {
                            auto it = std::upper_bound(cum.begin(), cum.end(), st_s);
                            size_t i1 = (it == cum.end()) ? (cum.size() - 1) : size_t(it - cum.begin());
                            if (i1 == 0) i1 = 1;
                            const size_t i0 = i1 - 1;
                            const double sl = std::max(1e-6, cum[i1] - cum[i0]);
                            const double t = std::clamp((st_s - cum[i0]) / sl, 0.0, 1.0);
                            const Vec2d p = pts[i0] + (pts[i1] - pts[i0]) * t;
                            const Vec2d dir = safe_unit_xy(pts[i1] - pts[i0], Vec2d(1.0, 0.0));
                            const Vec2d perp(-dir.y(), dir.x());
                            const double half_rib = 0.5 * double(sw.stiffener_rib_length_mm);
                            CandidateSolidStroke rib;
                            rib.pts                 = { p - perp * half_rib, p + perp * half_rib };
                            rib.closed              = false;
                            rib.line_count          = 1;
                            rib.line_width_mm       = pe.lw_mm;
                            rib.alternate_dir       = sw.alternate_layer_direction;
                            rib.xy_clearance_mm     = std::max(0.0, double(sw.xy_clearance_mm));
                            rib.build_plate_only    = sw.build_plate_only;
                            rib.bottom_z_distance_mm = std::max(0.0, double(sw.bottom_z_distance_mm));
                            solid_candidates.emplace_back(std::move(rib));
                        }
                    }
                }
            }
        }

        // Run global shared-edge / centerline deduplication across all SolidLineWall strokes!
        solid_candidates = deduplicate_solid_wall_layer_strokes(std::move(solid_candidates));

        for (const CandidateSolidStroke &cs : solid_candidates) {
            Polygons keepout;
            if (!obj_polys_here.empty())
                keepout = offset(obj_polys_here, float(scale_(cs.xy_clearance_mm + 0.5 * cs.line_width_mm)), jtMiter);
            if (!cs.build_plate_only && cs.bottom_z_distance_mm > 0.0) {
                Polygons below = object_polys_in_z_range(object, std::max(0.0, z_mm - cs.bottom_z_distance_mm - layer_h), z_mm);
                if (!below.empty()) {
                    Polygons b_exp = offset(below, float(scale_(0.5 * cs.line_width_mm)), jtMiter);
                    keepout = keepout.empty() ? std::move(b_exp) : union_(keepout, b_exp);
                }
            }

            int eff_lines = cs.line_count;
            if (int(li) < cs.base_foot_layers && cs.base_foot_width_mm > 0.1) {
                const int extra = std::max(0, int(std::round(cs.base_foot_width_mm / std::max(0.2, cs.line_width_mm))));
                eff_lines = std::min(16, eff_lines + extra);
            }

            const bool rev = cs.alternate_dir && ((li & 1u) != 0u);
            emit_direct_wall_extrusions(
                cs.pts, cs.closed, eff_lines, cs.line_width_mm, layer_h, nozzle_d,
                rev, keepout, fills, island_polys);
        }

        // 2. Triangular / Multi-Leg Finned Supports (`TriangularFin`)
        for (const PreparedEntity &pe : prepared) {
            if (pe.entity->kind != PaintedSupportKind::TriangularFin)
                continue;
            const TriangularFinParams &tf = pe.entity->tri_fin;
            const double eff_top_gap = tf.exact_top_z
                ? double(tf.top_z_distance_mm)
                : compute_effective_snapped_top_z_gap(double(tf.top_z_distance_mm), std_lh);
            if (z_mm > pe.max_target_z + 0.02)
                continue;

            const std::vector<double> leg_angles = compute_triangular_leg_angles_rad(tf);
            const bool rev = tf.alternate_layer_direction && ((li & 1u) != 0u);

            Polygons keepout;
            if (!obj_polys_here.empty())
                keepout = offset(obj_polys_here, float(scale_(double(tf.xy_clearance_mm) + 0.5 * pe.lw_mm)), jtMiter);
            if (!tf.build_plate_only && tf.bottom_z_distance_mm > 0.0f) {
                Polygons below = object_polys_in_z_range(object, std::max(0.0, z_mm - double(tf.bottom_z_distance_mm) - layer_h), z_mm);
                if (!below.empty()) {
                    Polygons b_exp = offset(below, float(scale_(0.5 * pe.lw_mm)), jtMiter);
                    keepout = keepout.empty() ? std::move(b_exp) : union_(keepout, b_exp);
                }
            }

            int eff_leg_lines = std::clamp(tf.leg_line_count, 1, 5);
            if (int(li) < tf.base_foot_layers && tf.base_foot_width_mm > 0.1f) {
                eff_leg_lines = std::min(8, eff_leg_lines + std::max(0, int(std::round(double(tf.base_foot_width_mm) / pe.lw_mm))));
            }

            const bool emit_tie_bar = (tf.tie_bar_interval_mm >= 1.5f && li > 0 &&
                std::fmod(z_mm - raft_top_z, double(tf.tie_bar_interval_mm)) < layer_h + 1e-4);

            for (const WorldPolyline &wpl : pe.wpls) {
                if (tf.longitudinal_mode == TriangularLongitudinalMode::Continuous && wpl.samples.size() >= 2) {
                    const std::vector<ActiveSpan2D> spans = extract_active_spans_at_z(wpl, z_mm, eff_top_gap, true);
                    for (const ActiveSpan2D &sp : spans) {
                        if (sp.pts.size() < 2)
                            continue;
                        // Average dz along span for clean splay offset per leg
                        double avg_dz = 0.0;
                        for (double zt : sp.z_top_eff)
                            avg_dz += std::max(0.0, zt - z_mm);
                        avg_dz /= double(sp.z_top_eff.size());

                        for (double theta : leg_angles) {
                            const double lat = avg_dz * std::tan(theta);
                            const std::vector<Vec2d> leg_pts = offset_polyline_2d_mm(sp.pts, sp.closed, lat);
                            emit_direct_wall_extrusions(
                                leg_pts, sp.closed, eff_leg_lines, pe.lw_mm, layer_h, nozzle_d,
                                rev, keepout, fills, island_polys);
                        }
                    }
                } else {
                    // Finned mode: place discrete triangular multi-leg fin clusters along the curve / corner.
                    const std::vector<double> arc_s = polyline_arc_lengths_xy(wpl);
                    const double total_len = arc_s.empty() ? 0.0 : arc_s.back();
                    const std::vector<double> stations = compute_station_positions(total_len, double(tf.fin_spacing_mm), 0.0, wpl.closed);

                    for (double st_s : stations) {
                        const StationFrame sf = sample_polyline_at_arc_length(wpl, arc_s, st_s);
                        const double z_top_eff = sf.pos.z() - eff_top_gap;
                        if (z_mm > z_top_eff + 0.02)
                            continue;

                        const double dz = std::max(0.0, z_top_eff - z_mm);
                        const double total_h = std::max(0.1, z_top_eff - raft_top_z);
                        const double frac_down = std::clamp(dz / total_h, 0.0, 1.0);
                        const double tip_len = std::max(double(tf.fin_tip_length_mm), 1.6 * pe.lw_mm);
                        // Cap longitudinal taper slope at <= 60 deg so short fins never become unprintable overhangs
                        const double max_base_by_slope = tip_len + 2.0 * dz * std::tan(60.0 * kPi / 180.0);
                        const double desired_len = tip_len + frac_down * std::max(0.0, double(tf.fin_length_mm) - tip_len);
                        const double fin_len_here = std::max(tip_len, std::min(desired_len, max_base_by_slope));
                        const double half_len = 0.5 * fin_len_here;

                        const Vec2d center_xy(sf.pos.x(), sf.pos.y());
                        for (double theta : leg_angles) {
                            const double lat = dz * std::tan(theta);
                            const Vec2d leg_c = center_xy + sf.normal_xy * lat;
                            const std::vector<Vec2d> leg_seg = {
                                leg_c - sf.tangent_xy * half_len,
                                leg_c + sf.tangent_xy * half_len
                            };
                            emit_direct_wall_extrusions(
                                leg_seg, false, eff_leg_lines, pe.lw_mm, layer_h, nozzle_d,
                                rev, keepout, fills, island_polys);
                        }

                        if (emit_tie_bar && leg_angles.size() >= 2) {
                            const double lat_min = dz * std::tan(leg_angles.front());
                            const double lat_max = dz * std::tan(leg_angles.back());
                            if (std::abs(lat_max - lat_min) >= 1.5 * pe.lw_mm) {
                                const std::vector<Vec2d> tie_seg = {
                                    center_xy + sf.normal_xy * lat_min,
                                    center_xy + sf.normal_xy * lat_max
                                };
                                emit_direct_wall_extrusions(
                                    tie_seg, false, 1, pe.lw_mm, layer_h, nozzle_d,
                                    rev, keepout, fills, island_polys);
                            }
                        }
                    }
                }
            }
        }

        // 3. Wall-Mounted Cantilever Gusset / Corbel Brackets (`WallGusset`)
        for (const PreparedEntity &pe : prepared) {
            if (pe.entity->kind != PaintedSupportKind::WallGusset)
                continue;
            const WallGussetParams &wg = pe.entity->wall_gusset;
            const double eff_top_gap = wg.exact_top_z
                ? double(wg.top_z_distance_mm)
                : compute_effective_snapped_top_z_gap(double(wg.top_z_distance_mm), std_lh);
            if (z_mm > pe.max_target_z + 0.02)
                continue;

            const double reach_max = (wg.length_from_face_mm > 0.1f)
                ? double(wg.length_from_face_mm)
                : (pe.entity->auto_lip_reach_mm > 0.5f ? double(pe.entity->auto_lip_reach_mm) : 6.0);
            const double angle_rad = std::clamp(double(wg.gusset_angle_deg), 20.0, 70.0) * (kPi / 180.0);
            const double tan_a = std::tan(angle_rad);
            const double derived_h = reach_max / std::max(0.2, tan_a);
            const double gusset_h  = (wg.max_height_mm > 0.5f) ? std::min(derived_h, double(wg.max_height_mm)) : derived_h;
            const double top_lip_flat = std::max(0.0, double(wg.top_lip_flat_mm));
            const double min_root_reach = std::max(1.6 * pe.lw_mm, std::min(reach_max, 0.8));
            const int    n_lines = std::clamp(wg.gusset_line_count, 1, 6);
            const bool   rev = wg.alternate_layer_direction && ((li & 1u) != 0u);

            // Obstruction keepout excludes the intentional wall-anchor contact zone by using a minimal inset,
            // while still clipping gussets against any opposing walls/ledges across the gap.
            Polygons oppose_keepout;
            if (!obj_polys_here.empty())
                oppose_keepout = offset(obj_polys_here, float(scale_(0.15 * pe.lw_mm)), jtMiter);

            for (const WorldPolyline &wpl : pe.wpls) {
                const std::vector<double> arc_s = polyline_arc_lengths_xy(wpl);
                const double total_len = arc_s.empty() ? 0.0 : arc_s.back();
                const std::vector<double> stations = compute_station_positions(
                    total_len, double(wg.gusset_spacing_mm), double(wg.edge_margin_mm), wpl.closed);

                for (double st_s : stations) {
                    const StationFrame sf = sample_polyline_at_arc_length(wpl, arc_s, st_s);
                    const double z_top_eff = sf.pos.z() - eff_top_gap;
                    const double z_root    = std::max(pe.wall_bottom_z_slice, z_top_eff - gusset_h);
                    if (z_mm < z_root - 1e-4 || z_mm > z_top_eff + 0.02)
                        continue;

                    // Outer reach along diagonal hypotenuse + vertical outer nose return `top_lip_flat`.
                    const double dz_from_root = std::max(0.0, z_mm - z_root);
                    const double dz_from_top  = std::max(0.0, z_top_eff - z_mm);
                    double outer_reach = (dz_from_top <= top_lip_flat)
                        ? reach_max
                        : std::min(reach_max, dz_from_root * tan_a + min_root_reach);
                    outer_reach = std::max(outer_reach, min_root_reach);

                    // Inner wall-side standoff:
                    //   - Bottom anchor pad (`dz_from_root <= wall_anchor_height_mm`): wall_anchor_gap_mm (0 = light tack)
                    //   - Intermediate periodic tack tabs: wall_anchor_gap_mm
                    //   - Main body: wall_xy_gap_mm breakaway standoff
                    const double anchor_h = std::max(0.0, double(wg.wall_anchor_height_mm));
                    bool in_anchor_or_tack = (dz_from_root <= anchor_h + 1e-4);
                    if (!in_anchor_or_tack && wg.wall_tack_tab_interval_mm >= 2.0f && wg.wall_tack_tab_height_mm > 0.05f) {
                        const double above_anchor = dz_from_root - anchor_h;
                        const double rem = std::fmod(above_anchor, double(wg.wall_tack_tab_interval_mm));
                        if (above_anchor >= double(wg.wall_tack_tab_interval_mm) - 1e-4 &&
                            rem <= double(wg.wall_tack_tab_height_mm) + 1e-4)
                            in_anchor_or_tack = true;
                    }

                    const double inner_gap = in_anchor_or_tack
                        ? std::max(0.0, double(wg.wall_anchor_gap_mm))
                        : std::max(0.0, double(wg.wall_xy_gap_mm));

                    if (outer_reach - inner_gap < 1.5 * pe.lw_mm)
                        continue;

                    // Offset start by +0.5*lw so the inner edge of the printed bead lands exactly at inner_gap
                    // from the vertical wall face.
                    const double start_center = inner_gap + 0.5 * pe.lw_mm;
                    const double end_center   = std::max(start_center + 1.5 * pe.lw_mm, outer_reach - 0.5 * pe.lw_mm);

                    const Vec2d wall_xy(sf.pos.x(), sf.pos.y());
                    const std::vector<Vec2d> gusset_seg = {
                        wall_xy + sf.normal_xy * start_center,
                        wall_xy + sf.normal_xy * end_center
                    };

                    // Do not clip the intentional wall-anchor root pad against the parent wall;
                    // clip against opposing objects using `oppose_keepout` only beyond the root contact.
                    const Polygons &active_keepout = in_anchor_or_tack ? Polygons{} : oppose_keepout;
                    emit_direct_wall_extrusions(
                        gusset_seg, false, n_lines, pe.lw_mm, layer_h, nozzle_d,
                        rev, active_keepout, fills, island_polys);
                }
            }
        }

        if (!fills.empty()) {
            SupportLayer *sl = object.add_support_layer(int(li), 0, layer_h, z_mm);
            sl->slice_z = z_mm - 0.5 * layer_h;
            sl->support_fills.entities.swap(fills.entities);
            if (!island_polys.empty()) {
                ExPolygons ex = union_ex(island_polys);
                sl->support_islands = std::move(ex);
            }
        }
    }

    custom_zone.layers.swap(object.support_layers_mut());
    saved_layers.swap(object.support_layers_mut());

    if (!custom_zone.layers.empty())
        out_zones.emplace_back(std::move(custom_zone));
    return out_zones;
}

indexed_triangle_set build_painted_support_preview_mesh(
    const PaintedSupportEntity &entity,
    const Transform3d          &instance_trafo,
    double                      build_plate_z,
    double                      default_line_width_mm)
{
    indexed_triangle_set its;
    if (entity.polylines.empty())
        return its;

    const Eigen::Matrix3d norm_mat = normal_matrix(instance_trafo.linear());
    std::vector<WorldPolyline> wpls;
    wpls.reserve(entity.polylines.size());
    for (const PaintedSupportPolyline &pl : entity.polylines) {
        if (pl.samples.empty())
            continue;
        WorldPolyline wpl;
        wpl.closed = pl.closed;
        wpl.samples.reserve(pl.samples.size());
        for (const PaintedSupportSample &s : pl.samples) {
            WorldSample ws;
            ws.pos = instance_trafo * s.pos_obj.cast<double>();
            Vec3d n = norm_mat * s.normal_obj.cast<double>();
            ws.normal = (n.norm() > 1e-8) ? n.normalized() : Vec3d(0.0, 0.0, -1.0);
            wpl.samples.push_back(ws);
        }
        wpls.emplace_back(std::move(wpl));
    }

    if (entity.kind == PaintedSupportKind::SolidLineWall) {
        const SolidLineWallParams &sw = entity.solid_wall;
        const double lw = (sw.line_width_mm > 0.05f) ? double(sw.line_width_mm) : std::max(0.2, default_line_width_mm);
        const double half_t = 0.5 * lw * std::clamp(sw.line_count, 1, 10);
        const double gap = std::max(0.0, double(sw.top_z_distance_mm));

        for (const WorldPolyline &wpl : wpls) {
            if (wpl.samples.size() < 2)
                continue;
            double min_z = std::numeric_limits<double>::max();
            for (const WorldSample &s : wpl.samples)
                min_z = std::min(min_z, s.pos.z());

            const size_t n = wpl.samples.size();
            const size_t seg_n = wpl.closed ? n : (n - 1);
            for (size_t i = 0; i < seg_n; ++i) {
                const Vec3d &p0 = wpl.samples[i].pos;
                const Vec3d &p1 = wpl.samples[(i + 1) % n].pos;
                const double zt0 = (sw.conformal_top ? p0.z() : min_z) - gap;
                const double zt1 = (sw.conformal_top ? p1.z() : min_z) - gap;
                if (std::max(zt0, zt1) <= build_plate_z + 0.05)
                    continue;
                const Vec2d d(p1.x() - p0.x(), p1.y() - p0.y());
                const double len = d.norm();
                if (len < 1e-4)
                    continue;
                const Vec3d n_perp(-d.y() / len, d.x() / len, 0.0);
                const Vec3d xy_off = n_perp * double(sw.edge_xy_offset_mm);
                append_preview_quad_prism(
                    its,
                    Vec3d(p0.x(), p0.y(), build_plate_z) + xy_off,
                    Vec3d(p1.x(), p1.y(), build_plate_z) + xy_off,
                    Vec3d(p0.x(), p0.y(), std::max(build_plate_z + 0.05, zt0)) + xy_off,
                    Vec3d(p1.x(), p1.y(), std::max(build_plate_z + 0.05, zt1)) + xy_off,
                    n_perp, half_t);
            }
        }
    } else if (entity.kind == PaintedSupportKind::TriangularFin) {
        const TriangularFinParams &tf = entity.tri_fin;
        const double lw = (tf.line_width_mm > 0.05f) ? double(tf.line_width_mm) : std::max(0.2, default_line_width_mm);
        const double half_t = 0.5 * lw * std::clamp(tf.leg_line_count, 1, 5);
        const double gap = std::max(0.0, double(tf.top_z_distance_mm));
        const std::vector<double> leg_angles = compute_triangular_leg_angles_rad(tf);

        for (const WorldPolyline &wpl : wpls) {
            if (tf.longitudinal_mode == TriangularLongitudinalMode::Continuous && wpl.samples.size() >= 2) {
                const size_t n = wpl.samples.size();
                const size_t seg_n = wpl.closed ? n : (n - 1);
                for (size_t i = 0; i < seg_n; ++i) {
                    const Vec3d &p0 = wpl.samples[i].pos;
                    const Vec3d &p1 = wpl.samples[(i + 1) % n].pos;
                    const double zt0 = p0.z() - gap;
                    const double zt1 = p1.z() - gap;
                    if (std::max(zt0, zt1) <= build_plate_z + 0.05)
                        continue;
                    const Vec2d d(p1.x() - p0.x(), p1.y() - p0.y());
                    const double len = d.norm();
                    if (len < 1e-4) continue;
                    const Vec3d n_perp(-d.y() / len, d.x() / len, 0.0);
                    for (double theta : leg_angles) {
                        const double lat0 = std::max(0.0, zt0 - build_plate_z) * std::tan(theta);
                        const double lat1 = std::max(0.0, zt1 - build_plate_z) * std::tan(theta);
                        append_preview_quad_prism(
                            its,
                            Vec3d(p0.x(), p0.y(), build_plate_z) + n_perp * lat0,
                            Vec3d(p1.x(), p1.y(), build_plate_z) + n_perp * lat1,
                            Vec3d(p0.x(), p0.y(), std::max(build_plate_z + 0.05, zt0)),
                            Vec3d(p1.x(), p1.y(), std::max(build_plate_z + 0.05, zt1)),
                            n_perp, half_t);
                    }
                }
            } else {
                const std::vector<double> arc_s = polyline_arc_lengths_xy(wpl);
                const double total_len = arc_s.empty() ? 0.0 : arc_s.back();
                const std::vector<double> stations = compute_station_positions(total_len, double(tf.fin_spacing_mm), 0.0, wpl.closed);

                for (double st_s : stations) {
                    const StationFrame sf = sample_polyline_at_arc_length(wpl, arc_s, st_s);
                    const double z_top = sf.pos.z() - gap;
                    if (z_top <= build_plate_z + 0.05)
                        continue;
                    const double h = z_top - build_plate_z;
                    const double tip_half = 0.5 * std::max(double(tf.fin_tip_length_mm), 1.5 * lw);
                    const double base_half = 0.5 * std::max(double(tf.fin_length_mm), 2.0 * tip_half);
                    const Vec3d tang(sf.tangent_xy.x(), sf.tangent_xy.y(), 0.0);
                    const Vec3d norm(sf.normal_xy.x(), sf.normal_xy.y(), 0.0);
                    const Vec3d top_c(sf.pos.x(), sf.pos.y(), z_top);
                    const Vec3d bot_c(sf.pos.x(), sf.pos.y(), build_plate_z);

                    for (double theta : leg_angles) {
                        const double lat = h * std::tan(theta);
                        append_preview_quad_prism(
                            its,
                            bot_c + norm * lat - tang * base_half,
                            bot_c + norm * lat + tang * base_half,
                            top_c - tang * tip_half,
                            top_c + tang * tip_half,
                            norm, half_t);
                    }
                }
            }
        }
    } else if (entity.kind == PaintedSupportKind::WallGusset) {
        const WallGussetParams &wg = entity.wall_gusset;
        const double lw = (wg.line_width_mm > 0.05f) ? double(wg.line_width_mm) : std::max(0.2, default_line_width_mm);
        const double half_t = 0.5 * lw * std::clamp(wg.gusset_line_count, 1, 6);
        const double gap = std::max(0.0, double(wg.top_z_distance_mm));
        const double reach = (wg.length_from_face_mm > 0.1f)
            ? double(wg.length_from_face_mm)
            : (entity.auto_lip_reach_mm > 0.5f ? double(entity.auto_lip_reach_mm) : 6.0);
        const double angle_rad = std::clamp(double(wg.gusset_angle_deg), 20.0, 70.0) * (kPi / 180.0);
        const double derived_h = reach / std::max(0.2, std::tan(angle_rad));
        const double gusset_h  = (wg.max_height_mm > 0.5f) ? std::min(derived_h, double(wg.max_height_mm)) : derived_h;
        const double wall_bot_z = std::max(build_plate_z, (instance_trafo * Vec3d(0.0, 0.0, double(entity.wall_bottom_z_obj))).z());

        for (const WorldPolyline &wpl : wpls) {
            const std::vector<double> arc_s = polyline_arc_lengths_xy(wpl);
            const double total_len = arc_s.empty() ? 0.0 : arc_s.back();
            const std::vector<double> stations = compute_station_positions(
                total_len, double(wg.gusset_spacing_mm), double(wg.edge_margin_mm), wpl.closed);

            for (double st_s : stations) {
                const StationFrame sf = sample_polyline_at_arc_length(wpl, arc_s, st_s);
                const double z_top = sf.pos.z() - gap;
                const double z_root = std::max(wall_bot_z, z_top - gusset_h);
                if (z_top <= z_root + 0.1)
                    continue;
                const Vec3d tang(sf.tangent_xy.x(), sf.tangent_xy.y(), 0.0);
                const Vec3d norm(sf.normal_xy.x(), sf.normal_xy.y(), 0.0);
                const double root_reach = std::max(0.6, std::min(reach, double(wg.top_lip_flat_mm)));
                const Vec3d b0(sf.pos.x(), sf.pos.y(), z_root);
                const Vec3d b1 = b0 + norm * root_reach;
                const Vec3d t0(sf.pos.x(), sf.pos.y(), z_top);
                const Vec3d t1 = t0 + norm * reach;
                append_preview_quad_prism(its, b0, b1, t0, t1, tang, half_t);
            }
        }
    }

    return its;
}

} // namespace Slic3r::FFFSupport
