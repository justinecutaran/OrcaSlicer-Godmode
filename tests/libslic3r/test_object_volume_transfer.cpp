#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/ObjectVolumeTransfer.hpp"
#include "libslic3r/TriangleMesh.hpp"

using namespace Slic3r;

TEST_CASE("Copying a modifier to another object clones config, mesh, and metadata without mutating source", "[ObjectVolumeTransfer]")
{
    Model model;

    ModelObject* src = model.add_object();
    src->name = "ObjectA";
    ModelVolume* src_part = src->add_volume(make_cube(20.0, 20.0, 20.0));
    src_part->name = "PartA";
    src->add_instance()->set_offset(Vec3d(0.0, 0.0, 10.0));

    ModelVolume* mod = src->add_volume(make_cube(10.0, 10.0, 10.0), ModelVolumeType::PARAMETER_MODIFIER);
    mod->name = "WallBoost";
    mod->config.set_key_value("wall_loops", new ConfigOptionInt(6));
    mod->config.set_key_value("sparse_infill_density", new ConfigOptionPercent(45.0));

    ModelObject* dst = model.add_object();
    dst->name = "ObjectB";
    ModelVolume* dst_part = dst->add_volume(make_cube(30.0, 30.0, 30.0));
    dst_part->name = "PartB";
    dst->add_instance()->set_offset(Vec3d(80.0, 40.0, 15.0));

    REQUIRE(src->volumes.size() == 2);
    REQUIRE(dst->volumes.size() == 1);

    ModelVolume* copied = copy_volume_to_object(*src, 1, *dst, 0);
    REQUIRE(copied != nullptr);
    CHECK(src->volumes.size() == 2);
    CHECK(dst->volumes.size() == 2);
    CHECK(copied->id() != mod->id());
    CHECK(copied->config.id() != mod->config.id());
    CHECK(copied->type() == ModelVolumeType::PARAMETER_MODIFIER);
    CHECK(copied->name == "WallBoost");
    REQUIRE(copied->config.has("wall_loops"));
    CHECK(copied->config.opt_int("wall_loops") == 6);
    REQUIRE(copied->config.has("sparse_infill_density"));
    CHECK_THAT(copied->config.opt_float("sparse_infill_density"), Catch::Matchers::WithinAbs(45.0, 1e-5));

    // Copying a second time onto the same destination appends " - copy" on name collision.
    ModelVolume* copied2 = copy_volume_to_object(*src, 1, *dst, 0);
    REQUIRE(copied2 != nullptr);
    CHECK(copied2->name == "WallBoost - copy");
    CHECK(dst->volumes.size() == 3);
}

TEST_CASE("Cross-object volume copy rejects model parts and accepts modifiers, negatives, and support volumes", "[ObjectVolumeTransfer]")
{
    CHECK_FALSE(is_cross_object_copyable_volume_type(ModelVolumeType::MODEL_PART));
    CHECK(is_cross_object_copyable_volume_type(ModelVolumeType::PARAMETER_MODIFIER));
    CHECK(is_cross_object_copyable_volume_type(ModelVolumeType::NEGATIVE_VOLUME));
    CHECK(is_cross_object_copyable_volume_type(ModelVolumeType::SUPPORT_BLOCKER));
    CHECK(is_cross_object_copyable_volume_type(ModelVolumeType::SUPPORT_ENFORCER));
}

TEST_CASE("Assemble bakes per-object PrintRegion overrides onto parts and reports PrintObject conflicts", "[ObjectVolumeTransfer]")
{
    Model model;

    ModelObject* obj_a = model.add_object();
    obj_a->name = "A";
    ModelVolume* part_a = obj_a->add_volume(make_cube(20.0, 20.0, 20.0));
    obj_a->config.set_key_value("wall_loops", new ConfigOptionInt(3));
    obj_a->config.set_key_value("sparse_infill_density", new ConfigOptionPercent(20.0));
    obj_a->config.set_key_value("extruder", new ConfigOptionInt(1));
    obj_a->config.set_key_value("enable_support", new ConfigOptionBool(true));

    // Existing modifier on A keeps its own override without inheriting A's object-level wall_loops.
    ModelVolume* mod_a = obj_a->add_volume(make_cube(8.0, 8.0, 8.0), ModelVolumeType::PARAMETER_MODIFIER);
    mod_a->config.set_key_value("sparse_infill_density", new ConfigOptionPercent(80.0));

    ModelObject* obj_b = model.add_object();
    obj_b->name = "B";
    ModelVolume* part_b = obj_b->add_volume(make_cube(20.0, 20.0, 20.0));
    obj_b->config.set_key_value("wall_loops", new ConfigOptionInt(6));
    obj_b->config.set_key_value("extruder", new ConfigOptionInt(2));
    obj_b->config.set_key_value("enable_support", new ConfigOptionBool(false));

    ModelObject* assembly = model.add_object();
    AssembleConfigMergeResult merge_res;
    DynamicPrintConfig defaults;
    defaults.set_key_value("enable_support", new ConfigOptionBool(false));

    ModelVolume* new_part_a = assembly->add_volume(*part_a);
    new_part_a->config.assign_config(part_a->config);
    bake_object_region_overrides_into_volume(*new_part_a, obj_a->config);

    ModelVolume* new_mod_a = assembly->add_volume(*mod_a);
    new_mod_a->config.assign_config(mod_a->config);
    bake_object_region_overrides_into_volume(*new_mod_a, obj_a->config);

    ModelVolume* new_part_b = assembly->add_volume(*part_b);
    new_part_b->config.assign_config(part_b->config);
    bake_object_region_overrides_into_volume(*new_part_b, obj_b->config);

    merge_assemble_object_config(assembly->config, obj_a->config, &defaults, merge_res);
    merge_assemble_object_config(assembly->config, obj_b->config, &defaults, merge_res);

    // Per-object PrintRegion overrides and extruders survive on each part volume.
    CHECK(new_part_a->config.opt_int("wall_loops") == 3);
    CHECK(new_part_a->config.opt_int("extruder") == 1);
    CHECK_THAT(new_part_a->config.opt_float("sparse_infill_density"), Catch::Matchers::WithinAbs(20.0, 1e-5));

    CHECK(new_part_b->config.opt_int("wall_loops") == 6);
    CHECK(new_part_b->config.opt_int("extruder") == 2);
    CHECK_FALSE(new_part_b->config.has("sparse_infill_density"));

    // Modifier retains only its own override.
    CHECK_THAT(new_mod_a->config.opt_float("sparse_infill_density"), Catch::Matchers::WithinAbs(80.0, 1e-5));
    CHECK_FALSE(new_mod_a->config.has("wall_loops"));

    // PrintRegion keys are not leaked onto assembly object config; PrintObject conflict is reported.
    CHECK_FALSE(assembly->config.has("wall_loops"));
    CHECK_FALSE(assembly->config.has("sparse_infill_density"));
    REQUIRE(assembly->config.has("enable_support"));
    CHECK(assembly->config.get().opt_bool("enable_support") == true);
    REQUIRE(merge_res.conflicting_object_keys.size() == 1);
    CHECK(merge_res.conflicting_object_keys.front() == "enable_support");
}

TEST_CASE("Assemble merges layer ranges without dropping unique ranges and reports overlapping conflicts", "[ObjectVolumeTransfer]")
{
    t_layer_config_ranges dst;
    t_layer_config_ranges src_a;
    t_layer_config_ranges src_b;

    const t_layer_height_range r1{0.0, 5.0};
    const t_layer_height_range r2{10.0, 15.0};

    src_a[r1].set_key_value("layer_height", new ConfigOptionFloat(0.12f));
    src_b[r1].set_key_value("layer_height", new ConfigOptionFloat(0.24f));
    src_b[r1].set_key_value("wall_loops", new ConfigOptionInt(4));
    src_b[r2].set_key_value("layer_height", new ConfigOptionFloat(0.16f));

    AssembleConfigMergeResult res;
    merge_assemble_layer_ranges(dst, src_a, res);
    merge_assemble_layer_ranges(dst, src_b, res);

    REQUIRE(dst.count(r1) == 1);
    REQUIRE(dst.count(r2) == 1);
    CHECK_THAT(dst[r1].opt_float("layer_height"), Catch::Matchers::WithinAbs(0.12, 1e-5));
    CHECK(dst[r1].opt_int("wall_loops") == 4);
    CHECK_THAT(dst[r2].opt_float("layer_height"), Catch::Matchers::WithinAbs(0.16, 1e-5));
    REQUIRE(res.conflicting_layer_ranges.size() == 1);
}
