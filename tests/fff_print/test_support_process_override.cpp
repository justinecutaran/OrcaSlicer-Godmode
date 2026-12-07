#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.hpp"

#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/SupportPreset.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;
using Catch::Matchers::WithinAbs;

namespace {

// Build an L-shaped overhanging bridge/tower mesh (20mm wide base + elevated 16mm overhang at Z=4..8mm)
// so both support base (Layer 0 + upper layers) and support interface extrusions are reliably generated.
TriangleMesh make_overhang_tower(double base_w = 6.0, double overhang_len = 16.0, double total_h = 10.0)
{
    TriangleMesh base = make_cube(base_w, 8.0, total_h);
    TriangleMesh arm  = make_cube(overhang_len, 8.0, 3.0);
    arm.translate(float(base_w - 1.0), 0.f, float(total_h - 3.0));
    base.merge(arm);
    return base;
}

struct ParsedSupportMetrics
{
    double max_model_accel { 0.0 };
    double max_support_accel_upper { 0.0 };
    double max_support_iface_accel_upper { 0.0 };
    double max_support_accel_layer0 { 0.0 };

    double max_model_jerk { 0.0 };
    double max_support_jerk_upper { 0.0 };

    double max_model_feedrate_mm_s { 0.0 };
    double max_support_feedrate_upper_mm_s { 0.0 };
    double max_support_iface_feedrate_upper_mm_s { 0.0 };
    double min_support_feedrate_upper_mm_s { 1e9 };
    double min_model_feedrate_upper_mm_s { 1e9 };

    size_t support_moves_upper { 0 };
    size_t support_iface_moves_upper { 0 };
    size_t model_moves_upper { 0 };
};

ParsedSupportMetrics inspect_support_gcode(const std::string &gcode, const DynamicPrintConfig &cfg)
{
    GCodeReader reader;
    PrintConfig pc;
    pc.apply(cfg, true);
    reader.apply_config(pc);

    ParsedSupportMetrics m;
    int    layer_idx = -1;
    double cur_accel = 0.0;
    double cur_jerk  = 0.0;
    std::string cur_type;

    reader.parse_buffer(gcode, [&](GCodeReader &r, const GCodeReader::GCodeLine &line) {
        const std::string &raw = line.raw();
        if (raw.find(";LAYER_CHANGE") != std::string::npos) {
            ++layer_idx;
            return;
        }
        if (raw.rfind(";TYPE:", 0) == 0) {
            cur_type = raw.substr(6);
            // Trim trailing CR/spaces
            while (!cur_type.empty() && (cur_type.back() == '\r' || cur_type.back() == ' '))
                cur_type.pop_back();
            return;
        }
        if (line.cmd_is("M204")) {
            float val = 0.f;
            if (line.has_value('P', val))
                cur_accel = double(val);
            else if (line.has_value('S', val))
                cur_accel = double(val);
            return;
        }
        if (line.cmd_is("M205")) {
            float val = 0.f;
            if (line.has_value('X', val))
                cur_jerk = double(val);
            return;
        }
        if (line.cmd_is("G1") && line.extruding(r) && line.dist_XY(r) > 0.05f) {
            const double f_mm_s = double(line.new_F(r)) / 60.0;
            const bool is_sup       = (cur_type == "Support" || cur_type == "Support transition");
            const bool is_sup_iface = (cur_type == "Support interface");
            const bool is_model     = (cur_type == "Outer wall" || cur_type == "Inner wall" || cur_type == "Sparse infill");

            if (is_sup) {
                if (layer_idx == 0) {
                    m.max_support_accel_layer0 = std::max(m.max_support_accel_layer0, cur_accel);
                } else if (layer_idx > 0) {
                    ++m.support_moves_upper;
                    m.max_support_accel_upper       = std::max(m.max_support_accel_upper, cur_accel);
                    m.max_support_jerk_upper        = std::max(m.max_support_jerk_upper, cur_jerk);
                    m.max_support_feedrate_upper_mm_s = std::max(m.max_support_feedrate_upper_mm_s, f_mm_s);
                    m.min_support_feedrate_upper_mm_s = std::min(m.min_support_feedrate_upper_mm_s, f_mm_s);
                }
            } else if (is_sup_iface && layer_idx > 0) {
                ++m.support_iface_moves_upper;
                m.max_support_iface_accel_upper         = std::max(m.max_support_iface_accel_upper, cur_accel);
                m.max_support_iface_feedrate_upper_mm_s = std::max(m.max_support_iface_feedrate_upper_mm_s, f_mm_s);
            } else if (is_model && layer_idx > 0) {
                ++m.model_moves_upper;
                m.max_model_accel         = std::max(m.max_model_accel, cur_accel);
                m.max_model_jerk          = std::max(m.max_model_jerk, cur_jerk);
                m.max_model_feedrate_mm_s = std::max(m.max_model_feedrate_mm_s, f_mm_s);
                m.min_model_feedrate_upper_mm_s = std::min(m.min_model_feedrate_upper_mm_s, f_mm_s);
            }
        }
    });
    return m;
}

DynamicPrintConfig make_base_support_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "enable_support",                   true },
        { "support_type",                     "normal(auto)" },
        { "support_style",                    "grid" },
        { "support_interface_top_layers",     2 },
        { "layer_height",                     0.2 },
        { "initial_layer_print_height",       0.2 },
        { "line_width",                       0.42 },
        { "outer_wall_line_width",            0.42 },
        { "inner_wall_line_width",            0.42 },
        { "support_line_width",               0.42 },
        { "gcode_flavor",                     "marlin2" },
        { "slow_down_layers",                 0 },
        { "slow_down_for_layer_cooling",      false },
        { "skirt_loops",                      0 },
        { "brim_type",                        "no_brim" },
    });
    return cfg;
}

} // namespace

TEST_CASE("Support process override options are byte-identical to stock at default values", "[SupportProcessOverride][Regression]")
{
    DynamicPrintConfig stock_cfg = make_base_support_config();
    DynamicPrintConfig explicit_cfg = stock_cfg;
    explicit_cfg.set_deserialize_strict({
        { "support_acceleration",           0.0 },
        { "support_interface_acceleration", 0.0 },
        { "support_jerk",                   0.0 },
        { "support_max_volumetric_speed",   0.0 },
        { "dont_slow_down_support",         false },
        { "support_process_preset",         "" },
    });

    const std::string g_stock    = slice({ make_overhang_tower() }, stock_cfg);
    const std::string g_explicit = slice({ make_overhang_tower() }, explicit_cfg);
    REQUIRE(!g_stock.empty());
    CHECK(g_stock == g_explicit);
}

TEST_CASE("Decoupled support acceleration and jerk apply to supports while preserving model and first-layer limits", "[SupportProcessOverride]")
{
    DynamicPrintConfig cfg = make_base_support_config();
    cfg.set_deserialize_strict({
        { "default_acceleration",             2000.0 },
        { "outer_wall_acceleration",          1500.0 },
        { "inner_wall_acceleration",          1800.0 },
        { "sparse_infill_acceleration",       "100%" },
        { "internal_solid_infill_acceleration", "100%" },
        { "initial_layer_acceleration",       500.0 },
        { "support_acceleration",             10000.0 },
        { "support_interface_acceleration",   5000.0 },
        { "default_jerk",                     5.0 },
        { "outer_wall_jerk",                  5.0 },
        { "inner_wall_jerk",                  5.0 },
        { "infill_jerk",                      5.0 },
        { "top_surface_jerk",                 5.0 },
        { "initial_layer_jerk",               4.0 },
        { "support_jerk",                     12.0 },
        { "machine_max_acceleration_x",       "20000,20000" },
        { "machine_max_acceleration_y",       "20000,20000" },
        { "machine_max_acceleration_extruding", "20000,20000" },
        { "machine_max_jerk_x",               "20,20" },
        { "machine_max_jerk_y",               "20,20" },
    });

    const std::string gcode = slice({ make_overhang_tower() }, cfg);
    REQUIRE(!gcode.empty());

    const ParsedSupportMetrics m = inspect_support_gcode(gcode, cfg);
    REQUIRE(m.model_moves_upper > 10);
    REQUIRE(m.support_moves_upper > 10);
    REQUIRE(m.support_iface_moves_upper > 2);

    // Model stays strictly at calibrated slow accel/jerk
    CHECK(m.max_model_accel <= 2000.5);
    CHECK(m.max_model_jerk <= 5.1);

    // Support base/transition gets dedicated 10000 mm/s^2 and jerk 12
    CHECK_THAT(m.max_support_accel_upper, WithinAbs(10000.0, 1.0));
    CHECK_THAT(m.max_support_jerk_upper, WithinAbs(12.0, 0.1));

    // Support interface gets dedicated 5000 mm/s^2
    CHECK_THAT(m.max_support_iface_accel_upper, WithinAbs(5000.0, 1.0));

    // First-layer support MUST still respect initial_layer_acceleration (500 mm/s^2)
    if (m.max_support_accel_layer0 > 0.0)
        CHECK(m.max_support_accel_layer0 <= 500.5);
}

TEST_CASE("Support max volumetric speed override unlocks fast supports while keeping model walls under filament cap", "[SupportProcessOverride]")
{
    DynamicPrintConfig cfg = make_base_support_config();
    cfg.set_deserialize_strict({
        { "filament_max_volumetric_speed",  6.0 },
        { "outer_wall_speed",               200.0 },
        { "inner_wall_speed",               200.0 },
        { "sparse_infill_speed",            200.0 },
        { "support_speed",                  250.0 },
        { "support_interface_speed",        200.0 },
        { "support_max_volumetric_speed",   20.0 },
        { "machine_max_speed_x",            "500,500" },
        { "machine_max_speed_y",            "500,500" },
        { "machine_max_speed_e",            "100,100" },
    });

    const std::string gcode = slice({ make_overhang_tower() }, cfg);
    REQUIRE(!gcode.empty());

    const ParsedSupportMetrics m = inspect_support_gcode(gcode, cfg);
    REQUIRE(m.model_moves_upper > 10);
    REQUIRE(m.support_moves_upper > 10);
    REQUIRE(m.support_iface_moves_upper > 2);

    // At 0.42mm x 0.2mm (~0.08 mm^3/mm), 6 mm^3/s clamps model walls around ~75-85 mm/s
    CHECK(m.max_model_feedrate_mm_s < 110.0);
    // Support interface also remains under the normal filament MVS cap
    CHECK(m.max_support_iface_feedrate_upper_mm_s < 110.0);
    // Support base unlocks much higher speed (up to 20 mm^3/s -> ~200-250 mm/s)
    CHECK(m.max_support_feedrate_upper_mm_s > 160.0);
}

TEST_CASE("CoolingBuffer support slowdown bypass keeps supports fast and leaks zero internal markers", "[SupportProcessOverride]")
{
    DynamicPrintConfig cfg = make_base_support_config();
    cfg.set_deserialize_strict({
        { "slow_down_for_layer_cooling",   true },
        { "slow_down_layer_time",          20.0 },
        { "slow_down_min_speed",           15.0 },
        { "outer_wall_speed",              120.0 },
        { "inner_wall_speed",              120.0 },
        { "sparse_infill_speed",           120.0 },
        { "support_speed",                 150.0 },
        { "filament_max_volumetric_speed", 25.0 },
        { "dont_slow_down_support",        true },
        { "independent_support_layer_height", true },
    });

    const std::string gcode = slice({ make_overhang_tower(4.0, 12.0, 10.0) }, cfg);
    REQUIRE(!gcode.empty());

    // ZERO raw CoolingBuffer markers may ever leak into final exported G-code!
    CHECK(gcode.find(";_SUPPORT_NO_SLOWDOWN") == std::string::npos);
    CHECK(gcode.find(";_EXTRUDE_SET_SPEED") == std::string::npos);

    const ParsedSupportMetrics m = inspect_support_gcode(gcode, cfg);
    REQUIRE(m.model_moves_upper > 10);
    REQUIRE(m.support_moves_upper > 10);

    // Model moves on short layers MUST still slow down toward slow_down_min_speed (~15 mm/s)
    CHECK(m.min_model_feedrate_upper_mm_s < 50.0);
    // Support moves stay at full commanded speed (~150 mm/s) despite short layer time
    CHECK(m.min_support_feedrate_upper_mm_s > 120.0);
}

TEST_CASE("Support process preset mapping copies fast support dynamics without clobbering model or support geometry", "[SupportProcessOverride]")
{
    DynamicPrintConfig dst = DynamicPrintConfig::full_print_config();
    dst.set_deserialize_strict({
        { "default_acceleration",      2000.0 },
        { "outer_wall_speed",          60.0 },
        { "default_jerk",              5.0 },
        { "support_top_z_distance",    0.362 },
        { "support_type",              "tree(auto)" },
        { "support_speed",             80.0 },
    });

    DynamicPrintConfig fast_stock = DynamicPrintConfig::full_print_config();
    fast_stock.set_deserialize_strict({
        { "default_acceleration",      10000.0 },
        { "default_jerk",              12.0 },
        { "outer_wall_speed",          200.0 },
        { "support_speed",             180.0 },
        { "support_interface_speed",   90.0 },
        { "support_acceleration",      0.0 }, // stock presets leave this 0 -> should pull default_acceleration!
        { "support_jerk",              0.0 }, // stock presets leave this 0 -> should pull default_jerk!
        { "support_top_z_distance",    0.2 },
        { "support_type",              "normal(auto)" },
        { "enable_support",            false },
    });

    SECTION("SpeedsAndDynamics preserves tuned support geometry and all model parameters") {
        DynamicPrintConfig out = dst;
        apply_support_preset_to_config(out, fast_stock, SupportPresetScope::SpeedsAndDynamics, "0.20mm Standard @BBL A1");

        // Decoupled support dynamics populated from fast_stock's default_acceleration & default_jerk
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_acceleration")->get_at(0), WithinAbs(10000.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_interface_acceleration")->get_at(0), WithinAbs(10000.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_jerk")->get_at(0), WithinAbs(12.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_speed")->get_at(0), WithinAbs(180.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_interface_speed")->get_at(0), WithinAbs(90.0, 1e-6));

        // Tuned support geometry MUST be preserved!
        CHECK_THAT(out.opt_float("support_top_z_distance"), WithinAbs(0.362, 1e-6));
        CHECK(out.option<ConfigOptionEnum<SupportType>>("support_type")->value == SupportType::stTreeAuto);

        // Model parameters MUST be completely untouched!
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("default_acceleration")->get_at(0), WithinAbs(2000.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("outer_wall_speed")->get_at(0), WithinAbs(60.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("default_jerk")->get_at(0), WithinAbs(5.0, 1e-6));
        CHECK(out.opt_string("support_process_preset") == "0.20mm Standard @BBL A1");
    }

    SECTION("FullSupport copies support geometry while never turning off enable_support or altering model settings") {
        DynamicPrintConfig out = dst;
        out.set_deserialize_strict({ { "enable_support", true } });
        apply_support_preset_to_config(out, fast_stock, SupportPresetScope::FullSupport, "0.20mm Standard @BBL A1");

        CHECK_THAT(out.opt_float("support_top_z_distance"), WithinAbs(0.2, 1e-6));
        CHECK(out.option<ConfigOptionEnum<SupportType>>("support_type")->value == SupportType::stNormalAuto);
        CHECK(out.opt_bool("enable_support") == true);

        // Model parameters still untouched
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("default_acceleration")->get_at(0), WithinAbs(2000.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("outer_wall_speed")->get_at(0), WithinAbs(60.0, 1e-6));
    }

    SECTION("Reset clears support preset and restores decoupled dynamics to inert defaults") {
        DynamicPrintConfig out = dst;
        apply_support_preset_to_config(out, fast_stock, SupportPresetScope::SpeedsAndDynamics, "0.20mm Standard @BBL A1");
        reset_support_preset_on_config(out);

        CHECK(out.opt_string("support_process_preset").empty());
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_acceleration")->get_at(0), WithinAbs(0.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_interface_acceleration")->get_at(0), WithinAbs(0.0, 1e-6));
        CHECK_THAT(out.option<ConfigOptionFloatsNullable>("support_jerk")->get_at(0), WithinAbs(0.0, 1e-6));
        CHECK_THAT(out.opt_float("support_max_volumetric_speed"), WithinAbs(0.0, 1e-6));
        CHECK(out.opt_bool("dont_slow_down_support") == false);
    }
}
