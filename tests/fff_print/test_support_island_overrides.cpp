#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.hpp"

#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/LivePreviewGeometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/SupportIslandOverride.hpp"
#include "libslic3r/Support/SupportPreset.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <boost/filesystem.hpp>
#include <cereal/archives/binary.hpp>
#include <cereal/types/map.hpp>
#include <cereal/types/memory.hpp>
#include <cereal/types/polymorphic.hpp>
#include <cereal/types/string.hpp>
#include <cereal/types/utility.hpp>
#include <cereal/types/vector.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;
using Catch::Matchers::WithinAbs;

namespace {

// Build a single ModelObject mesh containing N horizontally separated overhanging arms
// resting on a shared thin floor slab (so all islands belong to one ModelObject and have
// disjoint support columns along X).
// Arm i (0-based) is centered at X = i * pitch_x + arm_offset_x (from base), Y in [0, 12],
// with overhang underside at Z = overhang_z (mm).
TriangleMesh make_multi_overhang_mesh(int num_overhangs, double pitch_x = 40.0, double overhang_z = 8.0)
{
    const double total_w = (num_overhangs - 1) * pitch_x + 28.0;
    // Shared thin floor slab so the whole mesh is one connected body.
    TriangleMesh mesh = make_cube(total_w, 12.0, 1.0);
    for (int i = 0; i < num_overhangs; ++i) {
        const double x0 = i * pitch_x;
        // Pillar on left side of each bay
        TriangleMesh pillar = make_cube(6.0, 12.0, overhang_z + 3.0);
        pillar.translate(float(x0), 0.f, 0.f);
        mesh.merge(pillar);
        // Horizontal overhanging arm extending +18mm in X (well clear of next bay)
        TriangleMesh arm = make_cube(18.0, 12.0, 3.0);
        arm.translate(float(x0 + 5.0), 0.f, float(overhang_z));
        mesh.merge(arm);
    }
    return mesh;
}

DynamicPrintConfig make_base_island_test_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict("enable_support", "1");
    cfg.set_deserialize_strict("support_type", "normal(auto)");
    cfg.set_deserialize_strict("support_style", "grid");
    cfg.set_deserialize_strict("support_threshold_angle", "30");
    cfg.set_deserialize_strict("support_base_pattern", "rectilinear");
    cfg.set_deserialize_strict("support_base_pattern_spacing", "3.0");
    cfg.set_deserialize_strict("support_interface_top_layers", "2");
    cfg.set_deserialize_strict("support_interface_spacing", "0.5");
    cfg.set_deserialize_strict("layer_height", "0.2");
    cfg.set_deserialize_strict("initial_layer_print_height", "0.2");
    cfg.set_deserialize_strict("support_speed", "90");
    cfg.set_deserialize_strict("support_interface_speed", "60");
    cfg.set_deserialize_strict("outer_wall_speed", "140");
    cfg.set_deserialize_strict("inner_wall_speed", "140");
    cfg.set_deserialize_strict("sparse_infill_speed", "140");
    cfg.set_deserialize_strict("initial_layer_speed", "50");
    cfg.set_deserialize_strict("default_acceleration", "2000");
    cfg.set_deserialize_strict("support_acceleration", "0");
    cfg.set_deserialize_strict("slow_down_for_layer_cooling", "0");
    cfg.set_deserialize_strict("enable_overhang_speed", "0");
    cfg.set_deserialize_strict("filament_max_volumetric_speed", "30");
    cfg.set_deserialize_strict("skirt_loops", "0");
    cfg.set_deserialize_strict("brim_type", "no_brim");
    return cfg;
}

std::string slice_model_to_gcode(
    const Model                                     &model,
    const DynamicPrintConfig                        &cfg,
    const std::map<std::string, DynamicPrintConfig> *preset_snapshots = nullptr)
{
    Print print;
    if (preset_snapshots)
        print.set_support_preset_snapshots(*preset_snapshots);
    print.apply(model, cfg);
    print.process();

    std::string gcode;
    const boost::filesystem::path tmp =
        boost::filesystem::temp_directory_path() / "orca_s9_island_test_out.gcode";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp, ec);
    print.export_gcode(tmp.string(), nullptr, nullptr);
    {
        std::ifstream ifs(tmp.string(), std::ios::binary);
        std::ostringstream oss;
        oss << ifs.rdbuf();
        gcode = oss.str();
    }
    boost::filesystem::remove(tmp, ec);
    return gcode;
}

struct SupportBucketStats {
    size_t move_count { 0 };
    double total_extruded_len_mm { 0.0 };
    double max_speed_mm_s { 0.0 };
    double min_speed_mm_s { 1e9 };
};

// Inspect upper-layer (layer >= 4) support & outer-wall extrusions bucketed by X range.
struct ParsedIslandGCode {
    std::vector<SupportBucketStats> support_by_bucket;
    double                          max_outer_wall_speed_mm_s { 0.0 };
    size_t                          outer_wall_moves { 0 };
};

ParsedIslandGCode analyze_gcode_by_x_buckets(
    const std::string                       &gcode,
    const DynamicPrintConfig                &cfg,
    const std::vector<std::pair<double,double>> &x_buckets)
{
    GCodeReader reader;
    PrintConfig pc;
    pc.apply(cfg, true);
    reader.apply_config(pc);

    ParsedIslandGCode out;
    out.support_by_bucket.resize(x_buckets.size());

    int         layer_idx = -1;
    std::string cur_type;
    double      prev_x = 0.0;
    double      prev_y = 0.0;
    double      cur_f_mm_s = 0.0;

    reader.parse_buffer(gcode, [&](GCodeReader & /*r*/, const GCodeReader::GCodeLine &line) {
        const std::string &raw = line.raw();
        if (raw.find(";LAYER_CHANGE") != std::string::npos) {
            ++layer_idx;
            return;
        }
        if (raw.rfind(";TYPE:", 0) == 0) {
            cur_type = raw.substr(6);
            while (!cur_type.empty() && (cur_type.back() == '\r' || cur_type.back() == ' '))
                cur_type.pop_back();
            return;
        }
        if (line.cmd_is("G1") || line.cmd_is("G0")) {
            float f = 0.f;
            if (line.has_value('F', f))
                cur_f_mm_s = double(f) / 60.0;

            float x = float(prev_x), y = float(prev_y), e = 0.f;
            const bool has_x = line.has_value('X', x);
            const bool has_y = line.has_value('Y', y);
            const bool has_e = line.has_value('E', e) && e > 0.f;

            if (layer_idx >= 4 && has_e && (has_x || has_y)) {
                const double dx = double(x) - prev_x;
                const double dy = double(y) - prev_y;
                const double len = std::hypot(dx, dy);
                if (len > 0.05) {
                    const double mid_x = 0.5 * (prev_x + double(x));
                    if (cur_type == "Support") {
                        for (size_t b = 0; b < x_buckets.size(); ++b) {
                            if (mid_x >= x_buckets[b].first && mid_x <= x_buckets[b].second) {
                                auto &st = out.support_by_bucket[b];
                                st.move_count++;
                                st.total_extruded_len_mm += len;
                                st.max_speed_mm_s = std::max(st.max_speed_mm_s, cur_f_mm_s);
                                st.min_speed_mm_s = std::min(st.min_speed_mm_s, cur_f_mm_s);
                                break;
                            }
                        }
                    } else if (cur_type == "Outer wall") {
                        out.outer_wall_moves++;
                        out.max_outer_wall_speed_mm_s = std::max(out.max_outer_wall_speed_mm_s, cur_f_mm_s);
                    }
                }
            }
            if (has_x) prev_x = double(x);
            if (has_y) prev_y = double(y);
        }
    });

    return out;
}

} // namespace

TEST_CASE("S9: Support island connected-component grouping, re-matching, and orphan detection", "[support][island]")
{
    // Build synthetic 2-layer inputs with 2 disjoint rectangular islands.
    auto make_rect = [](double x0, double y0, double x1, double y1) {
        Polygon p;
        p.points = {
            Point::new_scale(x0, y0),
            Point::new_scale(x1, y0),
            Point::new_scale(x1, y1),
            Point::new_scale(x0, y1),
        };
        return p;
    };

    std::vector<SupportIslandLayerInput> layers(2);
    layers[0].layer_index = 0;
    layers[0].bottom_z    = 0.0;
    layers[0].print_z     = 0.2;
    layers[0].polygons    = { make_rect(0.0, 0.0, 10.0, 10.0), make_rect(40.0, 0.0, 50.0, 10.0) };

    layers[1].layer_index = 1;
    layers[1].bottom_z    = 0.2;
    layers[1].print_z     = 0.4;
    layers[1].polygons    = { make_rect(0.0, 0.0, 10.0, 10.0), make_rect(40.0, 0.0, 50.0, 10.0) };

    const auto comps = group_support_island_components(layers, Vec2d::Zero());
    REQUIRE(comps.size() == 2);
    CHECK(comps[0].component_id == 1);
    CHECK(comps[1].component_id == 2);
    CHECK_THAT(comps[0].bbox_xy.min.x(), WithinAbs(0.0, 1e-3));
    CHECK_THAT(comps[1].bbox_xy.min.x(), WithinAbs(40.0, 1e-3));

    // Create two overrides: ov1 matches island 0, ov2 matches island 1.
    SupportIslandOverrides overrides;
    SupportIslandOverride ov1;
    ov1.id   = 1;
    ov1.name = "Support Island 1";
    SupportIslandSeed s1;
    s1.seed_point_obj = Vec3d(5.0, 5.0, 0.4);
    s1.z_min          = 0.0;
    s1.z_max          = 0.4;
    s1.bbox_xy        = BoundingBoxf(Vec2d(0.0, 0.0), Vec2d(10.0, 10.0));
    ov1.seeds.push_back(s1);
    overrides.push_back(ov1);

    SupportIslandOverride ov2;
    ov2.id   = 2;
    ov2.name = "Support Island 2";
    SupportIslandSeed s2;
    s2.seed_point_obj = Vec3d(45.0, 5.0, 0.4);
    s2.z_min          = 0.0;
    s2.z_max          = 0.4;
    s2.bbox_xy        = BoundingBoxf(Vec2d(40.0, 0.0), Vec2d(50.0, 10.0));
    ov2.seeds.push_back(s2);
    overrides.push_back(ov2);

    std::vector<uint32_t> matched_ids;
    auto mapping = match_all_support_islands(comps, Vec2d::Zero(), overrides, &matched_ids);
    REQUIRE(mapping.size() == 2);
    CHECK(mapping[0] == 1);
    CHECK(mapping[1] == 2);
    CHECK(matched_ids == std::vector<uint32_t>{ 1, 2 });

    // Small shift (+1.5 mm) keeps match via seed tolerance & IoU.
    std::vector<SupportIslandLayerInput> shifted_layers = layers;
    shifted_layers[0].polygons = { make_rect(1.5, 0.5, 11.5, 10.5), make_rect(41.0, 0.0, 51.0, 10.0) };
    shifted_layers[1].polygons = shifted_layers[0].polygons;
    const auto shifted_comps = group_support_island_components(shifted_layers, Vec2d::Zero());
    auto shifted_mapping = match_all_support_islands(shifted_comps, Vec2d::Zero(), overrides, &matched_ids);
    CHECK(shifted_mapping[0] == 1);
    CHECK(shifted_mapping[1] == 2);

    // Move second island far away (+100 mm): ov2 becomes unmatched (orphaned) while ov1 still matches.
    std::vector<SupportIslandLayerInput> far_layers = layers;
    far_layers[0].polygons = { make_rect(0.0, 0.0, 10.0, 10.0), make_rect(140.0, 0.0, 150.0, 10.0) };
    far_layers[1].polygons = far_layers[0].polygons;
    const auto far_comps = group_support_island_components(far_layers, Vec2d::Zero());
    auto far_mapping = match_all_support_islands(far_comps, Vec2d::Zero(), overrides, &matched_ids);
    CHECK(far_mapping[0] == 1);
    CHECK(far_mapping[1] == 0);
    CHECK(matched_ids == std::vector<uint32_t>{ 1 });

    // Multi-seed grouping: one override with both seeds matches both islands.
    SupportIslandOverrides grouped_overrides;
    SupportIslandOverride group_ov;
    group_ov.id   = 10;
    group_ov.name = "Grouped Islands";
    group_ov.seeds = { s1, s2 };
    grouped_overrides.push_back(group_ov);
    auto grouped_mapping = match_all_support_islands(comps, Vec2d::Zero(), grouped_overrides, &matched_ids);
    CHECK(grouped_mapping[0] == 10);
    CHECK(grouped_mapping[1] == 10);
    CHECK(matched_ids == std::vector<uint32_t>{ 10 });
}

TEST_CASE("S9: Per-island support fill spacing override produces distinct densities on same object", "[support][island]")
{
    DynamicPrintConfig cfg = make_base_island_test_config();
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "two_overhangs";
    mo->add_volume(make_multi_overhang_mesh(2, 40.0, 8.0));
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(80.0, 80.0, 0.0));

    // Discover islands via S6 LivePreview geometry so seeds match exact ModelObject coordinates.
    LivePreviewSupportsResult lp_res = build_live_preview_supports(model, cfg, []() { return false; });
    REQUIRE(lp_res.objects.size() == 1);
    REQUIRE(lp_res.objects.front().islands.size() == 2);

    const SupportIslandInfo &isl_a = lp_res.objects.front().islands[0];
    const SupportIslandInfo &isl_b = lp_res.objects.front().islands[1];
    const Vec2d obj_to_bed = lp_res.objects.front().instance_shifts_mm.front() - lp_res.objects.front().center_offset_mm;

    auto make_seed = [](const SupportIslandInfo &info) {
        SupportIslandSeed s;
        s.seed_point_obj        = info.seed_point_obj;
        s.seed_normal_obj       = info.seed_normal_obj;
        s.z_min                 = info.z_min;
        s.z_max                 = info.z_max;
        s.bbox_xy               = info.bbox_xy;
        s.overhang_footprint_xy = info.overhang_footprint_xy;
        return s;
    };

    // Island A: dense 1.5 mm spacing. Island B: sparse 6.0 mm spacing.
    SupportIslandOverride ov_a;
    ov_a.id   = 1;
    ov_a.name = "Dense Island";
    ov_a.seeds.push_back(make_seed(isl_a));
    ov_a.config.set_key_value("support_base_pattern_spacing", new ConfigOptionFloat(1.5f));

    SupportIslandOverride ov_b;
    ov_b.id   = 2;
    ov_b.name = "Sparse Island";
    ov_b.seeds.push_back(make_seed(isl_b));
    ov_b.config.set_key_value("support_base_pattern_spacing", new ConfigOptionFloat(6.0f));

    mo->support_island_overrides = { ov_a, ov_b };

    const std::string gcode = slice_model_to_gcode(model, cfg);
    REQUIRE(!gcode.empty());

    const std::vector<std::pair<double, double>> buckets = {
        { isl_a.bbox_xy.min.x() + obj_to_bed.x() - 3.0, isl_a.bbox_xy.max.x() + obj_to_bed.x() + 3.0 },
        { isl_b.bbox_xy.min.x() + obj_to_bed.x() - 3.0, isl_b.bbox_xy.max.x() + obj_to_bed.x() + 3.0 },
    };
    const ParsedIslandGCode parsed = analyze_gcode_by_x_buckets(gcode, cfg, buckets);

    REQUIRE(parsed.support_by_bucket[0].move_count > 10);
    REQUIRE(parsed.support_by_bucket[1].move_count > 5);
    // Dense 1.5 mm island must extrude dramatically more support length than sparse 6.0 mm island.
    CHECK(parsed.support_by_bucket[0].total_extruded_len_mm > parsed.support_by_bucket[1].total_extruded_len_mm * 1.6);
}

TEST_CASE("S9: Per-island G-code speed and S8 preset precedence (island.config > island.preset > global)", "[support][island][preset]")
{
    DynamicPrintConfig cfg = make_base_island_test_config();
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "three_overhangs";
    mo->add_volume(make_multi_overhang_mesh(3, 40.0, 8.0));
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(60.0, 60.0, 0.0));

    LivePreviewSupportsResult lp_res = build_live_preview_supports(model, cfg, []() { return false; });
    REQUIRE(lp_res.objects.size() == 1);
    REQUIRE(lp_res.objects.front().islands.size() == 3);

    const auto &islands = lp_res.objects.front().islands;
    const Vec2d obj_to_bed = lp_res.objects.front().instance_shifts_mm.front() - lp_res.objects.front().center_offset_mm;

    auto make_seed = [](const SupportIslandInfo &info) {
        SupportIslandSeed s;
        s.seed_point_obj        = info.seed_point_obj;
        s.seed_normal_obj       = info.seed_normal_obj;
        s.z_min                 = info.z_min;
        s.z_max                 = info.z_max;
        s.bbox_xy               = info.bbox_xy;
        s.overhang_footprint_xy = info.overhang_footprint_xy;
        return s;
    };

    // Define an S8 Support Process Preset with support_speed = 45 mm/s.
    DynamicPrintConfig slow_preset = DynamicPrintConfig::full_print_config();
    slow_preset.set_deserialize_strict("support_speed", "45");
    slow_preset.set_deserialize_strict("outer_wall_speed", "35"); // must NOT leak to model walls!
    std::map<std::string, DynamicPrintConfig> snapshots;
    snapshots["IslandSlowPreset"] = slow_preset;

    // Island 0: Preset (45 mm/s) + explicit override support_speed = 25 mm/s -> effective 25 mm/s.
    SupportIslandOverride ov0;
    ov0.id                   = 1;
    ov0.name                 = "Island Explicit";
    ov0.support_preset_name  = "IslandSlowPreset";
    ov0.support_preset_scope = SupportPresetScope::SpeedsAndDynamics;
    ov0.seeds.push_back(make_seed(islands[0]));
    ov0.config.set_key_value("support_speed", new ConfigOptionFloatsNullable({ 25.0 }));

    // Island 1: Preset only (45 mm/s) -> effective 45 mm/s.
    SupportIslandOverride ov1;
    ov1.id                   = 2;
    ov1.name                 = "Island Preset";
    ov1.support_preset_name  = "IslandSlowPreset";
    ov1.support_preset_scope = SupportPresetScope::SpeedsAndDynamics;
    ov1.seeds.push_back(make_seed(islands[1]));

    // Island 2: No override -> effective global 90 mm/s.
    mo->support_island_overrides = { ov0, ov1 };

    const std::string gcode = slice_model_to_gcode(model, cfg, &snapshots);
    REQUIRE(!gcode.empty());

    const std::vector<std::pair<double, double>> buckets = {
        { islands[0].bbox_xy.min.x() + obj_to_bed.x() - 3.0, islands[0].bbox_xy.max.x() + obj_to_bed.x() + 3.0 },
        { islands[1].bbox_xy.min.x() + obj_to_bed.x() - 3.0, islands[1].bbox_xy.max.x() + obj_to_bed.x() + 3.0 },
        { islands[2].bbox_xy.min.x() + obj_to_bed.x() - 3.0, islands[2].bbox_xy.max.x() + obj_to_bed.x() + 3.0 },
    };
    const ParsedIslandGCode parsed = analyze_gcode_by_x_buckets(gcode, cfg, buckets);

    REQUIRE(parsed.support_by_bucket[0].move_count > 5);
    REQUIRE(parsed.support_by_bucket[1].move_count > 5);
    REQUIRE(parsed.support_by_bucket[2].move_count > 5);
    REQUIRE(parsed.outer_wall_moves > 10);

    CHECK_THAT(parsed.support_by_bucket[0].max_speed_mm_s, WithinAbs(25.0, 2.0));
    CHECK_THAT(parsed.support_by_bucket[1].max_speed_mm_s, WithinAbs(45.0, 2.0));
    CHECK_THAT(parsed.support_by_bucket[2].max_speed_mm_s, WithinAbs(90.0, 2.0));
    // Model outer walls remain completely unaffected by island overrides or presets.
    CHECK_THAT(parsed.max_outer_wall_speed_mm_s, WithinAbs(140.0, 3.0));
}

TEST_CASE("S9: No support island overrides produces byte-identical G-code", "[support][island]")
{
    DynamicPrintConfig cfg = make_base_island_test_config();
    Model model_a;
    ModelObject *mo_a = model_a.add_object();
    mo_a->name = "identical_test";
    mo_a->add_volume(make_multi_overhang_mesh(2, 40.0, 8.0));
    mo_a->add_instance()->set_offset(Vec3d(80.0, 80.0, 0.0));

    Model model_b = model_a;

    const std::string gcode_a = slice_model_to_gcode(model_a, cfg);
    const std::string gcode_b = slice_model_to_gcode(model_b, cfg);
    REQUIRE(!gcode_a.empty());
    // Strip the wall-clock timestamp line in the header comment block before byte-for-byte comparison.
    auto strip_timestamp = [](const std::string &gc) {
        const auto pos = gc.find("; HEADER_BLOCK_END");
        return pos != std::string::npos ? gc.substr(pos) : gc;
    };
    CHECK(strip_timestamp(gcode_a) == strip_timestamp(gcode_b));
}

TEST_CASE("S9: Persistence — 3MF round-trip, old 3MF load, cereal Undo/Redo, and ModelObject copy", "[support][island][3mf]")
{
    DynamicPrintConfig cfg_in = make_base_island_test_config();

    Model model_out;
    ModelObject *mo = model_out.add_object();
    mo->name = "island_persist_box";
    mo->add_volume(make_cube(20.0, 20.0, 10.0));
    mo->add_instance();

    SupportIslandOverride ov;
    ov.id                   = 3;
    ov.name                 = "Fine Bridge Support";
    ov.support_preset_name  = "PrecisionSupports";
    ov.support_preset_scope = SupportPresetScope::FullSupport;
    ov.config.set_key_value("support_base_pattern_spacing", new ConfigOptionFloat(1.75f));
    ov.config.set_key_value("support_speed", new ConfigOptionFloatsNullable({ 38.0 }));

    SupportIslandSeed seed;
    seed.seed_point_obj  = Vec3d(12.5, 6.25, 8.0);
    seed.seed_normal_obj = Vec3d(0.0, 0.0, -1.0);
    seed.z_min           = 0.0;
    seed.z_max           = 8.0;
    seed.bbox_xy         = BoundingBoxf(Vec2d(5.0, 1.0), Vec2d(20.0, 11.5));
    Polygon fp;
    fp.points = { Point::new_scale(5.0, 1.0), Point::new_scale(20.0, 1.0), Point::new_scale(20.0, 11.5), Point::new_scale(5.0, 11.5) };
    seed.overhang_footprint_xy.push_back(fp);
    ov.seeds.push_back(seed);
    mo->support_island_overrides.push_back(ov);

    // 1. ModelObject copy preserves overrides.
    Model copy_model;
    ModelObject *mo_copy = copy_model.add_object(*mo);
    REQUIRE(mo_copy->support_island_overrides.size() == 1);
    CHECK(mo_copy->support_island_overrides.front() == ov);

    // 2. Cereal round-trip (Undo/Redo archive serialization) preserves overrides.
    {
        std::stringstream ss;
        {
            cereal::BinaryOutputArchive oarchive(ss);
            oarchive(mo->support_island_overrides);
        }
        SupportIslandOverrides restored;
        {
            cereal::BinaryInputArchive iarchive(ss);
            iarchive(restored);
        }
        REQUIRE(restored.size() == 1);
        CHECK(restored.front() == ov);
    }

    // 3. 3MF round-trip with overrides sidecar.
    const boost::filesystem::path tmp_path =
        boost::filesystem::temp_directory_path() / "orca_s9_island_overrides_roundtrip.3mf";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_path, ec);
    const std::string path_str = tmp_path.string();

    {
        PlateDataPtrs out_plates;
        auto *pd        = new PlateData();
        pd->plate_index = 0;
        pd->plate_name  = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        out_plates.push_back(pd);

        StoreParams sp;
        sp.path            = path_str.c_str();
        sp.model           = &model_out;
        sp.plate_data_list = out_plates;
        sp.config          = &cfg_in;
        sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(sp));
        release_PlateData_list(out_plates);
    }

    {
        Model model_in;
        DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
        ConfigSubstitutionContext substitutions{ ForwardCompatibilitySubstitutionRule::Enable };
        PlateDataPtrs in_plates;
        std::vector<Preset *> presets;
        bool bbs = false, orca = false;
        Semver version;
        REQUIRE(load_bbs_3mf(path_str.c_str(), &cfg_out, &substitutions, &model_in, &in_plates,
                             &presets, &bbs, &orca, &version, nullptr,
                             LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
        release_PlateData_list(in_plates);

        REQUIRE(model_in.objects.size() == 1);
        const auto &loaded = model_in.objects.front()->support_island_overrides;
        REQUIRE(loaded.size() == 1);
        CHECK(loaded[0].id == 3);
        CHECK(loaded[0].name == "Fine Bridge Support");
        CHECK(loaded[0].support_preset_name == "PrecisionSupports");
        CHECK(loaded[0].support_preset_scope == SupportPresetScope::FullSupport);
        REQUIRE(loaded[0].config.has("support_base_pattern_spacing"));
        CHECK_THAT(loaded[0].config.opt_float("support_base_pattern_spacing"), WithinAbs(1.75, 1e-4));
        REQUIRE(loaded[0].config.has("support_speed"));
        CHECK_THAT(loaded[0].config.option<ConfigOptionFloatsNullable>("support_speed")->get_at(0), WithinAbs(38.0, 1e-4));
        REQUIRE(loaded[0].seeds.size() == 1);
        CHECK_THAT(loaded[0].seeds[0].seed_point_obj.x(), WithinAbs(12.5, 1e-3));
        CHECK_THAT(loaded[0].seeds[0].z_max, WithinAbs(8.0, 1e-3));
        CHECK(loaded[0].seeds[0].overhang_footprint_xy.size() == 1);
    }
    boost::filesystem::remove(tmp_path, ec);

    // 4. Old-format 3MF without sidecar loads cleanly with empty overrides.
    const boost::filesystem::path old_path =
        boost::filesystem::temp_directory_path() / "orca_s9_no_island_sidecar.3mf";
    boost::filesystem::remove(old_path, ec);
    const std::string old_path_str = old_path.string();
    {
        Model plain_model;
        ModelObject *pmo = plain_model.add_object();
        pmo->name = "plain_box";
        pmo->add_volume(make_cube(10.0, 10.0, 10.0));
        pmo->add_instance();

        PlateDataPtrs out_plates;
        auto *pd        = new PlateData();
        pd->plate_index = 0;
        pd->plate_name  = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        out_plates.push_back(pd);

        StoreParams sp;
        sp.path            = old_path_str.c_str();
        sp.model           = &plain_model;
        sp.plate_data_list = out_plates;
        sp.config          = &cfg_in;
        sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(sp));
        release_PlateData_list(out_plates);
    }
    {
        Model loaded_plain;
        DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
        ConfigSubstitutionContext substitutions{ ForwardCompatibilitySubstitutionRule::Enable };
        PlateDataPtrs in_plates;
        std::vector<Preset *> presets;
        bool bbs = false, orca = false;
        Semver version;
        REQUIRE(load_bbs_3mf(old_path_str.c_str(), &cfg_out, &substitutions, &loaded_plain, &in_plates,
                             &presets, &bbs, &orca, &version, nullptr,
                             LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
        release_PlateData_list(in_plates);
        REQUIRE(loaded_plain.objects.size() == 1);
        CHECK(loaded_plain.objects.front()->support_island_overrides.empty());
    }
    boost::filesystem::remove(old_path, ec);
}
