#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/BridgeTierPartition.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// Build a clean two-span bridge test model (each bridge sits between two 6 mm wide pillars,
// height 4.0 mm, topped by a 1.0 mm deck from Z=4.0..5.0):
//   - Short bridge: 4 mm clear span (x in [6, 10]), y in [0, 8]
//   - Long bridge: 30 mm clear span (x in [16, 46]), y in [0, 8]
TriangleMesh make_dual_span_bridge_mesh()
{
    auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
        TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
        m.translate(float(x0), float(y0), float(z0));
        return m;
    };

    // Three pillars supporting a 4 mm span and a 30 mm span under a single continuous top deck.
    TriangleMesh combined = box(0.0, 0.0, 0.0, 6.0, 8.0, 4.0);        // left pillar
    combined.merge(box(10.0, 0.0, 0.0, 16.0, 8.0, 4.0));              // middle pillar (gap = 4 mm)
    combined.merge(box(46.0, 0.0, 0.0, 52.0, 8.0, 4.0));              // right pillar (gap = 30 mm)
    combined.merge(box(0.0, 0.0, 4.0, 52.0, 8.0, 5.0));               // continuous bridge roof
    return combined;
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

void collect_bridge_tiers(const ExtrusionEntity *entity, std::vector<int8_t> &tiers_out)
{
    if (!entity)
        return;
    if (const auto *coll = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        for (const ExtrusionEntity *child : coll->entities)
            collect_bridge_tiers(child, tiers_out);
    } else if (const auto *path = dynamic_cast<const ExtrusionPath *>(entity)) {
        if (path->role() == erBridgeInfill)
            tiers_out.push_back(path->bridge_tier);
    } else if (const auto *mp = dynamic_cast<const ExtrusionMultiPath *>(entity)) {
        for (const ExtrusionPath &p : mp->paths)
            if (p.role() == erBridgeInfill)
                tiers_out.push_back(p.bridge_tier);
    } else if (const auto *loop = dynamic_cast<const ExtrusionLoop *>(entity)) {
        for (const ExtrusionPath &p : loop->paths)
            if (p.role() == erBridgeInfill)
                tiers_out.push_back(p.bridge_tier);
    }
}

} // namespace

TEST_CASE("Disabling length-tiered bridges matches stock G-code byte-for-byte", "[LengthTieredBridges]")
{
    DynamicPrintConfig cfg_stock = DynamicPrintConfig::full_print_config();
    cfg_stock.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" }
    });

    DynamicPrintConfig cfg_off = cfg_stock;
    cfg_off.set_deserialize_strict({
        { "enable_length_tiered_bridges", false },
        { "bridge_short_speed", 90.0 },
        { "bridge_long_speed", 15.0 },
        { "bridge_fan_prespin_ms", 0 }
    });

    const std::string gcode_stock = extract_executable_gcode(Test::slice({ make_dual_span_bridge_mesh() }, cfg_stock));
    const std::string gcode_off   = extract_executable_gcode(Test::slice({ make_dual_span_bridge_mesh() }, cfg_off));

    REQUIRE(gcode_off == gcode_stock);
}

TEST_CASE("Dual-span bridge applies tier speeds, fan control, pre-spin, and strips all internal markers", "[LengthTieredBridges]")
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" },
        { "wall_loops", 2 },
        { "sparse_infill_density", "15%" },
        { "enable_length_tiered_bridges", true },
        { "bridge_tier_short_max_len", 5.0 },
        { "bridge_tier_medium_max_len", 20.0 },
        { "bridge_short_speed", 80.0 },
        { "bridge_medium_speed", 50.0 },
        { "bridge_long_speed", 25.0 },
        { "bridge_short_fan_speed", -1 },
        { "bridge_long_fan_speed", 100 },
        { "bridge_fan_prespin_ms", 300 },
        { "fan_min_speed", 40 },
        { "fan_max_speed", 40 },
        { "close_fan_the_first_x_layers", 1 },
        { "full_fan_speed_layer", 2 },
        { "filament_max_volumetric_speed", 25.0 },
        { "slow_down_for_layer_cooling", false },
        { "gcode_comments", true }
    });

    Print print;
    Model model;
    Test::init_print({ make_dual_span_bridge_mesh() }, print, model, cfg);
    const std::string gcode = Test::gcode(print);

    // 1. ZERO internal cooling markers leak into exported G-code.
    REQUIRE(gcode.find(";_BRIDGE_TIER_FAN") == std::string::npos);

    // 2. Both Tier 0 (Short) and Tier 2 (Long) erBridgeInfill paths exist in sliced PrintObject.
    REQUIRE(print.objects().size() == 1);
    bool has_tier0 = false;
    bool has_tier2 = false;
    for (const Layer *layer : print.objects()[0]->layers()) {
        for (const LayerRegion *reg : layer->regions()) {
            std::vector<int8_t> tiers;
            for (const ExtrusionEntity *e : reg->fills.entities)
                collect_bridge_tiers(e, tiers);
            for (int8_t t : tiers) {
                if (t == 0) has_tier0 = true;
                if (t == 2) has_tier2 = true;
            }
        }
    }
    REQUIRE(has_tier0);
    REQUIRE(has_tier2);

    // 3. Parse the bridge layer (~Z=4.2) in exported G-code and verify:
    //    - Short bridge extrusions run at ~80 mm/s (F4800) with NO 100% fan spike (M106 S255).
    //    - Long bridge extrusions run at ~25 mm/s (F1500) WITH M106 S255 active.
    //    - Pre-spin emits M106 S255 strictly BEFORE the first Long bridge extrusion line.
    bool        in_bridge_layer        = false;
    bool        in_bridge_type         = false;
    int         current_fan_s          = 0;
    double      current_f              = 0.0;
    bool        saw_short_speed_no_100 = false;
    bool        saw_long_speed_100     = false;
    int         m106_255_line_idx       = -1;
    int         long_bridge_type_idx    = -1;
    int         first_long_extrude_idx  = -1;
    int         last_bridge_type_idx    = -1;
    int         line_num                = 0;
    std::string bridge_layer_debug;

    std::istringstream iss(gcode);
    std::string        line;
    while (std::getline(iss, line)) {
        ++line_num;
        if (line.rfind(";Z:", 0) == 0) {
            const double z = std::stod(line.substr(3));
            in_bridge_layer = (z >= 4.05 && z <= 4.35);
            continue;
        }
        if (line.rfind("M106 ", 0) == 0) {
            const size_t spos = line.find('S');
            if (spos != std::string::npos) {
                current_fan_s = std::atoi(line.c_str() + spos + 1);
                if (in_bridge_layer && current_fan_s >= 254 && first_long_extrude_idx < 0)
                    m106_255_line_idx = line_num;
            }
            if (in_bridge_layer)
                bridge_layer_debug += std::to_string(line_num) + ": " + line + "\n";
            continue;
        }
        if (line.rfind("G1 ", 0) == 0) {
            const size_t fpos = line.find(" F");
            if (fpos != std::string::npos) {
                current_f = std::atof(line.c_str() + fpos + 2);
                if (in_bridge_layer)
                    bridge_layer_debug += std::to_string(line_num) + ": " + line + "\n";
            }
        }
        if (!in_bridge_layer)
            continue;

        if (line.rfind(";TYPE:", 0) == 0) {
            in_bridge_type = (line.find("Bridge") != std::string::npos);
            if (in_bridge_type)
                last_bridge_type_idx = line_num;
            bridge_layer_debug += std::to_string(line_num) + ": " + line + "\n";
            continue;
        }
        if (line.rfind("G1 ", 0) == 0) {
            const bool is_extrude = (line.find(" E") != std::string::npos) &&
                                    (line.find(" X") != std::string::npos || line.find(" Y") != std::string::npos);
            if (in_bridge_type && is_extrude) {
                const double speed_mm_s = current_f / 60.0;
                if (std::abs(speed_mm_s - 80.0) < 2.0 && current_fan_s < 200)
                    saw_short_speed_no_100 = true;
                if (std::abs(speed_mm_s - 25.0) < 2.0 && current_fan_s >= 254) {
                    saw_long_speed_100 = true;
                    if (first_long_extrude_idx < 0) {
                        first_long_extrude_idx = line_num;
                        long_bridge_type_idx   = last_bridge_type_idx;
                    }
                }
            }
        }
    }

    INFO("Bridge layer trace:\n" << bridge_layer_debug);
    REQUIRE(saw_short_speed_no_100);
    REQUIRE(saw_long_speed_100);
    REQUIRE(m106_255_line_idx > 0);
    REQUIRE(long_bridge_type_idx > 0);
    // Pre-spin emits M106 S255 strictly BEFORE entering the Long bridge `;TYPE:Bridge` section!
    REQUIRE(m106_255_line_idx < long_bridge_type_idx);
    REQUIRE(first_long_extrude_idx > m106_255_line_idx);
}

TEST_CASE("Bridge fan pre-spin works on regular bridges with length-tiered bridges disabled", "[LengthTieredBridges]")
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" },
        { "wall_loops", 2 },
        { "sparse_infill_density", "15%" },
        { "enable_length_tiered_bridges", false },
        { "bridge_fan_prespin_ms", 400 },
        { "fan_min_speed", { 20 } },
        { "fan_max_speed", { 20 } },
        { "overhang_fan_speed", { 100 } },
        { "overhang_fan_threshold", { "95%" } },
        { "close_fan_the_first_x_layers", { 0 } },
        { "full_fan_speed_layer", { 0 } },
        { "gcode_comments", true }
    });

    const std::string gcode = Test::slice({ make_dual_span_bridge_mesh() }, cfg);

    bool in_bridge_layer = false;
    int  m106_255_line   = -1;
    int  first_bridge_type_line = -1;
    int  line_num = 0;

    std::istringstream iss(gcode);
    std::string        line;
    while (std::getline(iss, line)) {
        ++line_num;
        if (line.rfind(";Z:", 0) == 0) {
            const double z = std::stod(line.substr(3));
            in_bridge_layer = (z >= 4.05 && z <= 4.35);
            continue;
        }
        if (!in_bridge_layer)
            continue;
        if (line.rfind("M106 ", 0) == 0) {
            const size_t spos = line.find('S');
            if (spos != std::string::npos) {
                const int s = std::atoi(line.c_str() + spos + 1);
                if (s >= 254 && m106_255_line < 0)
                    m106_255_line = line_num;
            }
        } else if (line.rfind(";TYPE:Bridge", 0) == 0 && first_bridge_type_line < 0) {
            first_bridge_type_line = line_num;
        }
    }

    REQUIRE(m106_255_line > 0);
    REQUIRE(first_bridge_type_line > 0);
    REQUIRE(m106_255_line < first_bridge_type_line);
}

TEST_CASE("bridge_print_together Option A: prints bridge infill together with adjacent overhang perimeter edges per span", "[LengthTieredBridges]")
{
    auto slice_with_option = [](bool together) {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", false },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
            { "wall_loops", 2 },
            { "sparse_infill_density", "15%" },
            { "enable_length_tiered_bridges", false },
            { "bridge_print_together", together },
            { "use_relative_e_distances", true },
            { "gcode_comments", true }
        });
        return Test::slice({ make_dual_span_bridge_mesh() }, cfg);
    };

    struct LayerTypeStats {
        int    overhang_before_first_bridge = 0;
        int    overhang_after_first_bridge  = 0;
        int    bridge_blocks                = 0;
        int    non_monotonic_bridge_blocks  = 0;
        double bridge_e                     = 0.0;
        double total_e                      = 0.0;
        double max_bridge_or_oh_y           = -1e9;
        double min_bridge_or_oh_y           =  1e9;
        std::string diag;
    };

    auto inspect_bridge_layer = [](const std::string &gcode) -> LayerTypeStats {
        LayerTypeStats st;
        bool           in_bridge_layer = false;
        bool           seen_bridge     = false;
        std::string    cur_type;
        double         cur_x = 0.0, cur_y = 0.0;
        std::vector<double> block_strand_ys;
        std::ostringstream  diag;

        auto flush_bridge_block = [&]() {
            if (block_strand_ys.size() >= 3) {
                int pos_steps = 0, neg_steps = 0;
                for (size_t i = 1; i < block_strand_ys.size(); ++i) {
                    const double dy = block_strand_ys[i] - block_strand_ys[i - 1];
                    if (dy > 0.15) ++pos_steps;
                    else if (dy < -0.15) ++neg_steps;
                }
                if (pos_steps > 0 && neg_steps > 0) {
                    ++st.non_monotonic_bridge_blocks;
                    diag << "NON-MONO block ys:";
                    for (double y : block_strand_ys) diag << " " << y;
                    diag << "\n";
                }
            }
            block_strand_ys.clear();
        };

        auto parse_coord = [](const std::string &line, const char *key, double &out) -> bool {
            const size_t p = line.find(key);
            if (p == std::string::npos)
                return false;
            out = std::atof(line.c_str() + p + 2);
            return true;
        };

        std::istringstream iss(gcode);
        std::string        line;
        while (std::getline(iss, line)) {
            if (line.rfind(";Z:", 0) == 0) {
                flush_bridge_block();
                const double z = std::stod(line.substr(3));
                in_bridge_layer = (z >= 4.05 && z <= 4.35);
                cur_type.clear();
                continue;
            }
            if (!in_bridge_layer)
                continue;
            if (line.rfind(";TYPE:", 0) == 0) {
                flush_bridge_block();
                cur_type = line.substr(6);
                if (cur_type == "Bridge") {
                    seen_bridge = true;
                    ++st.bridge_blocks;
                } else if (cur_type == "Overhang wall") {
                    if (seen_bridge)
                        ++st.overhang_after_first_bridge;
                    else
                        ++st.overhang_before_first_bridge;
                }
            } else if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
                const double prev_x = cur_x, prev_y = cur_y;
                const bool has_x = parse_coord(line, " X", cur_x);
                const bool has_y = parse_coord(line, " Y", cur_y);
                const size_t epos = line.find(" E");
                if (epos != std::string::npos && (has_x || has_y)) {
                    const double e = std::atof(line.c_str() + epos + 2);
                    if (e > 0.0) {
                        st.total_e += e;
                        if (cur_type == "Bridge") {
                            st.bridge_e += e;
                            const double dx = std::abs(cur_x - prev_x);
                            const double dy = std::abs(cur_y - prev_y);
                            if (dx > 5.0 && dy < 0.2) {
                                const double mid_y = 0.5 * (prev_y + cur_y);
                                block_strand_ys.push_back(mid_y);
                                st.min_bridge_or_oh_y = std::min(st.min_bridge_or_oh_y, mid_y);
                                st.max_bridge_or_oh_y = std::max(st.max_bridge_or_oh_y, mid_y);
                            }
                        } else if (cur_type == "Overhang wall") {
                            const double dx = std::abs(cur_x - prev_x);
                            const double dy = std::abs(cur_y - prev_y);
                            if (dx > 5.0 && dy < 0.2) {
                                const double mid_y = 0.5 * (prev_y + cur_y);
                                diag << "OH strand y=" << mid_y << " x=" << prev_x << "->" << cur_x << "\n";
                                st.min_bridge_or_oh_y = std::min(st.min_bridge_or_oh_y, mid_y);
                                st.max_bridge_or_oh_y = std::max(st.max_bridge_or_oh_y, mid_y);
                            }
                        }
                    }
                }
            }
        }
        flush_bridge_block();
        st.diag = diag.str();
        return st;
    };

    const std::string gcode_off = slice_with_option(false);
    const std::string gcode_on  = slice_with_option(true);

    const LayerTypeStats st_off = inspect_bridge_layer(gcode_off);
    const LayerTypeStats st_on  = inspect_bridge_layer(gcode_on);

    REQUIRE(st_off.bridge_blocks >= 2);
    REQUIRE(st_on.bridge_blocks >= 2);

    // With Option A + welded bridge ribbon enabled, bridge-adjacent overhang walls are detached from
    // pillar Pass 1, promoted to full ;TYPE:Bridge settings (no trailing Overhang wall hanging off),
    // tucked slightly inward, and printed inline in one monotonic serpentine bridge ribbon.
    INFO("OFF diag:\n" << st_off.diag << "\nON diag:\n" << st_on.diag);
    CHECK(st_on.overhang_before_first_bridge < st_off.overhang_before_first_bridge);
    CHECK(st_on.overhang_after_first_bridge == 0);
    CHECK(st_on.non_monotonic_bridge_blocks == 0);
    CHECK(st_on.bridge_e > st_off.bridge_e);
    // Outer bridge edges are tucked strictly inward compared to the stock overhanging outer walls.
    // Outer welded bridge edges never exceed the original object outer envelope.
    const double span_y_off = st_off.max_bridge_or_oh_y - st_off.min_bridge_or_oh_y;
    const double span_y_on  = st_on.max_bridge_or_oh_y  - st_on.min_bridge_or_oh_y;
    CHECK(span_y_on <= span_y_off + 0.05);

    // Conservation check: total extruded plastic stays consistent (allowing extra full welded strand(s) inside envelope).
    REQUIRE(st_off.total_e > 1.0);
    CHECK(std::abs(st_on.total_e - st_off.total_e) / st_off.total_e < 0.16);
}

TEST_CASE("bridge_print_together preserves all outer edge strands on 1-wall 6mm multi-span coupon", "[LengthTieredBridges]")
{
    // Exact 6 mm wide coupon geometry (5, 15, 30, 50 mm spans separated by 4 mm pillars).
    auto make_coupon = []() {
        auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
            TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
            m.translate(float(x0), float(y0), float(z0));
            return m;
        };
        const std::vector<double> spans = { 5.0, 15.0, 30.0, 50.0 };
        const double bw = 6.0, ph = 5.0, base_h = 1.2, deck_h = 1.6, pillar_len = 4.0;
        double total_x = pillar_len;
        for (double sp : spans) total_x += sp + pillar_len;
        TriangleMesh m = box(0.0, 0.0, 0.0, total_x, bw, base_h);
        double cx = 0.0;
        m.merge(box(cx, 0.0, base_h - 0.05, cx + pillar_len, bw, base_h + ph + 0.05));
        cx += pillar_len;
        for (double sp : spans) {
            cx += sp;
            m.merge(box(cx, 0.0, base_h - 0.05, cx + pillar_len, bw, base_h + ph + 0.05));
            cx += pillar_len;
        }
        m.merge(box(0.0, 0.0, base_h + ph, total_x, bw, base_h + ph + deck_h));
        return m;
    };

    auto slice_coupon = [&](bool together, int walls) {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", false },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
            { "wall_loops", walls },
            { "sparse_infill_density", "15%" },
            { "enable_length_tiered_bridges", false },
            { "bridge_print_together", together },
            { "use_relative_e_distances", true },
            { "gcode_comments", true }
        });
        return Test::slice({ make_coupon() }, cfg);
    };

    auto count_long_strands = [](const std::string &gcode, double min_dx) {
        int bridge_n = 0, oh_n = 0, outer_n = 0;
        bool in_layer = false;
        std::string cur_type;
        double cx = 0.0, cy = 0.0;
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
                const double z = std::stod(line.substr(3));
                in_layer = (z >= 6.25 && z <= 6.55);
                cur_type.clear();
                continue;
            }
            if (!in_layer) continue;
            if (line.rfind(";TYPE:", 0) == 0) {
                cur_type = line.substr(6);
            } else if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
                const double px = cx, py = cy;
                const bool hx = parse(line, " X", cx);
                const bool hy = parse(line, " Y", cy);
                const size_t ep = line.find(" E");
                if (ep != std::string::npos && (hx || hy) && std::atof(line.c_str() + ep + 2) > 0.0) {
                    const double dx = std::abs(cx - px);
                    const double dy = std::abs(cy - py);
                    if (dx >= min_dx && dy < 0.2) {
                        if (cur_type == "Bridge") ++bridge_n;
                        else if (cur_type == "Overhang wall") ++oh_n;
                        else if (cur_type == "Outer wall") ++outer_n;
                    }
                }
            }
        }
        return std::tuple<int, int, int>{ bridge_n, oh_n, outer_n };
    };

    for (int walls : { 1, 2 }) {
        const auto [b_off, oh_off, ow_off] = count_long_strands(slice_coupon(false, walls), 25.0);
        const auto [b_on,  oh_on,  ow_on]  = count_long_strands(slice_coupon(true,  walls), 25.0);
        CAPTURE(walls, b_off, oh_off, ow_off, b_on, oh_on, ow_on);
        REQUIRE(oh_off >= 2 * walls);
        CHECK(oh_on == 0);
        CHECK(b_on >= b_off + oh_off);
    }
}

TEST_CASE("bridge_print_together adds extra non-squeezed full welded strands inside object width", "[LengthTieredBridges]")
{
    // 6.0 mm wide bridge with 0.50 mm outer wall and 120% bridge density (~0.33 mm pitch):
    // extra full welded strand(s) fit cleanly inside the 6.0 mm envelope at exact pitch with zero squeezing.
    auto make_span = []() {
        auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
            TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
            m.translate(float(x0), float(y0), float(z0));
            return m;
        };
        TriangleMesh m = box(0.0, 0.0, 0.0, 38.0, 6.0, 1.2);
        m.merge(box(0.0,  0.0, 1.15,  4.0, 6.0, 6.25));
        m.merge(box(34.0, 0.0, 1.15, 38.0, 6.0, 6.25));
        m.merge(box(0.0,  0.0, 6.2,  38.0, 6.0, 7.8));
        return m;
    };

    auto slice_span = [&](bool together) {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", false },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
            { "wall_loops", 1 },
            { "outer_wall_line_width", 0.50 },
            { "bridge_density", "120%" },
            { "bridge_flow", 1.0 },
            { "enable_length_tiered_bridges", false },
            { "bridge_print_together", together },
            { "use_relative_e_distances", true },
            { "gcode_comments", true }
        });
        return Test::slice({ make_span() }, cfg);
    };

    auto collect_bridge_ys = [](const std::string &gcode, int &oh_count) {
        std::vector<double> ys;
        oh_count = 0;
        bool in_layer = false;
        std::string cur_type;
        double cx = 0.0, cy = 0.0;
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
                const double z = std::stod(line.substr(3));
                in_layer = (z >= 6.25 && z <= 6.55);
                cur_type.clear();
                continue;
            }
            if (!in_layer) continue;
            if (line.rfind(";TYPE:", 0) == 0) {
                cur_type = line.substr(6);
            } else if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
                const double px = cx, py = cy;
                const bool hx = parse(line, " X", cx);
                const bool hy = parse(line, " Y", cy);
                const size_t ep = line.find(" E");
                if (ep != std::string::npos && (hx || hy) && std::atof(line.c_str() + ep + 2) > 0.0) {
                    if (std::abs(cx - px) >= 25.0 && std::abs(cy - py) < 0.2) {
                        if (cur_type == "Bridge")
                            ys.push_back(0.5 * (cy + py));
                        else if (cur_type == "Overhang wall")
                            ++oh_count;
                    }
                }
            }
        }
        std::sort(ys.begin(), ys.end());
        return ys;
    };

    int oh_off = 0, oh_on = 0;
    const auto ys_off = collect_bridge_ys(slice_span(false), oh_off);
    const auto ys_on  = collect_bridge_ys(slice_span(true),  oh_on);

    REQUIRE(oh_off >= 2);
    CHECK(oh_on == 0);
    // Must contain at least all infill + outer walls (and can gain extra full strand(s) inside 6.0 mm width).
    CHECK(ys_on.size() >= ys_off.size() + size_t(oh_off));

    // Verify zero air gap between adjacent welded strands AND zero squeezing below ~0.26 mm.
    REQUIRE(ys_on.size() >= 6);
    double max_dy = 0.0, min_dy = 999.0;
    for (size_t i = 1; i < ys_on.size(); ++i) {
        const double dy = ys_on[i] - ys_on[i - 1];
        max_dy = std::max(max_dy, dy);
        min_dy = std::min(min_dy, dy);
    }
    CAPTURE(ys_on.size(), min_dy, max_dy);
    CHECK(max_dy <= 0.38);
    CHECK(min_dy >= 0.25);
    // Outermost centers stay strictly inside the 6.0 mm part width (total center span <= 5.65 mm).
    CHECK((ys_on.back() - ys_on.front()) <= 5.65);
}

TEST_CASE("Continuous bridge length curve parsing and piecewise-linear evaluation", "[LengthTieredBridges]")
{
    const std::string curve_json =
        R"([{"span":50,"speed":15,"flow":1.02,"density":120,"fan":100},)"
        R"({"span":5,"speed":60,"flow":0.80,"density":100,"fan":70},)"
        R"({"span":15,"speed":40,"flow":0.90,"density":110,"fan":85},)"
        R"({"span":30,"speed":25,"flow":0.96,"density":115,"fan":95}])";

    const auto knots = parse_bridge_length_curve(curve_json);
    REQUIRE(knots.size() == 4);
    CHECK(knots[0].span_mm == Catch::Approx(5.0));
    CHECK(knots[3].span_mm == Catch::Approx(50.0));

    // Flat clamping outside calibrated bounds.
    const auto p_low = eval_bridge_curve(knots, 2.0);
    CHECK(p_low.speed   == Catch::Approx(60.0));
    CHECK(p_low.flow    == Catch::Approx(0.80));
    CHECK(p_low.density == Catch::Approx(100.0));
    CHECK(p_low.fan     == 70);

    const auto p_high = eval_bridge_curve(knots, 80.0);
    CHECK(p_high.speed   == Catch::Approx(15.0));
    CHECK(p_high.flow    == Catch::Approx(1.02));
    CHECK(p_high.density == Catch::Approx(120.0));
    CHECK(p_high.fan     == 100);

    // Midpoint interpolation between 5 mm and 15 mm (span = 10 mm -> t = 0.5).
    const auto p_mid = eval_bridge_curve(knots, 10.0);
    CHECK(p_mid.speed   == Catch::Approx(50.0));
    CHECK(p_mid.flow    == Catch::Approx(0.85));
    CHECK(p_mid.density == Catch::Approx(105.0));
    CHECK(p_mid.fan     == 78);

    // Malformed JSON safely returns empty without throwing.
    CHECK(parse_bridge_length_curve("{not-valid-json").empty());
}

TEST_CASE("Continuous per-strand bridge interpolation smoothly transitions speed, flow, density, and fan on tapered bridge", "[LengthTieredBridges]")
{
    // Trapezoidal slanted-pillar bridge: unsupported X span grows linearly from ~6 mm at y=0 to ~40 mm at y=20.
    auto make_tapered_bridge = []() {
        auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
            TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
            m.translate(float(x0), float(y0), float(z0));
            return m;
        };
        // Solid base + left vertical pillar (x=0..4) + stepped/slanted right pillar creating 6..38 mm spans across Y=0..20.
        TriangleMesh m = box(0.0, 0.0, 0.0, 46.0, 20.0, 1.0);
        m.merge(box(0.0, 0.0, 0.95, 4.0, 20.0, 4.05));
        // Build slanted right pillar from 20 thin Y slices so span length varies continuously from 6 mm to 38 mm.
        for (int i = 0; i < 20; ++i) {
            const double y0 = double(i);
            const double y1 = double(i + 1) + 0.02;
            const double gap_x = 6.0 + (32.0 * (double(i) + 0.5) / 20.0);
            m.merge(box(4.0 + gap_x, y0, 0.95, 46.0, y1, 4.05));
        }
        // Top bridge deck at z = 4.0..5.2
        m.merge(box(0.0, 0.0, 4.0, 46.0, 20.0, 5.2));
        return m;
    };

    const std::string curve_json =
        R"([{"span":5,"speed":70,"flow":0.80,"density":90,"fan":60},)"
        R"({"span":15,"speed":50,"flow":0.90,"density":105,"fan":75},)"
        R"({"span":30,"speed":30,"flow":1.00,"density":115,"fan":90},)"
        R"({"span":50,"speed":15,"flow":1.10,"density":125,"fan":100}])";

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" },
        { "wall_loops", 1 },
        { "sparse_infill_density", "15%" },
        { "enable_length_tiered_bridges", true },
        { "bridge_tier_interpolate", true },
        { "bridge_length_curve", curve_json },
        { "bridge_print_together", true },
        { "bridge_angle", 180.0 }, // force horizontal X strands across the tapered Y gap
        { "filament_max_volumetric_speed", 25.0 },
        { "slow_down_for_layer_cooling", false },
        { "fan_min_speed", 40 },
        { "fan_max_speed", 40 },
        { "close_fan_the_first_x_layers", 1 },
        { "full_fan_speed_layer", 2 },
        { "use_relative_e_distances", true },
        { "gcode_comments", true }
    });

    Print print;
    Model model;
    Test::init_print({ make_tapered_bridge() }, print, model, cfg);
    const std::string gcode = Test::gcode(print);

    int n_paths_total = 0, n_paths_with_span = 0;
    float min_span = 1e9f, max_span = -1.f;
    for (const Layer *layer : print.objects()[0]->layers()) {
        if (layer->print_z < 4.05 || layer->print_z > 4.35) continue;
        for (const LayerRegion *reg : layer->regions()) {
            auto visit = [&](auto &&self, const ExtrusionEntity *e) -> void {
                if (!e) return;
                if (auto *c = dynamic_cast<const ExtrusionEntityCollection *>(e)) {
                    for (const ExtrusionEntity *ch : c->entities) self(self, ch);
                } else if (auto *p = dynamic_cast<const ExtrusionPath *>(e)) {
                    if (p->role() == erBridgeInfill) {
                        ++n_paths_total;
                        if (p->bridge_span_mm >= 0.f) {
                            ++n_paths_with_span;
                            min_span = std::min(min_span, p->bridge_span_mm);
                            max_span = std::max(max_span, p->bridge_span_mm);
                        }
                    }
                } else if (auto *mp = dynamic_cast<const ExtrusionMultiPath *>(e)) {
                    for (const ExtrusionPath &p : mp->paths) {
                        if (p.role() == erBridgeInfill) {
                            ++n_paths_total;
                            if (p.bridge_span_mm >= 0.f) {
                                ++n_paths_with_span;
                                min_span = std::min(min_span, p.bridge_span_mm);
                                max_span = std::max(max_span, p.bridge_span_mm);
                            }
                        }
                    }
                }
            };
            for (const ExtrusionEntity *e : reg->fills.entities) visit(visit, e);
        }
    }
    const auto &rcfg0 = print.default_region_config();
    CAPTURE(rcfg0.bridge_tier_interpolate.value, rcfg0.bridge_length_curve.value, n_paths_total, n_paths_with_span, min_span, max_span);

    // Inspect bridge layer (z ~ 4.2): collect (y, dx, feedrate_mm_s, e_per_mm, fan_pct) per Bridge strand.
    struct StrandRec { double y, dx, speed, e_per_mm; int fan; };
    std::vector<StrandRec> recs;
    int oh_strands = 0;
    bool in_bridge_layer = false;
    std::string cur_type;
    double cx = 0.0, cy = 0.0, cur_f = 0.0;
    int cur_fan = -1;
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
            const double z = std::stod(line.substr(3));
            in_bridge_layer = (z >= 4.05 && z <= 4.35);
            cur_type.clear();
            continue;
        }
        if (line.rfind("M106 ", 0) == 0) {
            const size_t sp = line.find(" S");
            if (sp != std::string::npos)
                cur_fan = int(std::llround(std::atof(line.c_str() + sp + 2) * 100.0 / 255.0));
        }
        if (!in_bridge_layer) continue;
        if (line.rfind(";TYPE:", 0) == 0) {
            cur_type = line.substr(6);
        } else if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
            parse(line, " F", cur_f);
            const double px = cx, py = cy;
            const bool hx = parse(line, " X", cx);
            const bool hy = parse(line, " Y", cy);
            const size_t ep = line.find(" E");
            if (ep != std::string::npos && (hx || hy)) {
                const double de = std::atof(line.c_str() + ep + 2);
                const double dx = std::abs(cx - px);
                const double dy = std::abs(cy - py);
                if (de > 0.0 && dx >= 4.0 && dy < 0.25) {
                    if (cur_type == "Bridge")
                        recs.push_back(StrandRec{ 0.5 * (cy + py), dx, cur_f / 60.0, de / dx, cur_fan });
                    else if (cur_type == "Overhang wall")
                        ++oh_strands;
                }
            }
        }
    }

    REQUIRE(recs.size() >= 15);
    CHECK(oh_strands == 0);

    // Sort by Y (short-span end -> long-span end) and verify smooth multi-step transition across > 3 distinct speeds.
    std::sort(recs.begin(), recs.end(), [](const StrandRec &a, const StrandRec &b) { return a.y < b.y; });
    std::set<int> distinct_speeds;
    for (const auto &r : recs)
        distinct_speeds.insert(int(std::llround(r.speed)));
    CAPTURE(recs.size(), distinct_speeds.size(), recs.front().speed, recs.back().speed,
            recs.front().e_per_mm, recs.back().e_per_mm, recs.front().fan, recs.back().fan);

    // Must produce genuinely smooth per-strand speeds (well beyond 3 discrete tiers).
    CHECK(distinct_speeds.size() >= 6);
    // Short end runs significantly faster with lower flow & lower fan; long end runs slower with higher flow & higher fan.
    CHECK(recs.front().speed > recs.back().speed + 20.0);
    CHECK(recs.back().e_per_mm > recs.front().e_per_mm * 1.15);
    CHECK(recs.back().fan > recs.front().fan + 15);
    // Zero internal fan markers may leak into exported G-code.
    CHECK(gcode.find(";_BRIDGE_TIER_FAN") == std::string::npos);
}

TEST_CASE("Thin-wall window lintel composed solely of erOverhangPerimeter applies length-tiered bridge curve speed, flow, and fan", "[LengthTieredBridges]")
{
    // 2.0 mm thick wall (Y in [0, 2.0]) with a 10.0 mm clear window opening (X in [5, 15], Z in [0, 4.0])
    // and a 1.6 mm lintel header above it (Z in [4.0, 5.6]). With 3 walls x 0.50 mm, the 2.0 mm lintel
    // has ZERO erBridgeInfill — 100% of the 10 mm free-spanning lintel is erOverhangPerimeter.
    auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
        TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
        m.translate(float(x0), float(y0), float(z0));
        return m;
    };
    TriangleMesh window_frame = box(0.0, 0.0, 0.0, 5.0, 2.0, 4.05);   // left pillar
    window_frame.merge(box(15.0, 0.0, 0.0, 20.0, 2.0, 4.05));         // right pillar (10 mm clear opening)
    window_frame.merge(box(0.0, 0.0, 4.0, 20.0, 2.0, 5.6));           // 2.0 mm thick window header

    const std::string curve_json =
        R"([{"span":5,"speed":85,"flow":0.88,"density":90,"fan":100},)"
        R"({"span":10,"speed":10,"flow":0.67,"density":140,"fan":100},)"
        R"({"span":30,"speed":10,"flow":0.72,"density":140,"fan":100}])";

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "wall_generator", "arachne" },
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" },
        { "wall_loops", 3 },
        { "outer_wall_line_width", 0.5 },
        { "inner_wall_line_width", 0.5 },
        { "bridge_flow", 0.81 },
        { "bridge_speed", 50.0 },
        { "enable_length_tiered_bridges", true },
        { "bridge_tier_interpolate", true },
        { "bridge_length_curve", curve_json },
        { "enable_geometry_overhangs", true },
        { "overhang_straight_speed", 25.0 },
        { "overhang_straight_flow", 1.0 },
        { "overhang_fan_speed", 75 },
        { "fan_min_speed", 60 },
        { "fan_max_speed", 60 },
        { "close_fan_the_first_x_layers", 1 },
        { "full_fan_speed_layer", 2 },
        { "slow_down_for_layer_cooling", false },
        { "filament_max_volumetric_speed", 25.0 },
        { "use_relative_e_distances", true },
        { "gcode_comments", true }
    });

    const std::string gcode = Test::slice({ window_frame }, cfg);
    CHECK(gcode.find(";_BRIDGE_TIER_FAN") == std::string::npos);

    bool in_lintel_layer = false;
    std::string cur_type;
    double cx = 0.0, cy = 0.0, cur_f = 0.0;
    int cur_fan_s = 0;
    int bridge_infill_moves = 0;
    int lintel_strands = 0;
    double max_lintel_speed = 0.0;
    double max_lintel_e_per_mm = 0.0;
    int min_lintel_fan_s = 999;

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
            const double z = std::stod(line.substr(3));
            in_lintel_layer = (std::abs(z - 4.2) < 0.05);
            cur_type.clear();
            continue;
        }
        if (line.rfind("M106 ", 0) == 0) {
            const size_t sp = line.find(" S");
            if (sp != std::string::npos)
                cur_fan_s = std::atoi(line.c_str() + sp + 2);
        }
        if (!in_lintel_layer) continue;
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
            if (ep != std::string::npos && (hx || hy)) {
                const double de = std::atof(line.c_str() + ep + 2);
                const double dx = std::abs(cx - px);
                const double dy = std::abs(cy - py);
                if (de > 0.0) {
                    if (cur_type == "Bridge")
                        ++bridge_infill_moves;
                    if (cur_type == "Overhang wall" && dx >= 5.0 && dy < 0.2) {
                        ++lintel_strands;
                        max_lintel_speed    = std::max(max_lintel_speed, cur_f / 60.0);
                        max_lintel_e_per_mm = std::max(max_lintel_e_per_mm, de / dx);
                        min_lintel_fan_s    = std::min(min_lintel_fan_s, cur_fan_s);
                    }
                }
            }
        }
    }

    // Confirm zero erBridgeInfill and all 10 mm lintel strands received curve speed (~10 mm/s), ~0.67x flow, and 100% fan (S255).
    CHECK(bridge_infill_moves == 0);
    REQUIRE(lintel_strands >= 4);
    CHECK(max_lintel_speed <= 12.0);
    // Nominal 1.0x flow for 0.50 x 0.20 mm is ~0.0380 E/mm; 0.67x is ~0.0255 E/mm (and 0.54 mm medial is ~0.0278 E/mm).
    CHECK(max_lintel_e_per_mm < 0.030);
    CHECK(max_lintel_e_per_mm > 0.022);
    CHECK(min_lintel_fan_s >= 254);
}

TEST_CASE("Wipe on retract never drags across mid-air overhang perimeter bridges", "[LengthTieredBridges]")
{
    auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
        TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
        m.translate(float(x0), float(y0), float(z0));
        return m;
    };
    TriangleMesh window_frame = box(0.0, 0.0, 0.0, 5.0, 2.0, 4.05);
    window_frame.merge(box(15.0, 0.0, 0.0, 20.0, 2.0, 4.05));
    window_frame.merge(box(0.0, 0.0, 4.0, 20.0, 2.0, 5.0));

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "wall_generator", "arachne" },
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" },
        { "wall_loops", 3 },
        { "outer_wall_line_width", 0.5 },
        { "inner_wall_line_width", 0.5 },
        { "seam_slope_type", "all" },
        { "seam_slope_min_length", 10.0 },
        { "wipe", true },
        { "wipe_distance", 2.0 },
        { "retraction_length", 0.8 },
        { "use_relative_e_distances", true },
        { "gcode_comments", true }
    });

    const std::string gcode = Test::slice({ window_frame }, cfg);

    // Find the X bounding box of the bridge layer (Z=4.2) and verify zero negative-E wipe moves
    // travel across the clear 10 mm bridge span interior.
    bool in_lintel_layer = false;
    double cx = 0.0, cy = 0.0;
    double min_x = 1e9, max_x = -1e9;
    struct WipeSeg { double x0, x1; };
    std::vector<WipeSeg> wipe_segs;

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
            in_lintel_layer = (std::abs(std::stod(line.substr(3)) - 4.2) < 0.05);
            continue;
        }
        if (!in_lintel_layer) continue;
        if (line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0) {
            const double px = cx;
            const bool hx = parse(line, " X", cx);
            const bool hy = parse(line, " Y", cy);
            const size_t ep = line.find(" E");
            if (hx) {
                min_x = std::min(min_x, cx);
                max_x = std::max(max_x, cx);
            }
            if (ep != std::string::npos && (hx || hy)) {
                const double de = std::atof(line.c_str() + ep + 2);
                if (de < -1e-6 && std::abs(cx - px) > 0.05)
                    wipe_segs.push_back({ std::min(px, cx), std::max(px, cx) });
            }
        }
    }

    REQUIRE(max_x - min_x > 18.0);
    // Clear 10 mm bridge span sits in [min_x + 5.0, max_x - 5.0]; check interior [min_x + 5.4, max_x - 5.4].
    const double gap_lo = min_x + 5.4;
    const double gap_hi = max_x - 5.4;
    int midair_wipes = 0;
    for (const auto &ws : wipe_segs) {
        if (ws.x1 > gap_lo && ws.x0 < gap_hi)
            ++midair_wipes;
    }
    CHECK(midair_wipes == 0);
}
