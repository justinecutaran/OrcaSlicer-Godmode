#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/GCode/SpiralVase.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PlateModifierHost.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/libslic3r.h"
#include "test_helpers.hpp"

using namespace Slic3r;

namespace {

// The extrusion moves of `gcode`.
std::vector<GCodeReader::GCodeLine> extrusions(const PrintConfig &config, const std::string &gcode)
{
    std::vector<GCodeReader::GCodeLine> out;
    GCodeReader reader;
    reader.apply_config(config);
    reader.parse_buffer(gcode, [&out](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        if (line.extruding(self))
            out.push_back(line);
    });
    return out;
}

struct LayerZStats
{
    size_t extrusions      { 0 };
    size_t z_increases     { 0 };
    size_t z_decreases     { 0 };
    double min_z           { 1e9 };
    double max_z           { -1e9 };
    double min_x           { 1e9 };
    double min_y           { 1e9 };
};

std::map<int, LayerZStats> analyze_gcode_layers(const DynamicPrintConfig &cfg, const std::string &gcode)
{
    GCodeReader reader;
    PrintConfig pc;
    pc.apply(cfg, true);
    reader.apply_config(pc);

    std::map<int, LayerZStats> by_layer;
    int current_layer = -1;
    double prev_z = -1.0;

    reader.parse_buffer(gcode, [&](GCodeReader &r, const GCodeReader::GCodeLine &line) {
        const std::string &raw = line.raw();
        if (raw.find(";LAYER_CHANGE") != std::string::npos) {
            ++current_layer;
            prev_z = -1.0;
            return;
        }
        if (current_layer >= 0 && line.cmd_is("G1") && line.extruding(r) && line.dist_XY(r) > 1e-4) {
            const double z = double(line.new_Z(r));
            const double x = double(line.new_X(r));
            const double y = double(line.new_Y(r));
            LayerZStats &st = by_layer[current_layer];
            ++st.extrusions;
            st.min_z = std::min(st.min_z, z);
            st.max_z = std::max(st.max_z, z);
            st.min_x = std::min(st.min_x, x);
            st.min_y = std::min(st.min_y, y);
            if (prev_z >= 0.0) {
                if (z > prev_z + 1e-4)
                    ++st.z_increases;
                else if (z < prev_z - 1e-4)
                    ++st.z_decreases;
            }
            prev_z = z;
        }
    });
    return by_layer;
}

bool has_spiral_warning(const Print &print, std::string *out_message = nullptr)
{
    const auto state = print.step_state_with_warnings(psGCodeExport);
    for (const auto &w : state.warnings) {
        if (w.message_id == PrintStateBase::SlicingSpiralVaseWarning) {
            if (out_message != nullptr)
                *out_message = w.message;
            return true;
        }
    }
    return false;
}

DynamicPrintConfig base_spiral_vase_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "spiral_mode",                true },
        { "wall_loops",                 1 },
        { "top_shell_layers",           0 },
        { "bottom_shell_layers",        2 },
        { "bottom_shell_thickness",     0.0 },
        { "sparse_infill_density",      "0%" },
        { "brim_type",                  "no_brim" },
        { "skirt_loops",                0 },
        { "layer_height",               0.2 },
        { "initial_layer_print_height", 0.2 },
        { "use_relative_e_distances",   true },
        { "enable_arc_fitting",         false },
    });
    return cfg;
}

} // namespace

TEST_CASE("Spiral vase keeps the selected coordinate and extrusion precision", "[SpiralVase][Regression]")
{
    const bool high_precision = GENERATE(false, true);
    CAPTURE(high_precision);
    PrintConfig config;
    config.high_precision_gcode.value        = high_precision;
    config.use_relative_e_distances.value    = true;
    config.spiral_mode_smooth.value          = false;
    config.spiral_starting_flow_ratio.value  = 0.5;
    config.spiral_finishing_flow_ratio.value = 0.5;
    config.resolution.value                  = 0.001;

    SpiralVase vase(config);
    vase.process_layer("G1 X0 Y0 Z0.2\n", false);

    // The first spiral layer ramps Z up from 0.2 and the flow up from half. A third of the way along,
    // Z is 0.2 + 0.02 / 3 and E is 0.001234 * (0.5 + 0.5 / 3).
    vase.enable(true);
    const std::vector<GCodeReader::GCodeLine> first = extrusions(config,
        vase.process_layer("G1 Z0.22\nG1 X1 Y0 E0.001234 F3600\nG1 X1 Y2 E0.002468\n", false));
    REQUIRE(first.size() == 2);
    CHECK_THAT(first.front().precise_value(Z), Catch::Matchers::WithinAbs(high_precision ? 0.2067 : 0.207, 1e-9));
    CHECK_THAT(first.front().precise_value(E), Catch::Matchers::WithinAbs(high_precision ? 0.000823 : 0.00082, 1e-9));

    // The last layer is followed by a copy of its moves whose flow ramps down to half.
    // Halfway along, E is 0.001236 * (0.5 + 0.5 * 0.5).
    vase.enable(true);
    const std::vector<GCodeReader::GCodeLine> last = extrusions(config,
        vase.process_layer("G1 Z0.24\nG1 X1 Y0 E0.001236\nG1 X1 Y2 E0.002468\n", true));
    REQUIRE(last.size() == 4);
    CHECK_THAT(last[2].precise_value(E), Catch::Matchers::WithinAbs(high_precision ? 0.000927 : 0.00093, 1e-9));
}

TEST_CASE("Spiral vase reaches full layer Z when tiny segments are filtered out", "[SpiralVase][Regression]")
{
    PrintConfig config;
    config.high_precision_gcode.value     = true;
    config.use_relative_e_distances.value = true;
    config.spiral_mode_smooth.value       = false;
    config.resolution.value               = 0.05; // min_segment_length = 0.1

    SpiralVase vase(config);
    vase.process_layer("G1 X0 Y0 Z0.2\n", false);
    vase.enable(true);

    // Include several sub-resolution moves (< 0.1 mm) plus two real moves (length 1.0 each).
    const std::string layer_gcode =
        "G1 Z0.4\n"
        "G1 X0.05 Y0 E0.001 F3600\n"
        "G1 X0.08 Y0 E0.001\n"
        "G1 X1.08 Y0 E0.02\n"
        "G1 X1.08 Y1.0 E0.02\n";
    const auto lines = extrusions(config, vase.process_layer(layer_gcode, false));
    REQUIRE(lines.size() == 2);
    CHECK_THAT(lines.back().precise_value(Z), Catch::Matchers::WithinAbs(0.4, 1e-4));
}

TEST_CASE("Smooth spiral preserves coordinates on axis-aligned moves and duplicate vertices", "[SpiralVase][Regression]")
{
    PrintConfig config;
    config.high_precision_gcode.value     = true;
    config.use_relative_e_distances.value = true;
    config.spiral_mode_smooth.value       = true;
    config.resolution.value               = 0.001;

    SpiralVase vase(config);
    vase.set_max_xy_smoothing(1.0f);
    vase.process_layer("G1 X100 Y100 Z0.2\n", false);

    // Layer 1 has axis-aligned moves (omitting unchanged X or Y) around (100..110, 100..110).
    vase.enable(true);
    const std::string layer1 =
        "G1 Z0.4\n"
        "G1 X110 E0.1 F3600\n"
        "G1 Y110 E0.1\n"
        "G1 X100 E0.1\n"
        "G1 Y100 E0.1\n";
    const auto l1 = extrusions(config, vase.process_layer(layer1, false));
    REQUIRE(l1.size() == 4);

    // Layer 2 runs smooth_spiral against layer 1; coordinates must stay near 100..110 (never jump to 0 or NaN).
    vase.enable(true);
    const std::string layer2 =
        "G1 Z0.6\n"
        "G1 X110 E0.1\n"
        "G1 Y110 E0.1\n"
        "G1 X100 E0.1\n"
        "G1 Y100 E0.1\n";
    const auto l2 = extrusions(config, vase.process_layer(layer2, false));
    REQUIRE(l2.size() == 4);
    for (const auto &line : l2) {
        if (line.has(X)) {
            CHECK(std::isfinite(line.x()));
            CHECK(line.x() >= 99.0f);
            CHECK(line.x() <= 111.0f);
        }
        if (line.has(Y)) {
            CHECK(std::isfinite(line.y()));
            CHECK(line.y() >= 99.0f);
            CHECK(line.y() <= 111.0f);
        }
    }
}

TEST_CASE("Single-wall spiral vase cube ramps Z monotonically on mid-height layers", "[SpiralVase][Regression]")
{
    const DynamicPrintConfig cfg = base_spiral_vase_config();
    Print print;
    Model model;
    Test::init_print({ Test::cube(20) }, print, model, cfg);

    const std::string gcode = Test::gcode(print);
    REQUIRE(!gcode.empty());
    CHECK(!has_spiral_warning(print));

    const auto stats = analyze_gcode_layers(cfg, gcode);
    REQUIRE(stats.size() >= 10);
    // Mid-height layers (above bottom_shell_layers=2, below last transition_out layer) must ramp Z.
    for (int l = 3; l <= 15; ++l) {
        REQUIRE(stats.count(l) == 1);
        CHECK(stats.at(l).z_increases >= 3);
        CHECK(stats.at(l).z_decreases == 0);
        CHECK_THAT(stats.at(l).max_z - stats.at(l).min_z, Catch::Matchers::WithinAbs(0.2, 0.08));
    }
}

TEST_CASE("Spiral vase normalizes incompatible wall, infill, top, support, and object overrides", "[SpiralVase]")
{
    DynamicPrintConfig cfg = base_spiral_vase_config();
    cfg.set_deserialize_strict({
        { "wall_loops",             3 },
        { "top_shell_layers",       4 },
        { "sparse_infill_density",  "20%" },
        { "enable_support",         true },
        { "enforce_support_layers", 3 },
        { "detect_thin_wall",       true },
        { "alternate_extra_wall",   true },
        { "skirt_height",           50 }, // stale skirt_height with skirt_loops=0 must not block spiral
        { "skirt_loops",            0 },
    });

    // Also attach incompatible object-level overrides that used to bypass normalize_fdm_1().
    const std::vector<std::vector<ConfigBase::SetDeserializeItem>> obj_overrides = {
        {
            { "wall_loops",            4 },
            { "top_shell_layers",      5 },
            { "sparse_infill_density", "25%" },
            { "enable_support",        true },
            { "detect_thin_wall",      true },
        }
    };

    Print print;
    Model model;
    Test::init_print({ Test::cube(20) }, print, model, cfg, &obj_overrides);

    const std::string gcode = Test::gcode(print);
    REQUIRE(!gcode.empty());
    CHECK(!has_spiral_warning(print));

    const auto stats = analyze_gcode_layers(cfg, gcode);
    REQUIRE(stats.count(5) == 1);
    CHECK(stats.at(5).z_increases >= 3);
    CHECK(stats.at(5).z_decreases == 0);
}

TEST_CASE("Plate spiral_mode wins over conflicting PlateModifierHost overrides and ignores stale sync keys", "[SpiralVase]")
{
    DynamicPrintConfig base_cfg = base_spiral_vase_config();
    base_cfg.set_deserialize_strict({
        { "spiral_mode",           false },
        { "wall_loops",            2 },
        { "top_shell_layers",      3 },
        { "sparse_infill_density", "15%" },
    });

    SECTION("Plate spiral_mode=true overrides conflicting plate-host walls/infill/top/supports") {
        PlateModifierHost host;
        host.config().set_key_value("wall_loops",            new ConfigOptionInt(4));
        host.config().set_key_value("top_shell_layers",      new ConfigOptionInt(5));
        host.config().set_key_value("sparse_infill_density", new ConfigOptionPercent(25));
        host.config().set_key_value("enable_support",        new ConfigOptionBool(true));

        DynamicPrintConfig plate_cfg;
        plate_cfg.set_key_value("spiral_mode", new ConfigOptionBool(true));

        DynamicPrintConfig composed = base_cfg;
        host.apply_to_config(composed, plate_cfg);

        CHECK(composed.opt_bool("spiral_mode") == true);
        CHECK(composed.opt_int("wall_loops") == 1);
        CHECK(composed.opt_int("top_shell_layers") == 0);
        CHECK(composed.option<ConfigOptionPercent>("sparse_infill_density")->value == 0.);
        CHECK(composed.opt_bool("enable_support") == false);

        Print print;
        Model model;
        Test::init_print({ Test::cube(20) }, print, model, composed);
        const std::string gcode = Test::gcode(print);
        CHECK(!has_spiral_warning(print));
        const auto stats = analyze_gcode_layers(composed, gcode);
        REQUIRE(stats.count(5) == 1);
        CHECK(stats.at(5).z_increases >= 3);
    }

    SECTION("Stale spiral_mode in plate host does not leak when plate uses global setting") {
        PlateModifierHost host;
        host.config().set_key_value("spiral_mode", new ConfigOptionBool(true));
        host.config().set_key_value("wall_loops",  new ConfigOptionInt(3));

        DynamicPrintConfig empty_plate_cfg; // "Same as Global"
        DynamicPrintConfig composed = base_cfg;
        host.apply_to_config(composed, empty_plate_cfg);

        CHECK(composed.opt_bool("spiral_mode") == false);
        CHECK(composed.opt_int("wall_loops") == 3);
    }
}

TEST_CASE("Spiral vase brim bonding interaction and non-silent Stage B warnings", "[SpiralVase]")
{
    SECTION("brim_bonding_height == 0 matches stock brim_height gating") {
        DynamicPrintConfig cfg = base_spiral_vase_config();
        cfg.set_deserialize_strict({
            { "bottom_shell_layers", 1 },
            { "brim_type",           "outer_only" },
            { "brim_width",          5.0 },
            { "brim_height",         1 },
            { "brim_bonding_height", 0 },
        });
        Print print;
        Model model;
        Test::init_print({ Test::cube(20) }, print, model, cfg);
        const std::string gcode = Test::gcode(print);
        CHECK(!has_spiral_warning(print));
        const auto stats = analyze_gcode_layers(cfg, gcode);
        REQUIRE(stats.count(2) == 1);
        CHECK(stats.at(2).z_increases >= 3);
    }

    SECTION("brim_bonding_height > model height emits a visible spiral diagnostic warning instead of failing silently") {
        DynamicPrintConfig cfg = base_spiral_vase_config();
        cfg.set_deserialize_strict({
            { "bottom_shell_layers", 1 },
            { "brim_type",           "outer_only" },
            { "brim_width",          5.0 },
            { "brim_height",         1 },
            { "brim_bonding_height", 50 }, // 50 layers > 20 layers of a 4 mm cube
        });
        Print print;
        Model model;
        Test::init_print({ make_cube(20, 20, 4) }, print, model, cfg);
        const std::string gcode = Test::gcode(print);
        REQUIRE(!gcode.empty());
        std::string msg;
        CHECK(has_spiral_warning(print, &msg));
        CHECK(msg.find("brim height=50") != std::string::npos);
    }

    SECTION("Infinite skirt / draft shield emits a visible spiral diagnostic warning") {
        DynamicPrintConfig cfg = base_spiral_vase_config();
        cfg.set_deserialize_strict({
            { "skirt_loops",  1 },
            { "draft_shield", "enabled" },
        });
        Print print;
        Model model;
        Test::init_print({ make_cube(20, 20, 4) }, print, model, cfg);
        const std::string gcode = Test::gcode(print);
        REQUIRE(!gcode.empty());
        std::string msg;
        CHECK(has_spiral_warning(print, &msg));
        CHECK(msg.find("draft shield") != std::string::npos);
    }
}

TEST_CASE("Multi-wall Fermat spiral packs one perimeter item and ramps Z cleanly", "[SpiralVase][SpiralFermat]")
{
    DynamicPrintConfig cfg = base_spiral_vase_config();
    cfg.set_deserialize_strict({
        { "spiral_mode_walls",        3 },
        { "spiral_mode_solid",        false },
        { "spiral_mode_blend_length", 3.0 },
    });

    Print print;
    Model model;
    Test::init_print({ make_cylinder(15.0, 4.0, 2.0 * PI / 64.0) }, print, model, cfg);
    const std::string gcode = Test::gcode(print);
    REQUIRE(!gcode.empty());
    CHECK(!has_spiral_warning(print));

    const PrintObject *obj = print.objects().front();
    for (size_t i = 2; i < obj->layer_count(); ++i) {
        const Layer *layer = obj->get_layer(i);
        REQUIRE(layer->region_count() == 1);
        CHECK(layer->get_region(0)->perimeters.items_count() == 1u);
        CHECK(layer->get_region(0)->fills.items_count() == 0u);
    }

    const auto stats = analyze_gcode_layers(cfg, gcode);
    REQUIRE(stats.count(5) == 1);
    CHECK(stats.at(5).z_increases >= 10);
    CHECK(stats.at(5).z_decreases == 0);
}

TEST_CASE("Non-spiral cube keeps flat layers and emits no spiral warning", "[SpiralVase][Regression]")
{
    DynamicPrintConfig cfg = base_spiral_vase_config();
    cfg.set_deserialize_strict({
        { "spiral_mode",           false },
        { "wall_loops",            2 },
        { "top_shell_layers",      3 },
        { "sparse_infill_density", "15%" },
    });

    Print print;
    Model model;
    Test::init_print({ make_cube(20, 20, 4) }, print, model, cfg);
    const std::string gcode = Test::gcode(print);
    REQUIRE(!gcode.empty());
    CHECK(!has_spiral_warning(print));

    const auto stats = analyze_gcode_layers(cfg, gcode);
    REQUIRE(stats.count(5) == 1);
    CHECK(stats.at(5).z_increases == 0);
    CHECK(stats.at(5).z_decreases == 0);
}

TEST_CASE("Spiral vase with bottom_shell_layers=0 keeps layer 0 flat above bed and spirals layer 1+", "[SpiralVase][Regression]")
{
    DynamicPrintConfig cfg = base_spiral_vase_config();
    cfg.set_deserialize_strict({
        { "bottom_shell_layers",    0 },
        { "bottom_shell_thickness", 1.0 }, // must not block spiral when bottom_shell_layers == 0
    });

    Print print;
    Model model;
    Test::init_print({ make_cube(20, 20, 4) }, print, model, cfg);
    const std::string gcode = Test::gcode(print);
    REQUIRE(!gcode.empty());
    CHECK(!has_spiral_warning(print));

    const auto stats = analyze_gcode_layers(cfg, gcode);
    REQUIRE(stats.count(0) == 1);
    CHECK(stats.at(0).min_z >= 0.19);
    CHECK(stats.at(0).z_increases == 0);
    REQUIRE(stats.count(2) == 1);
    CHECK(stats.at(2).z_increases >= 3);
    CHECK(stats.at(2).z_decreases == 0);
}

TEST_CASE("Per-object spiral_mode in ByObject print spirals only the spiral object", "[SpiralVase]")
{
    DynamicPrintConfig cfg = base_spiral_vase_config();
    cfg.set_deserialize_strict({
        { "spiral_mode",           false },
        { "print_sequence",        "by object" },
        { "wall_loops",            2 },
        { "top_shell_layers",      3 },
        { "sparse_infill_density", "15%" },
    });

    const std::vector<std::vector<ConfigBase::SetDeserializeItem>> obj_overrides = {
        { { "spiral_mode", true } },
        {},
    };

    Print print;
    Model model;
    Test::init_print({ make_cube(16, 16, 4), make_cube(16, 16, 4) }, print, model, cfg, &obj_overrides);

    const std::string gcode = Test::gcode(print);
    REQUIRE(!gcode.empty());
    CHECK(!has_spiral_warning(print));

    // In ByObject order, object 0 (spiral) has ramping layers and object 1 (normal) has flat layers.
    const auto stats = analyze_gcode_layers(cfg, gcode);
    size_t ramping_layers = 0;
    size_t flat_mid_layers = 0;
    for (const auto &[layer_idx, st] : stats) {
        if (st.z_increases >= 3 && st.z_decreases == 0)
            ++ramping_layers;
        else if (st.z_increases == 0 && st.extrusions > 0 && st.min_z > 0.6)
            ++flat_mid_layers;
    }
    CHECK(ramping_layers >= 10);
    CHECK(flat_mid_layers >= 10);
}
