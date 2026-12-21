#include "SmallHoleCompensation.hpp"

#include "ClipperUtils.hpp"
#include "ExPolygon.hpp"
#include "Geometry.hpp"
#include "Point.hpp"
#include "Tesselate.hpp"
#include "libslic3r.h"

#include <algorithm>
#include <cmath>

namespace Slic3r {

double effective_hole_diameter_mm(const Polygon &hole_scaled)
{
    if (hole_scaled.points.size() < 3)
        return 0.0;

    const double area_scaled2 = std::abs(hole_scaled.area());
    const double perim_scaled = hole_scaled.length();
    if (perim_scaled <= 1.0 || area_scaled2 <= 1.0)
        return 0.0;

    const double s          = unscale<double>(1);
    const double area_mm2   = area_scaled2 * s * s;
    const double perim_mm   = perim_scaled * s;
    if (perim_mm <= 1e-6 || area_mm2 <= 1e-9)
        return 0.0;

    const double d_hydraulic = (4.0 * area_mm2) / perim_mm;
    const double iso_q       = std::clamp((4.0 * PI * area_mm2) / (perim_mm * perim_mm), 0.0, 1.0);
    if (iso_q >= 0.75)
        return d_hydraulic;

    const double disc      = std::max(0.0, perim_mm * perim_mm - 4.0 * PI * area_mm2);
    const double d_stadium = (perim_mm - std::sqrt(disc)) / PI;
    if (iso_q <= 0.65)
        return std::min(d_hydraulic, d_stadium);

    const double t = (iso_q - 0.65) / 0.10;
    return (1.0 - t) * std::min(d_hydraulic, d_stadium) + t * d_hydraulic;
}

double small_hole_taper_weight(double diameter_mm, double min_diam_mm, double max_diam_mm)
{
    if (!std::isfinite(diameter_mm) || !std::isfinite(min_diam_mm) || !std::isfinite(max_diam_mm))
        return 0.0;
    if (max_diam_mm <= min_diam_mm + 1e-6 || diameter_mm >= max_diam_mm)
        return 0.0;
    if (diameter_mm <= min_diam_mm)
        return 1.0;
    const double u = (max_diam_mm - diameter_mm) / (max_diam_mm - min_diam_mm);
    return u * u;
}

double small_hole_extra_compensation_mm(double diameter_mm, double boost_mm, double min_diam_mm, double max_diam_mm)
{
    if (std::abs(boost_mm) <= 1e-9)
        return 0.0;
    return boost_mm * small_hole_taper_weight(diameter_mm, min_diam_mm, max_diam_mm);
}

SmallHoleCurveFitResult fit_small_hole_compensation_curve(
    const std::vector<HoleFitObservation> &observations,
    double                                 min_diam_mm,
    double                                 max_diam_mm,
    double                                 prev_base_hole_mm,
    double                                 prev_boost_mm)
{
    SmallHoleCurveFitResult res;
    res.new_xy_hole_compensation_mm = prev_base_hole_mm;
    res.new_small_hole_boost_mm     = prev_boost_mm;

    // Collect valid observations: radial correction needed = (nominal - measured) / 2.
    struct Sample { double f; double target_delta; double w; };
    std::vector<Sample> samples;
    samples.reserve(observations.size());
    for (const HoleFitObservation &obs : observations) {
        if (obs.nominal_diameter_mm <= 0.1 || obs.measured_diameter_mm <= 0.05 || obs.weight <= 0.0)
            continue;
        if (!std::isfinite(obs.nominal_diameter_mm) || !std::isfinite(obs.measured_diameter_mm))
            continue;
        const double f      = small_hole_taper_weight(obs.nominal_diameter_mm, min_diam_mm, max_diam_mm);
        const double rad_d  = 0.5 * (obs.nominal_diameter_mm - obs.measured_diameter_mm);
        samples.push_back({ f, rad_d, obs.weight });
    }

    if (samples.empty())
        return res;

    double s_w  = 0.0;
    double s_wf = 0.0;
    double s_wff = 0.0;
    double s_wy  = 0.0;
    double s_wfy = 0.0;
    for (const Sample &s : samples) {
        s_w   += s.w;
        s_wf  += s.w * s.f;
        s_wff += s.w * s.f * s.f;
        s_wy  += s.w * s.target_delta;
        s_wfy += s.w * s.f * s.target_delta;
    }

    const double det = s_w * s_wff - s_wf * s_wf;
    double d_base  = 0.0;
    double d_boost = 0.0;
    if (samples.size() >= 2 && std::abs(det) > 1e-6 * s_w * s_w) {
        d_base  = (s_wff * s_wy - s_wf * s_wfy) / det;
        d_boost = (s_w * s_wfy - s_wf * s_wy) / det;
    } else {
        // All measured holes share nearly the same taper weight: attribute to boost if small holes, else base.
        const double mean_f = s_wf / std::max(1e-9, s_w);
        const double mean_y = s_wy / std::max(1e-9, s_w);
        if (mean_f > 0.35) {
            d_base  = 0.0;
            d_boost = mean_y / mean_f;
        } else {
            d_base  = mean_y;
            d_boost = 0.0;
        }
    }

    double sq_err = 0.0;
    for (const Sample &s : samples) {
        const double pred = d_base + d_boost * s.f;
        const double err  = s.target_delta - pred;
        sq_err += s.w * err * err;
    }

    res.valid                       = true;
    res.delta_base_mm               = d_base;
    res.delta_boost_mm              = d_boost;
    res.new_xy_hole_compensation_mm = std::clamp(prev_base_hole_mm + d_base, -2.0, 2.0);
    res.new_small_hole_boost_mm     = std::clamp(prev_boost_mm + d_boost, -2.0, 2.0);
    res.rmse_mm                     = std::sqrt(sq_err / std::max(1e-9, s_w));
    return res;
}

const std::vector<BoltBearingFeatureSpec> &standard_bolt_bearing_features()
{
    // Plate footprint: 96 x 64 mm (compact 1-plate print, ~18 minutes):
    // Row 1 (Y = 53 mm): M2..M8 Tap / Self-Thread Holes
    // Row 2 (Y = 38 mm): M2..M8 ISO Close-Clearance Holes
    // Row 3 (Y = 16 mm): M3/M4 Hex Nut Traps + MR105 (10mm), 625 (16mm), 608 (22mm) Bearing Bores
    static const std::vector<BoltBearingFeatureSpec> kSpecs = {
        { 1,  "M2_TAP",  "M2 Tap (Ø1.60)",       "tap",       1.60, 10.0, 53.0, false },
        { 2,  "M25_TAP", "M2.5 Tap (Ø2.05)",     "tap",       2.05, 21.0, 53.0, false },
        { 3,  "M3_TAP",  "M3 Tap (Ø2.50)",       "tap",       2.50, 33.0, 53.0, false },
        { 4,  "M4_TAP",  "M4 Tap (Ø3.30)",       "tap",       3.30, 46.0, 53.0, false },
        { 5,  "M5_TAP",  "M5 Tap (Ø4.20)",       "tap",       4.20, 60.0, 53.0, false },
        { 6,  "M6_TAP",  "M6 Tap (Ø5.00)",       "tap",       5.00, 74.0, 53.0, false },
        { 7,  "M8_TAP",  "M8 Tap (Ø6.80)",       "tap",       6.80, 87.0, 53.0, false },

        { 8,  "M2_CLR",  "M2 Clearance (Ø2.20)", "clearance", 2.20, 10.0, 38.0, false },
        { 9,  "M25_CLR", "M2.5 Clear. (Ø2.70)",  "clearance", 2.70, 21.0, 38.0, false },
        { 10, "M3_CLR",  "M3 Clearance (Ø3.20)", "clearance", 3.20, 33.0, 38.0, false },
        { 11, "M4_CLR",  "M4 Clearance (Ø4.30)", "clearance", 4.30, 46.0, 38.0, false },
        { 12, "M5_CLR",  "M5 Clearance (Ø5.30)", "clearance", 5.30, 60.0, 38.0, false },
        { 13, "M6_CLR",  "M6 Clearance (Ø6.40)", "clearance", 6.40, 74.0, 38.0, false },
        { 14, "M8_CLR",  "M8 Clearance (Ø8.40)", "clearance", 8.40, 87.0, 38.0, false },

        { 15, "M3_HEX",  "M3 Nut Trap (5.50 AF)","hex",       5.50, 11.0, 16.0, true  },
        { 16, "M4_HEX",  "M4 Nut Trap (7.00 AF)","hex",       7.00, 24.5, 16.0, true  },
        { 17, "B_10MM",  "MR105 Bore (Ø10.00)",  "bearing",  10.00, 40.0, 16.0, false },
        { 18, "B_16MM",  "625 Bore (Ø16.00)",    "bearing",  16.00, 58.5, 16.0, false },
        { 19, "B_608",   "608 Bearing (Ø22.00)", "bearing",  22.00, 81.0, 16.0, false }
    };
    return kSpecs;
}

namespace {

Polygon make_circle_poly_ccw(double cx_mm, double cy_mm, double diam_mm, int segments = 64)
{
    const double r = 0.5 * diam_mm;
    Polygon p;
    p.points.reserve(segments);
    for (int i = 0; i < segments; ++i) {
        const double ang = (2.0 * PI * double(i)) / double(segments);
        p.points.emplace_back(scale_(cx_mm + r * std::cos(ang)), scale_(cy_mm + r * std::sin(ang)));
    }
    p.make_counter_clockwise();
    return p;
}

Polygon make_hex_across_flats_ccw(double cx_mm, double cy_mm, double af_mm)
{
    const double r_circ = af_mm / std::sqrt(3.0);
    Polygon p;
    p.points.reserve(6);
    for (int i = 0; i < 6; ++i) {
        const double ang = (PI / 6.0) + (PI / 3.0) * double(i);
        p.points.emplace_back(scale_(cx_mm + r_circ * std::cos(ang)), scale_(cy_mm + r_circ * std::sin(ang)));
    }
    p.make_counter_clockwise();
    return p;
}

Polygon make_rounded_rect_ccw(double x0, double y0, double x1, double y1, double r_corner)
{
    Polygon base({
        Point(scale_(x0 + r_corner), scale_(y0 + r_corner)),
        Point(scale_(x1 - r_corner), scale_(y0 + r_corner)),
        Point(scale_(x1 - r_corner), scale_(y1 - r_corner)),
        Point(scale_(x0 + r_corner), scale_(y1 - r_corner))
    });
    Polygons grown = offset(base, float(scale_(r_corner)), jtRound, scale_(0.05));
    if (!grown.empty()) {
        grown.front().make_counter_clockwise();
        return grown.front();
    }
    Polygon rect({
        Point(scale_(x0), scale_(y0)),
        Point(scale_(x1), scale_(y0)),
        Point(scale_(x1), scale_(y1)),
        Point(scale_(x0), scale_(y1))
    });
    rect.make_counter_clockwise();
    return rect;
}

indexed_triangle_set extrude_expolygons_z(const ExPolygons &expolys, double z0, double z1)
{
    indexed_triangle_set its;
    auto append_wall_ring = [&its, z0, z1](const Polygon &ring) {
        // For CCW outer contours, outward wall normal points right of edge -> quad (p0,z0)-(p1,z0)-(p1,z1)-(p0,z1).
        // For CW hole contours, ring points run CW so the same winding points inward into the hole!
        const size_t n = ring.points.size();
        for (size_t i = 0; i < n; ++i) {
            const Point &a = ring.points[i];
            const Point &b = ring.points[(i + 1) % n];
            const Vec3f a0(float(unscale<double>(a.x())), float(unscale<double>(a.y())), float(z0));
            const Vec3f b0(float(unscale<double>(b.x())), float(unscale<double>(b.y())), float(z0));
            const Vec3f b1(float(unscale<double>(b.x())), float(unscale<double>(b.y())), float(z1));
            const Vec3f a1(float(unscale<double>(a.x())), float(unscale<double>(a.y())), float(z1));
            const int base = static_cast<int>(its.vertices.size());
            its.vertices.push_back(a0);
            its.vertices.push_back(b0);
            its.vertices.push_back(b1);
            its.vertices.push_back(a1);
            its.indices.emplace_back(base + 0, base + 1, base + 2);
            its.indices.emplace_back(base + 0, base + 2, base + 3);
        }
    };

    for (const ExPolygon &ex : expolys) {
        ExPolygon clean = ex;
        clean.contour.make_counter_clockwise();
        for (Polygon &h : clean.holes)
            h.make_clockwise();

        append_wall_ring(clean.contour);
        for (const Polygon &h : clean.holes)
            append_wall_ring(h);

        const std::vector<Vec3d> bot_tris = triangulate_expolygon_3d(clean, z0, NORMALS_DOWN);
        for (size_t i = 0; i + 2 < bot_tris.size(); i += 3) {
            const int base = static_cast<int>(its.vertices.size());
            its.vertices.push_back(bot_tris[i + 0].cast<float>());
            its.vertices.push_back(bot_tris[i + 1].cast<float>());
            its.vertices.push_back(bot_tris[i + 2].cast<float>());
            its.indices.emplace_back(base + 0, base + 1, base + 2);
        }

        const std::vector<Vec3d> top_tris = triangulate_expolygon_3d(clean, z1, NORMALS_UP);
        for (size_t i = 0; i + 2 < top_tris.size(); i += 3) {
            const int base = static_cast<int>(its.vertices.size());
            its.vertices.push_back(top_tris[i + 0].cast<float>());
            its.vertices.push_back(top_tris[i + 1].cast<float>());
            its.vertices.push_back(top_tris[i + 2].cast<float>());
            its.indices.emplace_back(base + 0, base + 1, base + 2);
        }
    }

    its_merge_vertices(its);
    return its;
}

} // namespace

TriangleMesh make_bolt_bearing_clearance_plate_mesh(double thickness_mm, bool include_bearings)
{
    const double h       = std::clamp(thickness_mm, 2.0, 20.0);
    const double plate_w = 96.0;
    const double y_min   = include_bearings ? 0.0 : 29.0;
    const double y_max   = 64.0;

    Polygons outer = { make_rounded_rect_ccw(0.0, y_min, plate_w, y_max, 3.0) };
    // Orientation corner notch at top-left (X=0, Y=y_max) so Row 1 / M2 side is unmistakable even after peeling off bed.
    Polygon corner_chamfer({
        Point(scale_(-1.0), scale_(y_max - 5.5)),
        Point(scale_(5.5),  scale_(y_max + 1.0)),
        Point(scale_(-1.0), scale_(y_max + 1.0))
    });
    outer = diff(outer, Polygons{ corner_chamfer });

    Polygons cutouts;
    for (const BoltBearingFeatureSpec &f : standard_bolt_bearing_features()) {
        if (!include_bearings && (f.category == "bearing" || f.category == "hex"))
            continue;
        if (f.is_hex)
            cutouts.push_back(make_hex_across_flats_ccw(f.center_x_mm, f.center_y_mm, f.nominal_mm));
        else
            cutouts.push_back(make_circle_poly_ccw(f.center_x_mm, f.center_y_mm, f.nominal_mm,
                                                  f.nominal_mm >= 12.0 ? 96 : 64));
    }

    const ExPolygons plate_2d = diff_ex(outer, cutouts);
    indexed_triangle_set its  = extrude_expolygons_z(plate_2d, 0.0, h);
    return TriangleMesh(std::move(its));
}

} // namespace Slic3r
