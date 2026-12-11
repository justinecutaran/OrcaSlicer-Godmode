#include <catch2/catch_all.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/LivePreviewGeometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <cmath>
#include <map>

using namespace Slic3r;

namespace {

DynamicPrintConfig make_base_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("enable_support", new ConfigOptionBool(false));
    cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btNoBrim));
    cfg.set_key_value("brim_width", new ConfigOptionFloat(0.0));
    cfg.set_key_value("raft_layers", new ConfigOptionInt(0));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));
    cfg.set_key_value("wall_loops", new ConfigOptionInt(2));
    cfg.set_key_value("sparse_infill_density", new ConfigOptionPercent(15.0));
    cfg.set_key_value("sparse_infill_pattern", new ConfigOptionEnum<InfillPattern>(ipGrid));
    return cfg;
}

// Build a T-shaped overhang model (stem + wide top shelf) that reliably generates two
// distinct overhang support regions (left & right of the central stem).
Model make_overhang_t_model()
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->name        = "overhang_t";

    // Central stem: 10 x 10 x 15 mm centered around X=20..30, Y=0..10, Z=0..15.
    TriangleMesh stem = make_cube(10.0, 10.0, 15.0);
    stem.translate(20.f, 0.f, 0.f);
    ModelVolume *v_stem = mo->add_volume(stem);
    v_stem->set_type(ModelVolumeType::MODEL_PART);

    // Wide top cap: 50 x 10 x 5 mm spanning X=0..50, Y=0..10, Z=15..20 (20 mm overhangs on both sides).
    TriangleMesh cap = make_cube(50.0, 10.0, 5.0);
    cap.translate(0.f, 0.f, 15.f);
    ModelVolume *v_cap = mo->add_volume(cap);
    v_cap->set_type(ModelVolumeType::MODEL_PART);

    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->invalidate_bounding_box();
    return model;
}

Model make_box_model(double sx = 30.0, double sy = 30.0, double sz = 20.0)
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->name        = "box";
    TriangleMesh cube = make_cube(sx, sy, sz);
    ModelVolume *v    = mo->add_volume(cube);
    v->set_type(ModelVolumeType::MODEL_PART);
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->invalidate_bounding_box();
    return model;
}

double area_mm2(const Polygons &polys)
{
    double a = 0.0;
    for (const Polygon &p : polys)
        a += p.area();
    return std::abs(a) * SCALING_FACTOR * SCALING_FACTOR;
}

double total_polyline_length_mm(const Polylines &pls)
{
    double len = 0.0;
    for (const Polyline &pl : pls)
        len += unscale<double>(pl.length());
    return len;
}

} // namespace

TEST_CASE("LivePreview Tier 1 supports match full slice per-layer area and yield deterministic island IDs", "[live_preview]")
{
    Model              model = make_overhang_t_model();
    DynamicPrintConfig cfg   = make_base_config();
    cfg.set_key_value("enable_support", new ConfigOptionBool(true));
    cfg.set_key_value("support_type", new ConfigOptionEnum<SupportType>(stNormalAuto));

    // 1. Run live preview twice and verify deterministic SupportIslandInfo IDs.
    LivePreviewSupportsResult res1 = build_live_preview_supports(model, cfg);
    LivePreviewSupportsResult res2 = build_live_preview_supports(model, cfg);

    REQUIRE(!res1.cancelled);
    REQUIRE(res1.objects.size() == 1);
    REQUIRE(!res1.objects[0].layers.empty());
    REQUIRE(res1.objects[0].islands.size() >= 2);

    REQUIRE(res2.objects.size() == 1);
    REQUIRE(res2.objects[0].islands.size() == res1.objects[0].islands.size());
    for (size_t i = 0; i < res1.objects[0].islands.size(); ++i) {
        const auto &a = res1.objects[0].islands[i];
        const auto &b = res2.objects[0].islands[i];
        CHECK(a.deterministic_id == static_cast<uint32_t>(i + 1));
        CHECK(a.deterministic_id == b.deterministic_id);
        CHECK(a.model_object_id == model.objects.front()->id());
        CHECK_THAT(a.bbox_xy.min.x(), Catch::Matchers::WithinAbs(b.bbox_xy.min.x(), 1e-4));
        CHECK_THAT(a.bbox_xy.min.y(), Catch::Matchers::WithinAbs(b.bbox_xy.min.y(), 1e-4));
        CHECK_THAT(a.z_min, Catch::Matchers::WithinAbs(b.z_min, 1e-4));
        CHECK_THAT(a.z_max, Catch::Matchers::WithinAbs(b.z_max, 1e-4));
        CHECK(!a.overhang_footprint_xy.empty());
    }

    // 2. Compare per-layer support polygon area against a full Print slice.
    Print full_print;
    full_print.apply(model, cfg);
    full_print.process();
    REQUIRE(full_print.objects().size() == 1);
    const PrintObject *full_po = full_print.objects().front();

    std::map<int, double> full_area_by_z;
    for (const SupportLayer *sl : full_po->support_layers()) {
        if (!sl || sl->support_islands.empty())
            continue;
        const int z_key = static_cast<int>(std::llround(sl->print_z * 100.0));
        full_area_by_z[z_key] = area_mm2(to_polygons(sl->support_islands));
    }

    std::map<int, double> preview_area_by_z;
    for (const auto &lp : res1.objects[0].layers) {
        Polygons all;
        polygons_append(all, lp.base_polygons);
        polygons_append(all, lp.interface_polygons);
        polygons_append(all, lp.buttress_polygons);
        const int z_key = static_cast<int>(std::llround(lp.print_z * 100.0));
        preview_area_by_z[z_key] = area_mm2(union_(all));
    }

    REQUIRE(preview_area_by_z.size() == full_area_by_z.size());
    for (const auto &[z_key, expected_area] : full_area_by_z) {
        REQUIRE(preview_area_by_z.count(z_key) == 1);
        CHECK_THAT(preview_area_by_z.at(z_key), Catch::Matchers::WithinRel(expected_area, 0.02));
    }
}

TEST_CASE("LivePreview Tier 2 brim and raft match full slice footprint area", "[live_preview]")
{
    SECTION("Outer brim footprint matches real Print brim area")
    {
        Model              model = make_box_model(20.0, 20.0, 15.0);
        DynamicPrintConfig cfg   = make_base_config();
        cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btOuterOnly));
        cfg.set_key_value("brim_width", new ConfigOptionFloat(6.0));
        cfg.set_key_value("brim_height", new ConfigOptionInt(2));

        LivePreviewBrimRaftResult preview = build_live_preview_brim_raft(model, cfg);
        REQUIRE(!preview.cancelled);
        REQUIRE(preview.brim_layers.size() == 2);
        CHECK(preview.raft_layers.empty());

        Print full_print;
        full_print.apply(model, cfg);
        full_print.process();

        Polygons real_brim;
        for (const auto &[inst_id, exs] : full_print.object_brim_areas_by_instance())
            polygons_append(real_brim, to_polygons(exs));
        const double expected_area = area_mm2(union_(real_brim));
        const double preview_area  = area_mm2(preview.brim_layers.front().polygons);

        REQUIRE(expected_area > 50.0);
        CHECK_THAT(preview_area, Catch::Matchers::WithinRel(expected_area, 0.03));
    }

    SECTION("Raft footprint matches real Print raft layers")
    {
        Model              model = make_box_model(20.0, 20.0, 15.0);
        DynamicPrintConfig cfg   = make_base_config();
        cfg.set_key_value("raft_layers", new ConfigOptionInt(3));

        LivePreviewBrimRaftResult preview = build_live_preview_brim_raft(model, cfg);
        REQUIRE(!preview.cancelled);
        REQUIRE(preview.raft_layers.size() == 3);
        CHECK(preview.brim_layers.empty());

        Print full_print;
        full_print.apply(model, cfg);
        full_print.process();
        const PrintObject *po = full_print.objects().front();
        const double obj_z_min = po->slicing_parameters().object_print_z_min;

        std::vector<double> real_raft_areas;
        for (const SupportLayer *sl : po->support_layers()) {
            if (!sl || sl->bottom_z() >= obj_z_min - EPSILON)
                continue;
            Polygons rp = to_polygons(sl->support_islands);
            if (rp.empty() && !sl->support_fills.empty()) {
                for (const ExtrusionEntity *ee : sl->support_fills.entities) {
                    if (ee) {
                        Polygons cov;
                        ee->polygons_covered_by_width(cov, float(SCALED_EPSILON));
                        polygons_append(rp, std::move(cov));
                    }
                }
                rp = union_(rp);
            }
            if (!rp.empty())
                real_raft_areas.push_back(area_mm2(rp));
        }

        REQUIRE(real_raft_areas.size() == preview.raft_layers.size());
        for (size_t i = 0; i < real_raft_areas.size(); ++i) {
            CHECK_THAT(area_mm2(preview.raft_layers[i].polygons),
                       Catch::Matchers::WithinRel(real_raft_areas[i], 0.03));
        }
    }
}

TEST_CASE("LivePreview Tier 3 infill slice scales with density and changes with pattern", "[live_preview]")
{
    Model              model = make_box_model(40.0, 40.0, 20.0);
    DynamicPrintConfig cfg15 = make_base_config();
    cfg15.set_key_value("sparse_infill_density", new ConfigOptionPercent(15.0));
    cfg15.set_key_value("sparse_infill_pattern", new ConfigOptionEnum<InfillPattern>(ipGrid));

    DynamicPrintConfig cfg45 = cfg15;
    cfg45.set_key_value("sparse_infill_density", new ConfigOptionPercent(45.0));

    DynamicPrintConfig cfg_gyroid = cfg15;
    cfg_gyroid.set_key_value("sparse_infill_pattern", new ConfigOptionEnum<InfillPattern>(ipGyroid));

    const double z_mid = 10.0;
    LivePreviewInfillResult r15     = build_live_preview_infill_slice(model, cfg15, z_mid);
    LivePreviewInfillResult r45     = build_live_preview_infill_slice(model, cfg45, z_mid);
    LivePreviewInfillResult rgyroid = build_live_preview_infill_slice(model, cfg_gyroid, z_mid);

    REQUIRE(!r15.cancelled);
    REQUIRE(!r15.slice_contours.empty());
    REQUIRE(!r15.infill_polylines.empty());
    REQUIRE(!r45.infill_polylines.empty());
    REQUIRE(!rgyroid.infill_polylines.empty());

    const double len15 = total_polyline_length_mm(r15.infill_polylines);
    const double len45 = total_polyline_length_mm(r45.infill_polylines);

    // 45% density should produce roughly ~3x total infill line length vs 15% density.
    CHECK(r45.infill_polylines.size() > r15.infill_polylines.size());
    CHECK(len45 > len15 * 2.2);
    CHECK(len45 < len15 * 3.8);

    // Gyroid curves have far more vertices per polyline than straight Grid lines.
    auto count_verts = [](const Polylines &pls) {
        size_t n = 0;
        for (const Polyline &pl : pls)
            n += pl.points.size();
        return n;
    };
    CHECK(count_verts(rgyroid.infill_polylines) != count_verts(r15.infill_polylines));
}

TEST_CASE("LivePreview scratch execution never mutates an already-sliced Print instance", "[live_preview]")
{
    Model              model = make_overhang_t_model();
    DynamicPrintConfig cfg   = make_base_config();
    cfg.set_key_value("enable_support", new ConfigOptionBool(true));
    cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btOuterOnly));
    cfg.set_key_value("brim_width", new ConfigOptionFloat(5.0));

    Print real_print;
    real_print.apply(model, cfg);
    real_print.process();

    REQUIRE(real_print.is_step_done(psSkirtBrim));
    REQUIRE(real_print.objects().size() == 1);
    const PrintObject *real_po = real_print.objects().front();
    REQUIRE(real_po->is_step_done(posSlice));
    REQUIRE(real_po->is_step_done(posSupportMaterial));
    REQUIRE(real_po->is_step_done(posPrepareInfill));

    // Mutate a separate config and run all 3 live preview tiers.
    DynamicPrintConfig edited_cfg = cfg;
    edited_cfg.set_key_value("support_base_pattern_spacing", new ConfigOptionFloat(4.5));
    edited_cfg.set_key_value("brim_width", new ConfigOptionFloat(9.0));
    edited_cfg.set_key_value("sparse_infill_density", new ConfigOptionPercent(35.0));

    auto r1 = build_live_preview_supports(model, edited_cfg);
    auto r2 = build_live_preview_brim_raft(model, edited_cfg);
    auto r3 = build_live_preview_infill_slice(model, edited_cfg, 10.0);

    CHECK(!r1.objects.empty());
    CHECK(!r2.brim_layers.empty());
    CHECK(!r3.infill_polylines.empty());

    // Real Print step completion state MUST be completely untouched.
    CHECK(real_print.is_step_done(psSkirtBrim));
    CHECK(real_po->is_step_done(posSlice));
    CHECK(real_po->is_step_done(posSupportMaterial));
    CHECK(real_po->is_step_done(posPrepareInfill));
}

TEST_CASE("LivePreviewDebouncer coalesces edits, cancels in-flight jobs, and auto-pauses over-budget tiers", "[live_preview]")
{
    int64_t now = 1000;
    LivePreviewDebouncer debouncer([&]() { return now; }, /*debounce_ms=*/250, /*budget_ms=*/1500);

    // Schedule edit at t=1000 -> not ready until t=1250.
    CHECK(!debouncer.schedule(to_tier_mask(LivePreviewTier::Supports), 111));
    CHECK(!debouncer.poll_ready().has_value());
    CHECK(debouncer.ms_until_ready() == 250);

    // Coalesce a second edit at t=1150 -> pushes deadline to t=1400 and merges tier mask.
    now = 1150;
    CHECK(!debouncer.schedule(to_tier_mask(LivePreviewTier::Infill), 222));
    now = 1350;
    CHECK(!debouncer.poll_ready().has_value());

    now = 1400;
    auto job1 = debouncer.poll_ready();
    REQUIRE(job1.has_value());
    CHECK(job1->config_hash == 222);
    CHECK((job1->tier_mask & to_tier_mask(LivePreviewTier::Supports)) != 0);
    CHECK((job1->tier_mask & to_tier_mask(LivePreviewTier::Infill)) != 0);
    CHECK(debouncer.has_in_flight());

    // New edit while job1 is in-flight -> requests immediate cancellation!
    now = 1450;
    CHECK(debouncer.schedule(to_tier_mask(LivePreviewTier::Supports), 333));

    // Soft-budget check: 2 consecutive runs > 2x budget (3000 ms) auto-pauses Supports.
    now = 1700;
    auto job2 = debouncer.poll_ready();
    REQUIRE(job2.has_value());
    CHECK(!debouncer.record_tier_timing(job2->generation, LivePreviewTier::Supports, 3200)); // streak = 1
    CHECK(!debouncer.is_tier_auto_paused(LivePreviewTier::Supports));
    debouncer.mark_job_finished(job2->generation);

    now = 2000;
    debouncer.schedule(to_tier_mask(LivePreviewTier::Supports), 444);
    now = 2250;
    auto job3 = debouncer.poll_ready();
    REQUIRE(job3.has_value());
    CHECK(debouncer.record_tier_timing(job3->generation, LivePreviewTier::Supports, 3500)); // streak = 2 -> paused!
    CHECK(debouncer.is_tier_auto_paused(LivePreviewTier::Supports));
    debouncer.mark_job_finished(job3->generation);

    // Scheduling only the auto-paused tier is dropped until resumed.
    now = 2500;
    debouncer.schedule(to_tier_mask(LivePreviewTier::Supports), 555);
    CHECK(!debouncer.has_pending());

    debouncer.resume_tier(LivePreviewTier::Supports);
    CHECK(!debouncer.is_tier_auto_paused(LivePreviewTier::Supports));
    debouncer.schedule(to_tier_mask(LivePreviewTier::Supports), 666);
    CHECK(debouncer.has_pending());
}
