#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Geometry.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/SmallHoleCompensation.hpp"
#include "test_helpers.hpp"

#include <cmath>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

Polygon make_circle_poly_for_test(double diam_mm, int segs = 96)
{
    const double r = 0.5 * diam_mm;
    Polygon p;
    p.points.reserve(segs);
    for (int i = 0; i < segs; ++i) {
        const double a = (2.0 * PI * double(i)) / double(segs);
        p.points.emplace_back(scale_(r * std::cos(a)), scale_(r * std::sin(a)));
    }
    p.make_clockwise();
    return p;
}

} // namespace

TEST_CASE("Effective hole diameter is rotation-invariant on circles, hexagons, squares, and angled slots", "[SmallHoleCompensation]")
{
    const Polygon circ_3mm = make_circle_poly_for_test(3.0);
    CHECK_THAT(effective_hole_diameter_mm(circ_3mm), Catch::Matchers::WithinAbs(3.0, 0.02));

    // Regular hexagon with 5.50 mm across-flats (M3 nut trap)
    const double af = 5.50;
    const double rc = af / std::sqrt(3.0);
    Polygon hex;
    for (int i = 0; i < 6; ++i) {
        const double a = (PI / 6.0) + (PI / 3.0) * double(i);
        hex.points.emplace_back(scale_(rc * std::cos(a)), scale_(rc * std::sin(a)));
    }
    hex.make_clockwise();
    CHECK_THAT(effective_hole_diameter_mm(hex), Catch::Matchers::WithinAbs(af, 0.02));

    // Elongated stadium slot: width 3.20 mm, center-to-center length 20.0 mm, rotated by 37 degrees!
    Polygon slot_rect({
        Point(scale_(-10.0), scale_(-1.60)),
        Point(scale_(+10.0), scale_(-1.60)),
        Point(scale_(+10.0), scale_(+1.60)),
        Point(scale_(-10.0), scale_(+1.60))
    });
    Polygon cap_l = make_circle_poly_for_test(3.20);
    cap_l.make_counter_clockwise();
    cap_l.translate(Point(scale_(-10.0), scale_(0.0)));
    Polygon cap_r = make_circle_poly_for_test(3.20);
    cap_r.make_counter_clockwise();
    cap_r.translate(Point(scale_(+10.0), scale_(0.0)));
    Polygons slot_polys = union_(Polygons{ slot_rect, cap_l, cap_r });
    REQUIRE_FALSE(slot_polys.empty());
    Polygon slot = slot_polys.front();
    slot.rotate(Geometry::deg2rad(37.0));
    slot.make_clockwise();
    CHECK_THAT(effective_hole_diameter_mm(slot), Catch::Matchers::WithinAbs(3.20, 0.08));
}

TEST_CASE("Weighted least-squares small-hole curve fit recovers exact base hole and boost", "[SmallHoleCompensation]")
{
    const double d_min       = 2.0;
    const double d_max       = 12.0;
    const double prev_base   = -0.02;
    const double prev_boost  = 0.00;
    const double extra_base  = +0.015; // needed base shift
    const double extra_boost = +0.085; // needed small-hole boost

    std::vector<HoleFitObservation> obs;
    for (double d : { 2.0, 3.2, 5.3, 8.4, 16.0, 22.0 }) {
        const double f      = small_hole_taper_weight(d, d_min, d_max);
        const double rad_in = extra_base + extra_boost * f;
        // Printed hole shrunk radially by rad_in -> measured diameter = d - 2 * rad_in
        obs.push_back({ d, d - 2.0 * rad_in, 1.0 });
    }

    const SmallHoleCurveFitResult fit = fit_small_hole_compensation_curve(obs, d_min, d_max, prev_base, prev_boost);
    REQUIRE(fit.valid);
    CHECK_THAT(fit.new_xy_hole_compensation_mm, Catch::Matchers::WithinAbs(prev_base + extra_base, 1e-5));
    CHECK_THAT(fit.new_small_hole_boost_mm, Catch::Matchers::WithinAbs(prev_boost + extra_boost, 1e-5));
    CHECK_THAT(fit.rmse_mm, Catch::Matchers::WithinAbs(0.0, 1e-6));
}

TEST_CASE("Radius-dependent small-hole compensation enlarges M3 holes while leaving 608 bearing bores at base hole comp", "[SmallHoleCompensation]")
{
    auto build_multi_hole_object = [](Model &model, const std::string &name, double x_off) -> ModelObject * {
        ModelObject *mo = model.add_object();
        mo->name = name;
        mo->add_volume(make_cube(60.0, 36.0, 2.0));

        // 3.0 mm M3 hole at (10, 18), 6.0 mm M6 hole at (22, 18), 22.0 mm 608 bore at (44, 18)
        auto cut_hole = [&](double cx, double cy, double diam) {
            TriangleMesh cyl = make_cylinder(0.5 * diam, 4.0, (2.0 * PI) / 96.0);
            cyl.translate(float(cx), float(cy), -1.0f);
            mo->add_volume(std::move(cyl), ModelVolumeType::NEGATIVE_VOLUME);
        };
        cut_hole(10.0, 18.0, 3.0);
        cut_hole(22.0, 18.0, 6.0);
        cut_hole(44.0, 18.0, 22.0);
        mo->add_instance()->set_offset(Vec3d(x_off, 100.0, 0.0));
        return mo;
    };

    Model model;
    ModelObject *mo_std = build_multi_hole_object(model, "StdPlate", 60.0);
    mo_std->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(false));

    ModelObject *mo_ann = build_multi_hole_object(model, "AnnPlate", 140.0);
    mo_ann->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "layer_height",               0.2 },
        { "initial_layer_print_height", 0.2 },
        { "small_hole_min_diameter",    2.0 },
        { "small_hole_max_diameter",   12.0 }
    });
    config.set_key_value("filament_xy_hole_compensation", new ConfigOptionFloatsNullable{ -0.03 });
    config.set_key_value("filament_small_hole_boost", new ConfigOptionFloatsNullable{ 0.10 });
    config.set_key_value("filament_annealed_xy_hole_compensation", new ConfigOptionFloatsNullable{ -0.01 });
    config.set_key_value("filament_annealed_small_hole_boost", new ConfigOptionFloatsNullable{ 0.16 });

    Print print;
    print.apply(model, config);
    print.process();
    REQUIRE(print.objects().size() == 2);

    for (const PrintObject *po : print.objects()) {
        const ExPolygons &ls = po->get_layer(2)->lslices;
        REQUIRE(ls.size() == 1);
        REQUIRE(ls.front().holes.size() == 3);

        const bool is_ann    = (po->model_object()->name == "AnnPlate");
        const double base_h  = is_ann ? -0.01 : -0.03;
        const double boost_h = is_ann ?  0.16 :  0.10;

        std::vector<double> hole_spans;
        for (const Polygon &h : ls.front().holes)
            hole_spans.push_back(unscale<double>(get_extents(h).size().x()));
        std::sort(hole_spans.begin(), hole_spans.end());

        // Expected diameters = nominal + 2 * (base_h + boost_h * f(nominal))
        const double exp_3  = 3.0  + 2.0 * (base_h + boost_h * small_hole_taper_weight(3.0,  2.0, 12.0));
        const double exp_6  = 6.0  + 2.0 * (base_h + boost_h * small_hole_taper_weight(6.0,  2.0, 12.0));
        const double exp_22 = 22.0 + 2.0 * (base_h + 0.0); // >= 12mm -> strictly zero boost!

        CHECK_THAT(hole_spans[0], Catch::Matchers::WithinAbs(exp_3,  0.025));
        CHECK_THAT(hole_spans[1], Catch::Matchers::WithinAbs(exp_6,  0.025));
        CHECK_THAT(hole_spans[2], Catch::Matchers::WithinAbs(exp_22, 0.025));
    }
}

TEST_CASE("Procedural Bolt and Bearing Clearance Gauge Block builds a valid sliceable mesh", "[SmallHoleCompensation]")
{
    TriangleMesh gauge = make_bolt_bearing_clearance_plate_mesh(6.0, true);
    REQUIRE_FALSE(gauge.empty());
    const BoundingBoxf3 bb = gauge.bounding_box();
    CHECK_THAT(double(bb.size().x()), Catch::Matchers::WithinAbs(96.0, 0.1));
    CHECK_THAT(double(bb.size().y()), Catch::Matchers::WithinAbs(64.0, 0.1));
    CHECK_THAT(double(bb.size().z()), Catch::Matchers::WithinAbs(6.0,  0.05));

    Print print;
    init_and_process_print({ std::move(gauge) }, print, {
        { "layer_height",               0.2 },
        { "initial_layer_print_height", 0.2 }
    });
    REQUIRE(print.objects().size() == 1);
    const PrintObject &po = *print.objects().front();
    REQUIRE(po.layer_count() == 30);
    // Mid-height layer contains all 19 bolt/hex/bearing holes cleanly!
    REQUIRE(po.get_layer(15)->lslices.size() == 1);
    CHECK(po.get_layer(15)->lslices.front().holes.size() == standard_bolt_bearing_features().size());
}
