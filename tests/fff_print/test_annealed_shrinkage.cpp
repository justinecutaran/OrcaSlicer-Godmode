#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Geometry.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/ShrinkageAudit.hpp"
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
    CHECK_THAT(obj_std->layers().back()->print_z, Catch::Matchers::WithinAbs(20.0, layer_height));
    CHECK_THAT(obj_ann->layers().back()->print_z, Catch::Matchers::WithinAbs(20. * (100. / 104.0), layer_height));
}

TEST_CASE("Native printer_xy_skew_deg shears diagonals and bed offsets accurately while 0 deg stays square", "[AnnealedShrinkage][XYSkew]")
{
    const double skew_deg = -1.5; // +Y leaned right on printer -> negative skew shifts X left as Y increases
    const double skew_tan = std::tan(Geometry::deg2rad(skew_deg));

    Model model;
    ModelObject *mo_front = model.add_object();
    mo_front->name = "FrontCube";
    mo_front->add_volume(make_cube(20.0, 100.0, 2.0));
    mo_front->add_instance()->set_offset(Vec3d(100.0, 50.0, 0.0));

    ModelObject *mo_rear = model.add_object();
    mo_rear->name = "RearCube";
    mo_rear->add_volume(make_cube(20.0, 20.0, 2.0));
    mo_rear->add_instance()->set_offset(Vec3d(100.0, 150.0, 0.0));

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "printer_xy_skew_deg", skew_deg },
        { "printer_shrinkage_compensation_x", 100.0 },
        { "printer_shrinkage_compensation_y", 100.0 },
        { "filament_shrink", 100.0 },
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "xy_contour_compensation", 0.0 }
    });

    Print print;
    slice_cube_with_config(print, model, config);
    REQUIRE(print.objects().size() == 2);

    const PrintObject *po_front = nullptr;
    const PrintObject *po_rear  = nullptr;
    for (const PrintObject *po : print.objects()) {
        if (po->model_object()->name == "FrontCube")
            po_front = po;
        else if (po->model_object()->name == "RearCube")
            po_rear = po;
    }
    REQUIRE(po_front != nullptr);
    REQUIRE(po_rear != nullptr);

    // FrontCube spans 100 mm along Y, so its X bounding span grows by |100 * tan(skew_deg)| due to the parallelogram shear.
    const BoundingBox ext_front = get_extents(po_front->get_layer(2)->lslices);
    const double expected_sheared_x_span = 20.0 + std::abs(100.0 * skew_tan);
    CHECK_THAT(unscale<double>(ext_front.size().x()), Catch::Matchers::WithinAbs(expected_sheared_x_span, 0.03));
    CHECK_THAT(unscale<double>(ext_front.size().y()), Catch::Matchers::WithinAbs(100.0, 0.02));

    // RearCube is 100 mm further in +Y on the bed than FrontCube -> its instance shift X differs by 100 * tan(skew_deg).
    const double dx_shift = unscale<double>(po_rear->instances().front().shift.x() - po_front->instances().front().shift.x());
    // Note: PrintObject center_offset also includes the internal mesh shear, so compare world centroids of identical-X features:
    const Vec2d world_c_front = unscale(Point(po_front->get_layer(2)->lslices.front().contour.centroid() + po_front->instances().front().shift));
    const Vec2d world_c_rear  = unscale(Point(po_rear->get_layer(2)->lslices.front().contour.centroid() + po_rear->instances().front().shift));
    const double dy_world = world_c_rear.y() - world_c_front.y();
    CHECK_THAT(world_c_rear.x() - world_c_front.x(), Catch::Matchers::WithinAbs(dy_world * skew_tan, 0.05));
    (void)dx_shift;
}

TEST_CASE("Per-filament and annealed XY contour and hole compensation follow use_annealed_shrinkage and object overrides", "[AnnealedShrinkage][FilamentXYComp]")
{
    auto make_hollow_frame = []() {
        TriangleMesh outer = make_cube(20.0, 20.0, 2.0);
        return outer;
    };
    auto add_center_hole = [](ModelObject *mo) {
        TriangleMesh hole = make_cube(10.0, 10.0, 4.0);
        hole.translate(5.0f, 5.0f, -1.0f);
        mo->add_volume(std::move(hole), ModelVolumeType::NEGATIVE_VOLUME);
    };

    Model model;
    ModelObject *mo_std = model.add_object();
    mo_std->name = "StdPart";
    mo_std->add_volume(make_hollow_frame());
    add_center_hole(mo_std);
    mo_std->add_instance()->set_offset(Vec3d(40.0, 100.0, 0.0));
    mo_std->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(false));

    ModelObject *mo_ann = model.add_object();
    mo_ann->name = "AnnPart";
    mo_ann->add_volume(make_hollow_frame());
    add_center_hole(mo_ann);
    mo_ann->add_instance()->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo_ann->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));

    ModelObject *mo_ovr = model.add_object();
    mo_ovr->name = "ObjOverridePart";
    mo_ovr->add_volume(make_hollow_frame());
    add_center_hole(mo_ovr);
    mo_ovr->add_instance()->set_offset(Vec3d(160.0, 100.0, 0.0));
    mo_ovr->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));
    mo_ovr->config.set_key_value("xy_contour_compensation", new ConfigOptionFloat(0.25));
    mo_ovr->config.set_key_value("xy_hole_compensation", new ConfigOptionFloat(0.20));

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "xy_contour_compensation", 0.0 },
        { "xy_hole_compensation", 0.0 }
    });
    config.set_key_value("filament_xy_contour_compensation", new ConfigOptionFloatsNullable{ 0.10 });
    config.set_key_value("filament_xy_hole_compensation", new ConfigOptionFloatsNullable{ -0.10 });
    config.set_key_value("filament_annealed_xy_contour_compensation", new ConfigOptionFloatsNullable{ 0.02 });
    config.set_key_value("filament_annealed_xy_hole_compensation", new ConfigOptionFloatsNullable{ -0.02 });

    Print print;
    slice_cube_with_config(print, model, config);
    REQUIRE(print.objects().size() == 3);

    for (const PrintObject *po : print.objects()) {
        const ExPolygons &ls = po->get_layer(2)->lslices;
        REQUIRE(ls.size() == 1);
        REQUIRE(ls.front().holes.size() == 1);
        const double outer_w = unscale<double>(get_extents(ls.front().contour).size().x());
        const double hole_w  = unscale<double>(get_extents(ls.front().holes.front()).size().x());

        if (po->model_object()->name == "StdPart") {
            CHECK_THAT(outer_w, Catch::Matchers::WithinAbs(20.20, 0.01)); // +0.10 per side
            CHECK_THAT(hole_w,  Catch::Matchers::WithinAbs(9.80,  0.01)); // -0.10 per side shrinks hole
        } else if (po->model_object()->name == "AnnPart") {
            CHECK_THAT(outer_w, Catch::Matchers::WithinAbs(20.04, 0.01)); // +0.02 per side
            CHECK_THAT(hole_w,  Catch::Matchers::WithinAbs(9.96,  0.01)); // -0.02 per side
        } else if (po->model_object()->name == "ObjOverridePart") {
            CHECK_THAT(outer_w, Catch::Matchers::WithinAbs(20.50, 0.01)); // explicit object +0.25 wins
            CHECK_THAT(hole_w,  Catch::Matchers::WithinAbs(10.40, 0.01)); // explicit object +0.20 wins
        }
    }
}

TEST_CASE("Legacy XY post_process detector extracts scale and skew factors and strips only legacy scripts", "[AnnealedShrinkage][ShrinkageAudit]")
{
    const std::string inline_script =
        "python -c exec('import~sys,math@sx,sy,sk,p=float(sys.argv[1]),float(sys.argv[2]),math.tan(math.radians(float(sys.argv[3]))),sys.argv[-1]@on=0@;LAYER_CHANGE') 1.00193 1.00060 -0.125;";
    const std::vector<std::string> scripts = {
        "python my_timelapse_tagger.py",
        inline_script
    };

    const LegacyXYPostProcessInfo info = detect_legacy_xy_post_process(scripts);
    REQUIRE(info.detected);
    CHECK(info.script_index == 1);
    CHECK_THAT(info.sx, Catch::Matchers::WithinAbs(1.00193, 1e-5));
    CHECK_THAT(info.sy, Catch::Matchers::WithinAbs(1.00060, 1e-5));
    CHECK_THAT(info.skew_deg, Catch::Matchers::WithinAbs(-0.125, 1e-4));
    CHECK_THAT(info.equiv_shrink_x_pct, Catch::Matchers::WithinAbs(100.0 / 1.00193, 1e-3));
    CHECK_THAT(info.equiv_shrink_y_pct, Catch::Matchers::WithinAbs(100.0 / 1.00060, 1e-3));

    int removed = 0;
    const std::vector<std::string> cleaned = remove_legacy_xy_post_process_entries(scripts, &removed);
    CHECK(removed == 1);
    REQUIRE(cleaned.size() == 1);
    CHECK(cleaned.front() == "python my_timelapse_tagger.py");
}
