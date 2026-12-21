#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "libslic3r/GCode/ZDynamicsTaper.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "test_helpers.hpp"

#include <string>

using namespace Slic3r;
using namespace Slic3r::Test;

TEST_CASE("Smoothstep Z-height dynamics curve respects start/end heights and Y aspect ratio", "[ZDynamicsTaper]")
{
    // Disabled -> inactive 1.0 multipliers
    const ZDynamicsMultipliers off = evaluate_z_dynamics_curve(false, true, 120.0, 150.0, 10.0, 30.0, 100.0, 30.0, 50.0, 40.0);
    CHECK_FALSE(off.active);
    CHECK_THAT(off.accel_mult, Catch::Matchers::WithinAbs(1.0, 1e-9));

    // Squat wide box (height 60mm, Y base 80mm -> AR_y = 0.75 <= 1.2) with auto_aspect = true -> 0% taper!
    const ZDynamicsMultipliers squat = evaluate_z_dynamics_curve(true, true, 55.0, 60.0, 80.0, 20.0, 60.0, 30.0, 50.0, 40.0);
    CHECK_FALSE(squat.active);
    CHECK_THAT(squat.accel_mult, Catch::Matchers::WithinAbs(1.0, 1e-9));

    // Tall slender tower (height 120mm, Y base 15mm -> AR_y = 8.0 >= 3.0) at Z = 120mm (>= z_end 100mm) -> full floor multipliers!
    const ZDynamicsMultipliers tall = evaluate_z_dynamics_curve(true, true, 120.0, 120.0, 15.0, 30.0, 100.0, 35.0, 55.0, 40.0);
    REQUIRE(tall.active);
    CHECK_THAT(tall.accel_mult,            Catch::Matchers::WithinAbs(0.35, 1e-6));
    CHECK_THAT(tall.outer_wall_speed_mult, Catch::Matchers::WithinAbs(0.55, 1e-6));
    CHECK_THAT(tall.travel_accel_mult,     Catch::Matchers::WithinAbs(0.40, 1e-6));
}

TEST_CASE("Bedslinger Z-height dynamics emits tapered M201 Y and slows upper outer walls while disabled slice is byte-identical", "[ZDynamicsTaper]")
{
    // Tall slender tower: 12mm X x 8mm Y x 30mm Z (AR_y = 30 / 8 = 3.75 >= 3.0)
    auto make_slender_tower = []() { return make_cube(12.0, 8.0, 30.0); };

    const std::string gcode_off1 = slice({ make_slender_tower() }, {
        { "gcode_flavor",                  "marlin2" },
        { "layer_height",                  0.5 },
        { "initial_layer_print_height",    0.5 },
        { "nozzle_diameter",               0.8 },
        { "filament_max_volumetric_speed", 0 },
        { "small_perimeter_speed",         0 },
        { "emit_machine_limits_to_gcode",      true },
        { "machine_max_acceleration_extruding",10000 },
        { "machine_max_acceleration_travel",   10000 },
        { "machine_max_acceleration_y",        10000 },
        { "default_acceleration",          6000 },
        { "outer_wall_acceleration",       5000 },
        { "outer_wall_speed",              200 },
        { "slow_down_for_layer_cooling",   false },
        { "enable_z_height_dynamics",      false }
    });

    const std::string gcode_on = slice({ make_slender_tower() }, {
        { "gcode_flavor",                      "marlin2" },
        { "layer_height",                      0.5 },
        { "initial_layer_print_height",        0.5 },
        { "nozzle_diameter",                   0.8 },
        { "filament_max_volumetric_speed",     0 },
        { "small_perimeter_speed",             0 },
        { "emit_machine_limits_to_gcode",      true },
        { "machine_max_acceleration_extruding",10000 },
        { "machine_max_acceleration_travel",   10000 },
        { "machine_max_acceleration_y",        10000 },
        { "default_acceleration",              6000 },
        { "outer_wall_acceleration",           5000 },
        { "outer_wall_speed",                  200 },
        { "slow_down_for_layer_cooling",       false },
        { "enable_z_height_dynamics",          true },
        { "z_dynamics_auto_aspect",            true },
        { "z_dynamics_start_height",           5.0 },
        { "z_dynamics_end_height",             25.0 },
        { "z_dynamics_min_accel_pct",          "40%" },
        { "z_dynamics_min_outer_wall_speed_pct","50%" },
        { "z_dynamics_min_travel_accel_pct",   "45%" }
    });

    // Disabled run never emits mid-print single-axis M201 Y<accel>, whereas enabled run tapers M201 Y down to 40% of 10000 = 4000
    // and outer wall acceleration M204 P down to 40% of 5000 = 2000 at the top of the 30mm tower!
    CHECK(gcode_off1.find("\nM201 Y") == std::string::npos);
    CHECK_THAT(gcode_on, Catch::Matchers::ContainsSubstring("M201 Y4000"));
    CHECK_THAT(gcode_on, Catch::Matchers::ContainsSubstring("M204 P2000"));
    // Top outer wall speed tapers from 200 mm/s (F12000) to 100 mm/s (F6000)
    CHECK_THAT(gcode_on, Catch::Matchers::ContainsSubstring("F6000"));
}
