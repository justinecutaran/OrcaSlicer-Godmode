#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.hpp"
#include "test_support_interface_helpers.hpp"

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/Support/SupportCommon.hpp"
#include "libslic3r/Support/SupportParameters.hpp"
#include "libslic3r/Support/SupportPreset.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <boost/filesystem.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

TriangleMesh make_box_mesh(double x0, double x1, double y0, double y1, double z0, double z1)
{
    TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
    m.translate(float(x0), float(y0), float(z0));
    return m;
}

// Two pillars supporting a clear horizontal bridge along X of length `span_mm`.
// Pillars: [0, pillar_w] and [pillar_w + span_mm, 2*pillar_w + span_mm], height = deck_z.
// Bridge deck: [0, 2*pillar_w + span_mm] x [0, depth] x [deck_z, deck_z + 2.0].
TriangleMesh make_bridge_arch(double span_mm, double pillar_w = 10.0, double depth = 12.0, double deck_z = 8.0)
{
    TriangleMesh m = make_box_mesh(0.0, pillar_w, 0.0, depth, 0.0, deck_z);
    m.merge(make_box_mesh(pillar_w + span_mm, 2.0 * pillar_w + span_mm, 0.0, depth, 0.0, deck_z));
    m.merge(make_box_mesh(0.0, 2.0 * pillar_w + span_mm, 0.0, depth, deck_z, deck_z + 2.0));
    return m;
}

// Combined model:
//   - 40 mm bridge along X: pillars at [0..10] and [50..60], bridge clear span [10..50] x [0..14] at Z=8..10
//   - Separate non-bridge cantilevered overhang at Y=[30..44]:
//       stem at [0..10] x [30..44] x [0..8], cantilever shelf at [0..35] x [30..44] x [8..10]
//       (open end at X=35, NOT a bridge!)
TriangleMesh make_bridge_plus_overhang()
{
    TriangleMesh m = make_bridge_arch(40.0, 10.0, 14.0, 8.0);
    // Cantilever stem + overhanging arm (connected via thin base slab so it is a single PrintObject)
    m.merge(make_box_mesh(0.0, 10.0, 14.0, 30.0, 0.0, 2.0));
    m.merge(make_box_mesh(0.0, 10.0, 30.0, 44.0, 0.0, 8.0));
    m.merge(make_box_mesh(0.0, 35.0, 30.0, 44.0, 8.0, 10.0));
    return m;
}

DynamicPrintConfig base_bridge_support_config()
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("enable_support", new ConfigOptionBool(true));
    cfg.set_key_value("support_type", new ConfigOptionEnum<SupportType>(stNormalAuto));
    cfg.set_key_value("support_style", new ConfigOptionEnum<SupportMaterialStyle>(smsGrid));
    cfg.set_key_value("support_base_pattern", new ConfigOptionEnum<SupportMaterialPattern>(smpRectilinear));
    cfg.set_key_value("support_base_pattern_spacing", new ConfigOptionFloat(2.5));
    cfg.set_key_value("support_interface_top_layers", new ConfigOptionInt(2));
    cfg.set_key_value("support_interface_spacing", new ConfigOptionFloat(0.5));
    cfg.set_key_value("support_top_z_distance", new ConfigOptionFloat(0.2));
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("wall_loops", new ConfigOptionInt(2));
    cfg.set_key_value("sparse_infill_density", new ConfigOptionPercent(15.0));
    cfg.set_key_value("bridge_no_support", new ConfigOptionBool(false));
    return cfg;
}

struct ZoneSupportMetrics {
    double base_length_mm      = 0.0;
    double interface_length_mm = 0.0;
    size_t base_paths          = 0;
    size_t interface_paths     = 0;
    double max_x_excursion_mm  = 0.0; // max |x_max - x_min| of individual non-loop base paths
    double avg_x_excursion_mm  = 0.0;
    size_t x_excursion_samples = 0;
};

void collect_zone_entity(
    const ExtrusionEntity *entity,
    double x_min, double x_max, double y_min, double y_max,
    ZoneSupportMetrics &out)
{
    if (!entity)
        return;
    if (const auto *eec = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        for (const ExtrusionEntity *child : eec->entities)
            collect_zone_entity(child, x_min, x_max, y_min, y_max, out);
        return;
    }

    Points pts;
    entity->collect_points(pts);
    if (pts.empty())
        return;

    double sx = 0.0, sy = 0.0;
    double px_min = 1e9, px_max = -1e9;
    for (const Point &pt : pts) {
        const double x = unscale<double>(pt.x());
        const double y = unscale<double>(pt.y());
        sx += x;
        sy += y;
        px_min = std::min(px_min, x);
        px_max = std::max(px_max, x);
    }
    const double cx = sx / double(pts.size());
    const double cy = sy / double(pts.size());
    if (cx < x_min || cx > x_max || cy < y_min || cy > y_max)
        return;

    const double len_mm = unscale<double>(entity->length());
    const ExtrusionRole role = entity->role();
    if (role == ExtrusionRole::erSupportMaterial) {
        out.base_length_mm += len_mm;
        ++out.base_paths;
        if (dynamic_cast<const ExtrusionLoop *>(entity) == nullptr && pts.size() >= 3) {
            const double span_x = px_max - px_min;
            out.max_x_excursion_mm = std::max(out.max_x_excursion_mm, span_x);
            out.avg_x_excursion_mm += span_x;
            ++out.x_excursion_samples;
        }
    } else if (role == ExtrusionRole::erSupportMaterialInterface) {
        out.interface_length_mm += len_mm;
        ++out.interface_paths;
    }
}

ZoneSupportMetrics measure_zone_support(
    const PrintObject &obj,
    double x_min, double x_max,
    double y_min, double y_max,
    double z_min, double z_max)
{
    ZoneSupportMetrics m;
    for (const SupportLayer *sl : obj.support_layers()) {
        if (!sl || sl->print_z < z_min - EPSILON || sl->print_z > z_max + EPSILON)
            continue;
        collect_zone_entity(&sl->support_fills, x_min, x_max, y_min, y_max, m);
    }
    if (m.x_excursion_samples > 0)
        m.avg_x_excursion_mm /= double(m.x_excursion_samples);
    return m;
}

} // namespace

TEST_CASE("S4: Bridge support key classification and defaults", "[support][bridge]")
{
    const auto &affecting = support_affecting_keys();
    const auto &overridable = support_island_overridable_keys();
    const auto &geometry = support_island_geometry_keys();

    for (const char *k : {
             "support_bridge_override",
             "support_bridge_pattern",
             "support_bridge_line_spacing",
             "support_bridge_zigzag_amplitude",
             "support_bridge_interface_spacing" }) {
        CHECK(std::find(overridable.begin(), overridable.end(), k) != overridable.end());
        CHECK(std::find(affecting.begin(), affecting.end(), k) != affecting.end());
    }
    for (const char *k : {
             "support_bridge_rib_spacing",
             "support_bridge_rib_width",
             "support_bridge_rib_min_span" }) {
        CHECK(std::find(geometry.begin(), geometry.end(), k) != geometry.end());
        CHECK(std::find(affecting.begin(), affecting.end(), k) != affecting.end());
    }

    const PrintObjectConfig def;
    CHECK(def.support_bridge_override.value == false);
    CHECK(def.support_bridge_pattern.value == sbpInherit);
    CHECK(def.support_bridge_line_spacing.value == 0.0);
    CHECK(def.support_bridge_zigzag_amplitude.value == 0.0);
    CHECK(def.support_bridge_interface_spacing.value == -1.0);
    CHECK(def.support_bridge_rib_spacing.value == 0.0);
    CHECK(def.support_bridge_rib_width.value == 0.0);
    CHECK(def.support_bridge_rib_min_span.value == 15.0);
}

TEST_CASE("S4: support_bridge_override=false produces byte-identical G-code", "[support][bridge]")
{
    const TriangleMesh mesh = make_bridge_arch(40.0);

    DynamicPrintConfig cfg_stock = base_bridge_support_config();
    cfg_stock.set_key_value("support_bridge_override", new ConfigOptionBool(false));

    DynamicPrintConfig cfg_disabled_with_values = base_bridge_support_config();
    cfg_disabled_with_values.set_key_value("support_bridge_override", new ConfigOptionBool(false));
    cfg_disabled_with_values.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(sbpZigZag));
    cfg_disabled_with_values.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(6.0));
    cfg_disabled_with_values.set_key_value("support_bridge_zigzag_amplitude", new ConfigOptionFloat(2.0));
    cfg_disabled_with_values.set_key_value("support_bridge_interface_spacing", new ConfigOptionFloat(2.5));
    cfg_disabled_with_values.set_key_value("support_bridge_rib_spacing", new ConfigOptionFloat(10.0));
    cfg_disabled_with_values.set_key_value("support_bridge_rib_width", new ConfigOptionFloat(2.0));

    Print print_a, print_b;
    Model model_a, model_b;
    init_print({ mesh }, print_a, model_a, cfg_stock);
    init_print({ mesh }, print_b, model_b, cfg_disabled_with_values);

    auto extract_executable_gcode = [](const std::string &gc) -> std::string {
        const size_t start = gc.find("; EXECUTABLE_BLOCK_START");
        const size_t end   = gc.find("; EXECUTABLE_BLOCK_END");
        if (start == std::string::npos)
            return gc;
        return end == std::string::npos ? gc.substr(start) : gc.substr(start, end - start);
    };

    const std::string gcode_a = extract_executable_gcode(gcode(print_a));
    const std::string gcode_b = extract_executable_gcode(gcode(print_b));
    REQUIRE(!gcode_a.empty());
    CHECK(gcode_a == gcode_b);
}

TEST_CASE("S4: Bridge line spacing and interface spacing affect bridge zone only", "[support][bridge]")
{
    const TriangleMesh mesh = make_bridge_plus_overhang();

    DynamicPrintConfig cfg_dense = base_bridge_support_config();
    cfg_dense.set_key_value("support_bridge_override", new ConfigOptionBool(true));
    cfg_dense.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(sbpRectilinear));
    cfg_dense.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(1.2));
    cfg_dense.set_key_value("support_bridge_interface_spacing", new ConfigOptionFloat(0.0));

    DynamicPrintConfig cfg_sparse = base_bridge_support_config();
    cfg_sparse.set_key_value("support_bridge_override", new ConfigOptionBool(true));
    cfg_sparse.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(sbpRectilinear));
    cfg_sparse.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(5.0));
    cfg_sparse.set_key_value("support_bridge_interface_spacing", new ConfigOptionFloat(2.0));

    Print print_dense, print_sparse;
    Model model_dense, model_sparse;
    init_print({ mesh }, print_dense, model_dense, cfg_dense);
    init_print({ mesh }, print_sparse, model_sparse, cfg_sparse);
    print_dense.process();
    print_sparse.process();

    const PrintObject *obj_dense  = print_dense.objects().front();
    const PrintObject *obj_sparse = print_sparse.objects().front();
    REQUIRE(obj_dense != nullptr);
    REQUIRE(obj_sparse != nullptr);

    // Compute object-local shifted bounding box to locate bridge (low Y) vs cantilever (high Y).
    const BoundingBox bb = obj_dense->bounding_box();
    const double x0 = unscale<double>(bb.min.x());
    const double y0 = unscale<double>(bb.min.y());

    // Bridge zone: X in [x0+12, x0+48], Y in [y0, y0+14]; mid-height base layers Z in [1.0, 6.5]
    const ZoneSupportMetrics bridge_dense  = measure_zone_support(*obj_dense,  x0 + 12.0, x0 + 48.0, y0 - 1.0, y0 + 15.0, 1.0, 8.0);
    const ZoneSupportMetrics bridge_sparse = measure_zone_support(*obj_sparse, x0 + 12.0, x0 + 48.0, y0 - 1.0, y0 + 15.0, 1.0, 8.0);

    // Non-bridge cantilever overhang zone: X in [x0+12, x0+35], Y in [y0+30, y0+44]
    const ZoneSupportMetrics overhang_dense  = measure_zone_support(*obj_dense,  x0 + 12.0, x0 + 36.0, y0 + 29.0, y0 + 45.0, 1.0, 8.0);
    const ZoneSupportMetrics overhang_sparse = measure_zone_support(*obj_sparse, x0 + 12.0, x0 + 36.0, y0 + 29.0, y0 + 45.0, 1.0, 8.0);

    INFO("bridge base dense=" << bridge_dense.base_length_mm << " sparse=" << bridge_sparse.base_length_mm);
    INFO("bridge iface dense=" << bridge_dense.interface_length_mm << " sparse=" << bridge_sparse.interface_length_mm);
    INFO("overhang base dense=" << overhang_dense.base_length_mm << " sparse=" << overhang_sparse.base_length_mm);

    REQUIRE(bridge_dense.base_length_mm > 50.0);
    REQUIRE(bridge_sparse.base_length_mm > 10.0);
    // Dense 1.2 mm bridge spacing should yield > 1.8x the base extrusion length of 5.0 mm spacing.
    CHECK(bridge_dense.base_length_mm > bridge_sparse.base_length_mm * 1.8);
    // Solid bridge interface (0.0 mm) should yield > 1.8x the interface length of sparse (2.0 mm).
    REQUIRE(bridge_dense.interface_length_mm > 20.0);
    REQUIRE(bridge_sparse.interface_length_mm > 5.0);
    CHECK(bridge_dense.interface_length_mm > bridge_sparse.interface_length_mm * 1.8);

    // Non-bridge cantilever overhang support must remain unaffected!
    REQUIRE(overhang_dense.base_length_mm > 20.0);
    CHECK_THAT(overhang_dense.base_length_mm, Catch::Matchers::WithinRel(overhang_sparse.base_length_mm, 0.02));
    CHECK_THAT(overhang_dense.interface_length_mm, Catch::Matchers::WithinRel(overhang_sparse.interface_length_mm, 0.02));

    // S1 invariant: interface layers must remain present beneath the bridge contact area.
    const SupportExtrusionStats stats_dense  = collect_support_extrusion_stats(*obj_dense);
    const SupportExtrusionStats stats_sparse = collect_support_extrusion_stats(*obj_sparse);
    CHECK(has_interface_in_z_range(stats_dense, 7.0, 8.0));
    CHECK(has_interface_in_z_range(stats_sparse, 7.0, 8.0));
}

TEST_CASE("S4: Zig-zag bridge pattern scales lateral excursion with amplitude", "[support][bridge]")
{
    const TriangleMesh mesh = make_bridge_arch(40.0, 10.0, 16.0, 8.0);

    DynamicPrintConfig cfg_small = base_bridge_support_config();
    cfg_small.set_key_value("support_bridge_override", new ConfigOptionBool(true));
    cfg_small.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(sbpZigZag));
    cfg_small.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(4.0));
    cfg_small.set_key_value("support_bridge_zigzag_amplitude", new ConfigOptionFloat(0.25));

    DynamicPrintConfig cfg_large = cfg_small;
    cfg_large.set_key_value("support_bridge_zigzag_amplitude", new ConfigOptionFloat(1.6));

    Print print_small, print_large;
    Model model_small, model_large;
    init_print({ mesh }, print_small, model_small, cfg_small);
    init_print({ mesh }, print_large, model_large, cfg_large);
    print_small.process();
    print_large.process();

    const PrintObject *obj_small = print_small.objects().front();
    const PrintObject *obj_large = print_large.objects().front();
    const BoundingBox bb = obj_small->bounding_box();
    const double bx0 = unscale<double>(bb.min.x());
    const double bx1 = unscale<double>(bb.max.x());
    const double by0 = unscale<double>(bb.min.y());
    const double by1 = unscale<double>(bb.max.y());

    const ZoneSupportMetrics m_small = measure_zone_support(*obj_small, bx0 + 11.0, bx1 - 11.0, by0 - 1.0, by1 + 1.0, 1.0, 6.5);
    const ZoneSupportMetrics m_large = measure_zone_support(*obj_large, bx0 + 11.0, bx1 - 11.0, by0 - 1.0, by1 + 1.0, 1.0, 6.5);

    INFO("zigzag small max_x=" << m_small.max_x_excursion_mm << " avg_x=" << m_small.avg_x_excursion_mm
         << " large max_x=" << m_large.max_x_excursion_mm << " avg_x=" << m_large.avg_x_excursion_mm);

    REQUIRE(m_small.x_excursion_samples > 0);
    REQUIRE(m_large.x_excursion_samples > 0);
    // Peak-to-peak excursion is ~2 * amplitude: ~0.5 mm vs ~3.2 mm.
    CHECK(m_small.max_x_excursion_mm < 1.0);
    CHECK(m_large.max_x_excursion_mm > 2.2);
    CHECK(m_large.avg_x_excursion_mm > m_small.avg_x_excursion_mm * 2.5);
}

TEST_CASE("S4: Periodic bridge support ribs respect min_span, spacing, and bridge_no_support", "[support][bridge]")
{
    SECTION("Unit test: generate_bridge_support_ribs geometry")
    {
        // 40 mm bridge along X (angle 0)
        BridgeRegionInfo long_bridge;
        long_bridge.area = ExPolygon(Polygon({
            Point::new_scale(10.0, 0.0),
            Point::new_scale(50.0, 0.0),
            Point::new_scale(50.0, 12.0),
            Point::new_scale(10.0, 12.0)
        }));
        long_bridge.bridge_angle_rad = 0.0;
        long_bridge.span_length_mm = 40.0;

        // 10 mm short bridge along X (below min_span = 15)
        BridgeRegionInfo short_bridge;
        short_bridge.area = ExPolygon(Polygon({
            Point::new_scale(10.0, 30.0),
            Point::new_scale(20.0, 30.0),
            Point::new_scale(20.0, 42.0),
            Point::new_scale(10.0, 42.0)
        }));
        short_bridge.bridge_angle_rad = 0.0;
        short_bridge.span_length_mm = 10.0;

        const Polygons ribs_long  = generate_bridge_support_ribs({ long_bridge }, 10.0, 1.5, 15.0);
        const Polygons ribs_short = generate_bridge_support_ribs({ short_bridge }, 10.0, 1.5, 15.0);

        CHECK(ribs_long.size() >= 3);
        CHECK(ribs_long.size() <= 4);
        CHECK(ribs_short.empty());

        // Each rib must be perpendicular to bridge_angle (taller in Y than wide in X).
        for (const Polygon &rib : ribs_long) {
            const BoundingBox bb = get_extents(rib);
            CHECK(unscale<double>(bb.size().y()) > unscale<double>(bb.size().x()) * 4.0);
        }
    }

    SECTION("End-to-end slice: 40 mm bridge gets 3-4 rib columns with bridge_no_support=true; 10 mm bridge gets 0")
    {
        DynamicPrintConfig cfg = base_bridge_support_config();
        cfg.set_key_value("bridge_no_support", new ConfigOptionBool(true));
        cfg.set_key_value("support_remove_small_overhang", new ConfigOptionBool(true));
        cfg.set_key_value("support_bridge_override", new ConfigOptionBool(true));
        cfg.set_key_value("support_bridge_rib_spacing", new ConfigOptionFloat(10.0));
        cfg.set_key_value("support_bridge_rib_width", new ConfigOptionFloat(1.6));
        cfg.set_key_value("support_bridge_rib_min_span", new ConfigOptionFloat(15.0));

        // 40 mm bridge
        Print print_long;
        Model model_long;
        init_print({ make_bridge_arch(40.0, 10.0, 12.0, 8.0) }, print_long, model_long, cfg);
        print_long.process();
        const PrintObject *obj_long = print_long.objects().front();
        REQUIRE(obj_long != nullptr);

        // Find a mid-height support layer under the 40 mm bridge (Z ~ 4.0 mm) and count distinct support islands.
        const SupportLayer *mid_layer = nullptr;
        for (const SupportLayer *sl : obj_long->support_layers()) {
            if (sl && sl->print_z >= 3.5 && sl->print_z <= 4.5 && !sl->support_islands.empty()) {
                mid_layer = sl;
                break;
            }
        }
        REQUIRE(mid_layer != nullptr);
        CHECK(mid_layer->support_islands.size() >= 3);
        CHECK(mid_layer->support_islands.size() <= 4);

        // Verify each rib island is oriented perpendicular to the X bridge span (Y extent > X extent).
        for (const ExPolygon &isl : mid_layer->support_islands) {
            const BoundingBox bb = get_extents(isl);
            CHECK(unscale<double>(bb.size().y()) > unscale<double>(bb.size().x()));
        }

        // S1 invariant: interface layers remain present atop the ribs beneath the bridge.
        const SupportExtrusionStats stats_long = collect_support_extrusion_stats(*obj_long);
        CHECK(has_interface_in_z_range(stats_long, 7.0, 8.0));

        // 10 mm bridge with same settings (10 < min_span 15) must generate 0 support ribs under the bridge.
        Print print_short;
        Model model_short;
        init_print({ make_bridge_arch(10.0, 10.0, 12.0, 8.0) }, print_short, model_short, cfg);
        print_short.process();
        const PrintObject *obj_short = print_short.objects().front();
        REQUIRE(obj_short != nullptr);
        const SupportExtrusionStats stats_short = collect_support_extrusion_stats(*obj_short);
        CHECK(stats_short.total_base_entities == 0);
        CHECK(stats_short.total_interface_entities == 0);
    }
}

TEST_CASE("S4: Seam integrity between bridge and non-bridge support zones", "[support][bridge]")
{
    // Exact geometric partition invariant: in_bridge and out_bridge are disjoint and cover original exactly.
    const Polygons support_poly = { Polygon({
        Point::new_scale(0.0, 0.0),
        Point::new_scale(60.0, 0.0),
        Point::new_scale(60.0, 20.0),
        Point::new_scale(0.0, 20.0)
    }) };
    const Polygons bridge_zone = { Polygon({
        Point::new_scale(15.0, 0.0),
        Point::new_scale(45.0, 0.0),
        Point::new_scale(45.0, 20.0),
        Point::new_scale(15.0, 20.0)
    }) };

    const Polygons in_bridge  = intersection(support_poly, bridge_zone);
    const Polygons out_bridge = diff(support_poly, bridge_zone);

    CHECK(intersection(in_bridge, out_bridge).empty());
    const Polygons reunited = union_(in_bridge, out_bridge);
    CHECK(diff(support_poly, reunited).empty());
    CHECK(diff(reunited, support_poly).empty());

    // Also test sbpLines and sbpRectilinearGrid end-to-end slicing without assertions or gaps.
    const TriangleMesh mesh = make_bridge_plus_overhang();
    for (SupportBridgePattern pat : { sbpLines, sbpRectilinearGrid }) {
        DynamicPrintConfig cfg = base_bridge_support_config();
        cfg.set_key_value("support_bridge_override", new ConfigOptionBool(true));
        cfg.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(pat));
        cfg.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(2.0));

        Print print;
        Model model;
        init_print({ mesh }, print, model, cfg);
        print.process();
        const PrintObject *obj = print.objects().front();
        REQUIRE(obj != nullptr);
        const SupportExtrusionStats stats = collect_support_extrusion_stats(*obj);
        CHECK(stats.total_base_entities > 0);
        CHECK(has_interface_in_z_range(stats, 7.0, 8.0));
    }
}

TEST_CASE("S4: 3MF round-trip preserves all support_bridge_* keys", "[support][bridge][3mf]")
{
    Model model_out;
    ModelObject *mo = model_out.add_object();
    mo->name = "bridge_s4_test";
    mo->add_volume(make_bridge_arch(40.0));
    mo->add_instance();

    DynamicPrintConfig cfg_in = base_bridge_support_config();
    cfg_in.set_key_value("support_bridge_override", new ConfigOptionBool(true));
    cfg_in.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(sbpZigZag));
    cfg_in.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(3.75));
    cfg_in.set_key_value("support_bridge_zigzag_amplitude", new ConfigOptionFloat(1.35));
    cfg_in.set_key_value("support_bridge_interface_spacing", new ConfigOptionFloat(0.85));
    cfg_in.set_key_value("support_bridge_rib_spacing", new ConfigOptionFloat(12.5));
    cfg_in.set_key_value("support_bridge_rib_width", new ConfigOptionFloat(1.8));
    cfg_in.set_key_value("support_bridge_rib_min_span", new ConfigOptionFloat(18.0));

    // Also attach distinct per-object overrides to verify object-level persistence.
    mo->config.set_key_value("support_bridge_override", new ConfigOptionBool(true));
    mo->config.set_key_value("support_bridge_pattern", new ConfigOptionEnum<SupportBridgePattern>(sbpLines));
    mo->config.set_key_value("support_bridge_line_spacing", new ConfigOptionFloat(4.5));
    mo->config.set_key_value("support_bridge_zigzag_amplitude", new ConfigOptionFloat(0.9));
    mo->config.set_key_value("support_bridge_interface_spacing", new ConfigOptionFloat(0.4));
    mo->config.set_key_value("support_bridge_rib_spacing", new ConfigOptionFloat(9.0));
    mo->config.set_key_value("support_bridge_rib_width", new ConfigOptionFloat(1.2));
    mo->config.set_key_value("support_bridge_rib_min_span", new ConfigOptionFloat(22.0));

    const boost::filesystem::path tmp_path = boost::filesystem::temp_directory_path() / "orca_s4_bridge_support_roundtrip.3mf";
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_path, ec);
    const std::string path_str = tmp_path.string();

    PlateDataPtrs out_plates;
    auto *pd        = new PlateData();
    pd->plate_index = 0;
    pd->plate_name  = "Plate 1";
    pd->objects_and_instances.emplace_back(0, 0);
    out_plates.push_back(pd);

    StoreParams store_params;
    store_params.path            = path_str.c_str();
    store_params.model           = &model_out;
    store_params.plate_data_list = out_plates;
    store_params.config          = &cfg_in;
    store_params.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(store_params));
    release_PlateData_list(out_plates);

    Model model_in;
    DynamicPrintConfig cfg_out = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext substitutions{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs in_plates;
    std::vector<Preset *> presets;
    bool bbs = false, orca = false;
    Semver version;
    REQUIRE(load_bbs_3mf(path_str.c_str(), &cfg_out, &substitutions, &model_in, &in_plates,
                         &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(in_plates);
    boost::filesystem::remove(tmp_path, ec);

    // Project config round-trip
    CHECK(cfg_out.opt_bool("support_bridge_override") == true);
    CHECK(cfg_out.opt_enum<SupportBridgePattern>("support_bridge_pattern") == sbpZigZag);
    CHECK_THAT(cfg_out.opt_float("support_bridge_line_spacing"), Catch::Matchers::WithinAbs(3.75, 1e-4));
    CHECK_THAT(cfg_out.opt_float("support_bridge_zigzag_amplitude"), Catch::Matchers::WithinAbs(1.35, 1e-4));
    CHECK_THAT(cfg_out.opt_float("support_bridge_interface_spacing"), Catch::Matchers::WithinAbs(0.85, 1e-4));
    CHECK_THAT(cfg_out.opt_float("support_bridge_rib_spacing"), Catch::Matchers::WithinAbs(12.5, 1e-4));
    CHECK_THAT(cfg_out.opt_float("support_bridge_rib_width"), Catch::Matchers::WithinAbs(1.8, 1e-4));
    CHECK_THAT(cfg_out.opt_float("support_bridge_rib_min_span"), Catch::Matchers::WithinAbs(18.0, 1e-4));

    // Per-object config round-trip
    REQUIRE(model_in.objects.size() == 1u);
    const DynamicPrintConfig &obj_cfg = model_in.objects.front()->config.get();
    CHECK(obj_cfg.opt_bool("support_bridge_override") == true);
    CHECK(obj_cfg.opt_enum<SupportBridgePattern>("support_bridge_pattern") == sbpLines);
    CHECK_THAT(obj_cfg.opt_float("support_bridge_line_spacing"), Catch::Matchers::WithinAbs(4.5, 1e-4));
    CHECK_THAT(obj_cfg.opt_float("support_bridge_zigzag_amplitude"), Catch::Matchers::WithinAbs(0.9, 1e-4));
    CHECK_THAT(obj_cfg.opt_float("support_bridge_interface_spacing"), Catch::Matchers::WithinAbs(0.4, 1e-4));
    CHECK_THAT(obj_cfg.opt_float("support_bridge_rib_spacing"), Catch::Matchers::WithinAbs(9.0, 1e-4));
    CHECK_THAT(obj_cfg.opt_float("support_bridge_rib_width"), Catch::Matchers::WithinAbs(1.2, 1e-4));
    CHECK_THAT(obj_cfg.opt_float("support_bridge_rib_min_span"), Catch::Matchers::WithinAbs(22.0, 1e-4));
}
