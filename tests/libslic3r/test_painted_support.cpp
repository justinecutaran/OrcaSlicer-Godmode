#include <catch2/catch_all.hpp>

#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PaintedSupport.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/CustomPaintedSupport.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <boost/filesystem.hpp>
#include <cmath>

using namespace Slic3r;

namespace {

// Build a clean two-face horizontal rectangular patch at Z = z_val:
//   Face A: x in [0, 10], y in [0, 6]
//   Face B: x in [10, 20], y in [0, 6]
// Sharing the seam edge x = 10, y in [0, 6], downward normal (0, 0, -1).
indexed_triangle_set make_two_neighboring_underside_faces(float z_val = 10.0f)
{
    indexed_triangle_set its;
    its.vertices = {
        Vec3f(0.0f,  0.0f, z_val),
        Vec3f(10.0f, 0.0f, z_val),
        Vec3f(20.0f, 0.0f, z_val),
        Vec3f(0.0f,  6.0f, z_val),
        Vec3f(10.0f, 6.0f, z_val),
        Vec3f(20.0f, 6.0f, z_val),
    };
    its.indices = {
        stl_triangle_vertex_indices(0, 3, 1), // Face A tri 0
        stl_triangle_vertex_indices(1, 3, 4), // Face A tri 1
        stl_triangle_vertex_indices(1, 4, 2), // Face B tri 2
        stl_triangle_vertex_indices(2, 4, 5), // Face B tri 3
    };
    return its;
}

// Build an L-bracket mesh: vertical wall at x=0 (y in [0,30], z in [5,25], normal +X)
// with an outward horizontal overhang lip extending to x=8 at z=25.
indexed_triangle_set make_wall_with_lip_mesh()
{
    indexed_triangle_set its;
    its.vertices = {
        Vec3f(0.0f,  0.0f,  5.0f),
        Vec3f(0.0f, 30.0f,  5.0f),
        Vec3f(0.0f, 30.0f, 25.0f),
        Vec3f(0.0f,  0.0f, 25.0f),
        Vec3f(8.0f,  0.0f, 25.0f),
        Vec3f(8.0f, 30.0f, 25.0f),
    };
    its.indices = {
        stl_triangle_vertex_indices(0, 1, 2),
        stl_triangle_vertex_indices(0, 2, 3),
        stl_triangle_vertex_indices(3, 2, 5),
        stl_triangle_vertex_indices(3, 5, 4),
    };
    return its;
}

} // namespace

TEST_CASE("PaintedSupport: 3D transforms preserve coordinates and normals", "[PaintedSupport]")
{
    PaintedSupportEntity e;
    e.id   = 1;
    e.kind = PaintedSupportKind::SolidLineWall;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(10.0f, 0.0f, 15.0f), Vec3f(1.0f, 0.0f, 0.0f) });
    pl.samples.push_back({ Vec3f(20.0f, 0.0f, 15.0f), Vec3f(1.0f, 0.0f, 0.0f) });
    e.polylines.push_back(pl);
    e.region_points_obj.push_back(Vec3f(10.0f, 0.0f, 15.0f));
    e.region_bbox_obj.merge(Vec3d(10.0, 0.0, 15.0));

    SECTION("90 deg Z rotation") {
        PaintedSupportEntity r = e;
        r.rotate(M_PI * 0.5, Z);
        REQUIRE(r.polylines[0].samples[0].pos_obj.isApprox(Vec3f(0.0f, 10.0f, 15.0f), 1e-4f));
        REQUIRE(r.polylines[0].samples[1].pos_obj.isApprox(Vec3f(0.0f, 20.0f, 15.0f), 1e-4f));
        REQUIRE(r.polylines[0].samples[0].normal_obj.isApprox(Vec3f(0.0f, 1.0f, 0.0f), 1e-4f));
    }

    SECTION("180 deg X rotation") {
        PaintedSupportEntity r = e;
        r.rotate(M_PI, X);
        REQUIRE(r.polylines[0].samples[0].pos_obj.isApprox(Vec3f(10.0f, 0.0f, -15.0f), 1e-4f));
    }

    SECTION("X mirror") {
        PaintedSupportEntity m = e;
        m.mirror(X);
        REQUIRE(m.polylines[0].samples[0].pos_obj.isApprox(Vec3f(-10.0f, 0.0f, 15.0f), 1e-4f));
        REQUIRE(m.polylines[0].samples[0].normal_obj.isApprox(Vec3f(-1.0f, 0.0f, 0.0f), 1e-4f));
    }

    SECTION("Non-uniform scale") {
        PaintedSupportEntity s = e;
        s.scale(Vec3d(2.0, 1.0, 0.5));
        REQUIRE(s.polylines[0].samples[0].pos_obj.isApprox(Vec3f(20.0f, 0.0f, 7.5f), 1e-4f));
    }
}

TEST_CASE("PaintedSupport: JSON and 3MF round-trip persistence", "[PaintedSupport]")
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "painted_test_obj";
    ModelVolume *vol = mo->add_volume(make_cube(20.0, 20.0, 20.0));
    vol->set_type(ModelVolumeType::MODEL_PART);
    mo->add_instance()->set_offset(Vec3d(100.0, 100.0, 0.0));

    // Entity 1: SolidLineWall with wave & base foot
    PaintedSupportEntity sw;
    sw.id = mo->next_painted_support_id();
    sw.kind = PaintedSupportKind::SolidLineWall;
    sw.solid_wall.line_count = 3;
    sw.solid_wall.top_z_distance_mm = 0.18f;
    sw.solid_wall.exact_top_z = true;
    sw.solid_wall.wave_amplitude_mm = 1.1f;
    sw.solid_wall.wave_wavelength_mm = 12.0f;
    sw.solid_wall.face_projection_mode = FaceProjectionMode::PerimeterAndCenterline;
    sw.solid_wall.face_perimeter_merge_mode = FacePerimeterMergeMode::OuterPerimeterOnly;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(2.0f, 5.0f, 15.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    pl.samples.push_back({ Vec3f(18.0f, 5.0f, 15.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    sw.polylines.push_back(pl);
    mo->painted_supports.push_back(sw);

    // Entity 2: TriangularFin
    PaintedSupportEntity tf;
    tf.id = mo->next_painted_support_id();
    tf.kind = PaintedSupportKind::TriangularFin;
    tf.tri_fin.leg_count = 4;
    tf.tri_fin.leg_angle_deg = 22.0f;
    tf.tri_fin.longitudinal_mode = TriangularLongitudinalMode::Continuous;
    tf.polylines.push_back(pl);
    mo->painted_supports.push_back(tf);

    // Entity 3: WallGusset
    PaintedSupportEntity wg;
    wg.id = mo->next_painted_support_id();
    wg.kind = PaintedSupportKind::WallGusset;
    wg.wall_gusset.gusset_spacing_mm = 14.0f;
    wg.wall_gusset.wall_anchor_height_mm = 2.5f;
    wg.wall_bottom_z_obj = 5.0f;
    wg.auto_lip_reach_mm = 7.5f;
    wg.polylines.push_back(pl);
    mo->painted_supports.push_back(wg);

    // Entity 4: Typed Tree Zone
    PaintedSupportEntity tz;
    tz.id = mo->next_painted_support_id();
    tz.kind = PaintedSupportKind::Tree;
    tz.zone_params.style = "tree_slim";
    tz.zone_params.top_z_distance_mm = 0.22f;
    tz.zone_params.tree_branch_angle_deg = 42.0f;
    tz.region_points_obj.push_back(Vec3f(5.0f, 5.0f, 15.0f));
    tz.region_bbox_obj.merge(Vec3d(5.0, 5.0, 15.0));
    mo->painted_supports.push_back(tz);

    // 1. Direct JSON round-trip
    const std::string json = painted_supports_entities_to_json(mo->painted_supports);
    PaintedSupportEntities parsed = painted_supports_entities_from_json(json);
    REQUIRE(parsed.size() == 4);
    REQUIRE(parsed[0].kind == PaintedSupportKind::SolidLineWall);
    REQUIRE(parsed[0].solid_wall.line_count == 3);
    REQUIRE(parsed[0].solid_wall.top_z_distance_mm == Catch::Approx(0.18f));
    REQUIRE(parsed[0].solid_wall.wave_amplitude_mm == Catch::Approx(1.1f));
    REQUIRE(parsed[0].solid_wall.face_projection_mode == FaceProjectionMode::PerimeterAndCenterline);
    REQUIRE(parsed[0].solid_wall.face_perimeter_merge_mode == FacePerimeterMergeMode::OuterPerimeterOnly);
    REQUIRE(parsed[1].kind == PaintedSupportKind::TriangularFin);
    REQUIRE(parsed[1].tri_fin.leg_count == 4);
    REQUIRE(parsed[1].tri_fin.longitudinal_mode == TriangularLongitudinalMode::Continuous);
    REQUIRE(parsed[2].kind == PaintedSupportKind::WallGusset);
    REQUIRE(parsed[2].wall_bottom_z_obj == Catch::Approx(5.0f));
    REQUIRE(parsed[2].auto_lip_reach_mm == Catch::Approx(7.5f));
    REQUIRE(parsed[3].kind == PaintedSupportKind::Tree);
    REQUIRE(parsed[3].zone_params.style == "tree_slim");
    REQUIRE(parsed[3].zone_params.tree_branch_angle_deg == Catch::Approx(42.0f));

    // 2. Full .3mf round-trip
    const boost::filesystem::path tmp_path = boost::filesystem::temp_directory_path() / "test_painted_support_roundtrip.3mf";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_path, ec);

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    PlateDataPtrs out_plates;
    auto *pd = new PlateData();
    pd->plate_index = 0;
    pd->plate_name  = "Plate 1";
    pd->objects_and_instances.emplace_back(0, 0);
    out_plates.push_back(pd);

    const std::string path_str = tmp_path.string();
    StoreParams sp;
    sp.path            = path_str.c_str();
    sp.model           = &model;
    sp.plate_data_list = out_plates;
    sp.config          = &cfg;
    sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(sp));
    release_PlateData_list(out_plates);

    Model loaded;
    DynamicPrintConfig loaded_cfg = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext csc{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs in_plates;
    std::vector<Preset *> presets;
    bool bbs = false, orca = false;
    Semver version;
    REQUIRE(load_bbs_3mf(path_str.c_str(), &loaded_cfg, &csc, &loaded, &in_plates,
                         &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(in_plates);

    REQUIRE(loaded.objects.size() == 1);
    REQUIRE(loaded.objects[0]->painted_supports.size() == 4);
    REQUIRE(loaded.objects[0]->painted_supports[0].solid_wall.line_count == 3);
    REQUIRE(loaded.objects[0]->painted_supports[1].tri_fin.leg_count == 4);
    REQUIRE(loaded.objects[0]->painted_supports[2].wall_gusset.gusset_spacing_mm == Catch::Approx(14.0f));
    REQUIRE(loaded.objects[0]->painted_supports[3].zone_params.style == "tree_slim");

    boost::filesystem::remove(tmp_path, ec);
}

TEST_CASE("PaintedSupport: Face patch perimeter, shared-seam deduplication, and centerline extraction", "[PaintedSupport]")
{
    const indexed_triangle_set its = make_two_neighboring_underside_faces(12.0f);
    const std::vector<int> face_a  = { 0, 1 };
    const std::vector<int> face_b  = { 2, 3 };
    const std::vector<std::vector<int>> two_groups = { face_a, face_b };
    const Transform3d id = Transform3d::Identity();

    SECTION("MergeSharedSeam on 2 neighboring face groups yields outer 52mm + 1 single 6mm shared seam (58mm total, zero doubling)") {
        auto pls = extract_face_patch_polylines(its, two_groups, id, id, FaceProjectionMode::Perimeter, FacePerimeterMergeMode::MergeSharedSeam, 0.42);
        REQUIRE(!pls.empty());
        double total_len = 0.0;
        for (const PaintedSupportPolyline &pl : pls) {
            for (size_t i = 0; i + 1 < pl.samples.size(); ++i)
                total_len += (pl.samples[i + 1].pos_obj - pl.samples[i].pos_obj).norm();
            if (pl.closed && pl.samples.size() >= 2)
                total_len += (pl.samples.front().pos_obj - pl.samples.back().pos_obj).norm();
        }
        // Two 10x6 rectangles sharing a 6mm seam: outer perimeter = 52mm + single seam = 6mm -> 58mm (NOT 64mm!).
        REQUIRE(total_len == Catch::Approx(58.0).margin(0.5));
    }

    SECTION("OuterPerimeterOnly dissolves shared interior seam (52mm outer loop only)") {
        auto pls = extract_face_patch_polylines(its, two_groups, id, id, FaceProjectionMode::Perimeter, FacePerimeterMergeMode::OuterPerimeterOnly, 0.42);
        REQUIRE(!pls.empty());
        double total_len = 0.0;
        for (const PaintedSupportPolyline &pl : pls) {
            for (size_t i = 0; i + 1 < pl.samples.size(); ++i) {
                const Vec3f &a = pl.samples[i].pos_obj;
                const Vec3f &b = pl.samples[i + 1].pos_obj;
                const bool on_seam = (std::abs(a.x() - 10.0f) < 0.05f && std::abs(b.x() - 10.0f) < 0.05f &&
                                      std::abs(a.y() - b.y()) > 1.0f);
                REQUIRE_FALSE(on_seam);
                total_len += (b - a).norm();
            }
            if (pl.closed && pl.samples.size() >= 2)
                total_len += (pl.samples.front().pos_obj - pl.samples.back().pos_obj).norm();
        }
        REQUIRE(total_len == Catch::Approx(52.0).margin(0.5));
    }

    SECTION("Centerline extraction produces horizontal medial axis through y=3") {
        auto pls = extract_face_patch_polylines(its, two_groups, id, id, FaceProjectionMode::Centerline, FacePerimeterMergeMode::MergeSharedSeam, 0.42);
        REQUIRE(!pls.empty());
        bool found_centerline = false;
        for (const PaintedSupportPolyline &pl : pls) {
            for (const PaintedSupportSample &s : pl.samples) {
                if (std::abs(s.pos_obj.y() - 3.0f) < 0.5f && std::abs(s.pos_obj.z() - 12.0f) < 0.1f)
                    found_centerline = true;
            }
        }
        REQUIRE(found_centerline);
    }
}

TEST_CASE("PaintedSupport: Wall gusset span extraction and triangular overlap warning", "[PaintedSupport]")
{
    const indexed_triangle_set its = make_wall_with_lip_mesh();
    const std::vector<int> wall_facets = { 0, 1 };
    const Transform3d id = Transform3d::Identity();
    const WallGussetFaceExtract res = extract_wall_gusset_span_from_face(its, wall_facets, id, id);
    REQUIRE(res.valid);
    REQUIRE(!res.top_spans.empty());
    REQUIRE(res.top_spans.front().samples.size() >= 2);
    REQUIRE(res.wall_bottom_z_obj == Catch::Approx(5.0f).margin(0.1f));
    REQUIRE(res.auto_lip_reach_mm == Catch::Approx(8.0f).margin(0.5f));
    REQUIRE(res.avg_wall_normal_obj.x() > 0.9f);

    // Overlap warning threshold: h * tan(theta) > 0.65 * (leg_line_count * line_width_mm)
    // 0.2 * tan(20 deg) = 0.0728 <= 0.65 * 0.42 = 0.273 -> safe
    const auto safe_chk = check_triangular_fin_overlap_warning(0.2, 20.0, 1, 0.42);
    REQUIRE_FALSE(safe_chk.warns);
    // 0.2 * tan(60 deg) = 0.3464 > 0.65 * 0.42 = 0.273 -> warns!
    const auto warn_chk = check_triangular_fin_overlap_warning(0.2, 60.0, 1, 0.42);
    REQUIRE(warn_chk.warns);
}
