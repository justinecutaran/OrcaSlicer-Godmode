#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "catch2/matchers/catch_matchers.hpp"
#include "fff_print/test_helpers.hpp"
#include "slic3r/GUI/SequentialPrintClearance.hpp"

#include <libslic3r/libslic3r.h>
#include <libslic3r/Model.hpp>
#include <libslic3r/TriangleMesh.hpp>
#include <libslic3r/PrintConfig.hpp>
#include <libslic3r/Print.hpp>
#include <libslic3r/Polygon.hpp>
#include <libslic3r/ObjectID.hpp>
#include <cstddef>
#include <map>
#include <vector>
#include <utility>

using namespace Slic3r;
using namespace Slic3r::GUI;
using Catch::Matchers::WithinAbs;

namespace {

SequentialClearanceInstance instance(coord_t x, coord_t y, double height)
{
    return {height, BoundingBox(Point(x, y), Point(x + 5, y + 10)),
        Slic3r::Polygon{Point(x, y), Point(x + 5, y), Point(x + 5, y + 10), Point(x, y + 10)}};
}

} // namespace

TEST_CASE("Sequential clearance preserves model print order when objects move", "[SequentialClearance][Regression]")
{
    const coord_t last_y = GENERATE(-20, 20);
    std::vector<SequentialClearanceInstance> instances{instance(20, 0, 50.), instance(0, last_y, 50.)};
    const auto warnings = sequential_clearance_height_polygons(instances, 200., 30., 10.);

    REQUIRE(warnings.size() == 1);
    CHECK(warnings.front().first == instance(20, 0, 50.).hull_polygon);
    CHECK_THAT(warnings.front().second, WithinAbs(30., 1e-6));
}

TEST_CASE("Sequential clearance handles chains of overlapping Y ranges", "[SequentialClearance][Regression]")
{
    // A overlaps B, B overlaps C, but A does not overlap C. Combining X order
    // for overlaps with Y order otherwise formed the cycle B < A < C < B.
    std::vector<SequentialClearanceInstance> instances{
        instance(20, 0, 50.), instance(10, 8, 50.), instance(0, 16, 50.)};
    const auto warnings = sequential_clearance_height_polygons(instances, 200., 30., 10.);

    REQUIRE(warnings.size() == 2);
    CHECK(warnings[0].first == instance(20, 0, 50.).hull_polygon);
    CHECK(warnings[1].first == instance(10, 8, 50.).hull_polygon);
    CHECK_THAT(warnings[0].second, WithinAbs(10., 1e-6));
    CHECK_THAT(warnings[1].second, WithinAbs(10., 1e-6));
}

TEST_CASE("Sequential clearance applies rod height only to positive Y overlap", "[SequentialClearance]")
{
    const coord_t next_y = GENERATE(9, 10, 11);
    std::vector<SequentialClearanceInstance> instances{instance(0, 0, 50.), instance(20, next_y, 50.)};
    const auto warnings = sequential_clearance_height_polygons(instances, 200., 30., 10.);

    REQUIRE(warnings.size() == 1);
    CHECK(warnings.front().first == instances.front().hull_polygon);
    CHECK_THAT(warnings.front().second, WithinAbs(next_y < 10 ? 10. : 30., 1e-6));
}

TEST_CASE("Sequential clearance allows the last object up to printable height", "[SequentialClearance]")
{
    std::vector<SequentialClearanceInstance> instances;
    CHECK(sequential_clearance_height_polygons(instances, 200., 30., 10.).empty());

    instances.push_back(instance(0, 0, 200.));
    CHECK(sequential_clearance_height_polygons(instances, 200., 30., 10.).empty());

    instances.front().instance_height = 201.;
    const auto warnings = sequential_clearance_height_polygons(instances, 200., 30., 10.);
    REQUIRE(warnings.size() == 1);
    CHECK_THAT(warnings.front().second, WithinAbs(200., 1e-6));
}

TEST_CASE("Sequential clearance warns the same rotated copy as print validation", "[SequentialClearance][Regression]")
{
    constexpr double rod_height = 10.;
    constexpr double lid_height = 30.;
    constexpr double printable_height = 200.;
    Model model = Test::model("rotated copies", make_cube(10., 10., 50.));
    ModelObject* object = model.objects.front();
    object->instances.front()->set_offset(Vec3d(150., 80., 0.));
    ModelInstance* rotated = object->add_instance();
    rotated->set_offset(Vec3d(50., 80., 0.));
    rotated->set_rotation(Z, PI / 2.);

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({{"print_sequence", "by object"}, {"extruder_clearance_radius", 20.},
        {"extruder_clearance_height_to_lid", lid_height}, {"extruder_clearance_height_to_rod", rod_height},
        {"printable_height", printable_height}});
    Print print;
    print.auto_assign_extruders(object);
    print.apply(model, config);
    Polygons polygons;
    std::vector<std::pair<Slic3r::Polygon, float>> validation_warnings;
    Print::sequential_print_clearance_valid(print, &polygons, &validation_warnings);

    std::map<ObjectID, int> print_order;
    for (const PrintObject* print_object : print.objects())
        for (const PrintInstance& print_instance : print_object->instances())
            print_order.emplace(print_instance.model_instance->id(), print_instance.model_instance->arrange_order);

    std::vector<SequentialClearanceInstance> instances;
    for (size_t i = 0; i < object->instances.size(); ++i) {
        Slic3r::Polygon hull = object->convex_hull_2d(object->instances[i]->get_matrix());
        instances.push_back({object->get_instance_max_z(i), hull.bounding_box(), hull, object->instances[i]->id()});
    }
    const Slic3r::Polygon expected_warning = instances[1].hull_polygon;
    REQUIRE(validation_warnings.size() == 1);
    CHECK(validation_warnings.front().first.bounding_box().contains(instances[1].bounding_box.center()));
    CHECK_FALSE(validation_warnings.front().first.bounding_box().contains(instances[0].bounding_box.center()));

    sort_sequential_clearance_instances(instances.begin(), instances.end(), print_order);
    const auto warnings = sequential_clearance_height_polygons(instances, printable_height, lid_height, rod_height);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings.front().first == expected_warning);
    CHECK_THAT(warnings.front().second, WithinAbs(rod_height, 1e-6));
}

TEST_CASE("Sequential clearance keeps copy order when print order is unavailable", "[SequentialClearance]")
{
    std::vector<SequentialClearanceInstance> instances{instance(20, 0, 50.), instance(0, 0, 50.)};
    instances[0].instance_id = ObjectID(1);
    instances[1].instance_id = ObjectID(2);
    std::map<ObjectID, int> print_order{{ObjectID(1), 2}, {ObjectID(2), 1}};

    SECTION("No validation order") { print_order.clear(); }
    SECTION("New copy missing from print") { print_order.erase(ObjectID(2)); }
    SECTION("Copy has not been ordered") { print_order[ObjectID(2)] = 0; }
    SECTION("Copy has an invalid order") { print_order[ObjectID(2)] = -1; }

    sort_sequential_clearance_instances(instances.begin(), instances.end(), print_order);
    CHECK(instances[0].instance_id == ObjectID(1));
    CHECK(instances[1].instance_id == ObjectID(2));
}

TEST_CASE("Sequential clearance keeps object order when sorting copies", "[SequentialClearance]")
{
    std::vector<SequentialClearanceInstance> instances(4, instance(0, 0, 50.));
    for (size_t i = 0; i < instances.size(); ++i)
        instances[i].instance_id = ObjectID(instances.size() - i);
    const std::map<ObjectID, int> print_order{{ObjectID(1), 1}, {ObjectID(2), 2}, {ObjectID(3), 3}, {ObjectID(4), 4}};

    // The two objects were reordered in the model since the last validation.
    sort_sequential_clearance_instances(instances.begin(), instances.begin() + 2, print_order);
    sort_sequential_clearance_instances(instances.begin() + 2, instances.end(), print_order);
    CHECK(instances[0].instance_id == ObjectID(3));
    CHECK(instances[1].instance_id == ObjectID(4));
    CHECK(instances[2].instance_id == ObjectID(1));
    CHECK(instances[3].instance_id == ObjectID(2));
}

TEST_CASE("Dynamic sequential print order validation flags XY and order-dependent height conflicts", "[SequentialClearance]")
{
    auto make_item = [](int idx, const std::string &name, coord_t x, coord_t y, double h) {
        Slic3r::Polygon poly{ Point(x, y), Point(x + 10, y), Point(x + 10, y + 10), Point(x, y + 10) };
        return SequentialOrderCheckItem{ idx, name, h, poly.bounding_box(), poly };
    };

    SECTION("Short before tall is valid; tall before short triggers gantry rod conflict") {
        const auto short_item = make_item(0, "Short", 0, 0, 15.);
        const auto tall_item  = make_item(1, "Tall", 50, 0, 60.);

        const auto valid_res = validate_sequential_print_order({ short_item, tall_item }, 200., 40., 25.);
        CHECK(valid_res.valid);
        CHECK(valid_res.height_polygons.empty());

        const auto conflict_res = validate_sequential_print_order({ tall_item, short_item }, 200., 40., 25.);
        CHECK(!conflict_res.valid);
        CHECK(!conflict_res.is_xy_conflict);
        CHECK(conflict_res.is_rod_conflict);
        CHECK(conflict_res.first_issue_object == "Tall");
        CHECK(conflict_res.blocking_object == "Short");
        CHECK_THAT(conflict_res.allowed_height, WithinAbs(25., 1e-6));
        REQUIRE(conflict_res.height_polygons.size() == 1);
    }

    SECTION("Overlapping XY hulls trigger XY conflict") {
        const auto a = make_item(0, "A", 0, 0, 10.);
        const auto b = make_item(1, "B", 5, 0, 10.);
        const auto res = validate_sequential_print_order({ a, b }, 200., 40., 25.);
        CHECK(!res.valid);
        CHECK(res.is_xy_conflict);
        CHECK(res.first_issue_object == "A");
        CHECK(res.blocking_object == "B");
    }
}

TEST_CASE("Short L-shaped ByLayer assembly before nested tall assembly passes sequential clearance", "[SequentialClearance]")
{
    auto build_model = [](double flat_height, double tall_x, double tall_y, bool tall_first) {
        Model model;
        auto add_flats = [&]() {
            ModelObject *flats = model.add_object();
            flats->name = "Assembly 1 flats";
            // L-shaped multi-part assembly along the front and right edges of a 256x256 bed.
            TriangleMesh front_arm = make_cube(200., 50., flat_height);
            front_arm.translate(Vec3f(10.f, 10.f, 0.f));
            flats->add_volume(std::move(front_arm));

            TriangleMesh right_arm = make_cube(50., 160., flat_height);
            right_arm.translate(Vec3f(190.f, 60.f, 0.f));
            flats->add_volume(std::move(right_arm));

            flats->add_instance()->set_offset(Vec3d::Zero());
            flats->config.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByLayer));
            return flats;
        };
        auto add_talls = [&]() {
            ModelObject *talls = model.add_object();
            talls->name = "Assembly 2 talls";
            // Tall assembly tucked into the concave pocket of the L-shape, inside the global
            // convex hull of the L-shape and closer than extruder_clearance_radius (73 mm),
            // yet well outside MAX_OUTER_NOZZLE_DIAMETER (4 mm).
            TriangleMesh shell = make_cube(110., 80., 88.4);
            shell.translate(Vec3f(float(tall_x), float(tall_y), 0.f));
            talls->add_volume(std::move(shell));
            talls->add_instance()->set_offset(Vec3d::Zero());
            talls->config.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByLayer));
            return talls;
        };

        if (tall_first) {
            add_talls();
            add_flats();
        } else {
            add_flats();
            add_talls();
        }
        for (size_t i = 0; i < model.objects.size(); ++i)
            model.objects[i]->instances.front()->arrange_order = int(i + 1);
        return model;
    };

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "print_sequence",                   "by object" },
        { "printable_area",                   "0x0,256x0,256x256,0x256" },
        { "printable_height",                 256. },
        { "extruder_clearance_radius",        73. },
        { "extruder_clearance_height_to_rod", 25. },
        { "extruder_clearance_height_to_lid", 256. },
        { "nozzle_height",                    4.76 },
        { "skirt_loops",                      0 },
    });

    SECTION("Flats below nozzle_height printed before nested tall assembly are printable") {
        Model model = build_model(/*flat_height=*/2.5, /*tall_x=*/55., /*tall_y=*/80., /*tall_first=*/false);
        Print print;
        for (ModelObject *mo : model.objects)
            print.auto_assign_extruders(mo);
        print.apply(model, config);

        Polygons collisions;
        std::vector<std::pair<Slic3r::Polygon, float>> height_warnings;
        const StringObjectException err = Print::sequential_print_clearance_valid(print, &collisions, &height_warnings);
        INFO(err.string);
        CHECK(err.string.empty());
        CHECK(collisions.empty());
        CHECK(height_warnings.empty());
    }

    SECTION("Reversing order to print tall assembly before nested flats is rejected") {
        Model model = build_model(/*flat_height=*/2.5, /*tall_x=*/55., /*tall_y=*/80., /*tall_first=*/true);
        Print print;
        for (ModelObject *mo : model.objects)
            print.auto_assign_extruders(mo);
        print.apply(model, config);

        Polygons collisions;
        std::vector<std::pair<Slic3r::Polygon, float>> height_warnings;
        const StringObjectException err = Print::sequential_print_clearance_valid(print, &collisions, &height_warnings);
        CHECK_FALSE(err.string.empty());
        CHECK_FALSE(collisions.empty());
        CHECK_FALSE(height_warnings.empty());
    }

    SECTION("Flats taller than nozzle_height still require full toolhead clearance") {
        Model model = build_model(/*flat_height=*/10.0, /*tall_x=*/55., /*tall_y=*/80., /*tall_first=*/false);
        Print print;
        for (ModelObject *mo : model.objects)
            print.auto_assign_extruders(mo);
        print.apply(model, config);

        Polygons collisions;
        const StringObjectException err = Print::sequential_print_clearance_valid(print, &collisions, nullptr);
        CHECK_FALSE(err.string.empty());
        CHECK_FALSE(collisions.empty());
    }

    SECTION("Nested tall assembly within nozzle cone diameter of short flats is rejected") {
        // Front arm ends at y=60; placing tall at y=62 leaves only 2 mm (< 3.8 mm nozzle clearance).
        Model model = build_model(/*flat_height=*/2.5, /*tall_x=*/55., /*tall_y=*/62., /*tall_first=*/false);
        Print print;
        for (ModelObject *mo : model.objects)
            print.auto_assign_extruders(mo);
        print.apply(model, config);

        Polygons collisions;
        const StringObjectException err = Print::sequential_print_clearance_valid(print, &collisions, nullptr);
        CHECK_FALSE(err.string.empty());
        CHECK_FALSE(collisions.empty());
    }
}

TEST_CASE("Dynamic sequential order validation supports tiered hulls and shared groups", "[SequentialClearance]")
{
    auto rect = [](double x0, double y0, double x1, double y1) {
        return Slic3r::Polygon{
            Point(scale_(x0), scale_(y0)),
            Point(scale_(x1), scale_(y0)),
            Point(scale_(x1), scale_(y1)),
            Point(scale_(x0), scale_(y1))
        };
    };

    const Polygons flat_raw{ rect(10, 10, 210, 60), rect(190, 60, 240, 220) };
    const Polygons tall_raw{ rect(55, 80, 165, 160) };
    const float short_half = float(scale_(1.9));
    const float full_half  = float(scale_(36.4));

    SequentialOrderCheckItem flats;
    flats.object_idx           = 0;
    flats.name                 = "Assembly 1 flats";
    flats.instance_height      = 2.5;
    flats.group_id             = 0;
    flats.short_hulls          = union_(offset(flat_raw, short_half, jtRound, scale_(0.1)));
    flats.full_hulls           = union_(offset(flat_raw, full_half, jtRound, scale_(0.1)));
    flats.obstacle_short_hulls = flats.short_hulls;
    flats.raw_bounding_box     = get_extents(flat_raw);
    flats.rod_y_inflate        = coord_t(full_half);

    SequentialOrderCheckItem talls;
    talls.object_idx           = 1;
    talls.name                 = "Assembly 2 talls";
    talls.instance_height      = 88.4;
    talls.group_id             = 1;
    talls.short_hulls          = union_(offset(tall_raw, short_half, jtRound, scale_(0.1)));
    talls.full_hulls           = union_(offset(tall_raw, full_half, jtRound, scale_(0.1)));
    talls.obstacle_full_hulls  = talls.full_hulls;
    talls.raw_bounding_box     = get_extents(tall_raw);
    talls.rod_y_inflate        = coord_t(full_half);

    SECTION("Short L-shaped group before nested tall group is valid") {
        const auto res = validate_sequential_print_order({ flats, talls }, 256., 256., 25.);
        CHECK(res.valid);
        CHECK_FALSE(res.is_xy_conflict);
        CHECK(res.height_polygons.empty());
    }

    SECTION("Tall group before nested short L-shaped group triggers XY conflict") {
        flats.group_id = 1;
        talls.group_id = 0;
        const auto res = validate_sequential_print_order({ talls, flats }, 256., 256., 25.);
        CHECK_FALSE(res.valid);
        CHECK(res.is_xy_conflict);
        CHECK(res.first_issue_object == "Assembly 2 talls");
        CHECK(res.blocking_object == "Assembly 1 flats");
    }

    SECTION("Items sharing a ByLayer group do not conflict with each other") {
        talls.group_id = 0;
        const auto res = validate_sequential_print_order({ flats, talls }, 256., 256., 25.);
        CHECK(res.valid);
        CHECK_FALSE(res.is_xy_conflict);
    }
}

