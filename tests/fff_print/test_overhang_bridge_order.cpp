#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_helpers.hpp"

#include "libslic3r/BridgeSolidFilter.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Surface.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/libslic3r.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

constexpr double kCeilingZ = 6.2;

DynamicPrintConfig make_base_config(
    const char *wall_generator,
    bool        unsupported_wall_last,
    double      unsupported_wall_threshold,
    double      min_external_bridge_sliver_width,
    double      min_internal_bridge_sliver_width = 0.0)
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "wall_generator",                       wall_generator },
        { "layer_height",                         0.2 },
        { "initial_layer_print_height",           0.2 },
        { "wall_loops",                           3 },
        { "detect_overhang_wall",                 true },
        { "detect_narrow_internal_solid_infill",  true },
        { "wall_sequence",                        "outer wall/inner wall" },
        { "is_infill_first",                      false },
        { "sparse_infill_density",                "20%" },
        { "unsupported_wall_last",                unsupported_wall_last },
        { "unsupported_wall_threshold",           unsupported_wall_threshold },
        { "min_external_bridge_sliver_width",     min_external_bridge_sliver_width },
        { "min_internal_bridge_sliver_width",     min_internal_bridge_sliver_width },
        { "gcode_comments",                       true },
    });
    return config;
}

std::string extract_layer_gcode(const std::string &full_gcode, double target_z)
{
    std::string out;
    GCodeReader reader;
    reader.parse_buffer(full_gcode, [&out, target_z](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        if (std::abs(self.z() - target_z) < EPSILON)
            out += line.raw() + "\n";
    });
    return out;
}

// Parse `;TYPE:...` feature headers in order (collapsing consecutive duplicates) from a single layer's G-code.
std::vector<std::string> extract_type_sequence(const std::string &layer_gcode)
{
    std::vector<std::string> seq;
    size_t pos = 0;
    while (pos < layer_gcode.size()) {
        size_t nl = layer_gcode.find('\n', pos);
        if (nl == std::string::npos)
            nl = layer_gcode.size();
        const std::string line = layer_gcode.substr(pos, nl - pos);
        pos = nl + 1;
        constexpr const char *kPrefix = ";TYPE:";
        if (line.rfind(kPrefix, 0) == 0) {
            std::string type = line.substr(6);
            while (!type.empty() && (type.back() == '\r' || type.back() == ' '))
                type.pop_back();
            if (seq.empty() || seq.back() != type)
                seq.emplace_back(std::move(type));
        }
    }
    return seq;
}

// Build a 40x40x8mm block containing:
//  - A cavity under a 10x10mm rectangular ceiling cutout (x=[10..20], y=[15..25], z=[5..8]).
//  - The cavity beneath the cutout extends only 1.85mm outside the cutout on 3 sides (U-collar):
//      with 3 walls (~1.26mm), this leaves a ~0.55mm narrow stBottomBridge collar around the U!
//  - Optionally a tiny 0.45x0.45mm corner pin grazing one corner of the cutout wall from below.
//  - Optionally a second genuinely wide 10x10mm bridge cavity at x=[26..36], y=[15..25], z=[2..6].
void build_u_collar_cutout_model(
    Print                    &print,
    Model                    &model,
    const DynamicPrintConfig &config,
    bool                      add_corner_graze_pin,
    bool                      add_wide_bridge_cavity)
{
    ModelObject *object = model.add_object();
    object->name = "u_collar_cutout.stl";
    object->add_volume(make_cube(44., 40., 8.), ModelVolumeType::MODEL_PART, false);

    // Narrow cavity around a 10x10mm cutout at x=[8..18], y=[15..25]:
    // Cavity is x=[6.1..19.9], y=[13.1..26.9], z=[2..6], leaving ~1.9mm overhang around the 10x10 hole.
    // With 3 walls (~1.26mm), ~0.6mm remains as a narrow U/ring stBottomBridge collar.
    TriangleMesh narrow_cavity = make_cube(13.8, 13.8, 4.);
    narrow_cavity.translate(6.1f, 13.1f, 2.f);
    object->add_volume(std::move(narrow_cavity), ModelVolumeType::NEGATIVE_VOLUME, false);

    // Ceiling cutout hole going through z=[5..8].
    TriangleMesh hole = make_cube(10., 10., 4.);
    hole.translate(8.f, 15.f, 4.5f);
    object->add_volume(std::move(hole), ModelVolumeType::NEGATIVE_VOLUME, false);

    // Optional tiny corner pin touching only one corner (~5%) of the cutout's wall stack.
    if (add_corner_graze_pin) {
        TriangleMesh pin = make_cube(0.5, 0.5, 4.);
        pin.translate(7.5f, 14.5f, 2.f);
        object->add_volume(std::move(pin), ModelVolumeType::MODEL_PART, false);
    }

    // Optional genuinely wide 10x10mm bridge cavity on the right side of the same layer.
    if (add_wide_bridge_cavity) {
        TriangleMesh wide_cavity = make_cube(10., 10., 4.);
        wide_cavity.translate(28.f, 15.f, 2.f);
        object->add_volume(std::move(wide_cavity), ModelVolumeType::NEGATIVE_VOLUME, false);
    }

    object->add_instance();
    object->ensure_on_bed();

    print.auto_assign_extruders(object);
    print.apply(model, config);
    print.validate();
    print.set_status_silent();
}

ExPolygon make_scaled_rect(double x, double y, double w, double h)
{
    Polygon p{
        Point::new_scale(x, y),
        Point::new_scale(x + w, y),
        Point::new_scale(x + w, y + h),
        Point::new_scale(x, y + h),
    };
    return ExPolygon{std::move(p)};
}

const Layer *find_layer_at_z(const Print &print, double target_z)
{
    for (const Layer *layer : print.objects().front()->layers())
        if (std::abs(layer->print_z - target_z) < EPSILON)
            return layer;
    return nullptr;
}

void collect_infill_roles(const ExtrusionEntity *entity, std::vector<ExtrusionRole> &roles)
{
    if (!entity)
        return;
    if (entity->is_collection()) {
        for (const ExtrusionEntity *child : static_cast<const ExtrusionEntityCollection *>(entity)->entities)
            collect_infill_roles(child, roles);
    } else {
        roles.push_back(entity->role());
    }
}

int count_surface_type(const Surfaces &surfaces, SurfaceType type)
{
    return int(std::count_if(surfaces.begin(), surfaces.end(),
                             [type](const Surface &s) { return s.surface_type == type; }));
}

} // namespace

TEST_CASE("Default unsupported_wall_last=false & bridge sliver thresholds=0 preserve stock behavior", "[OverhangBridgeOrder]")
{
    Print print;
    Model model;
    build_u_collar_cutout_model(print, model, make_base_config("classic", false, 85.0, 0.0, 0.0), false, false);
    print.process();

    const Layer *layer = find_layer_at_z(print, kCeilingZ);
    REQUIRE(layer != nullptr);

    int deferred_count = 0;
    for (const LayerRegion *region : layer->regions())
        for (const ExtrusionEntity *island : region->perimeters.entities)
            for (const ExtrusionEntity *e : static_cast<const ExtrusionEntityCollection *>(island)->entities)
                if (e->print_after_infill)
                    ++deferred_count;

    CHECK(deferred_count == 0);
}

TEST_CASE("Hardened unsupported wall deferral handles grazing corners, open paths, and innermost-first order", "[OverhangBridgeOrder]")
{
    const char *wall_generator = GENERATE("classic", "arachne");
    CAPTURE(wall_generator);

    Print print;
    Model model;
    // Tiny corner pin grazes <5% of the cutout perimeter — with threshold=85%, the floating
    // 3-wall cutout stack MUST still be deferred until after infill/bridges!
    build_u_collar_cutout_model(print, model, make_base_config(wall_generator, true, 85.0, 0.0), /*add_corner_graze_pin=*/true, false);
    print.process();

    const Layer *layer = find_layer_at_z(print, kCeilingZ);
    REQUIRE(layer != nullptr);

    std::vector<const ExtrusionEntity *> deferred;
    for (const LayerRegion *region : layer->regions())
        for (const ExtrusionEntity *island : region->perimeters.entities)
            for (const ExtrusionEntity *e : static_cast<const ExtrusionEntityCollection *>(island)->entities)
                if (e->print_after_infill)
                    deferred.push_back(e);

    REQUIRE(deferred.size() >= 3);

    // Deferred walls must be ordered innermost-first (inset_idx non-increasing).
    int prev_inset = std::numeric_limits<int>::max();
    for (const ExtrusionEntity *e : deferred) {
        CHECK(e->inset_idx <= prev_inset);
        prev_inset = e->inset_idx;
    }

    // Verify ExtrusionEntity::print_after_infill works on non-loop open entities (clone preserves it).
    ExtrusionPath open_path(erOverhangPerimeter, 0.08, 0.4f, 0.2f);
    open_path.print_after_infill = true;
    std::unique_ptr<ExtrusionEntity> cloned(open_path.clone());
    CHECK(cloned->print_after_infill);
}

TEST_CASE("Narrow stBottomBridge collars convert to smooth concentric solid infill while preserving wide bridges", "[OverhangBridgeOrder]")
{
    // First confirm that with min_external_bridge_sliver_width = 0, the narrow collar produces erBridgeInfill.
    {
        Print stock_print;
        Model stock_model;
        build_u_collar_cutout_model(stock_print, stock_model, make_base_config("classic", false, 85.0, 0.0), false, false);
        stock_print.process();
        const Layer *layer = find_layer_at_z(stock_print, kCeilingZ);
        REQUIRE(layer != nullptr);

        std::vector<ExtrusionRole> roles;
        for (const LayerRegion *region : layer->regions())
            collect_infill_roles(&region->fills, roles);
        const int bridge_count = int(std::count(roles.begin(), roles.end(), erBridgeInfill));
        REQUIRE(bridge_count > 0);
    }

    // Now enable min_external_bridge_sliver_width = 1.2mm on the narrow collar ONLY:
    // zero erBridgeInfill should remain, replaced by erSolidInfill!
    {
        Print filtered_print;
        Model filtered_model;
        build_u_collar_cutout_model(filtered_print, filtered_model, make_base_config("classic", true, 85.0, 1.2), false, false);
        filtered_print.process();
        const Layer *layer = find_layer_at_z(filtered_print, kCeilingZ);
        REQUIRE(layer != nullptr);

        std::vector<ExtrusionRole> roles;
        for (const LayerRegion *region : layer->regions())
            collect_infill_roles(&region->fills, roles);
        const int bridge_count = int(std::count(roles.begin(), roles.end(), erBridgeInfill));
        const int solid_count  = int(std::count(roles.begin(), roles.end(), erSolidInfill));
        CHECK(bridge_count == 0);
        CHECK(solid_count > 0);
    }

    // With BOTH the narrow collar AND a genuinely wide 10x10mm bridge cavity on the same layer:
    // the wide bridge must survive with its full bridge geometry intact!
    {
        Print mixed_print;
        Model mixed_model;
        build_u_collar_cutout_model(mixed_print, mixed_model, make_base_config("classic", true, 85.0, 1.2), false, /*add_wide_bridge_cavity=*/true);
        mixed_print.process();
        const Layer *layer = find_layer_at_z(mixed_print, kCeilingZ);
        REQUIRE(layer != nullptr);

        std::vector<ExtrusionRole> roles;
        for (const LayerRegion *region : layer->regions())
            collect_infill_roles(&region->fills, roles);
        const int bridge_count = int(std::count(roles.begin(), roles.end(), erBridgeInfill));
        const int solid_count  = int(std::count(roles.begin(), roles.end(), erSolidInfill));
        CHECK(bridge_count > 0);
        CHECK(solid_count > 0);
    }
}

TEST_CASE("Combined G-code emission order: anchored walls -> sparse infill -> solid collar -> deferred overhang walls", "[OverhangBridgeOrder]")
{
    Print print;
    Model model;
    build_u_collar_cutout_model(print, model, make_base_config("classic", true, 85.0, 1.2), false, false);
    const std::string full_gcode = gcode(print);
    const std::string ceiling    = extract_layer_gcode(full_gcode, kCeilingZ);
    REQUIRE_FALSE(ceiling.empty());

    const std::vector<std::string> types = extract_type_sequence(ceiling);
    REQUIRE_FALSE(types.empty());

    // Zero spurious single-line Bridge extrusions on the narrow collar.
    CHECK(std::find(types.begin(), types.end(), "Bridge") == types.end());

    auto find_first = [&](const std::string &name) -> int {
        for (int i = 0; i < int(types.size()); ++i)
            if (types[i] == name)
                return i;
        return -1;
    };
    auto find_last = [&](const std::string &name) -> int {
        for (int i = int(types.size()) - 1; i >= 0; --i)
            if (types[i] == name)
                return i;
        return -1;
    };

    const int first_wall    = find_first("Outer wall");
    const int sparse_idx    = find_first("Sparse infill");
    const int solid_idx     = find_first("Internal solid infill");
    const int last_overhang = find_last("Overhang wall");

    REQUIRE(first_wall >= 0);
    REQUIRE(sparse_idx >= 0);
    REQUIRE(solid_idx >= 0);
    REQUIRE(last_overhang >= 0);

    // Exact anchor-first ordering:
    //   1. Anchored walls
    //   2. Sparse infill
    //   3. Solid anchor collar (welding onto sparse infill)
    //   4. Deferred floating overhang walls (innermost -> outermost, welding onto the solid collar)
    CHECK(first_wall < sparse_idx);
    CHECK(sparse_idx < solid_idx);
    CHECK(solid_idx < last_overhang);
}

TEST_CASE("External bridge sliver threshold preserves bottom and top shells on solid parts without bridges", "[OverhangBridgeOrder]")
{
    // Regression test: LayerRegion::process_external_surfaces() previously moved stBottom/stTop
    // surfaces into a temporary vector and discarded them whenever a layer had no narrow
    // stBottomBridge slivers, causing bottom and top shell layers to disappear completely.
    Print print;
    Model model;
    TriangleMesh box = make_cube(24.0, 24.0, 4.0);
    box.translate(100.0f, 100.0f, 0.0f);
    ModelObject *mo = model.add_object();
    mo->name = "solid_box";
    mo->add_volume(box)->set_type(ModelVolumeType::MODEL_PART);
    mo->add_instance();
    model.center_instances_around_point({128.0, 128.0});

    DynamicPrintConfig cfg = make_base_config("classic", true, 85.0, 1.2);
    cfg.set_key_value("bottom_shell_layers", new ConfigOptionInt(5));
    cfg.set_key_value("top_shell_layers", new ConfigOptionInt(5));
    print.apply(model, cfg);
    print.process();

    const PrintObject *po = print.objects().front();
    REQUIRE(po->layers().size() >= 10);

    // Layer 0 MUST contain bottom surface solid infill!
    std::vector<ExtrusionRole> bottom_roles;
    for (const LayerRegion *r : po->layers().front()->regions())
        collect_infill_roles(&r->fills, bottom_roles);
    CHECK(std::count(bottom_roles.begin(), bottom_roles.end(), erBottomSurface) > 0);

    // Top layer MUST contain top surface solid infill!
    std::vector<ExtrusionRole> top_roles;
    for (const LayerRegion *r : po->layers().back()->regions())
        collect_infill_roles(&r->fills, top_roles);
    CHECK(std::count(top_roles.begin(), top_roles.end(), erTopSolidInfill) > 0);
}

TEST_CASE("External-only bridge sliver threshold converts narrow external collar", "[OverhangBridgeOrder]")
{
    Print print;
    Model model;
    DynamicPrintConfig cfg = make_base_config("classic", false, 85.0, /*external=*/1.2, /*internal=*/0.0);
    build_u_collar_cutout_model(print, model, cfg, false, false);
    print.process();

    const Layer *layer = find_layer_at_z(print, kCeilingZ);
    REQUIRE(layer != nullptr);

    std::vector<ExtrusionRole> roles;
    for (const LayerRegion *region : layer->regions())
        collect_infill_roles(&region->fills, roles);
    CHECK(std::count(roles.begin(), roles.end(), erBridgeInfill) == 0);
    CHECK(std::count(roles.begin(), roles.end(), erSolidInfill) > 0);
}

TEST_CASE("Internal-only bridge sliver threshold leaves external bridges alone", "[OverhangBridgeOrder]")
{
    Print print;
    Model model;
    build_u_collar_cutout_model(print, model, make_base_config("classic", false, 85.0, 0.0, 2.0), false, false);
    print.process();
    const Layer *layer = find_layer_at_z(print, kCeilingZ);
    REQUIRE(layer != nullptr);
    std::vector<ExtrusionRole> roles;
    for (const LayerRegion *region : layer->regions())
        collect_infill_roles(&region->fills, roles);
    // External threshold is 0, so the narrow U-collar still emits as bridge.
    CHECK(std::count(roles.begin(), roles.end(), erBridgeInfill) > 0);
}

TEST_CASE("convert_narrow_bridge_slivers_to_solid filters only the requested bridge type", "[OverhangBridgeOrder]")
{
    // Narrow 0.5 x 8 mm strips (below a 1.0 mm threshold) for both bridge classes,
    // plus a wide 5 x 8 mm external bridge that must survive.
    const float min_w = float(scale_(1.0));
    Surfaces surfaces;
    surfaces.emplace_back(stBottomBridge, make_scaled_rect(0, 0, 0.5, 8.0));
    surfaces.emplace_back(stInternalBridge, make_scaled_rect(10, 0, 0.5, 8.0));
    surfaces.emplace_back(stBottomBridge, make_scaled_rect(20, 0, 5.0, 8.0));

    ExPolygons solid_zone;
    ExPolygons sparse_zone;

    // External-only pass: converts narrow stBottomBridge, leaves stInternalBridge intact.
    {
        Surfaces s = surfaces;
        REQUIRE(convert_narrow_bridge_slivers_to_solid(s, stBottomBridge, min_w, 0.f, solid_zone, sparse_zone));
        CHECK(count_surface_type(s, stInternalBridge) == 1);
        CHECK(count_surface_type(s, stBottomBridge) == 1); // wide only
        CHECK_FALSE(solid_zone.empty());
    }

    solid_zone.clear();
    sparse_zone.clear();

    // Internal-only pass: converts narrow stInternalBridge, leaves stBottomBridge intact.
    {
        Surfaces s = surfaces;
        REQUIRE(convert_narrow_bridge_slivers_to_solid(s, stInternalBridge, min_w, 0.f, solid_zone, sparse_zone));
        CHECK(count_surface_type(s, stBottomBridge) == 2);
        CHECK(count_surface_type(s, stInternalBridge) == 0);
        CHECK_FALSE(solid_zone.empty());
    }
}

TEST_CASE("External and internal bridge sliver thresholds are independent on one print", "[OverhangBridgeOrder]")
{
    Print print;
    Model model;
    build_u_collar_cutout_model(print, model, make_base_config("classic", true, 85.0, 1.2, 0.4), false, true);
    print.process();

    const Layer *layer = find_layer_at_z(print, kCeilingZ);
    REQUIRE(layer != nullptr);

    std::vector<ExtrusionRole> roles;
    for (const LayerRegion *region : layer->regions())
        collect_infill_roles(&region->fills, roles);
    CHECK(std::count(roles.begin(), roles.end(), erBridgeInfill) > 0);
    CHECK(std::count(roles.begin(), roles.end(), erSolidInfill) > 0);
}

TEST_CASE("Legacy min_bridge_sliver_width migrates into both external and internal thresholds", "[OverhangBridgeOrder]")
{
    ConfigSubstitutionContext ctxt(ForwardCompatibilitySubstitutionRule::Enable);
    DynamicPrintConfig config;
    config.set_deserialize("min_bridge_sliver_width", "1.2", ctxt);
    config.handle_legacy_composite();

    REQUIRE(config.has("min_external_bridge_sliver_width"));
    REQUIRE(config.has("min_internal_bridge_sliver_width"));
    CHECK(config.option<ConfigOptionFloatOrPercent>("min_external_bridge_sliver_width")->value == Catch::Approx(1.2));
    CHECK(config.option<ConfigOptionFloatOrPercent>("min_internal_bridge_sliver_width")->value == Catch::Approx(1.2));
    CHECK_FALSE(config.has("min_bridge_sliver_width"));
}
