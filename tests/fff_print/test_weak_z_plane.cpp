#include <catch2/catch_test_macros.hpp>

#include "libslic3r/GCode/WeakZPlaneAnalyzer.hpp"

using namespace Slic3r;

namespace {

void append_square_layer(
    GCodeProcessorResult &res,
    unsigned int          layer_id,
    float                 z_mm,
    float                 half_span_mm,
    float                 layer_duration_sec,
    float                 fan_pct,
    const Vec2f          &seam_xy)
{
    GCodeProcessorResult::MoveVertex sv;
    sv.type     = EMoveType::Seam;
    sv.position = Vec3f(seam_xy.x(), seam_xy.y(), z_mm);
    sv.layer_id = layer_id;
    sv.print_z  = z_mm;
    res.moves.push_back(sv);

    const Vec2f pts[5] = {
        Vec2f(100.f - half_span_mm, 100.f - half_span_mm),
        Vec2f(100.f + half_span_mm, 100.f - half_span_mm),
        Vec2f(100.f + half_span_mm, 100.f + half_span_mm),
        Vec2f(100.f - half_span_mm, 100.f + half_span_mm),
        Vec2f(100.f - half_span_mm, 100.f - half_span_mm)
    };

    GCodeProcessorResult::MoveVertex tv;
    tv.type     = EMoveType::Travel;
    tv.position = Vec3f(pts[0].x(), pts[0].y(), z_mm);
    tv.layer_id = layer_id;
    res.moves.push_back(tv);

    for (int i = 1; i <= 4; ++i) {
        GCodeProcessorResult::MoveVertex mv;
        mv.type            = EMoveType::Extrude;
        mv.extrusion_role  = erExternalPerimeter;
        mv.position        = Vec3f(pts[i].x(), pts[i].y(), z_mm);
        mv.print_z         = z_mm;
        mv.layer_id        = layer_id;
        mv.width           = 0.45f;
        mv.height          = 0.2f;
        mv.mm3_per_mm      = 0.09f;
        mv.feedrate        = 120.f;
        mv.actual_feedrate = 120.f;
        mv.fan_speed       = fan_pct;
        mv.layer_duration  = layer_duration_sec;
        res.moves.push_back(mv);
    }
}

} // namespace

TEST_CASE("WeakZPlaneAnalyzer detects abrupt cross-section bottleneck, cold-weld plane, and aligned thin seam stack", "[WeakZPlane]")
{
    GCodeProcessorResult res;

    // Layers 1..8: wide 40x40mm cooled floor (45s layer duration, staggered seams)
    for (unsigned int l = 1; l <= 8; ++l) {
        append_square_layer(res, l, l * 0.2f, 20.0f, 45.0f, 95.0f, Vec2f(80.0f + (l % 3) * 8.0f, 80.0f));
    }
    // Layers 9..16: abrupt drop to slender 6x6mm stem with 100% fan and stacked seams at (97, 97)!
    for (unsigned int l = 9; l <= 16; ++l) {
        append_square_layer(res, l, l * 0.2f, 3.0f, 10.0f, 100.0f, Vec2f(97.0f, 97.0f));
    }

    const WeakZPlaneReport rep = analyze_weak_z_planes(res);
    REQUIRE(rep.analyzed);
    REQUIRE(rep.layers.size() == 16);
    CHECK(rep.max_risk > 0.65f);
    CHECK_FALSE(rep.bands.empty());

    // Layer 9 (index 8) experiences both an abrupt cross-section neck drop AND a cold-weld substrate transition!
    CHECK(rep.layers[8].neck_risk > 0.5f);
    CHECK(rep.layers[8].cold_weld_risk > 0.5f);

    // Upper thin stem layers experience aligned seam stacking!
    CHECK(rep.layers[12].seam_stack_risk > 0.4f);

    // Verify actionable reinforcement band spans across the transition Z = 1.8 mm
    bool covers_transition = false;
    for (const WeakZBand &b : rep.bands) {
        if (b.z_low_mm <= 1.8 && b.z_high_mm >= 1.8) {
            covers_transition = true;
            CHECK(b.extra_wall_loops >= 1);
            CHECK(b.enable_stagger_perimeters);
        }
    }
    CHECK(covers_transition);
}
