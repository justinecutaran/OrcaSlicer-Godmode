#include <catch2/catch_test_macros.hpp>

#include "test_utils.hpp"

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/GCode/AvoidCrossingPerimeters.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/ShortestPath.hpp"

#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace Slic3r;

namespace {

ExtrusionPath make_segment_path(const Point &a, const Point &b)
{
    ExtrusionPath path(erInternalInfill, 0.04, 0.45f, 0.2f);
    path.polyline = Polyline3(Polyline({a, b}));
    return path;
}

double measure_total_travel_distance_mm(const std::string &gcode)
{
    GCodeReader reader;
    double total_travel = 0.0;
    double last_x = 0.0, last_y = 0.0;
    bool have_pos = false;
    bool in_layers = false;

    reader.parse_buffer(gcode, [&](GCodeReader & /*self*/, const GCodeReader::GCodeLine &line) {
        if (line.raw().rfind(";LAYER_CHANGE", 0) == 0)
            in_layers = true;
        if (!in_layers)
            return;
        if (line.cmd_is("G1") || line.cmd_is("G0")) {
            const double x = line.has_x() ? double(line.x()) : last_x;
            const double y = line.has_y() ? double(line.y()) : last_y;
            const bool extruding = line.has_e() && line.e() > 0.0;
            if (have_pos && !extruding && (line.has_x() || line.has_y())) {
                total_travel += std::hypot(x - last_x, y - last_y);
            }
            if (line.has_x() || line.has_y()) {
                last_x = x;
                last_y = y;
                have_pos = true;
            }
        }
    });
    return total_travel;
}

std::string slice_four_cubes(const DynamicPrintConfig &config)
{
    Model model;
    auto add_cube = [&](const std::string &name, double cx, double cy) {
        TriangleMesh mesh = make_cube(12.0, 12.0, 4.0);
        mesh.translate(float(cx - 6.0), float(cy - 6.0), 0.f);
        ModelObject *obj = model.add_object(name.c_str(), (name + ".stl").c_str(), std::move(mesh));
        obj->add_instance();
    };
    // Spread 4 cubes across the build plate so layer-change wraparound travel is significant.
    add_cube("cube_a", 25.0,  25.0);
    add_cube("cube_b", 155.0, 25.0);
    add_cube("cube_c", 155.0, 155.0);
    add_cube("cube_d", 25.0,  155.0);

    Print print;
    print.apply(model, config);
    print.process();
    ScopedTemporaryFile tmp(".gcode");
    print.export_gcode(tmp.string(), nullptr, nullptr);
    std::ifstream ifs(tmp.string(), std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

DynamicPrintConfig make_base_travel_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("wall_loops", new ConfigOptionInt(2));
    cfg.set_key_value("top_shell_layers", new ConfigOptionInt(2));
    cfg.set_key_value("bottom_shell_layers", new ConfigOptionInt(2));
    cfg.set_key_value("sparse_infill_density", new ConfigOptionPercent(15));
    cfg.set_key_value("enable_support", new ConfigOptionBool(false));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));
    cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btNoBrim));
    cfg.set_key_value("use_relative_e_distances", new ConfigOptionBool(true));
    cfg.set_key_value("enable_prime_tower", new ConfigOptionBool(false));
    return cfg;
}

} // namespace

TEST_CASE("TravelOpt: TravelCostModel physics & retraction reduction + pruning soundness", "[TravelOpt]")
{
    // Construct an infill chain where pure Euclidean distance prefers a shorter link that
    // triggers a retraction (>= 2.0 mm), while physics mode prefers a slightly longer link
    // (2.3 mm) that stays inside the infill polygon (zero retraction) or avoids multiple
    // retractions.
    TravelCostModel model;
    model.travel_speed_mm_s         = 200.0;
    model.travel_accel_mm_s2        = 4000.0;
    model.retract_min_travel_scaled = scale_(1.5);
    model.retract_penalty_s         = 0.5; // 100 mm eq. at 200 mm/s
    model.wall_cross_penalty_s      = 0.2;

    SECTION("Monotonic lower bound holds for all distances") {
        const double d1 = scale_(0.5);
        const double d2 = scale_(5.0);
        const double d3 = scale_(50.0);
        REQUIRE(model.time_for_distance(d1) < model.time_for_distance(d2));
        REQUIRE(model.time_for_distance(d2) < model.time_for_distance(d3));

        const Vec2d a(0.0, 0.0);
        const Vec2d b(d2, 0.0);
        REQUIRE(model.edge_cost(&a, &b) >= model.time_for_distance(d2));
    }

    SECTION("Physics mode chooses fewer retractions over marginally shorter Euclidean distance (n <= 8 exact DP)") {
        // 4 short horizontal segments:
        //   Start at (0, 0).
        //   S0: (0, 0) -> (10, 0)
        //   S1: (10, 1.0) -> (0, 1.0)   [1.0 mm hop from S0: NO retract!]
        //   S2: (0, 2.0) -> (10, 2.0)   [1.0 mm hop from S1: NO retract!]
        //   S3: (10, 3.0) -> (0, 3.0)   [1.0 mm hop from S2: NO retract!]
        // Add an extra decoy S4 at (10, 2.6) -> (20, 2.6) that sits 1.6 mm (triggers retract)
        // from S1 end (10, 1.0), vs 0.6 mm from S3 end (10, 3.0).
        // Pure Euclidean vs Physics: both should avoid retractions; test specifically with
        // an infill polygon where staying inside avoids retraction even at slightly longer distance.
        ExPolygons infill_region;
        // L-shaped region: bottom bar [0..20, 0..10] and left arm [0..10, 0..20];
        // upper-right [10..20, 10..20] is OUTSIDE the region.
        Polygon l_poly;
        l_poly.points = {
            Point::new_scale(0.0,  0.0),
            Point::new_scale(20.0, 0.0),
            Point::new_scale(20.0, 10.0),
            Point::new_scale(10.0, 10.0),
            Point::new_scale(10.0, 20.0),
            Point::new_scale(0.0,  20.0),
        };
        infill_region.emplace_back(ExPolygon(l_poly));
        model.infill_region = &infill_region;

        // Point A inside left arm (8, 16), Point B inside bottom bar (16, 8):
        // Straight line A->B crosses outside corner (10, 10) -> incurs retract + wall_cross!
        // Point C inside intersection (5, 5):
        // A->C and C->B both stay strictly inside L-shape -> zero retract!
        const Vec2d pt_a(scale_(8.0), scale_(16.0));
        const Vec2d pt_b(scale_(16.0), scale_(8.0));
        const Vec2d pt_c(scale_(5.0), scale_(5.0));

        const double cost_ab_cross = model.edge_cost(&pt_a, &pt_b);
        const double cost_ac_in    = model.edge_cost(&pt_a, &pt_c);
        const double cost_cb_in    = model.edge_cost(&pt_c, &pt_b);
        REQUIRE(cost_ab_cross > cost_ac_in + cost_cb_in);

        // Now chain 3 non-reversible segments placed at A, B, C starting near A:
        // Euclidean picks A -> B -> C (since |A-B|=11.3 < |A-C|=11.4),
        // Physics picks A -> C -> B (zero wall crossing / zero retraction!).
        std::vector<ExtrusionPath> paths;
        paths.push_back(make_segment_path(Point::new_scale(8.0, 17.0), Point::new_scale(8.0, 16.0)));   // 0 (ends at A)
        paths.push_back(make_segment_path(Point::new_scale(16.0, 8.0), Point::new_scale(17.0, 8.0)));   // 1 (starts at B)
        paths.push_back(make_segment_path(Point::new_scale(5.0, 5.0), Point::new_scale(5.5, 5.0)));     // 2 (at C)

        std::vector<const ExtrusionEntity *> ptrs_euc  = {&paths[0], &paths[1], &paths[2]};
        std::vector<const ExtrusionEntity *> ptrs_phys = ptrs_euc;
        std::vector<std::unique_ptr<ExtrusionEntity>> rev_euc, rev_phys;

        const Point start = Point::new_scale(8.0, 18.0);
        chain_and_reorder_extrusion_entities(ptrs_euc, start, rev_euc, nullptr, nullptr);
        chain_and_reorder_extrusion_entities(ptrs_phys, start, rev_phys, nullptr, &model);

        // In physics mode, path at C (paths[2]) must be visited right after A (paths[0]) before B (paths[1])
        // to avoid the wall-crossing + retraction hop from A to B.
        REQUIRE(ptrs_phys[0]->first_point() == paths[0].first_point());
        // Middle stop must be the interior bridge C (near x=5, y=5), not B (near x=16, y=8).
        REQUIRE(unscale<double>(ptrs_phys[1]->first_point().x()) < 8.0);
        REQUIRE(unscale<double>(ptrs_phys[2]->first_point().x()) > 12.0);
    }

    SECTION("Pruning soundness: local search (n > 8) does not prune superior non-retracting hop") {
        // Create 12 segments in a row along X where a 1.0mm non-retracting step beats a 1.8mm retracting step.
        std::vector<ExtrusionPath> paths;
        paths.reserve(12);
        for (int i = 0; i < 12; ++i) {
            const double y = i * 1.0; // 1.0 mm spacing (< 1.5 mm retract threshold)
            paths.push_back(make_segment_path(Point::new_scale(0.0, y), Point::new_scale(15.0, y)));
        }
        // Scramble initial order so local search must untangle it.
        std::vector<const ExtrusionEntity *> ptrs = {
            &paths[0], &paths[5], &paths[2], &paths[9], &paths[1], &paths[7],
            &paths[3], &paths[11], &paths[4], &paths[8], &paths[6], &paths[10]
        };
        std::vector<std::unique_ptr<ExtrusionEntity>> rev;
        TravelCostModel local_model = model;
        local_model.infill_region = nullptr;
        chain_and_reorder_extrusion_entities(ptrs, Point::new_scale(0.0, 0.0), rev, nullptr, &local_model);

        // Count retracting inter-segment hops (>= 1.5 mm) in the resulting chain:
        // Optimal serpentine chain has ZERO hops >= 1.5 mm!
        int retracts = 0;
        for (size_t i = 0; i + 1 < ptrs.size(); ++i) {
            const double d = (ptrs[i]->last_point() - ptrs[i + 1]->first_point()).cast<double>().norm();
            if (d >= local_model.retract_min_travel_scaled)
                ++retracts;
        }
        REQUIRE(retracts == 0);
    }
}

TEST_CASE("TravelOpt: Lookahead end_near steers chain exit toward next target", "[TravelOpt]")
{
    // 20 infill segments arranged on a 2x10 grid spanning X in [0..100], Y in [0..40].
    std::vector<ExtrusionPath> paths;
    paths.reserve(20);
    for (int col = 0; col < 10; ++col) {
        const double x = col * 10.0;
        paths.push_back(make_segment_path(Point::new_scale(x, 0.0),  Point::new_scale(x, 15.0)));
        paths.push_back(make_segment_path(Point::new_scale(x, 25.0), Point::new_scale(x, 40.0)));
    }

    const Point start_near = Point::new_scale(0.0, 0.0);
    const Point end_near   = Point::new_scale(100.0, 0.0);

    std::vector<const ExtrusionEntity *> ptrs_free;
    std::vector<const ExtrusionEntity *> ptrs_steered;
    for (const auto &p : paths) {
        ptrs_free.push_back(&p);
        ptrs_steered.push_back(&p);
    }

    std::vector<std::unique_ptr<ExtrusionEntity>> rev_free, rev_steered;
    chain_and_reorder_extrusion_entities(ptrs_free, start_near, rev_free, nullptr, nullptr);
    chain_and_reorder_extrusion_entities(ptrs_steered, start_near, rev_steered, &end_near, nullptr);

    auto total_with_exit = [&](const std::vector<const ExtrusionEntity *> &chain) {
        double d = (start_near - chain.front()->first_point()).cast<double>().norm();
        for (size_t i = 0; i + 1 < chain.size(); ++i)
            d += (chain[i]->last_point() - chain[i + 1]->first_point()).cast<double>().norm();
        d += (chain.back()->last_point() - end_near).cast<double>().norm();
        return unscale<double>(d);
    };

    const double dist_free    = total_with_exit(ptrs_free);
    const double dist_steered = total_with_exit(ptrs_steered);
    INFO("Free chain + exit = " << dist_free << " mm, Steered chain + exit = " << dist_steered << " mm");
    REQUIRE(dist_steered <= dist_free);
    // And the steered chain's exit must be reasonably close to end_near (100, 0).
    const double steered_exit_dist = unscale<double>((ptrs_steered.back()->last_point() - end_near).cast<double>().norm());
    REQUIRE(steered_exit_dist < 25.0);
}

TEST_CASE("TravelOpt: Detour string-pulling shortens path and never crosses walls", "[TravelOpt]")
{
    // Concave C-shaped safe region: outer [0..40, 0..40], concave cutout [15..40, 12..28] on the right.
    Polygon c_poly;
    c_poly.points = {
        Point::new_scale(0.0,  0.0),
        Point::new_scale(40.0, 0.0),
        Point::new_scale(40.0, 12.0),
        Point::new_scale(15.0, 12.0),
        Point::new_scale(15.0, 28.0),
        Point::new_scale(40.0, 28.0),
        Point::new_scale(40.0, 40.0),
        Point::new_scale(0.0,  40.0),
    };
    ExPolygons safe_region = {ExPolygon(c_poly)};

    // Jagged wall-hugging detour from bottom-right (36, 4) around the left back to top-right (36, 36).
    Polyline detour;
    detour.points = {
        Point::new_scale(36.0, 4.0),
        Point::new_scale(30.0, 2.0),
        Point::new_scale(22.0, 5.0),
        Point::new_scale(14.0, 3.0),
        Point::new_scale(8.0,  6.0),
        Point::new_scale(4.0,  11.0),
        Point::new_scale(6.0,  16.0),
        Point::new_scale(3.0,  22.0),
        Point::new_scale(7.0,  27.0),
        Point::new_scale(5.0,  33.0),
        Point::new_scale(14.0, 37.0),
        Point::new_scale(24.0, 35.0),
        Point::new_scale(36.0, 36.0),
    };

    const double orig_len   = unscale<double>(detour.length());
    const size_t orig_verts = detour.points.size();
    const Point  orig_start = detour.first_point();
    const Point  orig_end   = detour.last_point();

    // Sanity check: input lies inside safe_region.
    REQUIRE(diff_pl({detour}, safe_region).empty());

    AvoidCrossingPerimeters::simplify_detour_string_pull(detour, safe_region);

    const double new_len   = unscale<double>(detour.length());
    const size_t new_verts = detour.points.size();
    INFO("Original: " << orig_verts << " verts, " << orig_len << " mm -> Simplified: " << new_verts << " verts, " << new_len << " mm");

    REQUIRE(detour.first_point() == orig_start);
    REQUIRE(detour.last_point() == orig_end);
    REQUIRE(new_verts < orig_verts);
    REQUIRE(new_len < orig_len);
    // Strict safety invariant: simplified path NEVER exits safe_region (zero wall crossings!).
    REQUIRE(diff_pl({detour}, safe_region).empty());
}

TEST_CASE("TravelOpt: End-to-end zero regression & cross-layer continuity reduces travel", "[TravelOpt]")
{
    // 1. Zero-regression stock test: defaults produce byte-identical G-code.
    DynamicPrintConfig stock_a = make_base_travel_config();
    DynamicPrintConfig stock_b = make_base_travel_config();
    stock_b.set_key_value("travel_opt_mode", new ConfigOptionEnum<TravelOptMode>(TravelOptMode::Distance));
    stock_b.set_key_value("travel_opt_layer_continuity", new ConfigOptionEnum<TravelLayerContinuity>(TravelLayerContinuity::Fixed));
    stock_b.set_key_value("travel_opt_shortcut_detours", new ConfigOptionBool(false));

    auto strip_timestamp = [](const std::string &gcode) {
        std::string out;
        out.reserve(gcode.size());
        size_t pos = 0;
        while (pos < gcode.size()) {
            size_t nl = gcode.find('\n', pos);
            size_t end = (nl == std::string::npos) ? gcode.size() : nl + 1;
            if (gcode.compare(pos, 26, "; generated by OrcaSlicer ") != 0)
                out.append(gcode, pos, end - pos);
            pos = end;
        }
        return out;
    };

    const std::string gcode_stock_a = slice_four_cubes(stock_a);
    const std::string gcode_stock_b = slice_four_cubes(stock_b);
    REQUIRE(!gcode_stock_a.empty());
    REQUIRE(strip_timestamp(gcode_stock_a) == strip_timestamp(gcode_stock_b));

    const double travel_fixed = measure_total_travel_distance_mm(gcode_stock_a);
    REQUIRE(travel_fixed > 0.0);

    // 2. NearestStart reduces total travel across layers.
    DynamicPrintConfig cfg_nearest = make_base_travel_config();
    cfg_nearest.set_key_value("travel_opt_layer_continuity", new ConfigOptionEnum<TravelLayerContinuity>(TravelLayerContinuity::NearestStart));
    const std::string gcode_nearest = slice_four_cubes(cfg_nearest);
    const double travel_nearest = measure_total_travel_distance_mm(gcode_nearest);
    INFO("Fixed travel = " << travel_fixed << " mm, NearestStart travel = " << travel_nearest << " mm");
    REQUIRE(travel_nearest < travel_fixed);

    // 3. Alternating reduces total travel across layers.
    DynamicPrintConfig cfg_alt = make_base_travel_config();
    cfg_alt.set_key_value("travel_opt_layer_continuity", new ConfigOptionEnum<TravelLayerContinuity>(TravelLayerContinuity::Alternating));
    // Disable cooling slowdown so the 4 small test cubes aren't held back by the thin-tower guard.
    cfg_alt.set_key_value("slow_down_for_layer_cooling", new ConfigOptionBools({false}));
    const std::string gcode_alt = slice_four_cubes(cfg_alt);
    const double travel_alt = measure_total_travel_distance_mm(gcode_alt);
    INFO("Fixed travel = " << travel_fixed << " mm, Alternating travel = " << travel_alt << " mm");
    REQUIRE(travel_alt < travel_fixed);

    // 4. TimeAndRetraction slices cleanly with no errors.
    DynamicPrintConfig cfg_phys = make_base_travel_config();
    cfg_phys.set_key_value("travel_opt_mode", new ConfigOptionEnum<TravelOptMode>(TravelOptMode::TimeAndRetraction));
    cfg_phys.set_key_value("travel_opt_layer_continuity", new ConfigOptionEnum<TravelLayerContinuity>(TravelLayerContinuity::NearestStart));
    const std::string gcode_phys = slice_four_cubes(cfg_phys);
    REQUIRE(!gcode_phys.empty());
    REQUIRE(measure_total_travel_distance_mm(gcode_phys) < travel_fixed);

    // 5. Explicit AsObjectList order is NEVER mutated by NearestStart / Alternating
    //    (compare motion body before CONFIG_BLOCK_START, since CONFIG_BLOCK logs the option value).
    auto strip_config_block = [&strip_timestamp](const std::string &gc) -> std::string {
        const size_t pos = gc.find("; CONFIG_BLOCK_START");
        return strip_timestamp(pos == std::string::npos ? gc : gc.substr(0, pos));
    };
    DynamicPrintConfig cfg_aol_fixed = make_base_travel_config();
    cfg_aol_fixed.set_key_value("print_order", new ConfigOptionEnum<PrintOrder>(PrintOrder::AsObjectList));
    DynamicPrintConfig cfg_aol_alt = cfg_aol_fixed;
    cfg_aol_alt.set_key_value("travel_opt_layer_continuity", new ConfigOptionEnum<TravelLayerContinuity>(TravelLayerContinuity::Alternating));
    REQUIRE(strip_config_block(slice_four_cubes(cfg_aol_fixed)) == strip_config_block(slice_four_cubes(cfg_aol_alt)));
}
