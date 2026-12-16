#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Geometry.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "test_helpers.hpp"

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

TriangleMesh make_test_cube(double side)
{
    TriangleMesh m = make_cube(side, side, side);
    m.translate(Vec3f(100.f, 100.f, 0.f));
    return m;
}

void slice_cube_with_config(Print &print, Model &model, const DynamicPrintConfig &config)
{
    print.apply(model, config);
    print.process();
}

} // namespace

TEST_CASE("Annealed shrinkage defaults to disabled and preserves standard shrinkage", "[AnnealedShrinkage]")
{
    const double std_x = 99.5;
    const double std_y = 99.0;
    const double std_z = 98.0;
    const double layer_height = 0.2;

    Model model;
    Print print;
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "filament_shrink", 100. },
        { "filament_shrinkage_compensation_x", std_x },
        { "filament_shrinkage_compensation_y", std_y },
        { "filament_shrinkage_compensation_z", std_z },
        { "filament_annealed_shrinkage_compensation_x", 95.0 },
        { "filament_annealed_shrinkage_compensation_y", 94.0 },
        { "filament_annealed_shrinkage_compensation_z", 104.0 },
        { "printer_shrinkage_compensation_x", 100. },
        { "printer_shrinkage_compensation_y", 100. },
        { "layer_height", layer_height },
        { "initial_layer_print_height", layer_height },
        { "precise_z_height", false },
        { "raft_layers", 0 },
        { "xy_contour_compensation", 0. },
    });

    REQUIRE_FALSE(config.opt_bool("use_annealed_shrinkage"));

    ModelObject *mo = model.add_object();
    mo->add_volume(make_test_cube(20.0));
    mo->add_instance()->set_offset(Vec3d::Zero());

    slice_cube_with_config(print, model, config);

    const PrintObject &object = *print.objects().front();
    const Layer &middle = *object.get_layer(int(object.layer_count() / 2));
    const BoundingBox extents = get_extents(middle.lslices);

    CHECK_THAT(unscale<double>(extents.size().x()), Catch::Matchers::WithinAbs(20. * (100. / std_x), 0.02));
    CHECK_THAT(unscale<double>(extents.size().y()), Catch::Matchers::WithinAbs(20. * (100. / std_y), 0.02));
    CHECK_THAT(object.layers().back()->print_z, Catch::Matchers::WithinAbs(20. * (100. / std_z), layer_height));
}

TEST_CASE("Enabling annealed shrinkage overrides standard X/Y/Z and multiplies with printer mechanical X/Y", "[AnnealedShrinkage]")
{
    const double ann_x = 98.5;
    const double ann_y = 99.0;
    const double ann_z = 102.5; // Annealing Z expansion (>100% shrinks printed Z height)
    const double prn_x = 99.2;
    const double prn_y = 99.6;
    const double layer_height = 0.2;

    Model model;
    Print print;
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "use_annealed_shrinkage", true },
        { "filament_shrink", 95.0 },
        { "filament_shrinkage_compensation_x", 96.0 },
        { "filament_shrinkage_compensation_y", 97.0 },
        { "filament_shrinkage_compensation_z", 94.0 },
        { "filament_annealed_shrinkage_compensation_x", ann_x },
        { "filament_annealed_shrinkage_compensation_y", ann_y },
        { "filament_annealed_shrinkage_compensation_z", ann_z },
        { "printer_shrinkage_compensation_x", prn_x },
        { "printer_shrinkage_compensation_y", prn_y },
        { "layer_height", layer_height },
        { "initial_layer_print_height", layer_height },
        { "precise_z_height", false },
        { "raft_layers", 0 },
        { "xy_contour_compensation", 0. },
    });

    ModelObject *mo = model.add_object();
    mo->add_volume(make_test_cube(20.0));
    mo->add_instance()->set_offset(Vec3d::Zero());

    slice_cube_with_config(print, model, config);

    const PrintObject &object = *print.objects().front();
    const Layer &middle = *object.get_layer(int(object.layer_count() / 2));
    const BoundingBox extents = get_extents(middle.lslices);

    const double expected_x = 20. * (100. / ann_x) * (100. / prn_x);
    const double expected_y = 20. * (100. / ann_y) * (100. / prn_y);
    const double expected_z = 20. * (100. / ann_z);

    CHECK_THAT(unscale<double>(extents.size().x()), Catch::Matchers::WithinAbs(expected_x, 0.02));
    CHECK_THAT(unscale<double>(extents.size().y()), Catch::Matchers::WithinAbs(expected_y, 0.02));
    CHECK_THAT(object.layers().back()->print_z, Catch::Matchers::WithinAbs(expected_z, layer_height));
    CHECK(object.layers().back()->print_z < 20.0);
}

TEST_CASE("Annealed shrinkage treats 100% as a literal axis value without falling back to standard shrinkage", "[AnnealedShrinkage]")
{
    const double layer_height = 0.2;

    Model model;
    Print print;
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "use_annealed_shrinkage", true },
        { "filament_shrink", 95.0 },
        { "filament_shrinkage_compensation_x", 96.0 },
        { "filament_shrinkage_compensation_y", 96.0 },
        { "filament_shrinkage_compensation_z", 96.0 },
        { "filament_annealed_shrinkage_compensation_x", 100.0 },
        { "filament_annealed_shrinkage_compensation_y", 98.0 },
        { "filament_annealed_shrinkage_compensation_z", 100.0 },
        { "printer_shrinkage_compensation_x", 100.0 },
        { "printer_shrinkage_compensation_y", 100.0 },
        { "layer_height", layer_height },
        { "initial_layer_print_height", layer_height },
        { "precise_z_height", false },
        { "raft_layers", 0 },
        { "xy_contour_compensation", 0. },
    });

    ModelObject *mo = model.add_object();
    mo->add_volume(make_test_cube(20.0));
    mo->add_instance()->set_offset(Vec3d::Zero());

    slice_cube_with_config(print, model, config);

    const PrintObject &object = *print.objects().front();
    const Layer &middle = *object.get_layer(int(object.layer_count() / 2));
    const BoundingBox extents = get_extents(middle.lslices);

    CHECK_THAT(unscale<double>(extents.size().x()), Catch::Matchers::WithinAbs(20.0, 0.02));
    CHECK_THAT(unscale<double>(extents.size().y()), Catch::Matchers::WithinAbs(20. * (100. / 98.0), 0.02));
    CHECK_THAT(object.layers().back()->print_z, Catch::Matchers::WithinAbs(20.0, layer_height));
}

TEST_CASE("Toggling use_annealed_shrinkage re-slices an existing Print with the updated compensation", "[AnnealedShrinkage]")
{
    const double layer_height = 0.2;

    Model model;
    ModelObject *mo = model.add_object();
    mo->add_volume(make_test_cube(20.0));
    mo->add_instance()->set_offset(Vec3d::Zero());

    Print print;
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "use_annealed_shrinkage", false },
        { "filament_shrink", 100.0 },
        { "filament_shrinkage_compensation_x", 99.0 },
        { "filament_shrinkage_compensation_y", 99.0 },
        { "filament_shrinkage_compensation_z", 100.0 },
        { "filament_annealed_shrinkage_compensation_x", 96.0 },
        { "filament_annealed_shrinkage_compensation_y", 97.0 },
        { "filament_annealed_shrinkage_compensation_z", 103.0 },
        { "layer_height", layer_height },
        { "initial_layer_print_height", layer_height },
        { "precise_z_height", false },
        { "raft_layers", 0 },
        { "xy_contour_compensation", 0. },
    });

    slice_cube_with_config(print, model, config);
    {
        const PrintObject &obj = *print.objects().front();
        const BoundingBox ext = get_extents(obj.get_layer(int(obj.layer_count() / 2))->lslices);
        CHECK_THAT(unscale<double>(ext.size().x()), Catch::Matchers::WithinAbs(20. * (100. / 99.0), 0.02));
        CHECK_THAT(obj.layers().back()->print_z, Catch::Matchers::WithinAbs(20.0, layer_height));
    }

    config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));
    slice_cube_with_config(print, model, config);
    {
        const PrintObject &obj = *print.objects().front();
        const BoundingBox ext = get_extents(obj.get_layer(int(obj.layer_count() / 2))->lslices);
        CHECK_THAT(unscale<double>(ext.size().x()), Catch::Matchers::WithinAbs(20. * (100. / 96.0), 0.02));
        CHECK_THAT(unscale<double>(ext.size().y()), Catch::Matchers::WithinAbs(20. * (100. / 97.0), 0.02));
        CHECK_THAT(obj.layers().back()->print_z, Catch::Matchers::WithinAbs(20. * (100. / 103.0), layer_height));
    }
}

TEST_CASE("Multi-filament uniformity checks annealed shrinkage values when annealed mode is enabled", "[AnnealedShrinkage]")
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->add_volume(make_test_cube(20.0));
    mo->add_instance()->set_offset(Vec3d::Zero());

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));
    // Standard shrinkages differ across extruders, but annealed shrinkages match -> annealed compensation applies.
    config.set_key_value("filament_shrinkage_compensation_x", new ConfigOptionPercents{ 99.0, 98.0 });
    config.set_key_value("filament_shrinkage_compensation_y", new ConfigOptionPercents{ 99.0, 98.0 });
    config.set_key_value("filament_shrinkage_compensation_z", new ConfigOptionPercents{ 100.0, 99.0 });
    config.set_key_value("filament_annealed_shrinkage_compensation_x", new ConfigOptionPercents{ 97.0, 97.0 });
    config.set_key_value("filament_annealed_shrinkage_compensation_y", new ConfigOptionPercents{ 98.0, 98.0 });
    config.set_key_value("filament_annealed_shrinkage_compensation_z", new ConfigOptionPercents{ 102.0, 102.0 });
    config.set_key_value("printer_shrinkage_compensation_x", new ConfigOptionPercent(99.5));
    config.set_key_value("printer_shrinkage_compensation_y", new ConfigOptionPercent(99.5));

    Print print;
    print.apply(model, config);
    const Vec3d comp = print.shrinkage_compensation_for_object(print.objects().front()->config());
    CHECK_THAT(comp.x(), Catch::Matchers::WithinAbs((100. / 99.5) * (100. / 97.0), 1e-6));
    CHECK_THAT(comp.y(), Catch::Matchers::WithinAbs((100. / 99.5) * (100. / 98.0), 1e-6));
    CHECK_THAT(comp.z(), Catch::Matchers::WithinAbs(100. / 102.0, 1e-6));
}

TEST_CASE("Mixed plate slices un-annealed and annealed objects independently via per-object override", "[AnnealedShrinkage]")
{
    const double layer_height = 0.2;

    Model model;
    ModelObject *mo_std = model.add_object();
    mo_std->name = "UnannealedCube";
    mo_std->add_volume(make_test_cube(20.0));
    mo_std->add_instance()->set_offset(Vec3d(-30.0, 0.0, 0.0));
    mo_std->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(false));

    ModelObject *mo_ann = model.add_object();
    mo_ann->name = "AnnealedCube";
    mo_ann->add_volume(make_test_cube(20.0));
    mo_ann->add_instance()->set_offset(Vec3d(30.0, 0.0, 0.0));
    mo_ann->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "use_annealed_shrinkage", false },
        { "filament_shrink", 100.0 },
        { "filament_shrinkage_compensation_x", 99.5 },
        { "filament_shrinkage_compensation_y", 99.0 },
        { "filament_shrinkage_compensation_z", 100.0 },
        { "filament_annealed_shrinkage_compensation_x", 96.0 },
        { "filament_annealed_shrinkage_compensation_y", 97.0 },
        { "filament_annealed_shrinkage_compensation_z", 104.0 },
        { "printer_shrinkage_compensation_x", 100.0 },
        { "printer_shrinkage_compensation_y", 100.0 },
        { "layer_height", layer_height },
        { "initial_layer_print_height", layer_height },
        { "precise_z_height", false },
        { "raft_layers", 0 },
        { "xy_contour_compensation", 0. },
    });

    Print print;
    slice_cube_with_config(print, model, config);
    REQUIRE(print.objects().size() == 2);

    const PrintObject *obj_std = nullptr;
    const PrintObject *obj_ann = nullptr;
    for (const PrintObject *po : print.objects()) {
        if (po->model_object()->name == "UnannealedCube")
            obj_std = po;
        else if (po->model_object()->name == "AnnealedCube")
            obj_ann = po;
    }
    REQUIRE(obj_std != nullptr);
    REQUIRE(obj_ann != nullptr);

    const BoundingBox ext_std = get_extents(obj_std->get_layer(int(obj_std->layer_count() / 2))->lslices);
    const BoundingBox ext_ann = get_extents(obj_ann->get_layer(int(obj_ann->layer_count() / 2))->lslices);

    CHECK_THAT(unscale<double>(ext_std.size().x()), Catch::Matchers::WithinAbs(20. * (100. / 99.5), 0.02));
    CHECK_THAT(unscale<double>(ext_std.size().y()), Catch::Matchers::WithinAbs(20. * (100. / 99.0), 0.02));
    CHECK_THAT(obj_std->layers().back()->print_z, Catch::Matchers::WithinAbs(20.0, layer_height));

    CHECK_THAT(unscale<double>(ext_ann.size().x()), Catch::Matchers::WithinAbs(20. * (100. / 96.0), 0.02));
    CHECK_THAT(unscale<double>(ext_ann.size().y()), Catch::Matchers::WithinAbs(20. * (100. / 97.0), 0.02));
    CHECK_THAT(obj_ann->layers().back()->print_z, Catch::Matchers::WithinAbs(20. * (100. / 104.0), layer_height));
}
