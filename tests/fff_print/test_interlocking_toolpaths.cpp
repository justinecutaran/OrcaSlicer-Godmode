#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/InterlockingToolpaths.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"

#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

std::string extract_executable_gcode(const std::string &gcode)
{
    const size_t start = gcode.find("; EXECUTABLE_BLOCK_START");
    const size_t end   = gcode.find("; EXECUTABLE_BLOCK_END");
    if (start != std::string::npos && end != std::string::npos && end > start)
        return gcode.substr(start, end - start);
    const size_t cfg_pos = gcode.find("; CONFIG_BLOCK_START");
    return cfg_pos == std::string::npos ? gcode : gcode.substr(0, cfg_pos);
}

// Shallow tapered pyramid (30 mm base, 14 mm top, 4.0 mm tall -> ~26.6 deg from horizontal,
// stepping inward ~0.40 mm per 0.20 mm layer so a full outer-adjacent inner wall would poke into air if shifted).
TriangleMesh make_shallow_pyramid_mesh()
{
    const float b0 = 0.f, b1 = 30.f;
    const float t0 = 8.f, t1 = 22.f;
    const float h  = 4.0f;

    indexed_triangle_set its;
    its.vertices = {
        {b0, b0, 0.f}, {b1, b0, 0.f}, {b1, b1, 0.f}, {b0, b1, 0.f},
        {t0, t0, h},   {t1, t0, h},   {t1, t1, h},   {t0, t1, h},
    };
    its.indices = {
        {0, 2, 1}, {0, 3, 2}, // bottom
        {4, 5, 6}, {4, 6, 7}, // top
        {0, 1, 5}, {0, 5, 4}, // front
        {1, 2, 6}, {1, 6, 5}, // right
        {2, 3, 7}, {2, 7, 6}, // back
        {3, 0, 4}, {3, 4, 7}, // left
    };
    return TriangleMesh(std::move(its));
}

// L-shaped overhang bracket for support interface verification:
// Pillar x in [0, 8], z in [0, 6]; overhang wing x in [8, 20], z in [3, 6].
TriangleMesh make_overhang_bracket_mesh()
{
    auto box = [](double x0, double y0, double z0, double x1, double y1, double z1) {
        TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
        m.translate(float(x0), float(y0), float(z0));
        return m;
    };
    TriangleMesh combined = box(0.0, 0.0, 0.0, 8.0, 12.0, 6.0);
    combined.merge(box(8.0, 0.0, 3.0, 20.0, 12.0, 6.0));
    return combined;
}

struct RoleLayerStats {
    double        total_e = 0.0;
    double        min_z   =  1e9;
    double        max_z   = -1e9;
    double        min_x   =  1e9;
    double        max_x   = -1e9;
    double        min_y   =  1e9;
    double        max_y   = -1e9;
    int           moves   = 0;
    int           arcs    = 0;
    std::set<int> z_millimicrons; // rounded to 0.001 mm
};

struct ParsedGCode {
    std::map<std::pair<int, std::string>, RoleLayerStats> stats;
    std::map<int, double>                                 layer_nominal_z;
};

ParsedGCode parse_gcode_by_layer_and_type(const std::string &gcode)
{
    ParsedGCode result;
    GCodeReader parser;
    int         layer_idx = -1;
    std::string current_type;
    bool        relative_e = false;

    parser.parse_buffer(gcode, [&](GCodeReader &reader, const GCodeReader::GCodeLine &line) {
        const std::string &raw = line.raw();
        if (raw.rfind(";LAYER_CHANGE", 0) == 0) {
            ++layer_idx;
            current_type.clear();
            return;
        }
        if (raw.rfind(";Z:", 0) == 0 && layer_idx >= 0) {
            result.layer_nominal_z[layer_idx] = std::stod(raw.substr(3));
            return;
        }
        if (raw.rfind(";TYPE:", 0) == 0) {
            current_type = raw.substr(6);
            while (!current_type.empty() && (current_type.back() == '\r' || current_type.back() == ' '))
                current_type.pop_back();
            return;
        }
        if (line.cmd_is("M83")) {
            relative_e = true;
            return;
        }
        if (line.cmd_is("M82")) {
            relative_e = false;
            return;
        }

        const bool is_g1  = line.cmd_is("G1");
        const bool is_arc = line.cmd_is("G2") || line.cmd_is("G3");
        if ((!is_g1 && !is_arc) || layer_idx < 0 || current_type.empty())
            return;
        // Skip pure filament retract/deretract moves (e.g. G1 E0.8 with no X/Y motion).
        if (!line.has_x() && !line.has_y())
            return;

        const double dE = relative_e ? (line.has_e() ? double(line.e()) : 0.0) : double(line.dist_E(reader));
        if (dE <= 1e-7)
            return;

        auto &st = result.stats[{layer_idx, current_type}];
        const double z = line.new_Z(reader);
        const double x = line.new_X(reader);
        const double y = line.new_Y(reader);
        st.total_e += dE;
        st.min_z    = std::min(st.min_z, z);
        st.max_z    = std::max(st.max_z, z);
        st.min_x    = std::min(st.min_x, x);
        st.max_x    = std::max(st.max_x, x);
        st.min_y    = std::min(st.min_y, y);
        st.max_y    = std::max(st.max_y, y);
        st.moves   += 1;
        if (is_arc)
            st.arcs += 1;
        st.z_millimicrons.insert(int(std::llround(z * 1000.0)));
    });
    return result;
}

void collect_paths(const ExtrusionEntity *entity, std::vector<const ExtrusionPath *> &out)
{
    if (!entity)
        return;
    if (const auto *coll = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        for (const ExtrusionEntity *c : coll->entities)
            collect_paths(c, out);
    } else if (const auto *loop = dynamic_cast<const ExtrusionLoop *>(entity)) {
        for (const ExtrusionPath &p : loop->paths)
            out.push_back(&p);
    } else if (const auto *mp = dynamic_cast<const ExtrusionMultiPath *>(entity)) {
        for (const ExtrusionPath &p : mp->paths)
            out.push_back(&p);
    } else if (const auto *p = dynamic_cast<const ExtrusionPath *>(entity)) {
        out.push_back(p);
    }
}

DynamicPrintConfig make_base_config()
{
    DynamicPrintConfig cfg = Slic3r::DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict("layer_height", "0.2");
    cfg.set_deserialize_strict("initial_layer_print_height", "0.2");
    cfg.set_deserialize_strict("wall_loops", "3");
    cfg.set_deserialize_strict("top_shell_layers", "3");
    cfg.set_deserialize_strict("bottom_shell_layers", "2");
    cfg.set_deserialize_strict("sparse_infill_density", "20%");
    cfg.set_deserialize_strict("enable_arc_fitting", "0");
    cfg.set_deserialize_strict("use_relative_e_distances", "1");
    return cfg;
}

} // namespace

TEST_CASE("InterlockingToolpaths: resolve_stagger_perimeters_flow auto & manual clamp", "[InterlockingToolpaths]")
{
    const double auto_02 = resolve_stagger_perimeters_flow("auto", 0.42, 0.20);
    CHECK(auto_02 > 1.00);
    CHECK(auto_02 <= 1.05);

    const double auto_empty = resolve_stagger_perimeters_flow("  ", 0.42, 0.12);
    CHECK(auto_empty >= 1.02);
    CHECK(auto_empty <= 1.05);

    CHECK_THAT(resolve_stagger_perimeters_flow("1.03", 0.42, 0.20), WithinAbs(1.03, 1e-6));
    CHECK_THAT(resolve_stagger_perimeters_flow("0.90", 0.42, 0.20), WithinAbs(1.00, 1e-6));
    CHECK_THAT(resolve_stagger_perimeters_flow("1.25", 0.42, 0.20), WithinAbs(1.08, 1e-6));
}

TEST_CASE("InterlockingToolpaths: Mode A off and Mode B off keep cube G-code byte-identical", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_cube(20.0, 20.0, 4.0);
    DynamicPrintConfig cfg1 = make_base_config();
    DynamicPrintConfig cfg2 = make_base_config();
    cfg2.set_deserialize_strict("stagger_perimeters", "0");
    cfg2.set_deserialize_strict("interlocking_solid", "0");
    cfg2.set_deserialize_strict("non_planar_sine_interlock", "0");

    const std::string gcode1 = Slic3r::Test::slice({mesh}, cfg1);
    const std::string gcode2 = Slic3r::Test::slice({mesh}, cfg2);

    REQUIRE(!gcode1.empty());
    CHECK(extract_executable_gcode(gcode1) == extract_executable_gcode(gcode2));
}

TEST_CASE("InterlockingToolpaths: Mode A staggers odd inner walls by +0.5h while keeping outer wall and top/first layers unchanged", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_cube(20.0, 20.0, 3.0); // 15 layers at 0.2 mm (0..14), top solids = 12,13,14

    for (const std::string &gen : {"classic", "arachne"}) {
        DYNAMIC_SECTION("wall_generator=" << gen) {
            DynamicPrintConfig cfg_off = make_base_config();
            cfg_off.set_deserialize_strict("wall_generator", gen);

            DynamicPrintConfig cfg_on = cfg_off;
            cfg_on.set_deserialize_strict("stagger_perimeters", "1");
            cfg_on.set_deserialize_strict("stagger_perimeters_flow", "auto");

            const std::string gcode_off = Slic3r::Test::slice({mesh}, cfg_off);
            const std::string gcode_on  = Slic3r::Test::slice({mesh}, cfg_on);

            const ParsedGCode p_off = parse_gcode_by_layer_and_type(gcode_off);
            const ParsedGCode p_on  = parse_gcode_by_layer_and_type(gcode_on);

            // First layer (layer 0) stays completely on nominal print_z.
            REQUIRE(p_on.layer_nominal_z.count(0) == 1);
            const double z0 = p_on.layer_nominal_z.at(0);
            REQUIRE(p_on.stats.count({0, "Inner wall"}) == 1);
            CHECK_THAT(p_on.stats.at({0, "Inner wall"}).min_z, WithinAbs(z0, 1e-3));
            CHECK_THAT(p_on.stats.at({0, "Inner wall"}).max_z, WithinAbs(z0, 1e-3));

            // Top solid layers (layers 12, 13, 14) stay on nominal print_z.
            for (int top_layer : {12, 13, 14}) {
                REQUIRE(p_on.layer_nominal_z.count(top_layer) == 1);
                const double z_nom = p_on.layer_nominal_z.at(top_layer);
                if (p_on.stats.count({top_layer, "Inner wall"})) {
                    CHECK_THAT(p_on.stats.at({top_layer, "Inner wall"}).min_z, WithinAbs(z_nom, 1e-3));
                    CHECK_THAT(p_on.stats.at({top_layer, "Inner wall"}).max_z, WithinAbs(z_nom, 1e-3));
                }
            }

            // Middle odd layers (3, 5, 7, 9): inner walls at print_z + 0.1, outer wall at print_z.
            for (int odd_layer : {3, 5, 7, 9}) {
                const double z_nom   = p_on.layer_nominal_z.at(odd_layer);
                const auto  &in_on   = p_on.stats.at({odd_layer, "Inner wall"});
                const auto  &in_off  = p_off.stats.at({odd_layer, "Inner wall"});
                const auto  &out_on  = p_on.stats.at({odd_layer, "Outer wall"});
                const auto  &out_off = p_off.stats.at({odd_layer, "Outer wall"});

                CHECK_THAT(in_on.min_z, WithinAbs(z_nom + 0.1, 1e-3));
                CHECK_THAT(in_on.max_z, WithinAbs(z_nom + 0.1, 1e-3));
                CHECK_THAT(out_on.min_z, WithinAbs(z_nom, 1e-3));
                CHECK_THAT(out_on.max_z, WithinAbs(z_nom, 1e-3));

                // Inner-wall E strictly above stagger-off and <= 1.05x.
                const double inner_ratio = in_on.total_e / in_off.total_e;
                CHECK(inner_ratio > 1.005);
                CHECK(inner_ratio <= 1.0505);

                // Outer-wall E and XY bounds match stagger-off.
                CHECK_THAT(out_on.total_e, WithinAbs(out_off.total_e, 1e-3));
                CHECK_THAT(out_on.min_x, WithinAbs(out_off.min_x, 1e-3));
                CHECK_THAT(out_on.max_x, WithinAbs(out_off.max_x, 1e-3));
                CHECK_THAT(out_on.min_y, WithinAbs(out_off.min_y, 1e-3));
                CHECK_THAT(out_on.max_y, WithinAbs(out_off.max_y, 1e-3));
            }

            // Middle even layers (4, 6, 8): every wall sits on nominal print_z, inner wall still gets void-fill flow.
            for (int even_layer : {4, 6, 8}) {
                const double z_nom   = p_on.layer_nominal_z.at(even_layer);
                const auto  &in_on   = p_on.stats.at({even_layer, "Inner wall"});
                const auto  &in_off  = p_off.stats.at({even_layer, "Inner wall"});
                const auto  &out_on  = p_on.stats.at({even_layer, "Outer wall"});
                const auto  &out_off = p_off.stats.at({even_layer, "Outer wall"});

                CHECK_THAT(in_on.min_z, WithinAbs(z_nom, 1e-3));
                CHECK_THAT(in_on.max_z, WithinAbs(z_nom, 1e-3));
                CHECK(in_on.total_e / in_off.total_e > 1.005);
                CHECK(in_on.total_e / in_off.total_e <= 1.0505);
                CHECK_THAT(out_on.total_e, WithinAbs(out_off.total_e, 1e-3));
            }
        }
    }
}

TEST_CASE("InterlockingToolpaths: manual stagger_perimeters_flow above 1.08 is clamped and leaves outer wall E unchanged", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_cube(20.0, 20.0, 2.4);
    DynamicPrintConfig cfg_off = make_base_config();
    DynamicPrintConfig cfg_120 = cfg_off;
    cfg_120.set_deserialize_strict("stagger_perimeters", "1");
    cfg_120.set_deserialize_strict("stagger_perimeters_flow", "1.20");

    const std::string gcode_off = Slic3r::Test::slice({mesh}, cfg_off);
    const std::string gcode_120 = Slic3r::Test::slice({mesh}, cfg_120);

    const ParsedGCode p_off = parse_gcode_by_layer_and_type(gcode_off);
    const ParsedGCode p_120 = parse_gcode_by_layer_and_type(gcode_120);

    const auto &in_off  = p_off.stats.at({5, "Inner wall"});
    const auto &in_120  = p_120.stats.at({5, "Inner wall"});
    const auto &out_off = p_off.stats.at({5, "Outer wall"});
    const auto &out_120 = p_120.stats.at({5, "Outer wall"});

    CHECK_THAT(in_120.total_e / in_off.total_e, WithinAbs(1.08, 0.005));
    CHECK_THAT(out_120.total_e, WithinAbs(out_off.total_e, 1e-3));
}

TEST_CASE("InterlockingToolpaths: sloped pyramid never lays a full shifted bead in air", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_shallow_pyramid_mesh();
    DynamicPrintConfig cfg  = make_base_config();
    cfg.set_deserialize_strict("wall_generator", "arachne");
    cfg.set_deserialize_strict("wall_loops", "4");
    cfg.set_deserialize_strict("stagger_perimeters", "1");
    cfg.set_deserialize_strict("stagger_perimeters_flow", "auto");

    Print print;
    Model model;
    Slic3r::Test::init_print({mesh}, print, model, cfg);
    print.process();

    const PrintObject *obj = print.objects().front();
    REQUIRE(obj->layer_count() >= 10);

    int shifted_paths_checked = 0;
    int unshifted_slope_paths = 0;
    for (size_t i = 1; i + 1 < obj->layer_count(); ++i) {
        const Layer *layer = obj->get_layer(i);
        if (layer->id() % 2 != 1)
            continue;
        for (const LayerRegion *region : layer->regions()) {
            std::vector<const ExtrusionPath *> paths;
            collect_paths(&region->perimeters, paths);
            for (const ExtrusionPath *p : paths) {
                if (p->role() != erPerimeter || p->inset_idx == 0)
                    continue;
                if (p->z_contoured) {
                    ++shifted_paths_checked;
                    // Every vertex of a Z-shifted bead must have full bead support inside BOTH lower and upper layers.
                    const float      half_w     = float(scale_(0.45 * p->width));
                    const ExPolygons lower_safe = offset_ex(layer->lower_layer->lslices, -half_w);
                    const ExPolygons upper_safe = offset_ex(layer->upper_layer->lslices, -half_w);
                    for (const Point3 &pt : p->polyline.points) {
                        const Point pt2 = pt.to_point();
                        bool in_lower = false, in_upper = false;
                        for (const ExPolygon &ex : lower_safe)
                            if (ex.contains(pt2)) { in_lower = true; break; }
                        for (const ExPolygon &ex : upper_safe)
                            if (ex.contains(pt2)) { in_upper = true; break; }
                        CHECK(in_lower);
                        CHECK(in_upper);
                    }
                } else {
                    ++unshifted_slope_paths;
                }
            }
        }
    }
    // Inner deeper walls safely shift; outer-adjacent slope wall stays unshifted instead of extruding in air.
    CHECK(shifted_paths_checked > 0);
    CHECK(unshifted_slope_paths > 0);
}

TEST_CASE("InterlockingToolpaths: support and support interface stay on normal layer Z", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_overhang_bracket_mesh();
    DynamicPrintConfig cfg  = make_base_config();
    cfg.set_deserialize_strict("enable_support", "1");
    cfg.set_deserialize_strict("support_type", "normal(auto)");
    cfg.set_deserialize_strict("stagger_perimeters", "1");

    const std::string gcode  = Slic3r::Test::slice({mesh}, cfg);
    const ParsedGCode parsed = parse_gcode_by_layer_and_type(gcode);

    int support_layers_checked = 0;
    for (const auto &[key, st] : parsed.stats) {
        const auto &[layer_idx, type] = key;
        if (type == "Support" || type == "Support interface") {
            REQUIRE(parsed.layer_nominal_z.count(layer_idx) == 1);
            const double z_nom = parsed.layer_nominal_z.at(layer_idx);
            CHECK_THAT(st.min_z, WithinAbs(z_nom, 1e-3));
            CHECK_THAT(st.max_z, WithinAbs(z_nom, 1e-3));
            ++support_layers_checked;
        }
    }
    CHECK(support_layers_checked > 0);
}

TEST_CASE("InterlockingToolpaths: spiral_mode disables Mode A, Mode B, and Mode C completely", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_cube(20.0, 20.0, 3.0);
    DynamicPrintConfig cfg_base = Slic3r::DynamicPrintConfig::full_print_config();
    cfg_base.set_deserialize_strict("layer_height", "0.2");
    cfg_base.set_deserialize_strict("initial_layer_print_height", "0.2");
    cfg_base.set_deserialize_strict("spiral_mode", "1");
    cfg_base.set_deserialize_strict("wall_loops", "1");
    cfg_base.set_deserialize_strict("top_shell_layers", "0");
    cfg_base.set_deserialize_strict("sparse_infill_density", "0%");
    cfg_base.set_deserialize_strict("enable_support", "0");
    cfg_base.set_deserialize_strict("detect_thin_wall", "0");
    cfg_base.set_deserialize_strict("overhang_reverse", "0");
    cfg_base.set_deserialize_strict("seam_slope_type", "none");

    DynamicPrintConfig cfg_all = cfg_base;
    cfg_all.set_deserialize_strict("stagger_perimeters", "1");
    cfg_all.set_deserialize_strict("interlocking_solid", "1");
    cfg_all.set_deserialize_strict("non_planar_sine_interlock", "1");

    const std::string gcode_base = Slic3r::Test::slice({mesh}, cfg_base);
    const std::string gcode_all  = Slic3r::Test::slice({mesh}, cfg_all);

    REQUIRE(!gcode_base.empty());
    CHECK(extract_executable_gcode(gcode_base) == extract_executable_gcode(gcode_all));
}

TEST_CASE("InterlockingToolpaths: Mode B maintains 2:1 width ratio across nozzle changes, alternate extra wall, and concentric solid infill", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_cube(20.0, 20.0, 2.0);

    for (const double nozzle : {0.4, 0.6}) {
        DYNAMIC_SECTION("nozzle_diameter=" << nozzle) {
            DynamicPrintConfig cfg = make_base_config();
            cfg.set_deserialize_strict("nozzle_diameter", std::to_string(nozzle));
            cfg.set_deserialize_strict("wall_loops", "2");
            cfg.set_deserialize_strict("sparse_infill_density", "100%");
            cfg.set_deserialize_strict("internal_solid_infill_pattern", "rectilinear");
            cfg.set_deserialize_strict("interlocking_solid", "1");

            Print print;
            Model model;
            Slic3r::Test::init_print({mesh}, print, model, cfg);
            print.process();

            const PrintObject *obj = print.objects().front();
            REQUIRE(obj->layer_count() >= 6);

            // Check 2:1 ratio on body layer (non-first layer).
            const PrintRegion &pr = obj->printing_region(0);
            const Flow inner_flow = pr.flow(*obj, frPerimeter, 0.2, false);
            const Flow solid_flow = pr.flow(*obj, frSolidInfill, 0.2, false);
            CHECK_THAT(inner_flow.width(), WithinAbs(nozzle, 1e-4));
            CHECK_THAT(solid_flow.width(), WithinAbs(2.0 * nozzle, 1e-4));
            CHECK_THAT(solid_flow.width() / inner_flow.width(), WithinAbs(2.0, 1e-4));

            // Check alternate extra wall: odd layer has strictly more perimeter loops than even layer.
            auto count_wall_loops = [](const Layer *l) {
                std::vector<const ExtrusionPath *> paths;
                for (const LayerRegion *r : l->regions())
                    collect_paths(&r->perimeters, paths);
                return paths.size();
            };
            const size_t even_walls = count_wall_loops(obj->get_layer(4));
            const size_t odd_walls  = count_wall_loops(obj->get_layer(5));
            CHECK(odd_walls > even_walls);

            // Check internal solid infill is concentric: FillConcentric emits nested ring
            // ExtrusionPaths whose ends are clipped only by loop_clipping (near-closed loops),
            // whereas rectilinear emits diagonal zig-zag lines whose endpoints are far apart.
            int concentric_rings = 0;
            std::vector<const ExtrusionPath *> fill_paths;
            for (const LayerRegion *r : obj->get_layer(4)->regions())
                collect_paths(&r->fills, fill_paths);
            const double close_thresh = scale_(2.5 * solid_flow.width());
            for (const ExtrusionPath *p : fill_paths) {
                if (p->role() == erSolidInfill && p->polyline.points.size() >= 4 &&
                    (p->first_point() - p->last_point()).cast<double>().norm() <= close_thresh)
                    ++concentric_rings;
            }
            CHECK(concentric_rings > 0);
        }
    }
}

TEST_CASE("InterlockingToolpaths: Mode C modulates inner walls and infill with Z sine wave, keeps outer wall planar, and disables arcs", "[InterlockingToolpaths]")
{
    const TriangleMesh mesh = make_cube(24.0, 24.0, 3.0);
    DynamicPrintConfig cfg  = make_base_config();
    cfg.set_deserialize_strict("enable_arc_fitting", "1");
    cfg.set_deserialize_strict("non_planar_sine_interlock", "1");
    cfg.set_deserialize_strict("non_planar_sine_amplitude", "25%");
    cfg.set_deserialize_strict("non_planar_sine_wavelength", "8");

    const std::string gcode  = Slic3r::Test::slice({mesh}, cfg);
    const ParsedGCode parsed = parse_gcode_by_layer_and_type(gcode);

    // Middle body layer 5: outer wall stays completely planar at nominal Z;
    // inner walls & sparse infill vary smoothly in Z within nozzle clearance with zero arc commands.
    REQUIRE(parsed.layer_nominal_z.count(5) == 1);
    const double z_nom = parsed.layer_nominal_z.at(5);

    const auto &outer = parsed.stats.at({5, "Outer wall"});
    CHECK_THAT(outer.min_z, WithinAbs(z_nom, 1e-3));
    CHECK_THAT(outer.max_z, WithinAbs(z_nom, 1e-3));

    const auto &inner = parsed.stats.at({5, "Inner wall"});
    CHECK(inner.z_millimicrons.size() > 3);
    CHECK(inner.max_z - inner.min_z > 0.02);
    CHECK(inner.max_z - inner.min_z <= 0.19); // <= 2 * 0.45 * 0.20 + eps
    CHECK(inner.arcs == 0);

    const auto &infill = parsed.stats.at({5, "Sparse infill"});
    CHECK(infill.z_millimicrons.size() > 3);
    CHECK(infill.max_z - infill.min_z > 0.02);
    CHECK(infill.arcs == 0);
}
