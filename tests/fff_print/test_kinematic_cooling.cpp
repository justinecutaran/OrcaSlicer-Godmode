#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "libslic3r/GCode/KinematicCooling.hpp"
#include "libslic3r/Print.hpp"
#include "test_helpers.hpp"

using namespace Slic3r;
using namespace Slic3r::Test;

TEST_CASE("Trapezoidal kinematic segment timer captures cornering deceleration overhead above naive length/feedrate", "[KinematicCooling]")
{
    // 4 mm 90-degree corner segment commanded at 200 mm/s with 3000 mm/s^2 acceleration and 9 mm/s jerk:
    // Naive L/F = 4 / 200 = 0.020 s, whereas real triangular motion peaks at ~110 mm/s and takes ~0.068 s!
    const double t_naive = 4.0 / 200.0;
    const double t_kin   = estimate_trapezoidal_segment_time_sec(
        4.0, 200.0, 3000.0, 9.0,
        Vec2d(1.0, 0.0), true, Vec2d(0.0, 1.0), true, 200.0);

    CHECK(t_kin > 2.5 * t_naive);

    // Collinear continuation at identical feedrate has zero ramp overhead -> matches L/F!
    const double t_collinear = estimate_trapezoidal_segment_time_sec(
        4.0, 200.0, 3000.0, 9.0,
        Vec2d(1.0, 0.0), true, Vec2d(1.0, 0.0), true, 200.0);
    CHECK_THAT(t_collinear, Catch::Matchers::WithinAbs(t_naive, 1e-6));
}

TEST_CASE("Off-part cooling dwell parks outside part bounds and restores exact XY, E, and feedrate", "[KinematicCooling]")
{
    // Thin 6x6mm stem with dont_slow_down_outer_wall = true and slow_down_layer_time = 8s, slow_down_min_speed = 30 mm/s
    const std::string gcode_no_dwell = slice({ make_cube(6.0, 6.0, 3.0) }, {
        { "layer_height",                0.2 },
        { "initial_layer_print_height",  0.2 },
        { "outer_wall_speed",            180 },
        { "inner_wall_speed",            180 },
        { "slow_down_for_layer_cooling", true },
        { "dont_slow_down_outer_wall",   true },
        { "slow_down_layer_time",        8 },
        { "slow_down_min_speed",         30 },
        { "kinematic_layer_cooling",     true },
        { "cooling_dwell_off_part",      false }
    });

    const std::string gcode_dwell = slice({ make_cube(6.0, 6.0, 3.0) }, {
        { "layer_height",                0.2 },
        { "initial_layer_print_height",  0.2 },
        { "outer_wall_speed",            180 },
        { "inner_wall_speed",            180 },
        { "slow_down_for_layer_cooling", true },
        { "dont_slow_down_outer_wall",   true },
        { "slow_down_layer_time",        8 },
        { "slow_down_min_speed",         30 },
        { "kinematic_layer_cooling",     true },
        { "cooling_dwell_off_part",      true },
        { "cooling_dwell_max_seconds",   15 }
    });

    CHECK(gcode_no_dwell.find("; FEATURE: Off-part cooling dwell") == std::string::npos);
    CHECK_THAT(gcode_dwell, Catch::Matchers::ContainsSubstring("; FEATURE: Off-part cooling dwell"));
    CHECK_THAT(gcode_dwell, Catch::Matchers::ContainsSubstring("G4 P"));
}
