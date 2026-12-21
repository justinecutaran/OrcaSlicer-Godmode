#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/GCode/PreviewCaliperMath.hpp"

using namespace Slic3r;

TEST_CASE("Preview caliper computes exact perpendicular outer and inner spans on parallel walls", "[PreviewCaliper]")
{
    // Left vertical wall at centerline X = 0.25 (width 0.50 -> outer edge X = 0.00, inner edge X = 0.50), clicked at Y = 3.20
    ToolpathProbeSample a;
    a.valid        = true;
    a.pos_mm       = Vec3d(0.25, 3.20, 0.40);
    a.seg_start_mm = Vec3d(0.25, 0.25, 0.40);
    a.seg_end_mm   = Vec3d(0.25, 19.75, 0.40);
    a.width_mm     = 0.50;

    // Right vertical wall at centerline X = 19.75 (width 0.50 -> outer edge X = 20.00, inner edge X = 19.50), clicked at Y = 15.80
    ToolpathProbeSample b;
    b.valid        = true;
    b.pos_mm       = Vec3d(19.75, 15.80, 0.40);
    b.seg_start_mm = Vec3d(19.75, 19.75, 0.40);
    b.seg_end_mm   = Vec3d(19.75, 0.25, 0.40);
    b.width_mm     = 0.50;

    const WallToWallSpanResult res = compute_wall_to_wall_span(a, b);
    REQUIRE(res.valid);
    REQUIRE(res.has_parallel_perp);
    // Even though Y differs by 12.60 mm, perpendicular parallel-wall span recovers exact 19.50 / 20.00 / 19.00 mm!
    CHECK_THAT(res.perp_center_mm, Catch::Matchers::WithinAbs(19.50, 1e-6));
    CHECK_THAT(res.perp_outer_mm,  Catch::Matchers::WithinAbs(20.00, 1e-6));
    CHECK_THAT(res.perp_inner_mm,  Catch::Matchers::WithinAbs(19.00, 1e-6));
}

TEST_CASE("Layer A/B diff reports exact elephant-foot outer-wall deltas between layers 1 and 2", "[PreviewCaliper]")
{
    LayerEnvelopeSummary l1;
    l1.valid = true;
    l1.min_x = 0.225;
    l1.max_x = 19.775;
    l1.min_y = 0.225;
    l1.max_y = 19.775;

    LayerEnvelopeSummary l2;
    l2.valid = true;
    l2.min_x = 0.000;
    l2.max_x = 20.000;
    l2.min_y = 0.000;
    l2.max_y = 20.000;

    const LayerABDiffMetrics diff = compute_layer_ab_diff(l1, l2);
    REQUIRE(diff.valid);
    CHECK_THAT(diff.delta_span_x_mm, Catch::Matchers::WithinAbs(+0.450, 1e-6));
    CHECK_THAT(diff.delta_span_y_mm, Catch::Matchers::WithinAbs(+0.450, 1e-6));
    CHECK_THAT(diff.delta_min_x_mm,  Catch::Matchers::WithinAbs(-0.225, 1e-6));
    CHECK_THAT(diff.delta_max_x_mm,  Catch::Matchers::WithinAbs(+0.225, 1e-6));
}
