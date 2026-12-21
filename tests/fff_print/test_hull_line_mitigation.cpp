#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "libslic3r/HullLineMitigation.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "test_helpers.hpp"

#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

TEST_CASE("Hull-line detector identifies floor-to-wall area drops and tapers smoothly without touching layer 0", "[HullLineMitigation]")
{
    // Layers 0..4 are solid 40x40 floor (1600 mm2), layers 5..11 are hollow 2mm walls (304 mm2 -> 81% drop at 4 -> 5)
    std::vector<double> areas = { 1600, 1600, 1600, 1600, 1600, 304, 304, 304, 304, 304, 304, 304 };
    const HullLineTransitionBand band = compute_hull_line_transitions(areas, 30.0, 4);

    REQUIRE(band.layer_factor.size() == areas.size());
    CHECK_THAT(band.layer_factor[0], Catch::Matchers::WithinAbs(0.0, 1e-9)); // Never touches first layer on bed!
    CHECK_THAT(band.layer_factor[4], Catch::Matchers::WithinAbs(1.0, 1e-6)); // Peak at top floor layer
    CHECK_THAT(band.layer_factor[5], Catch::Matchers::WithinAbs(1.0, 1e-6)); // Peak at first thin-wall layer
    CHECK(band.is_floor_side[4]);
    CHECK_FALSE(band.is_floor_side[5]);
    CHECK(band.layer_factor[3] > 0.1);
    CHECK(band.layer_factor[6] > 0.1);
    CHECK_THAT(band.layer_factor[9], Catch::Matchers::WithinAbs(0.0, 1e-9)); // Strictly zero far above transition
}

TEST_CASE("Hollow box floor-to-wall transition applies micro-XY offset, outer-wall speed blend, and cold-weld fan cap", "[HullLineMitigation]")
{
    // Build a 30x30x4mm hollow cup whose solid floor occupies Z = 0..1.2mm (6 layers at 0.2mm) and hollow cavity Z = 1.2..4.0mm
    auto build_cup = [](Model &model) {
        ModelObject *mo = model.add_object();
        mo->add_volume(make_cube(30.0, 30.0, 4.0));
        TriangleMesh cavity = make_cube(24.0, 24.0, 4.0);
        cavity.translate(3.0f, 3.0f, 1.2f);
        mo->add_volume(std::move(cavity), ModelVolumeType::NEGATIVE_VOLUME);
        mo->add_instance()->set_offset(Vec3d(100.0, 100.0, 0.0));
    };

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height",                     0.2 },
        { "initial_layer_print_height",       0.2 },
        { "filament_max_volumetric_speed",    0 },
        { "small_perimeter_speed",            0 },
        { "slow_down_for_layer_cooling",      false },
        { "outer_wall_speed",                 200 },
        { "fan_min_speed",                    100 },
        { "fan_max_speed",                    100 },
        { "close_fan_the_first_x_layers",     1 },
        { "enable_hull_line_mitigation",      true },
        { "hull_line_area_drop_pct",          "30%" },
        { "hull_line_transition_layers",      4 },
        { "hull_line_xy_compensation_mm",    -0.05 },
        { "hull_line_outer_wall_speed_cap_pct","60%" },
        { "hull_line_fan_cap_pct",            "50%" }
    });

    Model model;
    build_cup(model);
    Print print;
    print.apply(model, cfg);
    const std::string gcode = Test::gcode(print);

    REQUIRE(print.objects().size() == 1);
    const PrintObject &po = *print.objects().front();
    // Floor top is layer 5 (Z=1.2), first hollow wall layer is layer 6 (Z=1.4)
    REQUIRE(po.layer_count() >= 15);
    CHECK_THAT(double(po.get_layer(5)->hull_line_factor), Catch::Matchers::WithinAbs(1.0, 1e-4));
    CHECK_THAT(double(po.get_layer(6)->hull_line_factor), Catch::Matchers::WithinAbs(1.0, 1e-4));
    CHECK_THAT(double(po.get_layer(14)->hull_line_factor), Catch::Matchers::WithinAbs(0.0, 1e-6));

    // Floor layer 5 outer slice span is inset by 2 * (-0.05) = -0.10mm -> 29.90mm, while upper wall layer 14 stays 30.00mm!
    const double span_floor = unscale<double>(get_extents(po.get_layer(5)->regions().front()->slices.surfaces).size().x());
    const double span_upper = unscale<double>(get_extents(po.get_layer(14)->regions().front()->slices.surfaces).size().x());
    CHECK_THAT(span_upper - span_floor, Catch::Matchers::WithinAbs(0.10, 0.01));

    // Transition layers emit blended 60% outer-wall speed (120 mm/s = F7200) and 50% cold-weld fan cap (M106 S128 / S127)
    CHECK_THAT(gcode, Catch::Matchers::ContainsSubstring("F7200"));
    const bool has_capped_fan = (gcode.find("M106 S128") != std::string::npos) || (gcode.find("M106 S127") != std::string::npos);
    CHECK(has_capped_fan);
}
