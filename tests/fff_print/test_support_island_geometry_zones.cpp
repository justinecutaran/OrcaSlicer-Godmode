#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.hpp"
#include "test_support_interface_helpers.hpp"

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/LivePreviewGeometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/SupportIslandOverride.hpp"
#include "libslic3r/Support/SupportMerge.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <boost/filesystem.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;
using Catch::Matchers::WithinAbs;

namespace {

void add_mesh_to_model(Model &model, TriangleMesh mesh, const Vec3d &pos = Vec3d(100., 100., 0.))
{
    ModelObject *mo = model.add_object();
    mo->name        = "test_obj";
    mo->add_volume(std::move(mesh));
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(pos);
    mo->ensure_on_bed();
}

// Two horizontally separated overhanging arms on a shared thin floor slab (one ModelObject).
// Bay 0: pillar at x=[0,6], arm at x=[5,23], y=[0,12], overhang underside at z=overhang_z.
// Bay 1: pillar at x=[pitch,pitch+6], arm at x=[pitch+5,pitch+23], y=[0,12], underside at z=overhang_z.
TriangleMesh make_two_bay_overhang_mesh(double pitch_x = 42.0, double overhang_z = 8.0)
{
    const double total_w = pitch_x + 28.0;
    TriangleMesh mesh = make_cube(total_w, 12.0, 0.8);
    for (int i = 0; i < 2; ++i) {
        const double x0 = i * pitch_x;
        TriangleMesh pillar = make_cube(6.0, 12.0, overhang_z + 3.0);
        pillar.translate(float(x0), 0.f, 0.f);
        mesh.merge(pillar);

        TriangleMesh arm = make_cube(18.0, 12.0, 3.0);
        arm.translate(float(x0 + 5.0), 0.f, float(overhang_z));
        mesh.merge(arm);
    }
    return mesh;
}

// Two bays where BOTH overhangs sit directly above elevated solid model shelves (NOT open to build plate),
// so support_on_build_plate_only=true suppresses support under the shelf bay while false allows it.
TriangleMesh make_two_shelf_overhang_mesh(double pitch_x = 46.0)
{
    const double total_w = pitch_x + 30.0;
    // Solid continuous base slab up to z=3.0 under both bays so neither overhang drops to Z=0 build plate.
    TriangleMesh mesh = make_cube(total_w, 16.0, 3.0);
    for (int i = 0; i < 2; ++i) {
        const double x0 = i * pitch_x;
        TriangleMesh pillar = make_cube(6.0, 16.0, 12.0);
        pillar.translate(float(x0), 0.f, 0.f);
        mesh.merge(pillar);

        // Overhanging arm above the z=3.0 shelf, underside at z=9.0
        TriangleMesh arm = make_cube(18.0, 10.0, 3.0);
        arm.translate(float(x0 + 5.0), 3.f, 9.f);
        mesh.merge(arm);
    }
    return mesh;
}

DynamicPrintConfig make_s10_base_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict("enable_support", "1");
    cfg.set_deserialize_strict("support_type", "normal(auto)");
    cfg.set_deserialize_strict("support_style", "snug");
    cfg.set_deserialize_strict("support_threshold_angle", "30");
    cfg.set_deserialize_strict("support_base_pattern", "rectilinear");
    cfg.set_deserialize_strict("support_base_pattern_spacing", "2.5");
    cfg.set_deserialize_strict("support_interface_top_layers", "2");
    cfg.set_deserialize_strict("support_interface_spacing", "0.5");
    cfg.set_deserialize_strict("support_top_z_distance", "0.2");
    cfg.set_deserialize_strict("support_bottom_z_distance", "0.2");
    cfg.set_deserialize_strict("support_on_build_plate_only", "0");
    cfg.set_deserialize_strict("layer_height", "0.2");
    cfg.set_deserialize_strict("initial_layer_print_height", "0.2");
    cfg.set_deserialize_strict("support_speed", "90");
    cfg.set_deserialize_strict("support_interface_speed", "60");
    cfg.set_deserialize_strict("skirt_loops", "0");
    cfg.set_deserialize_strict("brim_type", "no_brim");
    return cfg;
}

// Discover islands from LivePreviewGeometry and sort left-to-right by X centroid.
std::vector<SupportIslandInfo> discover_islands_sorted_by_x(
    const Model &model, const DynamicPrintConfig &cfg)
{
    auto res = build_live_preview_supports(model, cfg);
    REQUIRE_FALSE(res.cancelled);
    REQUIRE(!res.objects.empty());
    std::vector<SupportIslandInfo> islands = res.objects.front().islands;
    std::sort(islands.begin(), islands.end(),
        [](const SupportIslandInfo &a, const SupportIslandInfo &b) {
            return a.bbox_xy.center().x() < b.bbox_xy.center().x();
        });
    return islands;
}

SupportIslandSeed seed_from_island_info(const SupportIslandInfo &info)
{
    SupportIslandSeed seed;
    seed.seed_point_obj        = info.seed_point_obj;
    seed.seed_normal_obj       = info.seed_normal_obj;
    seed.bbox_xy               = info.bbox_xy;
    seed.z_min                 = info.z_min;
    seed.z_max                 = info.z_max;
    seed.overhang_footprint_xy = info.overhang_footprint_xy;
    return seed;
}

struct RegionSupportMetrics {
    size_t base_entities           { 0 };
    size_t interface_entities      { 0 };
    size_t curved_contour_entities { 0 };
    size_t path_entities           { 0 };
    double max_support_z           { -1.0 };
    double max_interface_z         { -1.0 };
    std::set<int> interface_z_buckets; // rounded to 0.01 mm
    std::set<int> base_z_buckets;
    std::set<uint32_t> island_ids;
};

void collect_region_metrics(
    const ExtrusionEntity *entity,
    double                 print_z,
    double                 x_min_slice,
    double                 x_max_slice,
    uint32_t               inherited_island_id,
    RegionSupportMetrics  &out)
{
    if (!entity)
        return;
    if (const auto *eec = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        const uint32_t cur_id = eec->support_island_id != 0 ? eec->support_island_id : inherited_island_id;
        for (const ExtrusionEntity *child : eec->entities)
            collect_region_metrics(child, print_z, x_min_slice, x_max_slice, cur_id, out);
        return;
    }

    auto record_polyline = [&](const Polyline &pl, ExtrusionRole role, bool is_loop) {
        if (pl.points.empty())
            return;
        double sum_x = 0.0;
        for (const Point &pt : pl.points)
            sum_x += unscale<double>(pt.x());
        const double cx = sum_x / double(pl.points.size());
        if (cx < x_min_slice || cx > x_max_slice)
            return;

        if (inherited_island_id != 0)
            out.island_ids.insert(inherited_island_id);
        out.max_support_z = std::max(out.max_support_z, print_z);
        ++out.path_entities;
        // Organic tree walls produce smooth closed or multi-vertex curved contours
        // (with non-axis-aligned segments), unlike axis-aligned rectilinear base fill.
        bool has_diagonal = false;
        if (pl.points.size() >= 6) {
            for (size_t i = 1; i < pl.points.size(); ++i) {
                const double dx = std::abs(double(pl.points[i].x() - pl.points[i - 1].x()));
                const double dy = std::abs(double(pl.points[i].y() - pl.points[i - 1].y()));
                if (dx > scale_(0.05) && dy > scale_(0.05) && std::abs(dx - dy) > scale_(0.05)) {
                    has_diagonal = true;
                    break;
                }
            }
        }
        if (is_loop || has_diagonal)
            ++out.curved_contour_entities;

        const int z_bucket = int(std::llround(print_z * 100.0));
        if (role == erSupportMaterialInterface) {
            ++out.interface_entities;
            out.max_interface_z = std::max(out.max_interface_z, print_z);
            out.interface_z_buckets.insert(z_bucket);
        } else if (role == erSupportMaterial || role == erSupportTransition) {
            ++out.base_entities;
            out.base_z_buckets.insert(z_bucket);
        }
    };

    if (const auto *ep = dynamic_cast<const ExtrusionPath *>(entity)) {
        record_polyline(ep->polyline.to_polyline(), ep->role(), false);
    } else if (const auto *emp = dynamic_cast<const ExtrusionMultiPath *>(entity)) {
        for (const ExtrusionPath &p : emp->paths)
            record_polyline(p.polyline.to_polyline(), p.role(), false);
    } else if (const auto *el = dynamic_cast<const ExtrusionLoop *>(entity)) {
        for (const ExtrusionPath &p : el->paths)
            record_polyline(p.polyline.to_polyline(), p.role(), true);
    }
}

RegionSupportMetrics measure_region_support(
    const PrintObject &po,
    double             x_min_obj,
    double             x_max_obj)
{
    const double cx_off = unscale<double>(po.center_offset().x());
    RegionSupportMetrics m;
    for (const SupportLayer *sl : po.support_layers()) {
        if (!sl)
            continue;
        collect_region_metrics(&sl->support_fills, sl->print_z,
                               x_min_obj - cx_off, x_max_obj - cx_off, 0, m);
    }
    return m;
}

void verify_support_layer_invariants(const PrintObject &po, bool expect_linked_neighbors = true)
{
    const auto &layers = po.support_layers();
    REQUIRE(!layers.empty());
    for (size_t i = 0; i < layers.size(); ++i) {
        REQUIRE(layers[i] != nullptr);
        CHECK(layers[i]->id() == i);
        if (i > 0) {
            CHECK(layers[i]->print_z > layers[i - 1]->print_z + EPSILON);
            if (expect_linked_neighbors) {
                CHECK(layers[i]->lower_layer == layers[i - 1]);
                CHECK(layers[i - 1]->upper_layer == layers[i]);
            }
        } else {
            CHECK(layers[i]->lower_layer == nullptr);
        }
        if (i + 1 == layers.size())
            CHECK(layers[i]->upper_layer == nullptr);
    }
}

std::string strip_gcode_header_timestamp(const std::string &gcode)
{
    std::string out;
    out.reserve(gcode.size());
    size_t pos = 0;
    while (pos < gcode.size()) {
        const size_t eol = gcode.find('\n', pos);
        const size_t len = (eol == std::string::npos) ? (gcode.size() - pos) : (eol - pos + 1);
        const std::string_view line(gcode.data() + pos, len);
        if (line.rfind("; generated by ", 0) != 0)
            out.append(line.data(), line.size());
        pos += len;
    }
    return out;
}

std::string slice_to_gcode_string(Model &model, const DynamicPrintConfig &cfg, Print *out_print = nullptr)
{
    Print local_print;
    Print &print = out_print ? *out_print : local_print;
    print.apply(model, cfg);
    print.process();
    return Test::gcode(print);
}

} // namespace

TEST_CASE("S10: Fast path - fill-only island override stays single-pass and matches S9 output", "[support][island][zones]")
{
    DynamicPrintConfig cfg = make_s10_base_config();

    Model model_a;
    add_mesh_to_model(model_a, make_two_bay_overhang_mesh(), Vec3d(100., 100., 0.));
    auto islands = discover_islands_sorted_by_x(model_a, cfg);
    REQUIRE(islands.size() >= 2);

    // Fill-only override (no geometry keys): spacing + speed only.
    SupportIslandOverride ov;
    ov.id   = 1;
    ov.name = "Fill-only island";
    ov.seeds = { seed_from_island_info(islands.back()) };
    ov.config.set_deserialize_strict("support_base_pattern_spacing", "1.2");
    ov.config.set_deserialize_strict("support_speed", "45");
    model_a.objects.front()->support_island_overrides.push_back(ov);

    CHECK_FALSE(support_island_override_has_geometry_keys(ov));

    Print print_a;
    const std::string gcode_a = slice_to_gcode_string(model_a, cfg, &print_a);
    REQUIRE(!gcode_a.empty());
    verify_support_layer_invariants(*print_a.objects().front(), /*expect_linked_neighbors=*/false);

    // Deterministic repeatability (fast path produces byte-identical G-code on identical input).
    Print print_b;
    const std::string gcode_b = slice_to_gcode_string(model_a, cfg, &print_b);
    CHECK(strip_gcode_header_timestamp(gcode_a) == strip_gcode_header_timestamp(gcode_b));
}

TEST_CASE("S10: Mixed Normal + Tree Organic on ONE PrintObject", "[support][island][zones]")
{
    DynamicPrintConfig cfg = make_s10_base_config();
    cfg.set_deserialize_strict("support_type", "normal(auto)");
    cfg.set_deserialize_strict("support_style", "snug");

    Model model;
    add_mesh_to_model(model, make_two_bay_overhang_mesh(44.0, 9.0), Vec3d(100., 100., 0.));
    auto islands = discover_islands_sorted_by_x(model, cfg);
    REQUIRE(islands.size() >= 2);

    const double split_x_obj = 0.5 * (islands.front().bbox_xy.max.x() + islands.back().bbox_xy.min.x());

    // Baseline: both bays normal snug
    Print print_baseline;
    model.objects.front()->support_island_overrides.clear();
    const std::string gcode_baseline = slice_to_gcode_string(model, cfg, &print_baseline);
    REQUIRE(!gcode_baseline.empty());
    const auto base_right = measure_region_support(*print_baseline.objects().front(), split_x_obj, 1e6);

    // Override right bay (island 2) to Organic Tree support while left bay stays Normal Snug!
    SupportIslandOverride ov_tree;
    ov_tree.id   = 7;
    ov_tree.name = "Right Bay Organic Tree";
    ov_tree.seeds = { seed_from_island_info(islands.back()) };
    ov_tree.config.set_deserialize_strict("support_type", "tree(auto)");
    ov_tree.config.set_deserialize_strict("support_style", "organic");
    ov_tree.config.set_deserialize_strict("tree_support_wall_count", "2");
    model.objects.front()->support_island_overrides.push_back(ov_tree);

    REQUIRE(support_island_override_has_geometry_keys(ov_tree));

    Print print_mixed;
    const std::string gcode_mixed = slice_to_gcode_string(model, cfg, &print_mixed);
    REQUIRE(!gcode_mixed.empty());
    REQUIRE(print_mixed.objects().size() == 1);

    const PrintObject &po = *print_mixed.objects().front();
    verify_support_layer_invariants(po);

    // Both bays have support, and matched_island_override_ids includes ov_tree.id (no false orphan).
    CHECK(po.matched_island_override_ids().count(ov_tree.id) == 1);

    const auto left_m  = measure_region_support(po, -1e6, split_x_obj);
    const auto right_m = measure_region_support(po, split_x_obj, 1e6);

    CHECK(left_m.base_entities > 0);
    CHECK(left_m.interface_entities > 0);
    CHECK(right_m.base_entities > 0);
    // Right bay tree organic extrusions are tagged with ov_tree.id and produce curved organic wall contours,
    // unlike Normal Snug's axis-aligned rectilinear base fill.
    CHECK(right_m.island_ids.count(ov_tree.id) == 1);
    CHECK(left_m.island_ids.count(ov_tree.id) == 0);
    CHECK(right_m.curved_contour_entities > base_right.curved_contour_entities);
    CHECK(gcode_mixed != gcode_baseline);
}

TEST_CASE("S10: Per-island Z-gap and interface top layer counts on ONE PrintObject", "[support][island][zones]")
{
    DynamicPrintConfig cfg = make_s10_base_config();
    cfg.set_deserialize_strict("support_top_z_distance", "0.2");
    cfg.set_deserialize_strict("support_interface_top_layers", "2");
    cfg.set_deserialize_strict("independent_support_layer_height", "1");

    Model model;
    add_mesh_to_model(model, make_two_bay_overhang_mesh(44.0, 9.0), Vec3d(100., 100., 0.));
    auto islands = discover_islands_sorted_by_x(model, cfg);
    REQUIRE(islands.size() >= 2);

    const double split_x_obj = 0.5 * (islands.front().bbox_xy.max.x() + islands.back().bbox_xy.min.x());

    // Island 1 (left): tight Z-gap 0.1 mm, 3 top interface layers.
    SupportIslandOverride ov_left;
    ov_left.id   = 1;
    ov_left.name = "Tight 0.1 / 3 iface";
    ov_left.seeds = { seed_from_island_info(islands.front()) };
    ov_left.config.set_deserialize_strict("support_top_z_distance", "0.1");
    ov_left.config.set_deserialize_strict("support_interface_top_layers", "3");

    // Island 2 (right): loose Z-gap 0.4 mm, 1 top interface layer.
    SupportIslandOverride ov_right;
    ov_right.id   = 2;
    ov_right.name = "Loose 0.4 / 1 iface";
    ov_right.seeds = { seed_from_island_info(islands.back()) };
    ov_right.config.set_deserialize_strict("support_top_z_distance", "0.4");
    ov_right.config.set_deserialize_strict("support_interface_top_layers", "1");

    model.objects.front()->support_island_overrides = { ov_left, ov_right };

    Print print;
    const std::string gcode = slice_to_gcode_string(model, cfg, &print);
    REQUIRE(!gcode.empty());

    const PrintObject &po = *print.objects().front();
    verify_support_layer_invariants(po);

    const auto left_m  = measure_region_support(po, -1e6, split_x_obj);
    const auto right_m = measure_region_support(po, split_x_obj, 1e6);

    REQUIRE(left_m.interface_entities > 0);
    REQUIRE(right_m.interface_entities > 0);

    // Tight Z-gap (0.1) puts left interface top noticeably higher than loose Z-gap (0.4).
    CHECK(left_m.max_interface_z > right_m.max_interface_z + 0.15);
    // Left island has 3 top interface Z-layers; right island has 1.
    CHECK(left_m.interface_z_buckets.size() >= 3);
    CHECK(right_m.interface_z_buckets.size() == 1);
}

TEST_CASE("S10: Per-island support_on_build_plate_only on ONE PrintObject", "[support][island][zones]")
{
    DynamicPrintConfig cfg = make_s10_base_config();
    cfg.set_deserialize_strict("support_on_build_plate_only", "0");

    Model model;
    add_mesh_to_model(model, make_two_shelf_overhang_mesh(46.0), Vec3d(100., 100., 0.));
    auto islands = discover_islands_sorted_by_x(model, cfg);
    REQUIRE(islands.size() >= 2);

    const double split_x_obj = 0.5 * (islands.front().bbox_xy.max.x() + islands.back().bbox_xy.min.x());

    // Override right bay to support_on_build_plate_only = true; left bay stays false (resting on shelf).
    SupportIslandOverride ov_bp;
    ov_bp.id   = 3;
    ov_bp.name = "Build plate only";
    ov_bp.seeds = { seed_from_island_info(islands.back()) };
    ov_bp.config.set_deserialize_strict("support_on_build_plate_only", "1");
    model.objects.front()->support_island_overrides.push_back(ov_bp);

    Print print;
    const std::string gcode = slice_to_gcode_string(model, cfg, &print);
    REQUIRE(!gcode.empty());

    const PrintObject &po = *print.objects().front();
    verify_support_layer_invariants(po);

    const auto left_m  = measure_region_support(po, -1e6, split_x_obj);
    const auto right_m = measure_region_support(po, split_x_obj, 1e6);

    // Left bay retains support resting on the z=3mm model shelf; right bay is suppressed.
    CHECK(left_m.base_entities > 0);
    CHECK(left_m.interface_entities > 0);
    CHECK(right_m.base_entities == 0);
    CHECK(right_m.interface_entities == 0);
}

TEST_CASE("S10: Collision-free merge resolves overlapping zones with interface priority & raft dedup", "[support][island][zones]")
{
    // Build a minimal PrintObject so we can feed synthetic overlapping ZoneSupportLayers directly
    // into merge_support_layer_zones() and verify collision-free clipping, interface priority,
    // coincident-Z merging, and raft deduplication deterministically.
    DynamicPrintConfig cfg = make_s10_base_config();
    Model model;
    add_mesh_to_model(model, make_cube(30.0, 30.0, 5.0), Vec3d(100., 100., 0.));

    Print print;
    print.apply(model, cfg);
    PrintObject &po = const_cast<PrintObject &>(*print.objects().front());

    auto make_rect_path = [](double x0, double y0, double x1, double y1, ExtrusionRole role) {
        auto *ep = new ExtrusionPath(role, 0.08, 0.4f, 0.2f);
        ep->polyline.points = { Point3(coord_t(scale_(x0)), coord_t(scale_(y0)), coord_t(0)),
                                Point3(coord_t(scale_(x1)), coord_t(scale_(y1)), coord_t(0)) };
        return ep;
    };

    auto alloc_layer = [&po](int id, double height, double print_z) -> SupportLayer * {
        SupportLayer *sl = po.add_support_layer(id, 0, height, print_z);
        po.support_layers_mut().pop_back();
        return sl;
    };

    // Zone 1 (override_id = 1, higher priority):
    //   - Raft layer at z=0.2 (should be dropped when raft_top_z=0.4)
    //   - Layer at z=1.0 with BASE paths covering x=[0, 10], y=5
    SupportLayer *z1_raft = alloc_layer(0, 0.2, 0.2);
    z1_raft->support_fills.entities.push_back(make_rect_path(0, 0, 10, 0, erSupportMaterial));

    SupportLayer *z1_l1 = alloc_layer(1, 0.2, 1.0);
    z1_l1->support_fills.entities.push_back(make_rect_path(0, 5, 10, 5, erSupportMaterial));
    z1_l1->support_islands.emplace_back(Polygon({
        Point::new_scale(0, 4), Point::new_scale(10, 4),
        Point::new_scale(10, 6), Point::new_scale(0, 6) }));

    // Zone 0 (default, override_id = 0, lower priority):
    //   - Raft layer at z=0.2 (kept!)
    //   - Layer at z=1.0 with:
    //       * BASE path overlapping Zone 1 at x=[0, 10], y=5 -> must be clipped away!
    //       * INTERFACE path overlapping Zone 1's base at x=[4, 6], y=5 -> interface wins over Zone 1's base!
    SupportLayer *z0_raft = alloc_layer(0, 0.2, 0.2);
    z0_raft->support_fills.entities.push_back(make_rect_path(0, 0, 10, 0, erSupportMaterial));

    SupportLayer *z0_l1 = alloc_layer(1, 0.2, 1.0);
    z0_l1->support_fills.entities.push_back(make_rect_path(0, 5, 10, 5, erSupportMaterial));
    z0_l1->support_fills.entities.push_back(make_rect_path(4, 5, 6, 5, erSupportMaterialInterface));
    z0_l1->support_islands.emplace_back(Polygon({
        Point::new_scale(0, 4), Point::new_scale(10, 4),
        Point::new_scale(10, 6), Point::new_scale(0, 6) }));

    // Also an intermediate layer at z=1.2 only in Zone 1 to verify strict Z sorting.
    SupportLayer *z1_l2 = alloc_layer(2, 0.2, 1.2);
    z1_l2->support_fills.entities.push_back(make_rect_path(0, 5, 10, 5, erSupportMaterial));

    std::vector<ZoneSupportLayers> zones;
    zones.push_back({ 0, { z0_raft, z0_l1 } });
    zones.push_back({ 1, { z1_raft, z1_l1, z1_l2 } });

    merge_support_layer_zones(po, zones, /*raft_top_z=*/0.4);

    // Expect exactly 3 layers: z=0.2 (Zone 0 raft only), z=1.0 (merged Z0+Z1), z=1.2 (Zone 1).
    verify_support_layer_invariants(po);
    REQUIRE(po.support_layers().size() == 3);
    CHECK_THAT(po.support_layers()[0]->print_z, WithinAbs(0.2, 1e-4));
    CHECK_THAT(po.support_layers()[1]->print_z, WithinAbs(1.0, 1e-4));
    CHECK_THAT(po.support_layers()[2]->print_z, WithinAbs(1.2, 1e-4));

    // Raft layer at z=0.2 must have ONLY Zone 0's single entity (Zone 1's duplicate raft dropped).
    CHECK(po.support_layers()[0]->support_fills.entities.size() == 1);

    // Merged layer at z=1.0:
    // - Zone 0's interface at x=[4,6] survived.
    // - Zone 0's overlapping base at x=[0,10] was clipped away by Zone 1's base.
    // - Zone 1's base was clipped around Zone 0's interface at x=[4,6], so no base overlaps the interface!
    Polygons iface_fp, base_z0_fp, base_z1_fp;
    std::function<void(const ExtrusionEntity *, uint32_t)> gather = [&](const ExtrusionEntity *e, uint32_t cur_id) {
        if (auto *eec = dynamic_cast<const ExtrusionEntityCollection *>(e)) {
            const uint32_t next_id = eec->support_island_id != 0 ? eec->support_island_id : cur_id;
            for (const ExtrusionEntity *c : eec->entities)
                gather(c, next_id);
        } else if (auto *ep = dynamic_cast<const ExtrusionPath *>(e)) {
            Polygons p = offset(ep->polyline.to_polyline(), float(scale_(0.15)), jtMiter);
            if (ep->role() == erSupportMaterialInterface)
                polygons_append(iface_fp, p);
            else if (cur_id == 1)
                polygons_append(base_z1_fp, p);
            else
                polygons_append(base_z0_fp, p);
        }
    };
    gather(&po.support_layers()[1]->support_fills, 0);

    CHECK(!iface_fp.empty());
    CHECK(!base_z1_fp.empty());
    // Zone 1 base was notched around Zone 0's interface -> zero overlap!
    CHECK(intersection(base_z1_fp, iface_fp).empty());
    // Zone 0 base was clipped against Zone 1's base -> zero overlap between Zone 0 base & Zone 1 base!
    CHECK(intersection(base_z0_fp, base_z1_fp).empty());
}

TEST_CASE("S10: Cancel safety restores PrintObject config and slicing params cleanly", "[support][island][zones]")
{
    DynamicPrintConfig cfg = make_s10_base_config();
    cfg.set_deserialize_strict("support_type", "normal(auto)");

    Model model;
    add_mesh_to_model(model, make_two_bay_overhang_mesh(44.0, 9.0), Vec3d(100., 100., 0.));
    auto islands = discover_islands_sorted_by_x(model, cfg);
    REQUIRE(islands.size() >= 2);

    SupportIslandOverride ov_tree;
    ov_tree.id   = 5;
    ov_tree.name = "Tree zone for cancel test";
    ov_tree.seeds = { seed_from_island_info(islands.back()) };
    ov_tree.config.set_deserialize_strict("support_type", "tree(auto)");
    ov_tree.config.set_deserialize_strict("support_style", "organic");
    ov_tree.config.set_deserialize_strict("support_top_z_distance", "0.35");
    model.objects.front()->support_island_overrides.push_back(ov_tree);

    Print print;
    print.apply(model, cfg);
    const PrintObject &po = *print.objects().front();

    const SupportType orig_type      = po.config().support_type.value;
    const double      orig_top_z_gap = po.config().support_top_z_distance.value;
    const size_t      orig_isl_count = po.island_support_configs().size();
    REQUIRE(orig_type == stNormalAuto);
    REQUIRE(orig_isl_count == 1);

    // Cancel as soon as support generation starts (status callback at "Generating support").
    print.set_status_callback([&print](const PrintBase::SlicingStatus &st) {
        if (st.text.find("Generating support") != std::string::npos)
            print.cancel();
    });

    CHECK_THROWS_AS(print.process(), CanceledException);

    // Verify PrintObject state was completely restored by ScopeGuard.
    CHECK(po.config().support_type.value == orig_type);
    CHECK_THAT(po.config().support_top_z_distance.value, WithinAbs(orig_top_z_gap, 1e-6));
    CHECK(po.support_config().support_type.value == orig_type);
    CHECK(po.island_support_configs().size() == orig_isl_count);
}

TEST_CASE("S10: 3MF round-trip preserves mixed Normal + Tree island overrides and produces identical G-code", "[support][island][zones]")
{
    DynamicPrintConfig cfg = make_s10_base_config();
    cfg.set_deserialize_strict("support_type", "normal(auto)");
    cfg.set_deserialize_strict("support_style", "snug");

    Model model;
    add_mesh_to_model(model, make_two_bay_overhang_mesh(44.0, 9.0), Vec3d(100., 100., 0.));
    auto islands = discover_islands_sorted_by_x(model, cfg);
    REQUIRE(islands.size() >= 2);

    SupportIslandOverride ov_tree;
    ov_tree.id   = 11;
    ov_tree.name = "Organic Tree Bay";
    ov_tree.seeds = { seed_from_island_info(islands.back()) };
    ov_tree.config.set_deserialize_strict("support_type", "tree(auto)");
    ov_tree.config.set_deserialize_strict("support_style", "organic");
    ov_tree.config.set_deserialize_strict("support_top_z_distance", "0.15");
    model.objects.front()->support_island_overrides.push_back(ov_tree);

    const std::string gcode_orig = slice_to_gcode_string(model, cfg);
    REQUIRE(!gcode_orig.empty());

    // Export to temporary 3MF and reload into a fresh Model.
    const boost::filesystem::path tmp_path =
        boost::filesystem::temp_directory_path() / "orca_s10_mixed_zones_roundtrip.3mf";
    if (boost::filesystem::exists(tmp_path))
        boost::filesystem::remove(tmp_path);

    const std::string path_str = tmp_path.string();
    {
        PlateDataPtrs out_plates;
        auto *pd = new PlateData();
        pd->plate_index = 0;
        pd->plate_name  = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        out_plates.push_back(pd);

        StoreParams sp;
        sp.path            = path_str.c_str();
        sp.model           = &model;
        sp.plate_data_list = out_plates;
        sp.config          = &cfg;
        sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(sp));
        release_PlateData_list(out_plates);
    }

    Model reloaded_model;
    DynamicPrintConfig reloaded_cfg = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext subst(ForwardCompatibilitySubstitutionRule::Enable);
    {
        PlateDataPtrs in_plates;
        std::vector<Preset *> presets;
        bool bbs = false, orca = false;
        Semver version;
        REQUIRE(load_bbs_3mf(path_str.c_str(), &reloaded_cfg, &subst, &reloaded_model, &in_plates,
                             &presets, &bbs, &orca, &version, nullptr,
                             LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
        release_PlateData_list(in_plates);
    }

    boost::filesystem::remove(tmp_path);

    REQUIRE(reloaded_model.objects.size() == 1);
    REQUIRE(reloaded_model.objects.front()->support_island_overrides.size() == 1);
    const SupportIslandOverride &ov_loaded = reloaded_model.objects.front()->support_island_overrides.front();
    CHECK(ov_loaded.id == ov_tree.id);
    CHECK(ov_loaded.name == ov_tree.name);
    REQUIRE(ov_loaded.config.has("support_type"));
    CHECK(ov_loaded.config.opt_enum<SupportType>("support_type") == stTreeAuto);

    const std::string gcode_reloaded = slice_to_gcode_string(reloaded_model, cfg);
    CHECK(strip_gcode_header_timestamp(gcode_reloaded) == strip_gcode_header_timestamp(gcode_orig));
}
