#include <catch2/catch_all.hpp>

#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/VerticalButtressLine.hpp"

#include <boost/filesystem.hpp>
#include <cereal/archives/binary.hpp>
#include <cereal/types/vector.hpp>

#include <cmath>
#include <sstream>

using namespace Slic3r;

namespace {

Model make_single_box_model(double sx = 10.0, double sy = 10.0, double sz = 50.0)
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "buttress_box";
    TriangleMesh mesh = make_cube(sx, sy, sz);
    ModelVolume *vol = mo->add_volume(mesh);
    vol->name = "box_part";
    vol->set_type(ModelVolumeType::MODEL_PART);
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->invalidate_bounding_box();
    return model;
}

} // namespace

TEST_CASE("VerticalButtressLine cereal serialization round-trip", "[buttress][3mf]")
{
    VerticalButtressLines original;
    original.emplace_back(Vec3f(5.f, 0.f, 20.f), Vec2f(1.f, 0.f), 0.f, 35.f, 0.f);
    original.emplace_back(Vec3f(-5.f, 2.5f, 15.f), Vec2f(-1.f, 0.25f), 4.5f, 42.25f, 11.5f);

    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    {
        cereal::BinaryOutputArchive oarchive(ss);
        oarchive(original);
    }

    VerticalButtressLines restored;
    {
        cereal::BinaryInputArchive iarchive(ss);
        iarchive(restored);
    }

    REQUIRE(restored.size() == original.size());
    for (size_t i = 0; i < original.size(); ++i)
        CHECK(restored[i] == original[i]);
}

TEST_CASE("VerticalButtressLine 3MF round-trip and backward compatibility", "[buttress][3mf]")
{
    const boost::filesystem::path tmp_with_lines =
        boost::filesystem::temp_directory_path() / "orca_s5_buttress_lines_roundtrip.3mf";
    const boost::filesystem::path tmp_no_lines =
        boost::filesystem::temp_directory_path() / "orca_s5_buttress_no_lines.3mf";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_with_lines, ec);
    boost::filesystem::remove(tmp_no_lines, ec);

    // 1. Save model WITH vertical buttress lines and custom support_stability_* config values.
    {
        Model model_out = make_single_box_model();
        ModelObject *mo = model_out.objects.front();
        mo->buttress_lines.emplace_back(Vec3f(10.f, 5.f, 25.f), Vec2f(1.f, 0.f), 0.f, 40.f, 0.f);
        mo->buttress_lines.emplace_back(Vec3f(0.f, 5.f, 15.f), Vec2f(-1.f, 0.f), 5.5f, 32.5f, 12.f);

        DynamicPrintConfig cfg_in = DynamicPrintConfig::full_print_config();
        cfg_in.set_key_value("support_stability_buttress_width", new ConfigOptionFloat(14.5));
        cfg_in.set_key_value("support_stability_top_width", new ConfigOptionFloat(2.5));
        cfg_in.set_key_value("support_stability_taper", new ConfigOptionEnum<SupportStabilityTaper>(sstEaseOut));
        cfg_in.set_key_value("support_stability_extend", new ConfigOptionFloat(3.0));
        cfg_in.set_key_value("support_stability_thickness", new ConfigOptionFloat(2.8));
        cfg_in.set_key_value("support_stability_standoff", new ConfigOptionFloat(0.6));
        cfg_in.set_key_value("support_stability_inset", new ConfigOptionFloat(0.75));
        cfg_in.set_key_value("support_stability_min_reach", new ConfigOptionFloat(1.8));
        cfg_in.set_key_value("support_stability_base_boost", new ConfigOptionPercent(50.0));
        cfg_in.set_key_value("support_stability_base_boost_height", new ConfigOptionPercent(20.0));
        cfg_in.set_key_value("support_stability_connector_lines", new ConfigOptionInt(3));
        cfg_in.set_key_value("support_stability_connector_spacing", new ConfigOptionFloat(2.2));
        cfg_in.set_key_value("support_stability_connector_width", new ConfigOptionFloat(0.65));
        cfg_in.set_key_value("support_stability_connector_gap", new ConfigOptionFloat(0.05));
        cfg_in.set_key_value("support_stability_connector_interval", new ConfigOptionInt(4));

        PlateDataPtrs out_plates;
        auto *pd        = new PlateData();
        pd->plate_index = 0;
        pd->plate_name  = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        out_plates.push_back(pd);

        const std::string path_str = tmp_with_lines.string();
        StoreParams sp;
        sp.path            = path_str.c_str();
        sp.model           = &model_out;
        sp.plate_data_list = out_plates;
        sp.config          = &cfg_in;
        sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(sp));
        release_PlateData_list(out_plates);

        Model model_in;
        DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
        ConfigSubstitutionContext subs{ ForwardCompatibilitySubstitutionRule::Enable };
        PlateDataPtrs in_plates;
        std::vector<Preset *> presets;
        bool bbs = false, orca = false;
        Semver version;
        REQUIRE(load_bbs_3mf(path_str.c_str(), &cfg_out, &subs, &model_in, &in_plates,
                             &presets, &bbs, &orca, &version, nullptr,
                             LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
        release_PlateData_list(in_plates);

        REQUIRE(model_in.objects.size() == 1);
        REQUIRE(model_in.objects[0]->buttress_lines.size() == 2);
        CHECK(model_in.objects[0]->buttress_lines[0] == mo->buttress_lines[0]);
        CHECK(model_in.objects[0]->buttress_lines[1] == mo->buttress_lines[1]);

        CHECK_THAT(cfg_out.opt_float("support_stability_buttress_width"), Catch::Matchers::WithinAbs(14.5, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_top_width"), Catch::Matchers::WithinAbs(2.5, 1e-4));
        CHECK(cfg_out.opt_enum<SupportStabilityTaper>("support_stability_taper") == sstEaseOut);
        CHECK_THAT(cfg_out.opt_float("support_stability_extend"), Catch::Matchers::WithinAbs(3.0, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_thickness"), Catch::Matchers::WithinAbs(2.8, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_standoff"), Catch::Matchers::WithinAbs(0.6, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_inset"), Catch::Matchers::WithinAbs(0.75, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_min_reach"), Catch::Matchers::WithinAbs(1.8, 1e-4));
        CHECK_THAT(cfg_out.option<ConfigOptionPercent>("support_stability_base_boost")->value, Catch::Matchers::WithinAbs(50.0, 1e-4));
        CHECK_THAT(cfg_out.option<ConfigOptionPercent>("support_stability_base_boost_height")->value, Catch::Matchers::WithinAbs(20.0, 1e-4));
        CHECK(cfg_out.opt_int("support_stability_connector_lines") == 3);
        CHECK_THAT(cfg_out.opt_float("support_stability_connector_spacing"), Catch::Matchers::WithinAbs(2.2, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_connector_width"), Catch::Matchers::WithinAbs(0.65, 1e-4));
        CHECK_THAT(cfg_out.opt_float("support_stability_connector_gap"), Catch::Matchers::WithinAbs(0.05, 1e-4));
        CHECK(cfg_out.opt_int("support_stability_connector_interval") == 4);
    }

    // 2. Old-style 3MF without vertical_buttress_lines.txt loads cleanly with empty buttress_lines.
    {
        Model model_out = make_single_box_model();
        DynamicPrintConfig cfg_in = DynamicPrintConfig::full_print_config();

        PlateDataPtrs out_plates;
        auto *pd        = new PlateData();
        pd->plate_index = 0;
        pd->plate_name  = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        out_plates.push_back(pd);

        const std::string path_str = tmp_no_lines.string();
        StoreParams sp;
        sp.path            = path_str.c_str();
        sp.model           = &model_out;
        sp.plate_data_list = out_plates;
        sp.config          = &cfg_in;
        sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(sp));
        release_PlateData_list(out_plates);

        Model model_in;
        DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
        ConfigSubstitutionContext subs{ ForwardCompatibilitySubstitutionRule::Enable };
        PlateDataPtrs in_plates;
        std::vector<Preset *> presets;
        bool bbs = false, orca = false;
        Semver version;
        REQUIRE(load_bbs_3mf(path_str.c_str(), &cfg_out, &subs, &model_in, &in_plates,
                             &presets, &bbs, &orca, &version, nullptr,
                             LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
        release_PlateData_list(in_plates);

        REQUIRE(model_in.objects.size() == 1);
        CHECK(!model_in.objects[0]->has_buttress_lines());
    }

    boost::filesystem::remove(tmp_with_lines, ec);
    boost::filesystem::remove(tmp_no_lines, ec);
}

TEST_CASE("ModelObject copy and transforms preserve and transform VerticalButtressLines", "[buttress][3mf]")
{
    Model model = make_single_box_model(10.0, 10.0, 50.0);
    ModelObject *mo = model.objects.front();
    mo->buttress_lines.emplace_back(Vec3f(10.f, 5.f, 20.f), Vec2f(1.f, 0.f), 2.f, 30.f, 9.f);

    // Clone preserves buttress_lines and model_buttress_lines_data_changed detects equality vs diff.
    ModelObject *cloned = model.add_object(*mo);
    REQUIRE(cloned->buttress_lines.size() == 1);
    CHECK(!model_buttress_lines_data_changed(*mo, *cloned));

    cloned->buttress_lines[0].z_top = 35.f;
    CHECK(model_buttress_lines_data_changed(*mo, *cloned));

    // Scale transforms anchor_pos and Z span.
    ModelObject *scaled_obj = model.add_object(*mo);
    scaled_obj->scale(Vec3d(2.0, 1.0, 1.5));
    CHECK_THAT(scaled_obj->buttress_lines[0].anchor_pos.x(), Catch::Matchers::WithinAbs(20.0, 1e-4));
    CHECK_THAT(scaled_obj->buttress_lines[0].anchor_pos.y(), Catch::Matchers::WithinAbs(5.0, 1e-4));
    CHECK_THAT(scaled_obj->buttress_lines[0].z_bottom, Catch::Matchers::WithinAbs(3.0, 1e-4));
    CHECK_THAT(scaled_obj->buttress_lines[0].z_top, Catch::Matchers::WithinAbs(45.0, 1e-4));

    // Rotate 90 deg around Z rotates outward_normal from (+1, 0) to (0, +1).
    ModelObject *rot_obj = model.add_object(*mo);
    rot_obj->rotate(M_PI * 0.5, Z);
    CHECK_THAT(rot_obj->buttress_lines[0].outward_normal.x(), Catch::Matchers::WithinAbs(0.0, 1e-4));
    CHECK_THAT(rot_obj->buttress_lines[0].outward_normal.y(), Catch::Matchers::WithinAbs(1.0, 1e-4));

    // Mirror across X flips anchor X and outward normal X.
    ModelObject *mir_obj = model.add_object(*mo);
    mir_obj->mirror(X);
    CHECK_THAT(mir_obj->buttress_lines[0].anchor_pos.x(), Catch::Matchers::WithinAbs(-10.0, 1e-4));
    CHECK_THAT(mir_obj->buttress_lines[0].outward_normal.x(), Catch::Matchers::WithinAbs(-1.0, 1e-4));

    // Mirror across Z flips anchor Z and flips [z_bottom, z_top] around the 50 mm object height.
    ModelObject *mir_z_obj = model.add_object(*mo);
    mir_z_obj->mirror(Z);
    CHECK_THAT(mir_z_obj->buttress_lines[0].anchor_pos.z(), Catch::Matchers::WithinAbs(-20.0, 1e-4));
    CHECK_THAT(mir_z_obj->buttress_lines[0].z_bottom, Catch::Matchers::WithinAbs(20.0, 1e-4));
    CHECK_THAT(mir_z_obj->buttress_lines[0].z_top, Catch::Matchers::WithinAbs(48.0, 1e-4));

    // Rotate 180 deg around X flips [z_bottom, z_top] around object height and preserves +X normal.
    ModelObject *rot180_obj = model.add_object(*mo);
    rot180_obj->rotate(M_PI, X);
    REQUIRE(rot180_obj->buttress_lines.size() == 1);
    CHECK_THAT(rot180_obj->buttress_lines[0].outward_normal.x(), Catch::Matchers::WithinAbs(1.0, 1e-4));
    CHECK_THAT(rot180_obj->buttress_lines[0].z_bottom, Catch::Matchers::WithinAbs(20.0, 1e-4));
    CHECK_THAT(rot180_obj->buttress_lines[0].z_top, Catch::Matchers::WithinAbs(48.0, 1e-4));

    // Rotate 90 deg around X turns vertical Z-axis lines horizontal -> invalidated cleanly.
    ModelObject *rot90_obj = model.add_object(*mo);
    rot90_obj->rotate(M_PI * 0.5, X);
    CHECK(rot90_obj->buttress_lines.empty());
}

TEST_CASE("VerticalButtressLine 3D normal (v2 3MF) round-trips and bakes XY instance rotation losslessly", "[buttress][3mf]")
{
    const boost::filesystem::path tmp_v2 =
        boost::filesystem::temp_directory_path() / "orca_s5_buttress_lines_v2.3mf";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_v2, ec);

    // Instance rotated 45 deg around X (non-90 deg so bake_xy_rotation_into_meshes actually bakes it):
    // world +Y normal corresponds to object-local M^T * (0,1,0) = (0, cos45, -sin45).
    Model model_out = make_single_box_model(10.0, 40.0, 20.0);
    ModelObject *mo = model_out.objects.front();
    mo->instances.front()->set_rotation(Vec3d(M_PI * 0.25, 0.0, 0.0));
    const float s45 = float(std::sqrt(0.5));
    mo->buttress_lines.emplace_back(Vec3f(5.f, 15.f, 0.f), Vec3f(0.f, s45, -s45), 0.f, 30.f, 0.f);

    DynamicPrintConfig cfg_in = DynamicPrintConfig::full_print_config();
    PlateDataPtrs out_plates;
    auto *pd = new PlateData();
    pd->plate_index = 0;
    pd->plate_name  = "Plate 1";
    pd->objects_and_instances.emplace_back(0, 0);
    out_plates.push_back(pd);

    const std::string path_str = tmp_v2.string();
    StoreParams sp;
    sp.path            = path_str.c_str();
    sp.model           = &model_out;
    sp.plate_data_list = out_plates;
    sp.config          = &cfg_in;
    sp.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(sp));
    release_PlateData_list(out_plates);

    Model model_in;
    DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext subs{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs in_plates;
    std::vector<Preset *> presets;
    bool bbs = false, orca = false;
    Semver version;
    REQUIRE(load_bbs_3mf(path_str.c_str(), &cfg_out, &subs, &model_in, &in_plates,
                         &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(in_plates);
    boost::filesystem::remove(tmp_v2, ec);

    REQUIRE(model_in.objects.size() == 1);
    REQUIRE(model_in.objects[0]->buttress_lines.size() == 1);
    CHECK(model_in.objects[0]->buttress_lines[0] == mo->buttress_lines[0]);
    CHECK_THAT(model_in.objects[0]->buttress_lines[0].outward_normal_z, Catch::Matchers::WithinAbs(-s45, 1e-4));

    // Baking 45 deg XY rotation into meshes rotates local normal (0, cos45, -sin45) -> (0, +1, 0) and preserves z_bottom/z_top.
    model_in.objects[0]->bake_xy_rotation_into_meshes(0);
    REQUIRE(model_in.objects[0]->buttress_lines.size() == 1);
    const VerticalButtressLine &baked = model_in.objects[0]->buttress_lines[0];
    CHECK_THAT(baked.outward_normal.x(), Catch::Matchers::WithinAbs(0.0, 1e-4));
    CHECK_THAT(baked.outward_normal.y(), Catch::Matchers::WithinAbs(1.0, 1e-4));
    CHECK_THAT(baked.outward_normal_z, Catch::Matchers::WithinAbs(0.0, 1e-4));
    CHECK_THAT(baked.z_bottom, Catch::Matchers::WithinAbs(0.0, 1e-4));
    CHECK_THAT(baked.z_top, Catch::Matchers::WithinAbs(30.0, 1e-4));
}
