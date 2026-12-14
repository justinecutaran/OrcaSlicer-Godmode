#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "libslic3r/PlateModifierHost.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <boost/filesystem.hpp>
#include <cereal/archives/binary.hpp>
#include <sstream>

using namespace Slic3r;

namespace {

ModelObject *add_cube_object(Model &model, const std::string &name, double size, const Vec3d &inst_offset)
{
    ModelObject *obj = model.add_object();
    obj->name        = name;
    ModelVolume *v   = obj->add_volume(make_cube(size, size, size), ModelVolumeType::MODEL_PART);
    v->name          = name + "_part";
    ModelInstance *inst = obj->add_instance();
    inst->set_offset(inst_offset);
    inst->printable = true;
    return obj;
}

} // namespace

TEST_CASE("PlateModifierHost empty fast-path returns nullptr", "[PlateModifierHost]")
{
    PlateModifierHost host;
    REQUIRE(host.is_empty());
    REQUIRE_FALSE(host.has_geometry_or_layers());

    Model model;
    add_cube_object(model, "CubeA", 20.0, Vec3d(100.0, 100.0, 0.0));
    std::set<std::pair<int, int>> on_plate = { {0, 0} };

    auto augmented = build_plate_augmented_model(model, host, Vec3d::Zero(), on_plate);
    REQUIRE(augmented == nullptr);
}

TEST_CASE("PlateModifierHost merges height ranges with object-wins precedence", "[PlateModifierHost]")
{
    t_layer_config_ranges plate_ranges;
    {
        ModelConfig pcfg;
        pcfg.set_key_value("wall_loops", new ConfigOptionInt(4));
        pcfg.set_key_value("sparse_infill_density", new ConfigOptionPercent(30.0));
        plate_ranges.emplace(t_layer_height_range(0.0, 10.0), std::move(pcfg));
    }

    t_layer_config_ranges obj_ranges;
    {
        ModelConfig ocfg;
        ocfg.set_key_value("wall_loops", new ConfigOptionInt(6));
        obj_ranges.emplace(t_layer_height_range(4.0, 8.0), std::move(ocfg));
    }

    t_layer_config_ranges merged = merge_plate_and_object_layer_ranges(plate_ranges, obj_ranges);
    REQUIRE(merged.size() == 3);

    auto it = merged.begin();
    // [0, 4]: plate only
    REQUIRE(it->first.first == Catch::Approx(0.0));
    REQUIRE(it->first.second == Catch::Approx(4.0));
    REQUIRE(it->second.opt_int("wall_loops") == 4);
    REQUIRE(it->second.opt_float("sparse_infill_density") == Catch::Approx(30.0));

    // [4, 8]: object wins on wall_loops, plate sparse_infill_density preserved
    ++it;
    REQUIRE(it->first.first == Catch::Approx(4.0));
    REQUIRE(it->first.second == Catch::Approx(8.0));
    REQUIRE(it->second.opt_int("wall_loops") == 6);
    REQUIRE(it->second.opt_float("sparse_infill_density") == Catch::Approx(30.0));

    // [8, 10]: plate only
    ++it;
    REQUIRE(it->first.first == Catch::Approx(8.0));
    REQUIRE(it->first.second == Catch::Approx(10.0));
    REQUIRE(it->second.opt_int("wall_loops") == 4);
    REQUIRE(it->second.opt_float("sparse_infill_density") == Catch::Approx(30.0));
}

TEST_CASE("PlateModifierHost injects volumes only onto objects on that plate with exact transforms", "[PlateModifierHost]")
{
    Model src_model;

    // Plate 2 origin is at X = 300.
    const Vec3d plate2_origin(300.0, 0.0, 0.0);

    // Object 0 sits on Plate 2 at world (350, 50, 0) -> plate-local (50, 50, 0).
    ModelObject *obj_p2 = add_cube_object(src_model, "OnPlate2", 20.0, Vec3d(350.0, 50.0, 0.0));
    // Object 1 sits on Plate 1 at world (50, 50, 0).
    ModelObject *obj_p1 = add_cube_object(src_model, "OnPlate1", 20.0, Vec3d(50.0, 50.0, 0.0));
    obj_p1->instances[0]->printable = false;

    PlateModifierHost host;
    ModelVolume *plate_mod = host.add_volume(make_cube(30.0, 30.0, 30.0), ModelVolumeType::PARAMETER_MODIFIER, "PlateWallsMod");
    // Place modifier at plate-local (50, 50, 0), which in world space is (350, 50, 0) — right on top of obj_p2.
    plate_mod->set_offset(Vec3d(50.0, 50.0, 0.0));
    plate_mod->config.set_key_value("wall_loops", new ConfigOptionInt(8));

    std::set<std::pair<int, int>> plate2_set = { {0, 0} };
    auto augmented = build_plate_augmented_model(src_model, host, plate2_origin, plate2_set);
    REQUIRE(augmented != nullptr);

    // Original model must remain completely unmutated.
    REQUIRE(obj_p2->volumes.size() == 1);
    REQUIRE(obj_p1->volumes.size() == 1);

    // Augmented model: obj 0 (on plate 2) gets the modifier; obj 1 (on plate 1) does not.
    REQUIRE(augmented->objects.size() == 2);
    REQUIRE(augmented->objects[0]->volumes.size() == 2);
    REQUIRE(augmented->objects[1]->volumes.size() == 1);

    const ModelVolume *injected = augmented->objects[0]->volumes[1];
    REQUIRE(injected->type() == ModelVolumeType::PARAMETER_MODIFIER);
    REQUIRE(injected->config.opt_int("wall_loops") == 8);

    // Verify world-space bounding box of injected modifier equals plate modifier's world-space bbox.
    const Transform3d expected_world = Transform3d(Eigen::Translation3d(plate2_origin)) * plate_mod->get_matrix();
    const BoundingBoxf3 expected_bb  = plate_mod->mesh().transformed_bounding_box(expected_world);
    const Transform3d actual_world   = augmented->objects[0]->instances[0]->get_matrix() * injected->get_matrix();
    const BoundingBoxf3 actual_bb    = injected->mesh().transformed_bounding_box(actual_world);

    REQUIRE(actual_bb.min.x() == Catch::Approx(expected_bb.min.x()).margin(1e-4));
    REQUIRE(actual_bb.min.y() == Catch::Approx(expected_bb.min.y()).margin(1e-4));
    REQUIRE(actual_bb.min.z() == Catch::Approx(expected_bb.min.z()).margin(1e-4));
    REQUIRE(actual_bb.max.x() == Catch::Approx(expected_bb.max.x()).margin(1e-4));
    REQUIRE(actual_bb.max.y() == Catch::Approx(expected_bb.max.y()).margin(1e-4));
    REQUIRE(actual_bb.max.z() == Catch::Approx(expected_bb.max.z()).margin(1e-4));
}

TEST_CASE("PlateModifierHost splits multi-instance object on plate for per-instance transforms", "[PlateModifierHost]")
{
    Model src_model;
    ModelObject *obj = add_cube_object(src_model, "MultiInst", 20.0, Vec3d(40.0, 40.0, 0.0));
    ModelInstance *inst2 = obj->add_instance();
    inst2->set_offset(Vec3d(160.0, 160.0, 0.0));
    inst2->printable = true;

    PlateModifierHost host;
    // Modifier covers only instance 0 around (40, 40), far from instance 1 at (160, 160).
    ModelVolume *mod = host.add_volume(make_cube(30.0, 30.0, 30.0), ModelVolumeType::NEGATIVE_VOLUME, "Hole");
    mod->set_offset(Vec3d(40.0, 40.0, 0.0));

    std::set<std::pair<int, int>> plate_set = { {0, 0}, {0, 1} };
    auto augmented = build_plate_augmented_model(src_model, host, Vec3d::Zero(), plate_set);
    REQUIRE(augmented != nullptr);
    REQUIRE(augmented->objects.size() == 2);
    // Instance 0 overlaps modifier -> 2 volumes; instance 1 does not overlap -> 1 volume.
    REQUIRE(augmented->objects[0]->volumes.size() == 2);
    REQUIRE(augmented->objects[1]->volumes.size() == 1);
}

TEST_CASE("PlateModifierHost round-trips through Cereal and BBS 3MF", "[PlateModifierHost]")
{
    PlateModifierHost host;
    host.config().set_key_value("wall_loops", new ConfigOptionInt(5));
    host.config().set_key_value("sparse_infill_density", new ConfigOptionPercent(35.0));

    ModelConfig rcfg;
    rcfg.set_key_value("layer_height", new ConfigOptionFloat(0.12f));
    host.layer_config_ranges().emplace(t_layer_height_range(1.0, 5.0), std::move(rcfg));

    ModelVolume *v = host.add_volume(make_cube(25.0, 15.0, 10.0), ModelVolumeType::PARAMETER_MODIFIER, "PlateReinforce");
    v->set_offset(Vec3d(60.0, 70.0, 5.0));
    v->config.set_key_value("wall_loops", new ConfigOptionInt(7));

    // 1. Cereal binary round-trip (Undo/Redo stack)
    {
        std::stringstream ss(std::ios::binary | std::ios::in | std::ios::out);
        {
            cereal::BinaryOutputArchive oar(ss);
            oar(host);
        }
        PlateModifierHost restored;
        {
            cereal::BinaryInputArchive iar(ss);
            iar(restored);
        }
        REQUIRE_FALSE(restored.is_empty());
        REQUIRE(restored.config().opt_int("wall_loops") == 5);
        REQUIRE(restored.config().opt_float("sparse_infill_density") == Catch::Approx(35.0));
        REQUIRE(restored.layer_config_ranges().size() == 1);
        REQUIRE(restored.layer_config_ranges().begin()->first.first == Catch::Approx(1.0));
        REQUIRE(restored.layer_config_ranges().begin()->first.second == Catch::Approx(5.0));
        REQUIRE(restored.volumes().size() == 1);
        REQUIRE(restored.volumes()[0]->name == "PlateReinforce");
        REQUIRE(restored.volumes()[0]->type() == ModelVolumeType::PARAMETER_MODIFIER);
        REQUIRE(restored.volumes()[0]->config.opt_int("wall_loops") == 7);
        REQUIRE(restored.volumes()[0]->get_offset().x() == Catch::Approx(60.0));
        REQUIRE(restored.volumes()[0]->get_offset().y() == Catch::Approx(70.0));
    }

    // 2. BBS 3MF archive round-trip
    {
        const boost::filesystem::path tmp_path =
            boost::filesystem::temp_directory_path() / "orca_test_plate_modifier_host.3mf";
        const std::string path_str = tmp_path.string();
        boost::system::error_code ec;
        boost::filesystem::remove(tmp_path, ec);

        Model model;
        add_cube_object(model, "Part1", 20.0, Vec3d(60.0, 70.0, 0.0));
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();

        PlateDataPtrs out_plates;
        auto *pd          = new PlateData();
        pd->plate_index   = 0;
        pd->plate_name    = "Plate 1";
        pd->objects_and_instances.emplace_back(0, 0);
        pd->plate_host    = std::make_shared<PlateModifierHost>(host);
        out_plates.push_back(pd);

        StoreParams params;
        params.path            = path_str.c_str();
        params.model           = &model;
        params.plate_data_list = out_plates;
        params.config          = &cfg;
        params.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
        REQUIRE(store_bbs_3mf(params));
        release_PlateData_list(out_plates);

        Model loaded_model;
        DynamicPrintConfig loaded_cfg;
        ConfigSubstitutionContext substitutions{ForwardCompatibilitySubstitutionRule::Enable};
        PlateDataPtrs in_plates;
        std::vector<Preset *> presets;
        bool bbs = false, orca = false;
        Semver version;
        REQUIRE(load_bbs_3mf(path_str.c_str(), &loaded_cfg, &substitutions, &loaded_model, &in_plates,
                             &presets, &bbs, &orca, &version, nullptr,
                             LoadStrategy::LoadModel | LoadStrategy::LoadConfig));

        REQUIRE(in_plates.size() == 1);
        REQUIRE(in_plates[0]->plate_host != nullptr);
        const PlateModifierHost &loaded_host = *in_plates[0]->plate_host;
        REQUIRE_FALSE(loaded_host.is_empty());
        REQUIRE(loaded_host.config().opt_int("wall_loops") == 5);
        REQUIRE(loaded_host.config().opt_float("sparse_infill_density") == Catch::Approx(35.0));
        REQUIRE(loaded_host.layer_config_ranges().size() == 1);
        REQUIRE(loaded_host.layer_config_ranges().begin()->first.first == Catch::Approx(1.0));
        REQUIRE(loaded_host.layer_config_ranges().begin()->first.second == Catch::Approx(5.0));
        REQUIRE(loaded_host.layer_config_ranges().begin()->second.opt_float("layer_height") == Catch::Approx(0.12f));
        REQUIRE(loaded_host.volumes().size() == 1);
        REQUIRE(loaded_host.volumes()[0]->name == "PlateReinforce");
        REQUIRE(loaded_host.volumes()[0]->type() == ModelVolumeType::PARAMETER_MODIFIER);
        REQUIRE(loaded_host.volumes()[0]->config.opt_int("wall_loops") == 7);
        REQUIRE(loaded_host.volumes()[0]->get_offset().x() == Catch::Approx(60.0));
        REQUIRE(loaded_host.volumes()[0]->get_offset().y() == Catch::Approx(70.0));
        REQUIRE(loaded_host.volumes()[0]->mesh().facets_count() == v->mesh().facets_count());

        release_PlateData_list(in_plates);
        for (auto *p : presets) delete p;
        boost::filesystem::remove(tmp_path, ec);
    }
}

TEST_CASE("PlateHardwarePreset serialization, G29.1 parsing, and 3MF plate thermal/Z round-trip", "[PlateModifierHost][PlateHardware]")
{
    // 1. Built-in presets and serialize/deserialize round-trip
    const auto builtins = PlateHardwarePreset::builtin_presets();
    REQUIRE(builtins.size() >= 4);

    PlateHardwarePreset custom;
    custom.name                    = "My CryoGrip Pro";
    custom.bed_type                = btPC;
    custom.bed_temp_initial_layer  = 50;
    custom.bed_temp_initial_layers = 3;
    custom.bed_temp                = 40;
    custom.z_offset                = -0.025;

    const std::string encoded = custom.serialize_fields();
    const auto decoded = PlateHardwarePreset::deserialize_fields(custom.name, encoded);
    REQUIRE(decoded.has_value());
    CHECK(decoded->name == "My CryoGrip Pro");
    CHECK(decoded->bed_type == btPC);
    CHECK(decoded->bed_temp_initial_layer == 50);
    CHECK(decoded->bed_temp_initial_layers == 3);
    CHECK(decoded->bed_temp == 40);
    CHECK(decoded->z_offset == Catch::Approx(-0.025).margin(1e-4));

    // 2. G29.1 Z parser
    CHECK(parse_last_g29_1_z_offset("G28\nM190 S60\n") == Catch::Approx(0.0));
    CHECK(parse_last_g29_1_z_offset("; G29.1 Z0.50\nG29.1 Z-0.02 ; Textured PEI\n") == Catch::Approx(-0.02));
    CHECK(parse_last_g29_1_z_offset("G29.1 Z-0.02\nG29.1 Z0.04 ; override\n") == Catch::Approx(0.04));

    // 3. 3MF round-trip of plate thermal & Z-offset metadata
    const boost::filesystem::path tmp_path =
        boost::filesystem::temp_directory_path() / "orca_test_plate_hardware_overrides.3mf";
    const std::string path_str = tmp_path.string();
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_path, ec);

    Model model;
    add_cube_object(model, "Cube", 20.0, Vec3d(60.0, 60.0, 0.0));
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();

    PlateDataPtrs out_plates;
    auto *pd = new PlateData();
    pd->plate_index = 0;
    pd->plate_name  = "CryoGrip Plate";
    pd->objects_and_instances.emplace_back(0, 0);
    pd->config.set_key_value("plate_bed_temp_initial_layer", new ConfigOptionInt(72));
    pd->config.set_key_value("plate_bed_temp_initial_layers", new ConfigOptionInt(4));
    pd->config.set_key_value("plate_bed_temp", new ConfigOptionInt(58));
    pd->config.set_key_value("plate_z_offset", new ConfigOptionFloat(-0.035));
    out_plates.push_back(pd);

    StoreParams params;
    params.path            = path_str.c_str();
    params.model           = &model;
    params.plate_data_list = out_plates;
    params.config          = &cfg;
    params.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(params));
    release_PlateData_list(out_plates);

    Model loaded_model;
    DynamicPrintConfig loaded_cfg;
    ConfigSubstitutionContext substitutions{ForwardCompatibilitySubstitutionRule::Enable};
    PlateDataPtrs in_plates;
    std::vector<Preset *> presets;
    bool bbs = false, orca = false;
    Semver version;
    REQUIRE(load_bbs_3mf(path_str.c_str(), &loaded_cfg, &substitutions, &loaded_model, &in_plates,
                         &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    REQUIRE(in_plates.size() == 1);
    CHECK(in_plates[0]->config.opt_int("plate_bed_temp_initial_layer") == 72);
    CHECK(in_plates[0]->config.opt_int("plate_bed_temp_initial_layers") == 4);
    CHECK(in_plates[0]->config.opt_int("plate_bed_temp") == 58);
    CHECK(in_plates[0]->config.opt_float("plate_z_offset") == Catch::Approx(-0.035).margin(1e-4));

    release_PlateData_list(in_plates);
    for (auto *p : presets) delete p;
    boost::filesystem::remove(tmp_path, ec);
}
