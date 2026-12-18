#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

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
    const double span_y_off = st_off.max_bridge_or_oh_y - st_off.min_bridge_or_oh_y;
    const double span_y_on  = st_on.max_bridge_or_oh_y  - st_on.min_bridge_or_oh_y;
    CHECK(span_y_on < span_y_off);

    // Conservation check: total extruded plastic stays consistent (small allowance for pillar anchor welding).
    REQUIRE(st_off.total_e > 1.0);
    CHECK(std::abs(st_on.total_e - st_off.total_e) / st_off.total_e < 0.08);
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
        CHECK(b_on == b_off + oh_off);
    }
}
