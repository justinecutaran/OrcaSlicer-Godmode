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
