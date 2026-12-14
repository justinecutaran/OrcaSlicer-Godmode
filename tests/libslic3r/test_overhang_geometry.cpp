#include <catch2/catch_test_macros.hpp>

#include "libslic3r/AABBTreeLines.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/GCode/OverhangGeometry.hpp"
#include "libslic3r/Line.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Slic3r;

namespace {

constexpr double kPi = 3.14159265358979323846;

Polygon make_circle_poly(double cx, double cy, double r, size_t n, bool ccw = true)
{
    Polygon poly;
    poly.points.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const double ang = (ccw ? 1.0 : -1.0) * (2.0 * kPi * double(i) / double(n));
        poly.points.emplace_back(scaled<coord_t>(cx + r * std::cos(ang)),
                                 scaled<coord_t>(cy + r * std::sin(ang)));
    }
    return poly;
}

std::vector<Vec2d> make_circle_loop_mm(double cx, double cy, double r, size_t n, bool ccw = true)
{
    std::vector<Vec2d> pts;
    pts.reserve(n + 1);
    for (size_t i = 0; i <= n; ++i) {
        const double ang = (ccw ? 1.0 : -1.0) * (2.0 * kPi * double(i % n) / double(n));
        pts.emplace_back(cx + r * std::cos(ang), cy + r * std::sin(ang));
    }
    return pts;
}

AABBTreeLines::LinesDistancer<Linef3> make_distancer(const ExPolygons &expolys)
{
    std::vector<Linef3> lines;
    auto add_poly = [&lines](const Polygon &poly) {
        for (size_t i = 0; i < poly.points.size(); ++i) {
            const Point &a = poly.points[i];
            const Point &b = poly.points[(i + 1) % poly.points.size()];
            lines.emplace_back(Vec3d(unscale<double>(a.x()), unscale<double>(a.y()), 0.0),
                               Vec3d(unscale<double>(b.x()), unscale<double>(b.y()), 0.0));
        }
    };
    for (const ExPolygon &ep : expolys) {
        add_poly(ep.contour);
        for (const Polygon &h : ep.holes)
            add_poly(h);
    }
    return AABBTreeLines::LinesDistancer<Linef3>(std::move(lines));
}

} // namespace

TEST_CASE("Classifies straight, convex, and concave overhangs accurately", "[OverhangGeometry]")
{
    // Lower layer: hollow ring (outer radius 15 mm, inner hole radius 8 mm)
    ExPolygon lower_ring(make_circle_poly(0.0, 0.0, 15.0, 64, true));
    lower_ring.holes.push_back(make_circle_poly(0.0, 0.0, 8.0, 64, false));
    const auto distancer = make_distancer({lower_ring});

    SECTION("Convex overhang around outer circumference (male screw)") {
        // Upper layer expands outward to R = 15.3 mm (overhanging outward over R = 15.0 mm)
        const auto pts = make_circle_loop_mm(0.0, 0.0, 15.3, 64, true);
        const std::vector<float> overlaps(pts.size() - 1, 0.25f);
        const auto res = classify_polyline_overhang_geometry(pts, overlaps, false, distancer, 25.0, 25.0);
        REQUIRE(res.size() == pts.size());
        for (OverhangGeometryType t : res)
            REQUIRE(t == OverhangGeometryType::Convex);
    }

    SECTION("Concave overhang around internal bore (female thread)") {
        // Upper layer shrinks inward to R = 7.7 mm (overhanging inward into R = 8.0 mm hole)
        const auto pts = make_circle_loop_mm(0.0, 0.0, 7.7, 64, false);
        const std::vector<float> overlaps(pts.size() - 1, 0.25f);
        const auto res = classify_polyline_overhang_geometry(pts, overlaps, false, distancer, 25.0, 25.0);
        REQUIRE(res.size() == pts.size());
        for (OverhangGeometryType t : res)
            REQUIRE(t == OverhangGeometryType::Concave);
    }

    SECTION("Orientation invariance under reversed loop winding (overhang_reverse)") {
        const auto convex_cw  = make_circle_loop_mm(0.0, 0.0, 15.3, 64, false);
        const auto concave_ccw = make_circle_loop_mm(0.0, 0.0, 7.7, 64, true);
        const std::vector<float> overlaps(64, 0.20f);

        const auto res_convex  = classify_polyline_overhang_geometry(convex_cw, overlaps, false, distancer, 25.0, 25.0);
        const auto res_concave = classify_polyline_overhang_geometry(concave_ccw, overlaps, false, distancer, 25.0, 25.0);
        for (OverhangGeometryType t : res_convex)
            REQUIRE(t == OverhangGeometryType::Convex);
        for (OverhangGeometryType t : res_concave)
            REQUIRE(t == OverhangGeometryType::Concave);
    }

    SECTION("Straight overhanging ledge classifies as Straight") {
        Polygon lower_rect;
        lower_rect.points = {
            Point::new_scale(0.0, 0.0),
            Point::new_scale(20.0, 0.0),
            Point::new_scale(20.0, 10.0),
            Point::new_scale(0.0, 10.0),
        };
        const auto rect_distancer = make_distancer({ExPolygon(lower_rect)});

        // Open straight line overhanging y = 10.3 above the y = 10.0 edge
        const std::vector<Vec2d> straight_pts = {{0.0, 10.3}, {5.0, 10.3}, {10.0, 10.3}, {15.0, 10.3}, {20.0, 10.3}};
        const std::vector<float> overlaps(straight_pts.size() - 1, 0.20f);
        const auto res = classify_polyline_overhang_geometry(straight_pts, overlaps, false, rect_distancer, 25.0, 25.0);
        REQUIRE(res.size() == straight_pts.size());
        for (OverhangGeometryType t : res)
            REQUIRE(t == OverhangGeometryType::Straight);
    }

    SECTION("Large radius arc above max_radius_mm falls back to Straight") {
        ExPolygon large_disk(make_circle_poly(0.0, 0.0, 40.0, 128, true));
        const auto large_distancer = make_distancer({large_disk});

        const auto pts = make_circle_loop_mm(0.0, 0.0, 40.3, 128, true);
        const std::vector<float> overlaps(pts.size() - 1, 0.20f);
        // R = 40.3 mm > max_radius = 25.0 mm => Straight
        const auto res_straight = classify_polyline_overhang_geometry(pts, overlaps, false, large_distancer, 25.0, 25.0);
        for (OverhangGeometryType t : res_straight)
            REQUIRE(t == OverhangGeometryType::Straight);
        // R = 40.3 mm <= max_radius = 60.0 mm => Convex
        const auto res_convex = classify_polyline_overhang_geometry(pts, overlaps, false, large_distancer, 25.0, 60.0);
        for (OverhangGeometryType t : res_convex)
            REQUIRE(t == OverhangGeometryType::Convex);
    }

    SECTION("Respects overhang percentage threshold and erOverhangPerimeter override") {
        const auto pts = make_circle_loop_mm(0.0, 0.0, 7.7, 64, false);
        // overlap = 0.90 => 10% overhang < 25% threshold => None
        const std::vector<float> supported_overlaps(pts.size() - 1, 0.90f);
        const auto res_none = classify_polyline_overhang_geometry(pts, supported_overlaps, false, distancer, 25.0, 25.0);
        for (OverhangGeometryType t : res_none)
            REQUIRE(t == OverhangGeometryType::None);

        // Same overlaps but flagged as erOverhangPerimeter => always classified as Concave
        const auto res_ov = classify_polyline_overhang_geometry(pts, supported_overlaps, true, distancer, 25.0, 25.0);
        for (OverhangGeometryType t : res_ov)
            REQUIRE(t == OverhangGeometryType::Concave);
    }
}

TEST_CASE("Detects concave overhang islands separately from convex islands", "[OverhangGeometry]")
{
    // Lower layer: female bore (outer 15, inner 8) and male post (outer 7)
    ExPolygon lower_female(make_circle_poly(0.0, 0.0, 15.0, 64, true));
    lower_female.holes.push_back(make_circle_poly(0.0, 0.0, 8.0, 64, false));

    ExPolygon upper_female(make_circle_poly(0.0, 0.0, 15.0, 64, true));
    upper_female.holes.push_back(make_circle_poly(0.0, 0.0, 7.6, 64, false)); // shrinks inward by 0.4 mm

    ExPolygon lower_male(make_circle_poly(40.0, 0.0, 7.0, 64, true));
    ExPolygon upper_male(make_circle_poly(40.0, 0.0, 7.4, 64, true)); // expands outward by 0.4 mm

    const ExPolygons lower_slices = {lower_female, lower_male};

    REQUIRE(island_has_concave_overhang(upper_female, &lower_slices, 0.1, 25.0));
    REQUIRE_FALSE(island_has_concave_overhang(upper_male, &lower_slices, 0.1, 25.0));
}

TEST_CASE("Classifies outer-wall geometry independently of overhangs", "[OverhangGeometry][OuterWallGeometry]")
{
    // Current-layer vertical ring: outer radius 15 mm (convex), inner bore radius 8 mm (concave).
    ExPolygon ring(make_circle_poly(0.0, 0.0, 15.0, 64, true));
    ring.holes.push_back(make_circle_poly(0.0, 0.0, 8.0, 64, false));
    const auto distancer = make_distancer({ring});

    // External perimeter paths sit ~0.21 mm inside the solid boundary:
    // - Outer contour perimeter at R = 14.79 mm -> Convex (both CCW and CW)
    SECTION("Convex outer cylinder wall (invariant to reversal)") {
        const auto pts_ccw = make_circle_loop_mm(0.0, 0.0, 14.79, 64, true);
        const auto res_ccw = classify_polyline_wall_geometry(pts_ccw, distancer, 25.0);
        REQUIRE(res_ccw.size() == pts_ccw.size());
        for (OverhangGeometryType t : res_ccw)
            REQUIRE(t == OverhangGeometryType::Convex);

        std::vector<Vec2d> pts_cw(pts_ccw.rbegin(), pts_ccw.rend());
        const auto res_cw = classify_polyline_wall_geometry(pts_cw, distancer, 25.0);
        for (OverhangGeometryType t : res_cw)
            REQUIRE(t == OverhangGeometryType::Convex);
    }

    // - Inner bore perimeter at R = 8.21 mm -> Concave (both CW and CCW)
    SECTION("Concave internal bore wall (invariant to reversal)") {
        const auto pts_cw = make_circle_loop_mm(0.0, 0.0, 8.21, 64, false);
        const auto res_cw = classify_polyline_wall_geometry(pts_cw, distancer, 25.0);
        REQUIRE(res_cw.size() == pts_cw.size());
        for (OverhangGeometryType t : res_cw)
            REQUIRE(t == OverhangGeometryType::Concave);

        std::vector<Vec2d> pts_ccw(pts_cw.rbegin(), pts_cw.rend());
        const auto res_ccw = classify_polyline_wall_geometry(pts_ccw, distancer, 25.0);
        for (OverhangGeometryType t : res_ccw)
            REQUIRE(t == OverhangGeometryType::Concave);
    }

    // - Straight wall inset from rectangle -> Straight
    SECTION("Straight outer wall and max_radius_mm cutoff") {
        Polygon rect({
            Point(scaled<coord_t>(0.0),  scaled<coord_t>(0.0)),
            Point(scaled<coord_t>(20.0), scaled<coord_t>(0.0)),
            Point(scaled<coord_t>(20.0), scaled<coord_t>(10.0)),
            Point(scaled<coord_t>(0.0),  scaled<coord_t>(10.0)),
        });
        const auto rect_distancer = make_distancer({ExPolygon(rect)});
        const std::vector<Vec2d> straight_pts = {{1.0, 9.79}, {6.0, 9.79}, {12.0, 9.79}, {19.0, 9.79}};
        const auto res_straight = classify_polyline_wall_geometry(straight_pts, rect_distancer, 25.0);
        for (OverhangGeometryType t : res_straight)
            REQUIRE(t == OverhangGeometryType::Straight);

        // Tight max_radius_mm = 10.0 classifies R = 14.79 mm outer cylinder as Straight, but R = 8.21 mm bore as Concave.
        const auto outer_pts = make_circle_loop_mm(0.0, 0.0, 14.79, 64, true);
        const auto inner_pts = make_circle_loop_mm(0.0, 0.0, 8.21, 64, false);
        for (OverhangGeometryType t : classify_polyline_wall_geometry(outer_pts, distancer, 10.0))
            REQUIRE(t == OverhangGeometryType::Straight);
        for (OverhangGeometryType t : classify_polyline_wall_geometry(inner_pts, distancer, 10.0))
            REQUIRE(t == OverhangGeometryType::Concave);
    }
}
