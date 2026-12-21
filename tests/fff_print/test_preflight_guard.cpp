#include <catch2/catch_test_macros.hpp>

#include "libslic3r/GCode/PreFlightGuard.hpp"

using namespace Slic3r;

namespace {

GCodeProcessorResult::MoveVertex make_extrude_mv(
    const Vec3f  &pos,
    unsigned int  layer_id,
    ExtrusionRole role,
    float         width,
    float         mm3_per_mm,
    float         feedrate_mm_s)
{
    GCodeProcessorResult::MoveVertex mv;
    mv.type            = EMoveType::Extrude;
    mv.position        = pos;
    mv.print_z         = pos.z();
    mv.layer_id        = layer_id;
    mv.extrusion_role  = role;
    mv.width           = width;
    mv.height          = 0.2f;
    mv.mm3_per_mm      = mm3_per_mm;
    mv.feedrate        = feedrate_mm_s;
    mv.actual_feedrate = feedrate_mm_s;
    mv.object_label_id = 0;
    return mv;
}

} // namespace

TEST_CASE("PreFlightGuard flags tall narrow Y-base bedslinger tip-over, tiny unbrimmed base, flow shocks, and double-stacked compensation", "[PreFlightGuard]")
{
    GCodeProcessorResult res;

    // Build a 120 mm tall slender tower on a 4 x 4 mm unbrimmed Y base with a 4x flow jump into outer wall on Layer 10
    for (unsigned int layer = 1; layer <= 60; ++layer) {
        const float z = layer * 2.0f;
        GCodeProcessorResult::MoveVertex tv;
        tv.type     = EMoveType::Travel;
        tv.position = Vec3f(100.0f, 100.0f, z);
        tv.layer_id = layer;
        res.moves.push_back(tv);

        // Inner perimeter at 3 mm^3/s (0.08 mm3/mm * 37.5 mm/s)
        res.moves.push_back(make_extrude_mv(Vec3f(104.0f, 100.0f, z), layer, erPerimeter, 0.42f, 0.08f, 37.5f));
        // Abrupt jump into erExternalPerimeter at 16 mm^3/s (0.08 mm3/mm * 200 mm/s = 4.27x!)
        res.moves.push_back(make_extrude_mv(Vec3f(104.0f, 104.0f, z), layer, erExternalPerimeter, 0.42f, 0.08f, 200.0f));
        res.moves.push_back(make_extrude_mv(Vec3f(100.0f, 104.0f, z), layer, erExternalPerimeter, 0.42f, 0.08f, 200.0f));
        res.moves.push_back(make_extrude_mv(Vec3f(100.0f, 100.0f, z), layer, erExternalPerimeter, 0.42f, 0.08f, 200.0f));
    }

    EffectiveSliceAuditReport audit;
    audit.warnings.push_back({ SliceAuditSeverity::Critical, "DOUBLE_STACK_POST_PROCESS", "Double-Stacked XY Compensation", "Legacy scale_xy.py stacked with native filament shrinkage." });

    const PreFlightReport rep = evaluate_preflight_guard(res, nullptr, &audit);
    REQUIRE(rep.analyzed);
    CHECK(rep.critical_count >= 2);
    CHECK(rep.worst_tipover_index > 5.0);
    CHECK(rep.worst_flow_jump_ratio > 4.0);

    bool found_tipover = false, found_tiny = false, found_flow = false, found_stack = false;
    for (const auto &iss : rep.issues) {
        if (iss.code == "BEDSLINGER_TIPOVER_RISK") {
            found_tipover = true;
            CHECK(iss.fix_action == PreFlightFixAction::EnableBrimAndZDynamics);
        }
        if (iss.code == "TINY_UNBRIMMED_FIRST_LAYER")
            found_tiny = true;
        if (iss.code == "OUTER_WALL_FLOW_SHOCK")
            found_flow = true;
        if (iss.code == "DOUBLE_STACK_POST_PROCESS") {
            found_stack = true;
            CHECK(iss.fix_action == PreFlightFixAction::RemoveLegacyPostProcess);
        }
    }
    CHECK(found_tipover);
    CHECK(found_tiny);
    CHECK(found_flow);
    CHECK(found_stack);
}

TEST_CASE("PreFlightGuard reports All Clear on squat wide-base part with smooth volumetric flow", "[PreFlightGuard]")
{
    GCodeProcessorResult res;
    for (unsigned int layer = 1; layer <= 10; ++layer) {
        const float z = layer * 0.2f;
        GCodeProcessorResult::MoveVertex tv;
        tv.type     = EMoveType::Travel;
        tv.position = Vec3f(80.0f, 80.0f, z);
        tv.layer_id = layer;
        res.moves.push_back(tv);

        res.moves.push_back(make_extrude_mv(Vec3f(120.0f, 80.0f, z), layer, erPerimeter, 0.42f, 0.084f, 120.0f));
        res.moves.push_back(make_extrude_mv(Vec3f(120.0f, 120.0f, z), layer, erExternalPerimeter, 0.42f, 0.084f, 100.0f));
    }

    const PreFlightReport rep = evaluate_preflight_guard(res, nullptr, nullptr);
    REQUIRE(rep.analyzed);
    CHECK(rep.issues.empty());
    CHECK(rep.critical_count == 0);
    CHECK(rep.warning_count == 0);
}
