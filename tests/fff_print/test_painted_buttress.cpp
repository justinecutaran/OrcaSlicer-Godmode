#include <catch2/catch_all.hpp>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/StabilityButtress.hpp"
#include "libslic3r/Support/SupportPreset.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/VerticalButtressLine.hpp"

#include <boost/filesystem.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace Slic3r;

namespace {

Model make_slender_tower_model(double sx = 6.0, double sy = 6.0, double sz = 60.0)
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "slender_tower";
    TriangleMesh mesh = make_cube(sx, sy, sz);
    ModelVolume *vol = mo->add_volume(mesh);
    vol->name = "tower";
    vol->set_type(ModelVolumeType::MODEL_PART);
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->invalidate_bounding_box();
    return model;
}

DynamicPrintConfig make_base_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("enable_support", new ConfigOptionBool(false));
    cfg.set_key_value("raft_layers", new ConfigOptionInt(0));
    cfg.set_key_value("support_type", new ConfigOptionEnum<SupportType>(stNormalAuto));
    cfg.set_key_value("support_object_xy_distance", new ConfigOptionFloat(0.8));
    cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btNoBrim));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));
    return cfg;
}

void slice_print(Print &print, Model &model, const DynamicPrintConfig &cfg)
{
    print.apply(model, cfg);
    print.process();
}

// Minimum Euclidean distance (mm) from any vertex of poly_a to any segment of poly_b.
double min_distance_between_polygons_mm(const Polygons &polys_a, const Polygons &polys_b)
{
    double best_sq = std::numeric_limits<double>::max();
    auto point_to_seg_sq = [](const Vec2d &p, const Vec2d &a, const Vec2d &b) -> double {
        const Vec2d ab = b - a;
        const double len2 = ab.squaredNorm();
        if (len2 < 1e-12)
            return (p - a).squaredNorm();
        const double t = std::clamp((p - a).dot(ab) / len2, 0.0, 1.0);
        return (p - (a + ab * t)).squaredNorm();
    };

    for (const Polygon &pa : polys_a) {
        for (const Point &pt : pa.points) {
            const Vec2d p(unscale<double>(pt.x()), unscale<double>(pt.y()));
            for (const Polygon &pb : polys_b) {
                const size_t n = pb.points.size();
                for (size_t i = 0; i < n; ++i) {
                    const Vec2d a(unscale<double>(pb.points[i].x()), unscale<double>(pb.points[i].y()));
                    const Vec2d b(unscale<double>(pb.points[(i + 1) % n].x()), unscale<double>(pb.points[(i + 1) % n].y()));
                    best_sq = std::min(best_sq, point_to_seg_sq(p, a, b));
                }
            }
        }
    }
    return std::sqrt(best_sq);
}

Polygons make_square_object_poly(double half_size_mm)
{
    const coord_t h = scale_(half_size_mm);
    Polygon p({ Point(-h, -h), Point(h, -h), Point(h, h), Point(-h, h) });
    p.make_counter_clockwise();
    return { p };
}

} // namespace

TEST_CASE("S5: No placed buttress lines produces zero buttresses even if legacy support_vertical_stability is true", "[support][buttress]")
{
    Model model = make_slender_tower_model(6.0, 6.0, 60.0);
    DynamicPrintConfig cfg = make_base_config();
    cfg.set_key_value("support_vertical_stability", new ConfigOptionBool(true));

    Print print;
    slice_print(print, model, cfg);

    REQUIRE(print.objects().size() == 1);
    const PrintObject *po = print.objects().front();
    CHECK(!po->has_support());
    CHECK(po->support_layers().empty());
    CHECK(FFFSupport::build_buttress_specs_from_lines(*po, po->config()).empty());
}

TEST_CASE("S5: Placed vertical buttress column tapers monotonically and respects base_boost and thickness", "[support][buttress]")
{
    // Geometry unit verification with exact wall at x = +3.0 mm (6x6 tower centered at origin).
    const Polygons obj_polys = make_square_object_poly(3.0);

    FFFSupport::StabilityButtressSpec spec;
    spec.anchor_xy_s           = Vec2d(scale_(3.0), 0.0);
    spec.outward_dir           = Vec2d(1.0, 0.0);
    spec.perp_dir              = Vec2d(0.0, 1.0);
    spec.z_bottom_mm           = 2.0;
    spec.z_top_mm              = 42.0;
    spec.extend_mm             = 0.0;
    spec.base_width_mm         = 12.0;
    spec.top_width_mm          = 2.0;
    spec.taper                 = sstLinear;
    spec.fin_thickness_mm      = 2.0;
    spec.standoff_mm           = 0.8;
    spec.inset_mm              = 0.5;
    spec.min_reach_mm          = 1.2;
    spec.base_boost_ratio      = 0.50; // +50% at z_bottom -> 3.0 mm thickness
    spec.base_boost_height_pct = 0.20; // bottom 20% of span (2..10 mm)
    spec.connector_lines       = 0;

    // Outside [z_bottom, z_top] -> empty.
    CHECK(FFFSupport::generate_buttress_layer_polygons({ spec }, 1.0, 0, obj_polys, 0.8).empty());
    CHECK(FFFSupport::generate_buttress_layer_polygons({ spec }, 43.0, 0, obj_polys, 0.8).empty());

    // Sample Z heights across [2.0, 42.0] and verify monotonic outward reach taper + base_boost thickness.
    const std::vector<double> zs = { 2.0, 6.0, 12.0, 22.0, 32.0, 42.0 };
    double prev_max_x = std::numeric_limits<double>::max();
    double bottom_thick_y = 0.0;
    double mid_thick_y    = 0.0;

    for (size_t i = 0; i < zs.size(); ++i) {
        const Polygons polys = FFFSupport::generate_buttress_layer_polygons({ spec }, zs[i], i, obj_polys, 0.8);
        REQUIRE(!polys.empty());
        const BoundingBox bb = get_extents(polys);
        const double max_x_mm = unscale<double>(bb.max.x());
        const double thick_y  = unscale<double>(bb.size().y());

        CHECK(max_x_mm < prev_max_x - 0.1);
        prev_max_x = max_x_mm;

        if (i == 0) {
            // At z_bottom = 2.0: outward reach = 12.0 mm -> max_x = 3.0 + 12.0 = 15.0 mm
            CHECK_THAT(max_x_mm, Catch::Matchers::WithinAbs(15.0, 0.05));
            bottom_thick_y = thick_y;
            // Base boost +50% on 2.0 mm thickness -> 3.0 mm
            CHECK_THAT(bottom_thick_y, Catch::Matchers::WithinAbs(3.0, 0.05));
        } else if (i == 2) {
            // Above base_boost zone (u = 0.25 > 0.20): thickness == fin_thickness_mm == 2.0 mm
            mid_thick_y = thick_y;
            CHECK_THAT(mid_thick_y, Catch::Matchers::WithinAbs(2.0, 0.05));
        } else if (i + 1 == zs.size()) {
            // At z_top = 42.0: outward reach = top_width = 2.0 mm -> max_x = 3.0 + 2.0 = 5.0 mm
            CHECK_THAT(max_x_mm, Catch::Matchers::WithinAbs(5.0, 0.05));
        }
    }
    CHECK(bottom_thick_y > mid_thick_y + 0.5);

    // End-to-end slicing check: placing a vertical line on a 6x6x60 tower with enable_support = false
    // generates support layers strictly covering [z_bottom, z_top].
    Model model = make_slender_tower_model(6.0, 6.0, 60.0);
    ModelObject *mo = model.objects.front();
    mo->buttress_lines.emplace_back(Vec3f(6.f, 3.f, 20.f), Vec2f(1.f, 0.f), 0.f, 36.f, 0.f);

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_key_value("support_stability_buttress_width", new ConfigOptionFloat(10.0));
    cfg.set_key_value("support_stability_top_width", new ConfigOptionFloat(2.0));
    cfg.set_key_value("support_stability_thickness", new ConfigOptionFloat(2.4));

    Print print;
    slice_print(print, model, cfg);

    REQUIRE(print.objects().size() == 1);
    const PrintObject *po = print.objects().front();
    REQUIRE(po->has_support());
    REQUIRE(!po->support_layers().empty());

    double max_sup_z = 0.0;
    for (const SupportLayer *sl : po->support_layers()) {
        if (!sl->support_fills.empty())
            max_sup_z = std::max(max_sup_z, sl->print_z);
    }
    CHECK(max_sup_z >= 35.5);
    CHECK(max_sup_z <= 36.5);
}

TEST_CASE("S5: Zero-gap 1-3 connector lines, spacing, zero-gap contact, and layer interval", "[support][buttress]")
{
    const Polygons obj_polys = make_square_object_poly(3.0);

    FFFSupport::StabilityButtressSpec spec;
    spec.anchor_xy_s           = Vec2d(scale_(3.0), 0.0);
    spec.outward_dir           = Vec2d(1.0, 0.0);
    spec.perp_dir              = Vec2d(0.0, 1.0);
    spec.z_bottom_mm           = 0.0;
    spec.z_top_mm              = 40.0;
    spec.base_width_mm         = 10.0;
    spec.top_width_mm          = 2.0;
    spec.fin_thickness_mm      = 4.0;
    spec.standoff_mm           = 1.2;
    spec.inset_mm              = 0.5;
    spec.min_reach_mm          = 1.2;
    spec.base_boost_ratio      = 0.0;
    spec.connector_spacing_mm  = 1.5;
    spec.connector_width_mm    = 0.42;
    spec.connector_gap_mm      = 0.0;
    spec.connector_interval    = 1;

    // 1. connector_lines = 1, 2, 3 produces 1, 2, 3 distinct connector bands spaced by connector_spacing_mm.
    // Slice the standoff zone x in [3.05, 4.15] mm (strictly between model wall at 3.0 and column at 4.2).
    const Polygon standoff_band({
        Point(scale_(3.05), scale_(-10.0)),
        Point(scale_(4.15), scale_(-10.0)),
        Point(scale_(4.15), scale_(10.0)),
        Point(scale_(3.05), scale_(10.0)),
    });

    for (int n_lines : { 1, 2, 3 }) {
        spec.connector_lines = n_lines;
        const FFFSupport::ButtressLayerGeometry geom =
            FFFSupport::generate_buttress_layer_geometry({ spec }, 10.0, 0, obj_polys, 1.2);
        REQUIRE(geom.connector_centerlines.size() == size_t(n_lines));
        REQUIRE(!geom.connector_polygons.empty());

        const Polygons bands_in_gap = intersection(geom.connector_polygons, Polygons{ standoff_band });
        REQUIRE(bands_in_gap.size() == size_t(n_lines));

        // Sort bands by Y center and verify exact center-to-center spacing = 1.5 mm.
        std::vector<double> y_centers;
        for (const Polygon &b : bands_in_gap) {
            const BoundingBox bb = get_extents(b);
            y_centers.push_back(unscale<double>(0.5 * double(bb.min.y() + bb.max.y())));
        }
        std::sort(y_centers.begin(), y_centers.end());
        for (size_t k = 1; k < y_centers.size(); ++k)
            CHECK_THAT(y_centers[k] - y_centers[k - 1], Catch::Matchers::WithinAbs(1.5, 0.05));

        // Verify literal zero-gap contact with model outline (distance <= EPSILON).
        const double dist_mm = min_distance_between_polygons_mm(geom.connector_polygons, obj_polys);
        CHECK(dist_mm <= 1e-3);
    }

    // 2. connector_interval = 3 emits connectors ONLY every 3rd layer (0, 3, 6, ...).
    spec.connector_lines    = 2;
    spec.connector_interval = 3;
    for (size_t layer_idx = 0; layer_idx < 9; ++layer_idx) {
        const FFFSupport::ButtressLayerGeometry geom =
            FFFSupport::generate_buttress_layer_geometry({ spec }, 10.0, layer_idx, obj_polys, 1.2);
        if (layer_idx % 3 == 0) {
            CHECK(geom.connector_polygons.size() == 2);
            CHECK(geom.connector_centerlines.size() == 2);
        } else {
            CHECK(geom.connector_polygons.empty());
            CHECK(geom.connector_centerlines.empty());
        }
    }

    // 3. Full end-to-end slicing with connector_gap = 0.0 & support_object_xy_distance = 1.0:
    // Verify normal XY gap trim NEVER erases the zero-gap connector in SupportLayer::support_islands.
    Model model = make_slender_tower_model(6.0, 6.0, 30.0);
    model.objects.front()->buttress_lines.emplace_back(Vec3f(6.f, 3.f, 15.f), Vec2f(1.f, 0.f), 0.f, 20.f, 0.f);

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_key_value("support_object_xy_distance", new ConfigOptionFloat(1.0));
    cfg.set_key_value("support_stability_connector_lines", new ConfigOptionInt(2));
    cfg.set_key_value("support_stability_connector_spacing", new ConfigOptionFloat(1.5));
    cfg.set_key_value("support_stability_connector_gap", new ConfigOptionFloat(0.0));
    cfg.set_key_value("support_stability_connector_interval", new ConfigOptionInt(1));

    Print print;
    slice_print(print, model, cfg);

    REQUIRE(print.objects().size() == 1);
    const PrintObject *po = print.objects().front();
    REQUIRE(!po->support_layers().empty());

    // Pick a mid-height support layer (~10 mm) and verify its support_islands touches the object layer outline.
    const SupportLayer *mid_sl = nullptr;
    for (const SupportLayer *sl : po->support_layers()) {
        if (std::abs(sl->print_z - 10.0) < 0.25) {
            mid_sl = sl;
            break;
        }
    }
    REQUIRE(mid_sl != nullptr);
    const Layer *mid_obj_layer = nullptr;
    for (const Layer *l : po->layers()) {
        if (std::abs(l->print_z - mid_sl->print_z) < 0.25) {
            mid_obj_layer = l;
            break;
        }
    }
    REQUIRE(mid_obj_layer != nullptr);

    const double contact_dist_mm = min_distance_between_polygons_mm(
        to_polygons(mid_sl->support_islands),
        to_polygons(mid_obj_layer->lslices));
    CHECK(contact_dist_mm <= 1e-3);
}

TEST_CASE("S5: Legacy 3MF with support_vertical_stability = true sets notice flag and emits no auto buttress", "[support][buttress]")
{
    const boost::filesystem::path tmp_path =
        boost::filesystem::temp_directory_path() / "orca_s5_legacy_stability.3mf";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_path, ec);

    {
        Model model_out = make_slender_tower_model(6.0, 6.0, 60.0);
        DynamicPrintConfig cfg_in = make_base_config();
        cfg_in.set_key_value("support_vertical_stability", new ConfigOptionBool(true));

        PlateDataPtrs out_plates;
        auto *pd        = new PlateData();
        pd->plate_index = 0;
        pd->plate_name  = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        out_plates.push_back(pd);

        const std::string path_str = tmp_path.string();
        StoreParams sp;
        sp.path            = path_str.c_str();
        sp.model           = &model_out;
        sp.plate_data_list = out_plates;
        sp.config          = &cfg_in;
        sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(sp));
        release_PlateData_list(out_plates);
    }

    Model model_in;
    DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext subs{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs in_plates;
    std::vector<Preset *> presets;
    bool bbs = false, orca = false;
    Semver version;
    const std::string path_str = tmp_path.string();
    REQUIRE(load_bbs_3mf(path_str.c_str(), &cfg_out, &subs, &model_in, &in_plates,
                         &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(in_plates);
    boost::filesystem::remove(tmp_path, ec);

    CHECK(cfg_out.opt_bool("support_vertical_stability") == true);
    CHECK(FFFSupport::has_legacy_vertical_stability_without_lines(model_in, cfg_out));

    // Slicing this legacy 3MF emits zero auto buttresses.
    cfg_out.set_key_value("enable_support", new ConfigOptionBool(false));
    cfg_out.set_key_value("raft_layers", new ConfigOptionInt(0));
    Print print;
    slice_print(print, model_in, cfg_out);
    REQUIRE(print.objects().size() == 1);
    CHECK(print.objects().front()->support_layers().empty());

    // Once a buttress line is placed on an object, legacy notice flag clears.
    model_in.objects.front()->buttress_lines.emplace_back(Vec3f(6.f, 3.f, 15.f), Vec2f(1.f, 0.f), 0.f, 30.f, 0.f);
    CHECK(!FFFSupport::has_legacy_vertical_stability_without_lines(model_in, cfg_out));
}

TEST_CASE("S5: support_stability_* keys are in support_affecting_keys and excluded from support preset overrides", "[support][buttress]")
{
    const DynamicPrintConfig full_cfg = DynamicPrintConfig::full_print_config();
    const std::vector<std::string> preset_keys = support_preset_keys_for_scope(full_cfg, SupportPresetScope::FullSupport);
    for (const std::string &k : preset_keys) {
        CHECK(k != "support_vertical_stability");
        CHECK(k.rfind("support_stability_", 0) != 0);
    }

    const std::vector<std::string> &affecting = support_affecting_keys();
    for (const char *k : {
             "support_stability_buttress_width",
             "support_stability_top_width",
             "support_stability_taper",
             "support_stability_thickness",
             "support_stability_connector_lines",
             "support_stability_connector_gap",
             "support_stability_connector_interval" }) {
        CHECK(std::find(affecting.begin(), affecting.end(), k) != affecting.end());
    }
}

TEST_CASE("Placed buttress on 180-deg flipped stepped bolt maintains continuous column envelope without mid-air gap", "[support][buttress][Regression]")
{
    // Build a bolt head-down in raw mesh: wide head (20x20x10) at raw z=[0,10], narrow shaft (8x8x30) at raw z=[10,40].
    // Then rotate the instance 180 deg around X so the narrow shaft sits on the bed (world z=[0,30])
    // and the wider head is on top (world z=[30,40]).
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "flipped_bolt";
    TriangleMesh head = make_cube(20.0, 20.0, 10.0);
    head.translate(Vec3f(-10.f, -10.f, 0.f));
    TriangleMesh shaft = make_cube(8.0, 8.0, 30.0);
    shaft.translate(Vec3f(-4.f, -4.f, 10.f));

    ModelVolume *v_head = mo->add_volume(head);
    v_head->set_type(ModelVolumeType::MODEL_PART);
    ModelVolume *v_shaft = mo->add_volume(shaft);
    v_shaft->set_type(ModelVolumeType::MODEL_PART);

    ModelInstance *inst = mo->add_instance();
    inst->set_rotation(Vec3d(M_PI, 0.0, 0.0));
    inst->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->ensure_on_bed();
    mo->invalidate_bounding_box();

    // Place a buttress on the +X face of the bolt head (raw x=+10, y=0, z=5 -> world x=+10, y=0, z=35)
    // spanning world z=[0, 38] mm (build plate up to the bolt head).
    mo->buttress_lines.emplace_back(Vec3f(10.f, 0.f, 5.f), Vec3f(1.f, 0.f, 0.f), 0.f, 38.f, 0.f);

    DynamicPrintConfig cfg = make_base_config();
    cfg.set_key_value("support_stability_buttress_width", new ConfigOptionFloat(8.0));
    cfg.set_key_value("support_stability_top_width", new ConfigOptionFloat(2.0));
    cfg.set_key_value("support_stability_thickness", new ConfigOptionFloat(2.4));
    cfg.set_key_value("support_stability_standoff", new ConfigOptionFloat(0.6));
    cfg.set_key_value("support_stability_connector_lines", new ConfigOptionInt(0));

    Print print;
    slice_print(print, model, cfg);

    REQUIRE(print.objects().size() == 1);
    const PrintObject *po = print.objects().front();
    const auto specs = FFFSupport::build_buttress_specs_from_lines(*po, po->config());
    REQUIRE(specs.size() == 1);
    CHECK_THAT(specs[0].outward_dir.x(), Catch::Matchers::WithinAbs(1.0, 1e-4));
    CHECK_THAT(specs[0].z_bottom_mm, Catch::Matchers::WithinAbs(0.0, 0.25));
    CHECK_THAT(specs[0].z_top_mm, Catch::Matchers::WithinAbs(38.0, 0.25));

    // Check continuity across the shaft-to-head step at world z = 30 mm:
    // Every upper support layer's X footprint must overlap the layer immediately below it (no horizontal air gap!).
    const SupportLayer *below_step = nullptr;
    const SupportLayer *above_step = nullptr;
    for (const SupportLayer *sl : po->support_layers()) {
        if (sl->print_z >= 28.5 && sl->print_z <= 29.8 && !sl->support_islands.empty())
            below_step = sl;
        if (sl->print_z >= 30.5 && sl->print_z <= 32.0 && !sl->support_islands.empty() && above_step == nullptr)
            above_step = sl;
    }
    REQUIRE(below_step != nullptr);
    REQUIRE(above_step != nullptr);

    const Polygons below_polys = to_polygons(below_step->support_islands);
    const Polygons above_polys = to_polygons(above_step->support_islands);
    const Polygons overlap     = intersection(below_polys, above_polys);
    CHECK(!overlap.empty());
    // Above-step fin must be 100% supported horizontally by the below-step column (above_max_x <= below_max_x + 0.2mm).
    const BoundingBox bb_below = get_extents(below_polys);
    const BoundingBox bb_above = get_extents(above_polys);
    CHECK(unscale<double>(bb_above.max.x()) <= unscale<double>(bb_below.max.x()) + 0.25);
}

TEST_CASE("Placed buttress on 90-deg X-rotated instance preserves world XY outward direction and unscaled Z span", "[support][buttress][Regression]")
{
    Model model = make_slender_tower_model(10.0, 40.0, 12.0);
    ModelObject *mo = model.objects.front();
    ModelInstance *inst = mo->instances.front();
    inst->set_rotation(Vec3d(M_PI * 0.5, 0.0, 0.0));
    inst->set_scaling_factor(Vec3d(1.0, 1.5, 1.0)); // 40mm along local Y becomes 60mm tall in world Z!
    mo->ensure_on_bed();
    mo->invalidate_bounding_box();

    // World +Y wall on a 90-deg X-rotated instance corresponds to object-local normal (0, 0, -1).
    mo->buttress_lines.emplace_back(Vec3f(5.f, 20.f, 0.f), Vec3f(0.f, 0.f, -1.f), 0.f, 45.f, 0.f);

    DynamicPrintConfig cfg = make_base_config();
    Print print;
    slice_print(print, model, cfg);

    REQUIRE(print.objects().size() == 1);
    const PrintObject *po = print.objects().front();
    const auto specs = FFFSupport::build_buttress_specs_from_lines(*po, po->config());
    REQUIRE(specs.size() == 1);
    // Outward dir must be world (0, +1), NOT fallback (+1, 0)!
    CHECK_THAT(specs[0].outward_dir.x(), Catch::Matchers::WithinAbs(0.0, 1e-4));
    CHECK_THAT(specs[0].outward_dir.y(), Catch::Matchers::WithinAbs(1.0, 1e-4));
    // World Z span must stay exact [0, 45] mm without distortion from lin.col(2).norm().
    CHECK_THAT(specs[0].z_bottom_mm, Catch::Matchers::WithinAbs(0.0, 0.25));
    CHECK_THAT(specs[0].z_top_mm, Catch::Matchers::WithinAbs(45.0, 0.25));
}
