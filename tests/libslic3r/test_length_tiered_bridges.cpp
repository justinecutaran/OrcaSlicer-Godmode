#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/BridgeTierPartition.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/Surface.hpp"
#include "libslic3r/libslic3r.h"

#include <cmath>
#include <utility>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

Polygon make_rect_ccw(double x0, double y0, double x1, double y1)
{
    Polygon p;
    p.points = {
        { coord_t(scale_(x0)), coord_t(scale_(y0)) },
        { coord_t(scale_(x1)), coord_t(scale_(y0)) },
        { coord_t(scale_(x1)), coord_t(scale_(y1)) },
        { coord_t(scale_(x0)), coord_t(scale_(y1)) },
    };
    return p;
}

double area_mm2(const ExPolygons &exps)
{
    return area(exps) * SCALING_FACTOR * SCALING_FACTOR;
}

} // namespace

TEST_CASE("Mixed-length L-shaped bridge splits cleanly into short and long fragments", "[LengthTieredBridges]")
{
    // Stepped L-shaped bridge:
    //   y in [0, 8]:  x in [0, 4]   -> 4 mm span (Short, tier 0)
    //   y in [8, 18]: x in [0, 30]  -> 30 mm span (Long, tier 2)
    const ExPolygons combined = union_safety_offset_ex(Polygons{
        make_rect_ccw(0.0, 0.0, 4.0, 8.0),
        make_rect_ccw(0.0, 8.0, 30.0, 18.0)
    });
    REQUIRE(combined.size() == 1);
    const double orig_area = combined.front().area() * SCALING_FACTOR * SCALING_FACTOR;

    BridgeTierPartitionParams params;
    params.short_max_mm      = 5.0;
    params.medium_max_mm     = 20.0;
    params.scan_spacing_mm   = 0.45;
    params.min_band_width_mm = 0.90;
    params.hysteresis_mm     = 0.35;

    const std::vector<TieredBridgeFragment> frags = partition_bridge_by_span_length(combined.front(), 0.0, params);
    REQUIRE(frags.size() == 2);

    bool found_short = false;
    bool found_long  = false;
    ExPolygons frag_exps;
    double sum_area = 0.0;
    for (const TieredBridgeFragment &f : frags) {
        REQUIRE(!f.expolygon.empty());
        const double fa = f.expolygon.area() * SCALING_FACTOR * SCALING_FACTOR;
        sum_area += fa;
        frag_exps.push_back(f.expolygon);
        if (f.tier == 0) {
            found_short = true;
            REQUIRE_THAT(double(f.median_span_mm), WithinAbs(4.0, 0.25));
            REQUIRE_THAT(fa, WithinAbs(4.0 * 8.0, 2.5));
        } else if (f.tier == 2) {
            found_long = true;
            REQUIRE_THAT(double(f.median_span_mm), WithinAbs(30.0, 0.25));
            REQUIRE_THAT(fa, WithinAbs(30.0 * 10.0, 10.0));
        }
    }
    REQUIRE(found_short);
    REQUIRE(found_long);

    // Coverage invariant: sum of areas and union area match original within < 0.5% (zero gaps, zero overlap).
    REQUIRE_THAT(sum_area, WithinRel(orig_area, 0.005));
    const ExPolygons reunited = union_ex(frag_exps);
    REQUIRE_THAT(area_mm2(reunited), WithinRel(orig_area, 0.005));
    const ExPolygons overlap = intersection_ex(ExPolygons{ frags[0].expolygon }, ExPolygons{ frags[1].expolygon });
    REQUIRE(area_mm2(overlap) < 0.01);
}

TEST_CASE("Uniform medium-span rectangular bridge stays intact without splitting", "[LengthTieredBridges]")
{
    const ExPolygon uniform_bridge(make_rect_ccw(0.0, 0.0, 12.0, 10.0));

    BridgeTierPartitionParams params;
    params.short_max_mm  = 5.0;
    params.medium_max_mm = 20.0;

    const std::vector<TieredBridgeFragment> frags = partition_bridge_by_span_length(uniform_bridge, 0.0, params);
    REQUIRE(frags.size() == 1);
    REQUIRE(frags[0].tier == 1);
    REQUIRE_THAT(double(frags[0].median_span_mm), WithinAbs(12.0, 0.1));
    REQUIRE(frags[0].expolygon.contour.points == uniform_bridge.contour.points);
}

TEST_CASE("Rotated mixed-length bridge splits accurately along bridge angle", "[LengthTieredBridges]")
{
    ExPolygons combined = union_safety_offset_ex(Polygons{
        make_rect_ccw(0.0, 0.0, 4.0, 8.0),
        make_rect_ccw(0.0, 8.0, 28.0, 18.0)
    });
    REQUIRE(combined.size() == 1);
    const double angle_rad = PI / 4.0;
    combined.front().rotate(angle_rad);
    const double orig_area = combined.front().area() * SCALING_FACTOR * SCALING_FACTOR;

    BridgeTierPartitionParams params;
    params.short_max_mm  = 5.0;
    params.medium_max_mm = 20.0;

    const std::vector<TieredBridgeFragment> frags = partition_bridge_by_span_length(combined.front(), angle_rad, params);
    REQUIRE(frags.size() == 2);

    ExPolygons frag_exps;
    for (const TieredBridgeFragment &f : frags)
        frag_exps.push_back(f.expolygon);
    REQUIRE_THAT(area_mm2(union_ex(frag_exps)), WithinRel(orig_area, 0.005));
}

TEST_CASE("Surface and ExtrusionPath preserve bridge_tier across all copy and move operations", "[LengthTieredBridges]")
{
    ExPolygon rect(make_rect_ccw(0.0, 0.0, 5.0, 5.0));

    Surface s1(stBottomBridge, rect);
    s1.bridge_tier = 2;
    Surface s2(s1);
    REQUIRE(s2.bridge_tier == 2);
    Surface s3(s1, rect);
    REQUIRE(s3.bridge_tier == 2);
    Surface s4(s1, ExPolygon(rect));
    REQUIRE(s4.bridge_tier == 2);
    Surface s5;
    s5 = s1;
    REQUIRE(s5.bridge_tier == 2);
    Surface s6(std::move(s2));
    REQUIRE(s6.bridge_tier == 2);
    Surface s7;
    s7 = std::move(s3);
    REQUIRE(s7.bridge_tier == 2);

    ExtrusionPath p1(erBridgeInfill, 0.1, 0.4f, 0.2f);
    p1.bridge_tier = 1;
    p1.polyline.points = { Point3(0, 0, 0), Point3(coord_t(scale_(10.0)), coord_t(0), coord_t(0)) };

    ExtrusionPath p2(p1);
    REQUIRE(p2.bridge_tier == 1);
    ExtrusionPath p3(p1.polyline, p1);
    REQUIRE(p3.bridge_tier == 1);
    ExtrusionPath p4(Polyline3(p1.polyline), p1);
    REQUIRE(p4.bridge_tier == 1);
    ExtrusionPath p5;
    p5 = p1;
    REQUIRE(p5.bridge_tier == 1);
    ExtrusionPath p6(std::move(p2));
    REQUIRE(p6.bridge_tier == 1);
    ExtrusionPath p7;
    p7 = std::move(p3);
    REQUIRE(p7.bridge_tier == 1);
}
