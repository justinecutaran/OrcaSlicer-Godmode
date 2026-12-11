#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ElephantFootCompensation.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Fill/FillBase.hpp"
#include "libslic3r/Fill/FillTrussWall.hpp"
#include "libslic3r/Fill/FillWaveOverhang.hpp"
#include "libslic3r/GCode/ConflictChecker.hpp"
#include "libslic3r/PerimeterGenerator.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/EngineeredRaft.hpp"
#include "libslic3r/Support/StabilityButtress.hpp"
#include "libslic3r/Support/SupportMerge.hpp"
#include "libslic3r/Surface.hpp"
#include "libslic3r/libslic3r.h"

#include <cmath>
#include <memory>

using namespace Slic3r;
using Catch::Approx;

namespace {

Polygon make_rect_poly(double x0, double y0, double x1, double y1)
{
    Polygon p;
    p.points = {
        { scale_(x0), scale_(y0) },
        { scale_(x1), scale_(y0) },
        { scale_(x1), scale_(y1) },
        { scale_(x0), scale_(y1) },
    };
    return p;
}

ExPolygon make_rect_ex(double x0, double y0, double x1, double y1)
{
    return ExPolygon(make_rect_poly(x0, y0, x1, y1));
}

double area_mm2(const Polygons &polys)
{
    double a = 0.0;
    for (const Polygon &p : polys)
        a += p.area();
    return a * SCALING_FACTOR * SCALING_FACTOR;
}

double total_polyline_length_mm(const Polylines &pls)
{
    double len = 0.0;
    for (const Polyline &pl : pls)
        len += unscale<double>(pl.length());
    return len;
}

} // namespace

TEST_CASE("Subsystem 1: Engineered anti-warp rafts", "[EngineeredRaft]")
{
    using namespace Slic3r::FFFSupport;

    const Polygons square = { make_rect_poly(0., 0., 20., 20.) };
    const double   sq_area = area_mm2(square);
    REQUIRE(sq_area == Approx(400.0).margin(0.5));

    SECTION("Circular raft footprint encloses square smoothly") {
        const Polygons circ = shape_raft_footprint(square, true, 0.0);
        REQUIRE(!circ.empty());
        // Minimum enclosing circle of 20x20 square has radius 10*sqrt(2) -> area ~ 200*pi ~ 628.3 mm^2.
        REQUIRE(area_mm2(circ) == Approx(200.0 * PI).margin(10.0));
        // Entire original square must lie inside the circular raft.
        REQUIRE(diff(square, circ).empty());
    }

    SECTION("Corner rounding removes sharp corner area without collapsing small islands") {
        const Polygons rounded = shape_raft_footprint(square, false, 3.0);
        REQUIRE(!rounded.empty());
        // Rounding 4 corners of radius 3 removes (4 - pi) * 9 ~ 7.726 mm^2.
        REQUIRE(area_mm2(rounded) == Approx(400.0 - (4.0 - PI) * 9.0).margin(1.5));

        // Oversized radius must clamp cleanly instead of destroying the raft.
        const Polygons clamped = shape_raft_footprint(square, false, 50.0);
        REQUIRE(!clamped.empty());
        REQUIRE(area_mm2(clamped) > 100.0);
    }

    SECTION("First-layer stress relief modes cut expected voids") {
        const Polygons hollow = apply_raft_first_layer_relief(square, rflrCenterHollow, 4.0, 1.2);
        REQUIRE(!hollow.empty());
        // 20x20 minus 12x12 inner core = 400 - 144 = 256 mm^2.
        REQUIRE(area_mm2(hollow) == Approx(256.0).margin(5.0));

        const Polygons cross = apply_raft_first_layer_relief(square, rflrCrossX, 4.0, 1.2);
        const ExPolygons cross_islands = union_ex(cross);
        REQUIRE(cross_islands.size() == 4);
        REQUIRE(area_mm2(cross) < sq_area);

        const Polygons both = apply_raft_first_layer_relief(square, rflrCenterAndCross, 4.0, 1.2);
        REQUIRE(union_ex(both).size() == 4);
        REQUIRE(area_mm2(both) < area_mm2(hollow));
    }

    SECTION("Contact layer breakaway struts and velcro rows") {
        const Polygons raft_sheet = { make_rect_poly(-4., -4., 24., 24.) };
        const Polygons model_fp   = { make_rect_poly(0., 0., 20., 20.) };

        const Polygons struts = apply_raft_contact_style(raft_sheet, model_fp, rcsBreakawayStruts, 1.0, 4.0);
        REQUIRE(!struts.empty());
        REQUIRE(union_ex(struts).size() >= 8);
        REQUIRE(area_mm2(struts) < area_mm2(model_fp) * 0.4);

        const Polygons velcro = apply_raft_contact_style(raft_sheet, model_fp, rcsVelcroRows, 1.0, 4.0);
        REQUIRE(!velcro.empty());
        REQUIRE(union_ex(velcro).size() >= 4);
        REQUIRE(area_mm2(velcro) < area_mm2(model_fp) * 0.5);
    }
}

TEST_CASE("Subsystem 2A: Internal Truss-Wall Infill", "[FillTrussWall]")
{
    std::unique_ptr<Fill> filler(Fill::new_from_type(ipTrussWall));
    REQUIRE(filler != nullptr);
    REQUIRE(std::unique_ptr<Fill>(Fill::new_from_type("truss_wall")) != nullptr);

    Surface surface(stInternal, make_rect_ex(0., 0., 40., 40.));
    FillParams params;
    params.density = 0.20f;

    filler->spacing = 0.45;
    filler->z       = 0.2;
    const Polylines lines_z1 = filler->fill_surface(&surface, params);
    REQUIRE(!lines_z1.empty());

    // Shift in Z must shift the 3D diagonal truss ribs.
    filler->z = 2.0;
    const Polylines lines_z2 = filler->fill_surface(&surface, params);
    REQUIRE(!lines_z2.empty());
    REQUIRE(lines_z1.front().points != lines_z2.front().points);

    // Higher density produces more total truss wall length.
    params.density = 0.40f;
    const Polylines lines_dense = filler->fill_surface(&surface, params);
    REQUIRE(total_polyline_length_mm(lines_dense) > total_polyline_length_mm(lines_z2));
}

TEST_CASE("Subsystem 2B: Vertical-stability buttress supports", "[StabilityButtress]")
{
    using namespace Slic3r::FFFSupport;

    SECTION("No placed buttress specs produces empty polygons") {
        const ExPolygons cube = { make_rect_ex(0., 0., 20., 20.) };
        const Polygons polys = generate_buttress_layer_polygons({}, 0.2, 0, to_polygons(cube), 0.35);
        REQUIRE(polys.empty());
    }

    SECTION("Opposing placed vertical buttress columns taper cleanly and never intersect the model wall") {
        const ExPolygons wall = { make_rect_ex(0., 0., 5., 30.) };
        const Polygons wall_polys = to_polygons(wall);

        StabilityButtressSpec left_spec;
        left_spec.anchor_xy_s     = Vec2d(scale_(0.0), scale_(15.0));
        left_spec.outward_dir     = Vec2d(-1.0, 0.0);
        left_spec.perp_dir        = Vec2d(0.0, 1.0);
        left_spec.z_bottom_mm     = 0.0;
        left_spec.z_top_mm        = 48.0;
        left_spec.base_width_mm   = 8.0;
        left_spec.fin_thickness_mm = 2.0;
        left_spec.connector_lines = 0;

        StabilityButtressSpec right_spec = left_spec;
        right_spec.anchor_xy_s = Vec2d(scale_(5.0), scale_(15.0));
        right_spec.outward_dir = Vec2d(1.0, 0.0);

        const std::vector<StabilityButtressSpec> specs = { left_spec, right_spec };

        const Polygons low_z  = generate_buttress_layer_polygons(specs, 0.2, 0, wall_polys, 0.35);
        const Polygons high_z = generate_buttress_layer_polygons(specs, 40.0, 200, wall_polys, 0.35);
        const Polygons past_z = generate_buttress_layer_polygons(specs, 50.0, 250, wall_polys, 0.35);

        REQUIRE(union_ex(low_z).size() == 2);
        REQUIRE(union_ex(high_z).size() == 2);
        REQUIRE(area_mm2(low_z) > area_mm2(high_z));
        REQUIRE(past_z.empty());
        // Must never intersect the model wall itself.
        REQUIRE(intersection(low_z, wall_polys).empty());
    }
}

TEST_CASE("Subsystem 3: Wave Overhangs (Huygens wavefronts)", "[FillWaveOverhang]")
{
    std::unique_ptr<Fill> base_filler(Fill::new_from_type(ipWaveOverhang));
    REQUIRE(base_filler != nullptr);
    auto *wave = dynamic_cast<FillWaveOverhang *>(base_filler.get());
    REQUIRE(wave != nullptr);

    // 90-degree cantilever: lower layer supports x in [0, 10], overhang extends x in [10, 20], y in [0, 12].
    const ExPolygons lower = { make_rect_ex(0., 0., 10., 12.) };
    Surface overhang(stBottomBridge, make_rect_ex(10., 0., 20., 12.));
    FillParams params;
    params.density = 1.0f;

    wave->spacing         = 0.45;
    wave->lower_slices    = &lower;
    wave->spacing_ratio   = 0.80;
    wave->max_distance_mm = 25.0;

    const Polylines paths = wave->fill_surface(&overhang, params);
    REQUIRE(paths.size() >= 10);

    // Wavefronts must march strictly outward from the supported edge (x = 10 -> x = 20).
    auto avg_x = [](const Polyline &pl) {
        double sum = 0.0;
        for (const Point &pt : pl.points)
            sum += unscale<double>(pt.x());
        return sum / static_cast<double>(pl.points.size());
    };
    REQUIRE(avg_x(paths.front()) < 11.5);
    REQUIRE(avg_x(paths.back()) > 18.0);
    REQUIRE(avg_x(paths.front()) < avg_x(paths[paths.size() / 2]));
    REQUIRE(avg_x(paths[paths.size() / 2]) < avg_x(paths.back()));

    // Fallback with no lower_slices must still produce valid paths.
    wave->lower_slices = nullptr;
    const Polylines fallback_paths = wave->fill_surface(&overhang, params);
    REQUIRE(!fallback_paths.empty());
}

TEST_CASE("Subsystem 4: Granular Overhang Wall Controls", "[OverhangWallControls]")
{
    PrintRegionConfig cfg;
    cfg.wall_sequence.value           = WallSequence::InnerOuterInner;
    cfg.overhang_wall_order.value     = owoInnerOuter;
    cfg.overhang_wall_min_width.value = 0.25;
    cfg.overhang_wall_min_width.percent = false;
    cfg.overhang_wall_min_angle.value = 45.0; // at 0.2mm layer height -> tan(45)*0.2 = 0.20mm

    // Stricter of 0.25mm width and 0.20mm angle is 0.25mm.
    REQUIRE(overhang_wall_threshold_mm(cfg, 0.2, 0.42) == Approx(0.25).margin(1e-4));

    // At 60 deg & 0.2mm layer height -> tan(60)*0.2 = 0.3464mm > 0.25mm.
    cfg.overhang_wall_min_angle.value = 60.0;
    REQUIRE(overhang_wall_threshold_mm(cfg, 0.2, 0.42) == Approx(0.2 * std::tan(PI / 3.0)).margin(1e-4));

    const ExPolygons lower = { make_rect_ex(0., 0., 10., 10.), make_rect_ex(30., 0., 40., 10.) };
    const ExPolygon  supported_island   = make_rect_ex(0., 0., 10., 10.);
    const ExPolygon  mild_overhang      = make_rect_ex(0., 0., 10.1, 10.);
    const ExPolygon  steep_overhang     = make_rect_ex(30., 0., 41.5, 10.);

    REQUIRE_FALSE(island_exceeds_overhang_threshold(supported_island, &lower, 0.3));
    REQUIRE_FALSE(island_exceeds_overhang_threshold(mild_overhang, &lower, 0.3));
    REQUIRE(island_exceeds_overhang_threshold(steep_overhang, &lower, 0.3));

    // Per-island wall order override: overhanging island switches to Inner/Outer, supported island stays Inner/Outer/Inner.
    REQUIRE(effective_island_wall_sequence(cfg, true) == WallSequence::InnerOuter);
    REQUIRE(effective_island_wall_sequence(cfg, false) == WallSequence::InnerOuterInner);
}

TEST_CASE("Subsystem 5: Profiled Multi-Layer Elephant's Foot Compensation & Config Caps", "[ElephantFoot]")
{
    SECTION("Height-based taper profiles and strict zero above cutoff") {
        // Height = 2.0 mm: layer 0 (z=0.0) -> 1.0, layer 5 (z=1.0) -> profile(0.5), layer 10 (z=2.0) -> strictly 0.0.
        REQUIRE(elephant_foot_taper_factor(0, 0.0, 2.0, 1, efpLinear)    == Approx(1.0));
        REQUIRE(elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpLinear)    == Approx(0.5));
        REQUIRE(elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpQuadratic) == Approx(0.25));
        REQUIRE(elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpConvex)    == Approx(0.75));
        REQUIRE(elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpUniform)   == Approx(1.0));

        // Strictly zero at and above 2.0 mm for ALL profiles (never messes with rest of print).
        for (ElephantFootProfile p : { efpLinear, efpQuadratic, efpConvex, efpUniform }) {
            REQUIRE(elephant_foot_taper_factor(10, 2.0, 2.0, 1, p) == 0.0);
            REQUIRE(elephant_foot_taper_factor(11, 2.2, 2.0, 1, p) == 0.0);
        }

        // Layer-count fallback matches stock behavior when height == 0.
        REQUIRE(elephant_foot_taper_factor(0, 0.0, 0.0, 4, efpLinear) == Approx(1.0));
        REQUIRE(elephant_foot_taper_factor(1, 0.2, 0.0, 4, efpLinear) == Approx(0.75));
        REQUIRE(elephant_foot_taper_factor(3, 0.6, 0.0, 4, efpLinear) == Approx(0.25));
        REQUIRE(elephant_foot_taper_factor(4, 0.8, 0.0, 4, efpLinear) == 0.0);
    }

    SECTION("Independent contour and hole compensation") {
        ExPolygon plate(make_rect_poly(0., 0., 20., 20.));
        Polygon   hole = make_rect_poly(6., 6., 14., 14.);
        hole.make_clockwise();
        plate.holes.push_back(hole);
        const ExPolygons input = { plate };

        // Case A: 1.0 mm outer contour shrink ONLY, 0.0 mm hole compensation -> hole stays 8x8.
        const ExPolygons contour_only = elephant_foot_compensation_contour_holes(input, 0.8, 1.0, 0.0);
        REQUIRE(contour_only.size() == 1);
        REQUIRE(contour_only[0].holes.size() == 1);
        const BoundingBox outer_bb_a = get_extents(contour_only[0].contour);
        const BoundingBox hole_bb_a  = get_extents(contour_only[0].holes[0]);
        REQUIRE(unscale<double>(outer_bb_a.size().x()) == Approx(18.0).margin(0.05));
        REQUIRE(unscale<double>(hole_bb_a.size().x())  == Approx(8.0).margin(0.05));

        // Case B: 0.0 mm outer contour, +0.5 mm hole compensation -> outer stays 20x20, hole enlarges to 9x9.
        const ExPolygons hole_only = elephant_foot_compensation_contour_holes(input, 0.8, 0.0, 0.5);
        REQUIRE(hole_only.size() == 1);
        REQUIRE(hole_only[0].holes.size() == 1);
        const BoundingBox outer_bb_b = get_extents(hole_only[0].contour);
        const BoundingBox hole_bb_b  = get_extents(hole_only[0].holes[0]);
        REQUIRE(unscale<double>(outer_bb_b.size().x()) == Approx(20.0).margin(0.05));
        REQUIRE(unscale<double>(hole_bb_b.size().x())  == Approx(9.0).margin(0.05));

        // Case C: Both simultaneously (1.0 mm outer shrink, +0.5 mm hole enlarge).
        const ExPolygons both = elephant_foot_compensation_contour_holes(input, 0.8, 1.0, 0.5);
        REQUIRE(both.size() == 1);
        REQUIRE(both[0].holes.size() == 1);
        REQUIRE(unscale<double>(get_extents(both[0].contour).size().x())  == Approx(18.0).margin(0.05));
        REQUIRE(unscale<double>(get_extents(both[0].holes[0]).size().x()) == Approx(9.0).margin(0.05));
    }

    SECTION("Bridge density max cap raised to 150%") {
        const ConfigOptionDef *ext_bridge = print_config_def.get("bridge_density");
        const ConfigOptionDef *int_bridge = print_config_def.get("internal_bridge_density");
        REQUIRE(ext_bridge != nullptr);
        REQUIRE(int_bridge != nullptr);
        REQUIRE(ext_bridge->max == Approx(150.0));
        REQUIRE(int_bridge->max == Approx(150.0));
    }
}

TEST_CASE("Subsystem 6: Ironing Elephant's Foot Compensation", "[IroningElephantFoot]")
{
    SECTION("Downward taper profiles and strict zero below depth/height") {
        // Depth 0 (ironed top layer itself) -> 1.0; depth 1.0 mm out of 2.0 mm -> profile(0.5); >= 2.0 mm -> strictly 0.
        REQUIRE(ironing_elephant_foot_taper_factor(0, 0.0, 2.0, 1, efpLinear)    == Approx(1.0));
        REQUIRE(ironing_elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpLinear)    == Approx(0.5));
        REQUIRE(ironing_elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpQuadratic) == Approx(0.25));
        REQUIRE(ironing_elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpConvex)    == Approx(0.75));
        REQUIRE(ironing_elephant_foot_taper_factor(5, 1.0, 2.0, 1, efpUniform)   == Approx(1.0));
        for (ElephantFootProfile p : { efpLinear, efpQuadratic, efpConvex, efpUniform }) {
            REQUIRE(ironing_elephant_foot_taper_factor(10, 2.0, 2.0, 1, p) == 0.0);
            REQUIRE(ironing_elephant_foot_taper_factor(12, 2.4, 2.0, 1, p) == 0.0);
        }

        // Layer-count mode when height == 0.
        REQUIRE(ironing_elephant_foot_taper_factor(0, 0.0, 0.0, 3, efpLinear) == Approx(1.0));
        REQUIRE(ironing_elephant_foot_taper_factor(1, 0.2, 0.0, 3, efpLinear) == Approx(2.0 / 3.0));
        REQUIRE(ironing_elephant_foot_taper_factor(2, 0.4, 0.0, 3, efpLinear) == Approx(1.0 / 3.0));
        REQUIRE(ironing_elephant_foot_taper_factor(3, 0.6, 0.0, 3, efpLinear) == 0.0);
    }

    SECTION("Stepped model: ironed shelf is compensated while continuing tower stays untouched") {
        // Base layer has a 20x20 shelf (x in [0,20], y in [0,20]) and a separate 10x10 continuing tower (x in [30,40]).
        const ExPolygon shelf = make_rect_ex(0., 0., 20., 20.);
        const ExPolygon tower = make_rect_ex(30., 0., 40., 10.);
        const ExPolygons layer_slices = { shelf, tower };
        const ExPolygons exposed_top  = { shelf };
        const ExPolygons continuing   = { tower };

        const ExPolygons res = apply_ironing_elephant_foot_compensation(
            layer_slices, exposed_top, continuing, 0.8, 0.5, 0.0, true);
        REQUIRE(res.size() == 2);

        // Identify shelf (min x < 10) vs tower (min x > 20).
        double shelf_w = 0.0, tower_w = 0.0;
        for (const ExPolygon &ex : res) {
            const BoundingBox bb = get_extents(ex.contour);
            if (unscale<double>(bb.min.x()) < 10.0)
                shelf_w = unscale<double>(bb.size().x());
            else
                tower_w = unscale<double>(bb.size().x());
        }
        // Shelf shrunk by 0.5 mm per side (20 -> 19); continuing tower stayed exact 10.0 mm.
        REQUIRE(shelf_w == Approx(19.0).margin(0.05));
        REQUIRE(tower_w == Approx(10.0).margin(0.05));
    }

    SECTION("Independent outer contour and hole ironing compensation + extra hole inset") {
        ExPolygon plate(make_rect_poly(0., 0., 20., 20.));
        Polygon   hole = make_rect_poly(6., 6., 14., 14.);
        hole.make_clockwise();
        plate.holes.push_back(hole);
        const ExPolygons input = { plate };

        // Compensate outer by 0.4 mm and enlarge hole by 0.3 mm.
        const ExPolygons comp = apply_ironing_elephant_foot_compensation(
            input, input, ExPolygons{}, 0.8, 0.4, 0.3, true);
        REQUIRE(comp.size() == 1);
        REQUIRE(comp[0].holes.size() == 1);
        REQUIRE(unscale<double>(get_extents(comp[0].contour).size().x())  == Approx(19.2).margin(0.05));
        REQUIRE(unscale<double>(get_extents(comp[0].holes[0]).size().x()) == Approx(8.6).margin(0.05));

        // Now verify inset_ironing_area_contour_holes trims outer by 0.2 mm and holes by 0.2 + 0.5 = 0.7 mm.
        const ExPolygons iron_area = inset_ironing_area_contour_holes(
            to_polygons(comp), comp, scale_(0.2), scale_(0.5));
        REQUIRE(iron_area.size() == 1);
        REQUIRE(iron_area[0].holes.size() == 1);
        REQUIRE(unscale<double>(get_extents(iron_area[0].contour).size().x())  == Approx(18.8).margin(0.05));
        REQUIRE(unscale<double>(get_extents(iron_area[0].holes[0]).size().x()) == Approx(10.0).margin(0.05));
    }
}

TEST_CASE("Subsystem 7: Combine Overlapping Supports Between Objects", "[SupportMerge]")
{
    SECTION("clip_support_extrusion_collection removes overlapping base paths while preserving non-overlapping segments and interface paths") {
        ExtrusionEntityCollection coll;
        // Support base path running horizontally from x=0 to x=20 at y=5 (world shift = (0,0)).
        auto *base_path = new ExtrusionPath(ExtrusionRole::erSupportMaterial, 0.08, 0.4f, 0.2f);
        base_path->polyline = Polyline3(Polyline(Points{ Point::new_scale(0., 5.), Point::new_scale(20., 5.) }));
        coll.entities.push_back(base_path);

        // Support interface path inside the keepout zone — must survive when clip_interface == false.
        auto *iface_path = new ExtrusionPath(ExtrusionRole::erSupportMaterialInterface, 0.08, 0.4f, 0.2f);
        iface_path->polyline = Polyline3(Polyline(Points{ Point::new_scale(2., 5.), Point::new_scale(8., 5.) }));
        coll.entities.push_back(iface_path);

        // Keepout from Object 1 covering x=[0, 10], y=[0, 10].
        Polygons keepout_world = { make_rect_poly(0., 0., 10., 10.) };
        clip_support_extrusion_collection(coll, keepout_world, Point(0, 0), /*clip_base=*/true, /*clip_interface=*/false);

        // Expect 2 surviving paths: the untouched interface path + the clipped base path from x=10..20.
        REQUIRE(coll.entities.size() == 2);
        bool saw_clipped_base = false;
        bool saw_intact_iface = false;
        for (const ExtrusionEntity *e : coll.entities) {
            const auto *p = dynamic_cast<const ExtrusionPath*>(e);
            REQUIRE(p != nullptr);
            if (p->role() == ExtrusionRole::erSupportMaterial) {
                const BoundingBox bb = get_extents(p->polyline.to_polyline());
                REQUIRE(unscale<double>(bb.min.x()) == Approx(10.0).margin(0.05));
                REQUIRE(unscale<double>(bb.max.x()) == Approx(20.0).margin(0.05));
                saw_clipped_base = true;
            } else if (p->role() == ExtrusionRole::erSupportMaterialInterface) {
                saw_intact_iface = true;
            }
        }
        REQUIRE(saw_clipped_base);
        REQUIRE(saw_intact_iface);
    }

    SECTION("ConflictChecker allows merged/abutting support-vs-support lines while still catching model collisions") {
        Line seg(Point::new_scale(0., 0.), Point::new_scale(10., 0.));
        LineWithID sup1(seg, reinterpret_cast<const void*>(1), ExtrusionRole::erSupportMaterial);
        LineWithID sup2(seg, reinterpret_cast<const void*>(2), ExtrusionRole::erSupportMaterial);
        REQUIRE_FALSE(ConflictChecker::line_intersect(sup1, sup2).has_value());

        // Real model-vs-model overlap must STILL be reported!
        LineWithID perim1(seg, reinterpret_cast<const void*>(1), ExtrusionRole::erExternalPerimeter);
        LineWithID perim2(seg, reinterpret_cast<const void*>(2), ExtrusionRole::erExternalPerimeter);
        REQUIRE(ConflictChecker::line_intersect(perim1, perim2).has_value());

        // Model-vs-support overlap must STILL be reported!
        REQUIRE(ConflictChecker::line_intersect(perim1, sup2).has_value());
    }
}

TEST_CASE("Subsystem 2 Reiteration: Configurable Multi-Wall Truss Infill", "[FillTrussWall]")
{
    ExPolygon sq(make_rect_poly(0., 0., 40., 40.));
    Surface   surf(stInternal, sq);

    auto run_truss = [&](int wall_loops, float angle, float cell_size, bool chords, bool boundary, bool z_shift, double z_mm) {
        std::unique_ptr<Fill> filler(Fill::new_from_type(ipTrussWall));
        REQUIRE(filler != nullptr);
        filler->spacing = 0.45;
        filler->z       = z_mm;
        FillParams params;
        params.density                    = 0.25f;
        params.truss_infill_wall_loops    = wall_loops;
        params.truss_infill_angle         = angle;
        params.truss_infill_cell_size     = cell_size;
        params.truss_infill_chord_ties    = chords;
        params.truss_infill_boundary_wall = boundary;
        params.truss_infill_z_shift       = z_shift;
        return filler->fill_surface(&surf, params);
    };

    SECTION("Multi-wall mode generates closed continuous perimeter wall loops around truss ribs and voids") {
        Polylines pls2 = run_truss(2, 45.f, 12.f, true, true, true, 1.0);
        Polylines pls4 = run_truss(4, 45.f, 12.f, true, true, true, 1.0);
        REQUIRE_FALSE(pls2.empty());
        REQUIRE(pls4.size() > pls2.size());

        // Every polyline in even multi-wall mode must be a closed loop (first point == last point).
        for (const Polyline &pl : pls2) {
            REQUIRE(pl.points.size() >= 4);
            REQUIRE(pl.points.front() == pl.points.back());
        }
    }

    SECTION("Z-shift toggle controls 3D climbing vs vertical prismatic truss walls") {
        Polylines shifted_z1 = run_truss(2, 45.f, 12.f, true, true, true, 1.0);
        Polylines shifted_z4 = run_truss(2, 45.f, 12.f, true, true, true, 4.0);
        REQUIRE(shifted_z1 != shifted_z4);

        Polylines prismatic_z1 = run_truss(2, 45.f, 12.f, true, true, false, 1.0);
        Polylines prismatic_z4 = run_truss(2, 45.f, 12.f, true, true, false, 4.0);
        REQUIRE(prismatic_z1 == prismatic_z4);
    }

    SECTION("Boundary wall, chord ties, and rib angle are independently configurable") {
        Polylines with_boundary = run_truss(2, 45.f, 12.f, true, true, true, 1.0);
        Polylines no_boundary   = run_truss(2, 45.f, 12.f, true, false, true, 1.0);
        REQUIRE(with_boundary != no_boundary);

        Polylines angle30 = run_truss(2, 30.f, 12.f, true, true, true, 1.0);
        Polylines angle60 = run_truss(2, 60.f, 12.f, true, true, true, 1.0);
        REQUIRE(angle30 != angle60);
    }
}
