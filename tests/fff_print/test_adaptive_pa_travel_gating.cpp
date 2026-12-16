#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/Config.hpp"
#include "libslic3r/GCode.hpp"
#include "libslic3r/GCode/AdaptivePAProcessor.hpp"
#include "libslic3r/Geometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "test_helpers.hpp"

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

// Audit a G-code stream after the first ;LAYER_CHANGE and return how many M900 commands
// occurred directly while actively extruding (between consecutive XY extrusion moves
// without an intervening travel, retraction, wipe, toolchange, or layer change).
struct M900Audit {
    int total_after_layer_start = 0;
    int mid_extrusion_count     = 0;
    std::vector<double> k_values;
};

static bool parse_word(const std::string &line, std::size_t code_end, char letter, double &out)
{
    for (std::size_t i = 0; i < code_end; ++i) {
        if (line[i] == letter && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t')) {
            const char *s = line.c_str() + i + 1;
            char *e = nullptr;
            double v = std::strtod(s, &e);
            if (e != s) {
                out = v;
                return true;
            }
        }
    }
    return false;
}

static M900Audit audit_m900_emissions(const std::string &gcode, bool use_relative_e)
{
    M900Audit res;
    std::istringstream ss(gcode);
    std::string line;
    bool in_layers = false;
    bool is_extruding = false;
    bool in_wipe = false;
    double last_e = 0.0;

    while (std::getline(ss, line)) {
        if (line.rfind(";LAYER_CHANGE", 0) == 0) {
            in_layers = true;
            is_extruding = false;
            continue;
        }
        if (line.find("WIPE_START") != std::string::npos) {
            in_wipe = true;
            is_extruding = false;
            continue;
        }
        if (line.find("WIPE_END") != std::string::npos) {
            in_wipe = false;
            continue;
        }
        if (!in_layers)
            continue;

        const std::size_t cpos = line.find(';');
        const std::size_t code_end = (cpos == std::string::npos) ? line.size() : cpos;
        if (code_end == 0)
            continue;

        if (line.rfind("M900", 0) == 0) {
            res.total_after_layer_start++;
            if (is_extruding)
                res.mid_extrusion_count++;
            double k = 0.0;
            if (parse_word(line, code_end, 'K', k))
                res.k_values.push_back(k);
            continue;
        }

        if (line.rfind("G92 ", 0) == 0) {
            double e = 0.0;
            if (parse_word(line, code_end, 'E', e))
                last_e = e;
            continue;
        }
        if (line.rfind("G10", 0) == 0 || (line[0] == 'T' && line.size() > 1 && std::isdigit(static_cast<unsigned char>(line[1])))) {
            is_extruding = false;
            continue;
        }
        if (line.size() >= 3 && line[0] == 'G' && (line[1] == '0' || line[1] == '1' || line[1] == '2' || line[1] == '3') && line[2] == ' ') {
            double dummy = 0.0;
            const bool has_xy = parse_word(line, code_end, 'X', dummy) ||
                                parse_word(line, code_end, 'Y', dummy) ||
                                parse_word(line, code_end, 'I', dummy) ||
                                parse_word(line, code_end, 'J', dummy);
            const bool has_z = parse_word(line, code_end, 'Z', dummy);
            double e_val = 0.0;
            if (parse_word(line, code_end, 'E', e_val)) {
                const double de = use_relative_e ? e_val : (e_val - last_e);
                last_e = use_relative_e ? 0.0 : e_val;
                if (de < -1e-6)
                    is_extruding = false;
                else if (de > 1e-6 && has_xy && !in_wipe)
                    is_extruding = true;
            } else if (has_xy || has_z) {
                is_extruding = false;
            }
        }
    }
    return res;
}

// Build a watertight 30 mm OD / 10 mm ID hollow cylinder (6 mm tall) representing a block with a female bore.
static TriangleMesh make_block_with_female_bore()
{
    indexed_triangle_set its;
    constexpr int segs = 48;
    constexpr double r_out = 15.0;
    constexpr double r_in  = 5.0;
    constexpr double z0 = 0.0, z1 = 6.0;
    constexpr double kPi = 3.14159265358979323846;

    for (int i = 0; i < segs; ++i) {
        const double a = 2.0 * kPi * double(i) / double(segs);
        its.vertices.emplace_back(float(r_out * std::cos(a)), float(r_out * std::sin(a)), float(z0));
    }
    for (int i = 0; i < segs; ++i) {
        const double a = 2.0 * kPi * double(i) / double(segs);
        its.vertices.emplace_back(float(r_out * std::cos(a)), float(r_out * std::sin(a)), float(z1));
    }
    for (int i = 0; i < segs; ++i) {
        const double a = 2.0 * kPi * double(i) / double(segs);
        its.vertices.emplace_back(float(r_in * std::cos(a)), float(r_in * std::sin(a)), float(z0));
    }
    for (int i = 0; i < segs; ++i) {
        const double a = 2.0 * kPi * double(i) / double(segs);
        its.vertices.emplace_back(float(r_in * std::cos(a)), float(r_in * std::sin(a)), float(z1));
    }

    const int ob = 0, ot = segs, ib = 2 * segs, it = 3 * segs;
    for (int i = 0; i < segs; ++i) {
        const int j = (i + 1) % segs;
        its.indices.emplace_back(ob + i, ob + j, ot + j);
        its.indices.emplace_back(ob + i, ot + j, ot + i);
        its.indices.emplace_back(ib + j, ib + i, it + i);
        its.indices.emplace_back(ib + j, it + i, it + j);
        its.indices.emplace_back(ot + i, ot + j, it + j);
        its.indices.emplace_back(ot + i, it + j, it + i);
        its.indices.emplace_back(ob + j, ob + i, ib + i);
        its.indices.emplace_back(ob + j, ib + i, ib + j);
    }
    return TriangleMesh(std::move(its));
}

} // namespace

TEST_CASE("Adaptive PA travel-only mode suppresses mid-extrusion M900 and preserves travel-boundary switches", "[AdaptivePATravelGating][AdaptivePressureAdvance]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "gcode_flavor",                    "marlin2" },
        { "gcode_comments",                  1 },
        { "use_relative_e_distances",        "1" },
        { "enable_pressure_advance",         "1" },
        { "adaptive_pressure_advance",       "1" },
        { "adaptive_pa_travel_only",         "1" },
        { "adaptive_pa_min_delta",           "0.0" },
        { "pressure_advance",                "0.05" },
        // Distinct PA values across flow (1 mm3/s -> 0.08, 20 mm3/s -> 0.02) and accel (1500 vs 5000)
        { "adaptive_pressure_advance_model", "0.08,1,1500\n0.02,20,1500\n0.06,1,5000\n0.015,20,5000" },
    });

    PrintConfig pcfg;
    pcfg.apply(config, true);
    GCode gcode_gen;
    gcode_gen.apply_print_config(pcfg);
    AdaptivePAProcessor proc(gcode_gen);

    // Synthetic layer with:
    //  1. Travel -> fast 200 mm/s wall -> mid-extrusion PA_CHANGE (MUST BE SUPPRESSED!)
    //  2. Retract + travel -> M204 S1500 + M106 (sits at line_counter==1,2!) -> G1 F900 (15 mm/s) slow thread bore
    //     (MUST NOT inherit 200 mm/s; MUST emit true 15 mm/s @ 1500 accel PA!)
    std::string layer_gcode =
        ";LAYER_CHANGE\n"
        "G1 Z0.4 F9000\n"
        "G1 X10 Y10 F18000\n"
        "G1 E0.8 F1800\n"
        "; PA_CHANGE:T0 MM3MM:0.08 ACCEL:5000 BR:0 RC:1 OV:0\n"
        "G1 F12000\n"
        "G1 X40 Y10 E1.2\n"
        "; PA_CHANGE:T0 MM3MM:0.08 ACCEL:1500 BR:0 RC:1 OV:1\n"
        "G1 F900\n"
        "G1 X40 Y40 E1.2\n"
        "G1 E-0.8 F1800\n"
        "G1 X20 Y20 F18000\n"
        "G1 E0.8 F1800\n"
        "; PA_CHANGE:T0 MM3MM:0.08 ACCEL:1500 BR:0 RC:1 OV:0\n"
        "M204 S1500\n"
        "M106 S200\n"
        "G1 F900\n"
        "G1 X25 Y20 E0.2\n"
        "G1 X25 Y25 E0.2\n";

    const std::string out = proc.process_layer(std::move(layer_gcode));
    const M900Audit audit = audit_m900_emissions(out, true);

    CHECK(audit.mid_extrusion_count == 0);
    REQUIRE(audit.k_values.size() == 2);
    // First island: 200 mm/s * 0.08 = 16 mm3/s @ 5000 accel -> near 0.024
    // Second island (slow 15 mm/s thread bore): 15 * 0.08 = 1.2 mm3/s @ 1500 accel -> near 0.079
    // Without the carry-over fix, 200 mm/s would have bled into the 15 mm/s bore and given ~0.032!
    CHECK(audit.k_values[0] < 0.035);
    CHECK(audit.k_values[1] > 0.070);
    CHECK(out.find("Suppressed mid-extrusion PA_CHANGE") != std::string::npos);
    CHECK(out.find("; APA Speed Used: 15.000000") != std::string::npos);
}

TEST_CASE("Adaptive PA deadband suppresses sub-threshold PA jitter", "[AdaptivePATravelGating][AdaptivePressureAdvance]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "gcode_flavor",                    "marlin2" },
        { "use_relative_e_distances",        "1" },
        { "enable_pressure_advance",         "1" },
        { "adaptive_pressure_advance",       "1" },
        { "adaptive_pa_travel_only",         "1" },
        { "adaptive_pa_min_delta",           "0.005" },
        { "pressure_advance",                "0.05" },
        { "adaptive_pressure_advance_model", "0.08,1,5000\n0.02,20,5000\n0.08,1,20000\n0.02,20,20000" },
    });

    PrintConfig pcfg;
    pcfg.apply(config, true);
    GCode gcode_gen;
    gcode_gen.apply_print_config(pcfg);
    AdaptivePAProcessor proc(gcode_gen);

    // Three travel-separated islands:
    //  Island 1: 100 mm/s -> flow 8.0 -> PA ~0.0579 (emitted)
    //  Island 2: 105 mm/s -> flow 8.4 -> PA ~0.0566 (delta ~0.0013 < 0.005 -> SUPPRESSED!)
    //  Island 3:  20 mm/s -> flow 1.6 -> PA ~0.0781 (delta ~0.0202 >= 0.005 -> EMITTED!)
    std::string layer_gcode =
        ";LAYER_CHANGE\n"
        "G1 X10 Y10 F18000\n"
        "; PA_CHANGE:T0 MM3MM:0.08 ACCEL:5000 BR:0 RC:1 OV:0\n"
        "G1 F6000\n"
        "G1 X20 Y10 E0.4\n"
        "G1 X30 Y10 F18000\n"
        "; PA_CHANGE:T0 MM3MM:0.08 ACCEL:5000 BR:0 RC:1 OV:0\n"
        "G1 F6300\n"
        "G1 X40 Y10 E0.4\n"
        "G1 X50 Y10 F18000\n"
        "; PA_CHANGE:T0 MM3MM:0.08 ACCEL:5000 BR:0 RC:1 OV:0\n"
        "G1 F1200\n"
        "G1 X60 Y10 E0.4\n";

    const std::string out = proc.process_layer(std::move(layer_gcode));
    const M900Audit audit = audit_m900_emissions(out, true);

    CHECK(audit.mid_extrusion_count == 0);
    REQUIRE(audit.k_values.size() == 2);
    CHECK(std::fabs(audit.k_values[1] - audit.k_values[0]) >= 0.005);
}

TEST_CASE("End-to-end slicing with travel-only Adaptive PA and slow concave female bore has zero mid-extrusion M900 and true slow-bore PA", "[AdaptivePATravelGating][AdaptivePressureAdvance]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "gcode_flavor",                        "marlin2" },
        { "gcode_comments",                      1 },
        { "use_relative_e_distances",            "1" },
        { "enable_pressure_advance",             "1" },
        { "adaptive_pressure_advance",           "1" },
        // Intentionally enable overhangs split to prove travel_only suppresses it cleanly
        { "adaptive_pressure_advance_overhangs", "1" },
        { "adaptive_pa_travel_only",             "1" },
        { "adaptive_pa_min_delta",               "0.002" },
        { "pressure_advance",                    "0.05" },
        { "adaptive_pressure_advance_model",     "0.08,1,1500\n0.02,20,1500\n0.06,1,5000\n0.015,20,5000" },
        { "wall_loops",                          2 },
        { "sparse_infill_density",               15 },
        { "top_shell_layers",                    0 },
        { "bottom_shell_layers",                 0 },
        { "skirt_loops",                         0 },
        { "brim_type",                           "no_brim" },
        { "filament_max_volumetric_speed",       "200" },
        { "outer_wall_speed",                    200 },
        { "inner_wall_speed",                    200 },
        { "sparse_infill_speed",                 200 },
        { "default_acceleration",                5000 },
        { "outer_wall_acceleration",             5000 },
        { "enable_outer_wall_geometry",          1 },
        { "outer_wall_geometry_max_radius",      20.0 },
        { "outer_wall_concave_speed",            "15" },
        { "outer_wall_concave_acceleration",     1500 },
        { "slow_down_for_layer_cooling",         "0" },
        { "slow_down_layer_time",                "0" },
        { "enable_overhang_speed",               "0" },
        { "retraction_length",                   "0.8" },
        { "wipe",                                "1" },
    });

    const std::string gcode = slice({ make_block_with_female_bore() }, config);
    const M900Audit audit = audit_m900_emissions(gcode, true);

    CHECK(audit.total_after_layer_start > 0);
    CHECK(audit.mid_extrusion_count == 0);
    // Geometry-overridden concave acceleration must reach PA_CHANGE
    CHECK(gcode.find("ACCEL:1500") != std::string::npos);
    // Slow concave female bore (15 mm/s) must use 15 mm/s PA (not leaked 200 mm/s PA)
    CHECK(gcode.find("; APA Speed Used: 15.000000") != std::string::npos);
    // Both high-PA slow bore (> 0.07) and low-PA fast wall/infill (< 0.04) must be emitted
    bool saw_high_pa = false;
    bool saw_low_pa  = false;
    for (double k : audit.k_values) {
        if (k > 0.07) saw_high_pa = true;
        if (k < 0.04) saw_low_pa  = true;
    }
    CHECK(saw_high_pa);
    CHECK(saw_low_pa);
}

TEST_CASE("Adaptive PA defaults remain byte-identical when travel-only is off and min_delta is 0", "[AdaptivePATravelGating][AdaptivePressureAdvance]")
{
    DynamicPrintConfig base_cfg = DynamicPrintConfig::full_print_config();
    base_cfg.set_deserialize_strict({
        { "gcode_flavor",                    "marlin2" },
        { "enable_pressure_advance",         "1" },
        { "adaptive_pressure_advance",       "1" },
        { "adaptive_pressure_advance_model", "0.08,1,4000\n0.04,20,4000\n0.08,1,100000\n0.04,20,100000" },
        { "pressure_advance",                "0.08" },
        { "wall_loops",                      2 },
        { "sparse_infill_density",           15 },
        { "skirt_loops",                     0 },
        { "brim_type",                       "no_brim" },
    });

    DynamicPrintConfig explicit_default_cfg = base_cfg;
    explicit_default_cfg.set_deserialize_strict({
        { "adaptive_pa_travel_only", "0" },
        { "adaptive_pa_min_delta",   "0.0" },
    });

    const std::string gcode_a = slice({ cube(15) }, base_cfg);
    const std::string gcode_b = slice({ cube(15) }, explicit_default_cfg);
    CHECK(gcode_a == gcode_b);
}
