#include <catch2/catch_test_macros.hpp>

#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

using namespace Slic3r;

namespace {

constexpr double kPi = 3.14159265358979323846;

// Build a watertight revolved frustum/cylinder with optional inner bore that tapers linearly from z0 to z1.
TriangleMesh make_tapered_tube(double cx, double cy, double z0, double z1,
                               double r_out_bot, double r_out_top,
                               double r_in_bot, double r_in_top, int segs = 48)
{
    indexed_triangle_set its;
    const bool has_hole = (r_in_bot > 0.0 && r_in_top > 0.0);

    if (!has_hole) {
        // Solid frustum (male screw-like convex overhang when r_out_top > r_out_bot)
        const int bot_center = 0;
        const int top_center = 1;
        its.vertices.emplace_back(float(cx), float(cy), float(z0));
        its.vertices.emplace_back(float(cx), float(cy), float(z1));
        for (int i = 0; i < segs; ++i) {
            const double a = 2.0 * kPi * double(i) / double(segs);
            its.vertices.emplace_back(float(cx + r_out_bot * std::cos(a)), float(cy + r_out_bot * std::sin(a)), float(z0));
        }
        for (int i = 0; i < segs; ++i) {
            const double a = 2.0 * kPi * double(i) / double(segs);
            its.vertices.emplace_back(float(cx + r_out_top * std::cos(a)), float(cy + r_out_top * std::sin(a)), float(z1));
        }
        const int b0 = 2;
        const int t0 = 2 + segs;
        for (int i = 0; i < segs; ++i) {
            const int j = (i + 1) % segs;
            // Bottom cap (normal -Z)
            its.indices.emplace_back(bot_center, b0 + j, b0 + i);
            // Top cap (normal +Z)
            its.indices.emplace_back(top_center, t0 + i, t0 + j);
            // Outer wall
            its.indices.emplace_back(b0 + i, b0 + j, t0 + j);
            its.indices.emplace_back(b0 + i, t0 + j, t0 + i);
        }
    } else {
        // Hollow tube (female inner thread-like concave overhang when r_in_top < r_in_bot)
        for (int i = 0; i < segs; ++i) {
            const double a = 2.0 * kPi * double(i) / double(segs);
            const double c = std::cos(a), s = std::sin(a);
            its.vertices.emplace_back(float(cx + r_out_bot * c), float(cy + r_out_bot * s), float(z0)); // 0..segs-1
        }
        for (int i = 0; i < segs; ++i) {
            const double a = 2.0 * kPi * double(i) / double(segs);
            const double c = std::cos(a), s = std::sin(a);
            its.vertices.emplace_back(float(cx + r_out_top * c), float(cy + r_out_top * s), float(z1)); // segs..2*segs-1
        }
        for (int i = 0; i < segs; ++i) {
            const double a = 2.0 * kPi * double(i) / double(segs);
            const double c = std::cos(a), s = std::sin(a);
            its.vertices.emplace_back(float(cx + r_in_bot * c), float(cy + r_in_bot * s), float(z0)); // 2*segs..3*segs-1
        }
        for (int i = 0; i < segs; ++i) {
            const double a = 2.0 * kPi * double(i) / double(segs);
            const double c = std::cos(a), s = std::sin(a);
            its.vertices.emplace_back(float(cx + r_in_top * c), float(cy + r_in_top * s), float(z1)); // 3*segs..4*segs-1
        }
        const int ob = 0, ot = segs, ib = 2 * segs, it = 3 * segs;
        for (int i = 0; i < segs; ++i) {
            const int j = (i + 1) % segs;
            // Outer wall
            its.indices.emplace_back(ob + i, ob + j, ot + j);
            its.indices.emplace_back(ob + i, ot + j, ot + i);
            // Inner wall (reversed winding so normals point inward into hole)
            its.indices.emplace_back(ib + j, ib + i, it + i);
            its.indices.emplace_back(ib + j, it + i, it + j);
            // Bottom annulus (normal -Z)
            its.indices.emplace_back(ob + j, ob + i, ib + i);
            its.indices.emplace_back(ob + j, ib + i, ib + j);
            // Top annulus (normal +Z)
            its.indices.emplace_back(ot + i, ot + j, it + j);
            its.indices.emplace_back(ot + i, it + j, it + i);
        }
    }
    return TriangleMesh(std::move(its));
}

// Straight 60-degree overhanging prism along +Y: bottom y in [0, 8], top y in [0, 12] over height 3 mm.
TriangleMesh make_straight_overhang_prism(double x0, double y0, double width_x, double base_y, double top_y, double height_z)
{
    indexed_triangle_set its;
    its.vertices = {
        {float(x0),           float(y0),          0.f},           // 0
        {float(x0 + width_x), float(y0),          0.f},           // 1
        {float(x0 + width_x), float(y0 + base_y), 0.f},           // 2
        {float(x0),           float(y0 + base_y), 0.f},           // 3
        {float(x0),           float(y0),          float(height_z)}, // 4
        {float(x0 + width_x), float(y0),          float(height_z)}, // 5
        {float(x0 + width_x), float(y0 + top_y),  float(height_z)}, // 6
        {float(x0),           float(y0 + top_y),  float(height_z)}, // 7
    };
    its.indices = {
        {0, 2, 1}, {0, 3, 2}, // bottom
        {4, 5, 6}, {4, 6, 7}, // top
        {0, 1, 5}, {0, 5, 4}, // front (vertical)
        {2, 3, 7}, {2, 7, 6}, // back (overhanging)
        {0, 4, 7}, {0, 7, 3}, // left
        {1, 2, 6}, {1, 6, 5}, // right
    };
    return TriangleMesh(std::move(its));
}

std::string extract_executable_gcode(const std::string &gcode)
{
    const size_t start = gcode.find("; EXECUTABLE_BLOCK_START");
    const size_t end   = gcode.find("; EXECUTABLE_BLOCK_END");
    if (start != std::string::npos && end != std::string::npos && end > start)
        return gcode.substr(start, end - start);
    const size_t cfg_pos = gcode.find("; CONFIG_BLOCK_START");
    return cfg_pos == std::string::npos ? gcode : gcode.substr(0, cfg_pos);
}

struct GCodeFeatureStats {
    bool   saw_speed_concave  = false;
    bool   saw_speed_convex   = false;
    bool   saw_speed_straight = false;
    bool   saw_accel_concave  = false;
    bool   saw_fan_concave    = false;
    bool   saw_fan_convex     = false;
    bool   saw_leaked_marker  = false;
    double max_e_per_mm_at_concave_speed = 0.0;
};

GCodeFeatureStats inspect_gcode(const std::string &gcode,
                                double target_concave_f,
                                double target_convex_f,
                                double target_straight_f,
                                int target_concave_accel,
                                int target_concave_fan_s,
                                int target_convex_fan_s)
{
    GCodeFeatureStats stats;
    std::istringstream iss(gcode);
    std::string line;
    double cur_x = 0.0, cur_y = 0.0, cur_e = 0.0, cur_f = 0.0;
    bool relative_e = false;
    bool in_z_band  = false;

    while (std::getline(iss, line)) {
        if (line.find("_OVERHANG_GEOM_FAN_") != std::string::npos)
            stats.saw_leaked_marker = true;
        if (line.rfind("M83", 0) == 0)
            relative_e = true;
        else if (line.rfind("M82", 0) == 0)
            relative_e = false;
        else if (line.rfind("M204", 0) == 0) {
            const size_t ppos = line.find('P');
            const size_t spos = line.find('S');
            const size_t pos  = (ppos != std::string::npos) ? ppos : spos;
            if (pos != std::string::npos && in_z_band) {
                const int val = std::atoi(line.c_str() + pos + 1);
                if (std::abs(val - target_concave_accel) <= 10)
                    stats.saw_accel_concave = true;
            }
        } else if (line.rfind("M106", 0) == 0 && in_z_band) {
            const size_t spos = line.find('S');
            if (spos != std::string::npos) {
                const int s_val = std::atoi(line.c_str() + spos + 1);
                if (std::abs(s_val - target_concave_fan_s) <= 2)
                    stats.saw_fan_concave = true;
                if (std::abs(s_val - target_convex_fan_s) <= 2)
                    stats.saw_fan_convex = true;
            }
        } else if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
            double nx = cur_x, ny = cur_y, de = 0.0;
            bool has_xy = false, has_e = false;
            std::istringstream tok(line);
            std::string w;
            tok >> w;
            while (tok >> w) {
                if (w.empty() || w[0] == ';')
                    break;
                if (w[0] == 'X') { nx = std::atof(w.c_str() + 1); has_xy = true; }
                else if (w[0] == 'Y') { ny = std::atof(w.c_str() + 1); has_xy = true; }
                else if (w[0] == 'Z') {
                    const double nz = std::atof(w.c_str() + 1);
                    in_z_band = (nz >= 0.7 && nz <= 2.9);
                } else if (w[0] == 'F') {
                    cur_f = std::atof(w.c_str() + 1);
                } else if (w[0] == 'E') {
                    const double ev = std::atof(w.c_str() + 1);
                    de = relative_e ? ev : (ev - cur_e);
                    cur_e = relative_e ? (cur_e + ev) : ev;
                    has_e = true;
                }
            }
            if (in_z_band && has_xy && has_e && de > 0.0) {
                const double dist = std::hypot(nx - cur_x, ny - cur_y);
                if (dist > 0.05) {
                    if (std::abs(cur_f - target_concave_f) <= 90.0) {
                        stats.saw_speed_concave = true;
                        stats.max_e_per_mm_at_concave_speed = std::max(stats.max_e_per_mm_at_concave_speed, de / dist);
                    }
                    if (std::abs(cur_f - target_convex_f) <= 90.0)
                        stats.saw_speed_convex = true;
                    if (std::abs(cur_f - target_straight_f) <= 90.0)
                        stats.saw_speed_straight = true;
                }
            }
            if (has_xy) { cur_x = nx; cur_y = ny; }
        }
    }
    return stats;
}

DynamicPrintConfig make_base_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict("layer_height", "0.2");
    cfg.set_deserialize_strict("initial_layer_print_height", "0.2");
    cfg.set_deserialize_strict("wall_loops", "3");
    cfg.set_deserialize_strict("outer_wall_speed", "120");
    cfg.set_deserialize_strict("inner_wall_speed", "150");
    cfg.set_deserialize_strict("filament_max_volumetric_speed", "20");
    cfg.set_deserialize_strict("bridge_speed", "20");
    cfg.set_deserialize_strict("bridge_flow", "0.70");
    cfg.set_deserialize_strict("enable_overhang_speed", "1");
    cfg.set_deserialize_strict("overhang_1_4_speed", "80");
    cfg.set_deserialize_strict("overhang_2_4_speed", "60");
    cfg.set_deserialize_strict("overhang_3_4_speed", "40");
    cfg.set_deserialize_strict("overhang_4_4_speed", "20");
    cfg.set_deserialize_strict("default_acceleration", "5000");
    cfg.set_deserialize_strict("outer_wall_acceleration", "4000");
    cfg.set_deserialize_strict("enable_support", "0");
    cfg.set_deserialize_strict("skirt_loops", "0");
    cfg.set_deserialize_strict("brim_width", "0");
    cfg.set_deserialize_strict("close_fan_the_first_x_layers", "1");
    cfg.set_deserialize_strict("fan_min_speed", "80");
    cfg.set_deserialize_strict("fan_max_speed", "80");
    cfg.set_deserialize_strict("enable_overhang_bridge_fan", "1");
    cfg.set_deserialize_strict("overhang_fan_speed", "100");
    cfg.set_deserialize_strict("slow_down_for_layer_cooling", "0");
    cfg.set_deserialize_strict("enable_arc_fitting", "0");
    return cfg;
}

} // namespace

TEST_CASE("Disabling geometry-aware overhangs preserves stock G-code byte-for-byte", "[OverhangGeometry]")
{
    // Female concave-overhang bore (hole shrinks from R=8.0 to R=4.5 over 3 mm => ~50 deg overhang)
    TriangleMesh mesh = make_tapered_tube(50.0, 50.0, 0.0, 3.0, 14.0, 14.0, 8.0, 4.5, 48);

    DynamicPrintConfig cfg_stock = make_base_config();
    cfg_stock.set_deserialize_strict("enable_geometry_overhangs", "0");

    DynamicPrintConfig cfg_modified_disabled = make_base_config();
    cfg_modified_disabled.set_deserialize_strict("enable_geometry_overhangs", "0");
    cfg_modified_disabled.set_deserialize_strict("overhang_concave_speed", "9");
    cfg_modified_disabled.set_deserialize_strict("overhang_concave_flow", "1.25");
    cfg_modified_disabled.set_deserialize_strict("overhang_concave_fan_speed", "50");

    const std::string gcode_a = Test::slice({mesh}, cfg_stock);
    const std::string gcode_b = Test::slice({mesh}, cfg_modified_disabled);

    REQUIRE(extract_executable_gcode(gcode_a) == extract_executable_gcode(gcode_b));
}

TEST_CASE("Applies independent Straight, Convex, and Concave overhang profiles", "[OverhangGeometry]")
{
    // Three distinct overhanging features on one plate:
    // 1. Female concave bore: inner radius shrinks 8.0 -> 3.5 over 3 mm (steep concave overhang)
    // 2. Male convex frustum: outer radius expands 5.0 -> 9.5 over 3 mm (steep convex overhang)
    // 3. Straight overhang ramp: back face expands 8.0 -> 12.5 over 3 mm (steep straight overhang)
    TriangleMesh concave_bore = make_tapered_tube(30.0, 30.0, 0.0, 3.0, 14.0, 14.0, 8.0, 3.5, 48);
    TriangleMesh convex_screw = make_tapered_tube(80.0, 30.0, 0.0, 3.0, 5.0,  9.5,  0.0, 0.0, 48);
    TriangleMesh straight_ramp = make_straight_overhang_prism(120.0, 20.0, 20.0, 8.0, 12.5, 3.0);

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_deserialize_strict("enable_geometry_overhangs", "1");
    cfg.set_deserialize_strict("overhang_geometry_min_overhang", "25");
    cfg.set_deserialize_strict("overhang_geometry_max_radius", "25");
    cfg.set_deserialize_strict("overhang_concave_speed", "11");
    cfg.set_deserialize_strict("overhang_concave_flow", "1.15");
    cfg.set_deserialize_strict("overhang_concave_acceleration", "1200");
    cfg.set_deserialize_strict("overhang_concave_fan_speed", "55");
    cfg.set_deserialize_strict("overhang_convex_speed", "37");
    cfg.set_deserialize_strict("overhang_convex_flow", "1.0");
    cfg.set_deserialize_strict("overhang_convex_fan_speed", "95");
    cfg.set_deserialize_strict("overhang_straight_speed", "23");
    cfg.set_deserialize_strict("overhang_straight_flow", "0.95");

    const std::string gcode = Test::slice({concave_bore, convex_screw, straight_ramp}, cfg);

    // 55% fan => S140; 95% fan => S242
    const GCodeFeatureStats stats = inspect_gcode(
        gcode,
        11.0 * 60.0,  // F660 concave
        37.0 * 60.0,  // F2220 convex
        23.0 * 60.0,  // F1380 straight
        1200,         // concave accel
        140,          // 55% fan
        242           // 95% fan
    );

    REQUIRE_FALSE(stats.saw_leaked_marker);
    REQUIRE(stats.saw_speed_concave);
    REQUIRE(stats.saw_speed_convex);
    REQUIRE(stats.saw_speed_straight);
    REQUIRE(stats.saw_accel_concave);
    REQUIRE(stats.saw_fan_concave);
    REQUIRE(stats.saw_fan_convex);

    // Verify flow boost decoupling: concave_flow = 1.15 produces more E/mm than concave_flow = 0.85
    DynamicPrintConfig cfg_low_flow = cfg;
    cfg_low_flow.set_deserialize_strict("overhang_concave_flow", "0.85");
    const std::string gcode_low = Test::slice({concave_bore}, cfg_low_flow);
    const std::string gcode_high = Test::slice({concave_bore}, cfg);

    const auto stats_low  = inspect_gcode(gcode_low,  11.0 * 60.0, 37.0 * 60.0, 23.0 * 60.0, 1200, 140, 242);
    const auto stats_high = inspect_gcode(gcode_high, 11.0 * 60.0, 37.0 * 60.0, 23.0 * 60.0, 1200, 140, 242);
    REQUIRE(stats_high.max_e_per_mm_at_concave_speed > stats_low.max_e_per_mm_at_concave_speed * 1.25);
}

TEST_CASE("Forces Inner/Outer wall order selectively on concave overhang islands", "[OverhangGeometry]")
{
    TriangleMesh concave_bore = make_tapered_tube(30.0, 30.0, 0.0, 3.0, 14.0, 14.0, 8.0, 3.5, 48);
    TriangleMesh convex_screw = make_tapered_tube(80.0, 30.0, 0.0, 3.0, 5.0,  9.5,  0.0, 0.0, 48);

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_deserialize_strict("wall_sequence", "outer wall/inner wall");
    cfg.set_deserialize_strict("enable_geometry_overhangs", "1");
    cfg.set_deserialize_strict("overhang_concave_inner_first", "1");

    Model model;
    Print print;
    Test::init_print({concave_bore, convex_screw}, print, model, cfg);
    print.process();

    // Object 0 = concave bore (should switch to Inner/Outer: first perimeter entity is inner erPerimeter)
    // Object 1 = convex screw (should stay Outer/Inner: first perimeter entity is outer erExternalPerimeter / erOverhangPerimeter)
    REQUIRE(print.objects().size() == 2);
    auto first_role_on_layer = [](const PrintObject *obj, size_t layer_idx) -> ExtrusionRole {
        const Layer *layer = obj->get_layer(layer_idx);
        const ExtrusionEntityCollection &perims = layer->regions().front()->perimeters;
        for (const ExtrusionEntity *e : perims.entities) {
            if (const auto *coll = dynamic_cast<const ExtrusionEntityCollection *>(e)) {
                for (const ExtrusionEntity *child : coll->entities)
                    if (child)
                        return child->role();
            } else if (e) {
                return e->role();
            }
        }
        return erNone;
    };

    const ExtrusionRole concave_first_role = first_role_on_layer(print.objects()[0], 5);
    const ExtrusionRole convex_first_role  = first_role_on_layer(print.objects()[1], 5);

    REQUIRE(concave_first_role == erPerimeter);
    REQUIRE((convex_first_role == erExternalPerimeter || convex_first_role == erOverhangPerimeter));
}

TEST_CASE("Outer wall geometry profiles apply on 0% overhang walls and obey Feature #36 precedence", "[OverhangGeometry][OuterWallGeometry]")
{
    // Pure vertical 0%-overhang hollow cylinder (outer R = 14 mm convex, inner bore R = 6 mm concave)
    TriangleMesh vertical_tube = make_tapered_tube(35.0, 35.0, 0.0, 2.0, 14.0, 14.0, 6.0, 6.0, 48);
    // Pure vertical 0%-overhang rectangular block (straight outer walls)
    TriangleMesh straight_box  = make_cube(20.0, 20.0, 2.0);
    straight_box.translate(Vec3f(70.f, 25.f, 0.f));

    SECTION("Inert when enable_outer_wall_geometry is false") {
        DynamicPrintConfig cfg_default = make_base_config();
        DynamicPrintConfig cfg_populated = cfg_default;
        cfg_populated.set_deserialize_strict("enable_outer_wall_geometry", "0");
        cfg_populated.set_deserialize_strict("outer_wall_concave_speed", "19");
        cfg_populated.set_deserialize_strict("outer_wall_concave_flow", "1.15");
        cfg_populated.set_deserialize_strict("outer_wall_convex_speed", "47");
        cfg_populated.set_deserialize_strict("outer_wall_straight_speed", "73");

        const std::string g_def = Test::slice({vertical_tube, straight_box}, cfg_default);
        const std::string g_pop = Test::slice({vertical_tube, straight_box}, cfg_populated);
        REQUIRE(extract_executable_gcode(g_def) == extract_executable_gcode(g_pop));
    }

    SECTION("Applies distinct speed, flow, acceleration, and fan on 0% overhang Concave/Convex/Straight walls") {
        DynamicPrintConfig cfg = make_base_config();
        cfg.set_deserialize_strict("enable_overhang_speed", "0");
        cfg.set_deserialize_strict("enable_geometry_overhangs", "0");
        cfg.set_deserialize_strict("enable_outer_wall_geometry", "1");
        cfg.set_deserialize_strict("outer_wall_geometry_max_radius", "25");
        cfg.set_deserialize_strict("outer_wall_concave_speed", "19");
        cfg.set_deserialize_strict("outer_wall_concave_flow", "1.15");
        cfg.set_deserialize_strict("outer_wall_concave_acceleration", "900");
        cfg.set_deserialize_strict("outer_wall_concave_fan_speed", "65");
        cfg.set_deserialize_strict("outer_wall_convex_speed", "47");
        cfg.set_deserialize_strict("outer_wall_convex_fan_speed", "85");
        cfg.set_deserialize_strict("outer_wall_straight_speed", "73");

        const std::string gcode = Test::slice({vertical_tube, straight_box}, cfg);
        // 65% fan => S165, 85% fan => S216
        const GCodeFeatureStats stats = inspect_gcode(
            gcode,
            19.0 * 60.0, // F1140 concave
            47.0 * 60.0, // F2820 convex
            73.0 * 60.0, // F4380 straight
            900,         // concave accel
            165,         // 65% fan
            216          // 85% fan
        );

        REQUIRE_FALSE(stats.saw_leaked_marker);
        REQUIRE(stats.saw_speed_concave);
        REQUIRE(stats.saw_speed_convex);
        REQUIRE(stats.saw_speed_straight);
        REQUIRE(stats.saw_accel_concave);
        REQUIRE(stats.saw_fan_concave);
        REQUIRE(stats.saw_fan_convex);

        // Flow ratio check on 0%-overhang concave bore
        DynamicPrintConfig cfg_low = cfg;
        cfg_low.set_deserialize_strict("outer_wall_concave_flow", "0.85");
        const auto stats_low  = inspect_gcode(Test::slice({vertical_tube}, cfg_low),  19.0 * 60.0, 47.0 * 60.0, 73.0 * 60.0, 900, 165, 216);
        const auto stats_high = inspect_gcode(Test::slice({vertical_tube}, cfg),      19.0 * 60.0, 47.0 * 60.0, 73.0 * 60.0, 900, 165, 216);
        REQUIRE(stats_high.max_e_per_mm_at_concave_speed > stats_low.max_e_per_mm_at_concave_speed * 1.25);
    }

    SECTION("Precedence with Feature #36: overhang profile governs overhanging arcs, outer-wall profile caps 0% arcs") {
        TriangleMesh overhanging_bore = make_tapered_tube(90.0, 35.0, 0.0, 2.4, 14.0, 14.0, 8.0, 4.0, 48);

        DynamicPrintConfig cfg = make_base_config();
        cfg.set_deserialize_strict("enable_geometry_overhangs", "1");
        cfg.set_deserialize_strict("overhang_concave_speed", "11");
        cfg.set_deserialize_strict("overhang_concave_acceleration", "700");
        cfg.set_deserialize_strict("enable_outer_wall_geometry", "1");
        cfg.set_deserialize_strict("outer_wall_concave_speed", "29");
        cfg.set_deserialize_strict("outer_wall_concave_acceleration", "1400");

        const std::string gcode = Test::slice({vertical_tube, overhanging_bore}, cfg);
        // Check that BOTH overhang concave speed (11 mm/s -> F660, accel 700) AND supported concave speed (29 mm/s -> F1740) appear.
        const GCodeFeatureStats stats = inspect_gcode(
            gcode,
            11.0 * 60.0, // F660 concave overhang (Feature #36 wins)
            29.0 * 60.0, // F1740 supported 0%-overhang concave wall (FEAT-1 caps instead of jumping to 120 mm/s)
            120.0 * 60.0,
            700,
            -1,
            -1
        );
        REQUIRE_FALSE(stats.saw_leaked_marker);
        REQUIRE(stats.saw_speed_concave);
        REQUIRE(stats.saw_speed_convex); // here reused to check 29 mm/s (F1740)
        REQUIRE(stats.saw_accel_concave);
    }
}

TEST_CASE("Arachne unscaled erOverhangPerimeter does not divide geometry flow by bridge_flow", "[OverhangGeometry]")
{
    TriangleMesh concave_bore = make_tapered_tube(40.0, 40.0, 0.0, 3.0, 14.0, 14.0, 8.0, 3.2, 48);

    DynamicPrintConfig cfg_bf_low = make_base_config();
    cfg_bf_low.set_deserialize_strict("wall_generator", "arachne");
    cfg_bf_low.set_deserialize_strict("thick_bridges", "0");
    cfg_bf_low.set_deserialize_strict("outer_wall_line_width", "0.5");
    cfg_bf_low.set_deserialize_strict("inner_wall_line_width", "0.5");
    cfg_bf_low.set_deserialize_strict("bridge_flow", "0.65");
    cfg_bf_low.set_deserialize_strict("enable_geometry_overhangs", "1");
    cfg_bf_low.set_deserialize_strict("overhang_concave_speed", "12");
    cfg_bf_low.set_deserialize_strict("overhang_concave_flow", "1.0");

    DynamicPrintConfig cfg_bf_unit = cfg_bf_low;
    cfg_bf_unit.set_deserialize_strict("bridge_flow", "1.0");

    const auto st_low  = inspect_gcode(Test::slice({concave_bore}, cfg_bf_low),  12.0 * 60.0, 35.0 * 60.0, 25.0 * 60.0, 0, -1, -1);
    const auto st_unit = inspect_gcode(Test::slice({concave_bore}, cfg_bf_unit), 12.0 * 60.0, 35.0 * 60.0, 25.0 * 60.0, 0, -1, -1);

    REQUIRE(st_low.saw_speed_concave);
    REQUIRE(st_unit.saw_speed_concave);
    // Must stay invariant to bridge_flow (not inflated by 1 / 0.65 = +53.8% over-extrusion!).
    REQUIRE(std::abs(st_low.max_e_per_mm_at_concave_speed - st_unit.max_e_per_mm_at_concave_speed) < 0.0015);
}

TEST_CASE("Inner/Outer/Inner switches thin overhanging pillars to Inner/Outer and clamps scarf seams before mid-air overhangs", "[OverhangGeometry]")
{
    // Thin 1.9 mm pillar along X=[20, 21.9] whose +Y doorway arch overhangs from Y=26 at Z=0..2 to Y=33.5 at Z=4.0 (~75 deg doorway arch step).
    indexed_triangle_set its;
    its.vertices = {
        {20.0f, 20.0f, 0.0f}, {21.9f, 20.0f, 0.0f}, {21.9f, 26.0f, 0.0f}, {20.0f, 26.0f, 0.0f},
        {20.0f, 20.0f, 2.0f}, {21.9f, 20.0f, 2.0f}, {21.9f, 26.0f, 2.0f}, {20.0f, 26.0f, 2.0f},
        {20.0f, 20.0f, 4.0f}, {21.9f, 20.0f, 4.0f}, {21.9f, 33.5f, 4.0f}, {20.0f, 33.5f, 4.0f},
    };
    its.indices = {
        {0, 2, 1}, {0, 3, 2}, // bottom
        {8, 9, 10}, {8, 10, 11}, // top
        {0, 1, 5}, {0, 5, 4}, {4, 5, 9}, {4, 9, 8}, // front (vertical)
        {2, 3, 7}, {2, 7, 6}, {6, 7, 11}, {6, 11, 10}, // back (vertical then steep overhang)
        {0, 4, 7}, {0, 7, 3}, {4, 8, 11}, {4, 11, 7}, // left
        {1, 2, 6}, {1, 6, 5}, {5, 6, 10}, {5, 10, 9}, // right
    };
    TriangleMesh pillar(std::move(its));

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_deserialize_strict("wall_generator", "arachne");
    cfg.set_deserialize_strict("wall_loops", "3");
    cfg.set_deserialize_strict("outer_wall_line_width", "0.5");
    cfg.set_deserialize_strict("inner_wall_line_width", "0.5");
    cfg.set_deserialize_strict("wall_sequence", "inner-outer-inner wall");
    cfg.set_deserialize_strict("overhang_wall_order", "default");
    cfg.set_deserialize_strict("unsupported_wall_last", "1");
    cfg.set_deserialize_strict("seam_slope_type", "all");
    cfg.set_deserialize_strict("seam_slope_min_length", "12");
    cfg.set_deserialize_strict("seam_position", "aligned");
    cfg.set_deserialize_strict("use_relative_e_distances", "1");
    cfg.set_deserialize_strict("gcode_comments", "1");

    const std::string gcode = Test::slice({pillar}, cfg);

    // On overhanging upper layers (Z in [2.6, 4.8]):
    // 1. Inner wall MUST print before Outer wall / Overhang wall (not Outer/Inner fallback).
    // 2. Zero sloped Z-extrusion scarf moves (`G1 ... Z... E...`) may occur inside `;TYPE:Overhang wall`.
    double cur_z = 0.0;
    std::string cur_type;
    std::string first_wall_type_on_oh_layer;
    int overhang_sloped_z_moves = 0;
    int overhang_blocks = 0;

    std::istringstream iss(gcode);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.rfind(";Z:", 0) == 0) {
            cur_z = std::stod(line.substr(3));
            cur_type.clear();
            continue;
        }
        if (cur_z < 2.6 || cur_z > 3.8)
            continue;
        if (line.rfind(";TYPE:", 0) == 0) {
            cur_type = line.substr(6);
            while (!cur_type.empty() && (cur_type.back() == '\r' || cur_type.back() == ' '))
                cur_type.pop_back();
            if (first_wall_type_on_oh_layer.empty() &&
                (cur_type == "Inner wall" || cur_type == "Outer wall" || cur_type == "Overhang wall"))
                first_wall_type_on_oh_layer = cur_type;
            if (cur_type == "Overhang wall")
                ++overhang_blocks;
        } else if (cur_type == "Overhang wall" && line.rfind("G1 ", 0) == 0) {
            if (line.find(" Z") != std::string::npos && line.find(" E") != std::string::npos)
                ++overhang_sloped_z_moves;
        }
    }

    REQUIRE(overhang_blocks > 0);
    CHECK(first_wall_type_on_oh_layer == "Inner wall");
    CHECK(overhang_sloped_z_moves == 0);
}

TEST_CASE("Extreme >= 85% cantilevered lip respects overhang_4_4_speed under geometry overhangs", "[OverhangGeometry]")
{
    // A 12x12 mm box from Z=0..2.0 mm topped by a wider shelf that steps out +0.46 mm on +Y
    // (92% unsupported on a 0.50 mm outer wall, matching a roof visor eave).
    indexed_triangle_set its;
    auto append_box = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
        const int b = int(its.vertices.size());
        its.vertices.emplace_back(float(x0), float(y0), float(z0));
        its.vertices.emplace_back(float(x1), float(y0), float(z0));
        its.vertices.emplace_back(float(x1), float(y1), float(z0));
        its.vertices.emplace_back(float(x0), float(y1), float(z0));
        its.vertices.emplace_back(float(x0), float(y0), float(z1));
        its.vertices.emplace_back(float(x1), float(y0), float(z1));
        its.vertices.emplace_back(float(x1), float(y1), float(z1));
        its.vertices.emplace_back(float(x0), float(y1), float(z1));
        const int f[12][3] = {
            {0,2,1},{0,3,2}, {4,5,6},{4,6,7},
            {0,1,5},{0,5,4}, {2,3,7},{2,7,6},
            {1,2,6},{1,6,5}, {3,0,4},{3,4,7}
        };
        for (const auto &tri : f)
            its.indices.emplace_back(b + tri[0], b + tri[1], b + tri[2]);
    };
    append_box(10.0, 10.0, 0.0, 24.0, 22.0, 2.02);
    append_box(10.0, 10.0, 2.0, 24.0, 22.46, 3.0);

    TriangleMesh shelf(std::move(its));

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_deserialize_strict("wall_generator", "arachne");
    cfg.set_deserialize_strict("outer_wall_line_width", "0.5");
    cfg.set_deserialize_strict("inner_wall_line_width", "0.5");
    cfg.set_deserialize_strict("enable_overhang_speed", "1");
    cfg.set_deserialize_strict("overhang_4_4_speed", "10");
    cfg.set_deserialize_strict("slowdown_for_curled_perimeters", "1");
    cfg.set_deserialize_strict("enable_geometry_overhangs", "1");
    cfg.set_deserialize_strict("overhang_straight_speed", "25");
    cfg.set_deserialize_strict("overhang_straight_flow", "1.0");
    cfg.set_deserialize_strict("use_relative_e_distances", "1");
    cfg.set_deserialize_strict("gcode_comments", "1");

    const std::string gcode = Test::slice({shelf}, cfg);

    // At Z=2.20 mm, the +0.46 mm straight lip must stay at ~10 mm/s (F600), not sped up to 25 mm/s (F1500).
    double cur_z = 0.0, cur_f = 0.0, cx = 0.0, cy = 0.0;
    std::string cur_type;
    int lip_moves = 0;
    double max_lip_speed = 0.0;

    auto parse = [](const std::string &l, const char *k, double &o) {
        const size_t p = l.find(k);
        if (p == std::string::npos) return false;
        o = std::atof(l.c_str() + p + 2);
        return true;
    };

    std::istringstream iss(gcode);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.rfind(";Z:", 0) == 0) {
            cur_z = std::stod(line.substr(3));
            cur_type.clear();
            continue;
        }
        if (std::abs(cur_z - 2.2) > 0.05)
            continue;
        if (line.rfind(";TYPE:", 0) == 0) {
            cur_type = line.substr(6);
            while (!cur_type.empty() && (cur_type.back() == '\r' || cur_type.back() == ' '))
                cur_type.pop_back();
        } else if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
            parse(line, " F", cur_f);
            const double px = cx, py = cy;
            const bool hx = parse(line, " X", cx);
            const bool hy = parse(line, " Y", cy);
            const size_t ep = line.find(" E");
            if (cur_type == "Overhang wall" && ep != std::string::npos && (hx || hy)) {
                const double de = std::atof(line.c_str() + ep + 2);
                const double dist = std::hypot(cx - px, cy - py);
                if (de > 0.0 && dist > 3.0) {
                    ++lip_moves;
                    max_lip_speed = std::max(max_lip_speed, cur_f / 60.0);
                }
            }
        }
    }

    REQUIRE(lip_moves > 0);
    CHECK(max_lip_speed <= 12.0);
}
