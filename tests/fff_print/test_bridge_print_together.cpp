#include <catch2/catch_test_macros.hpp>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"
#include "test_utils.hpp"

#include <boost/filesystem.hpp>
#include <cmath>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

TriangleMesh make_box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
    m.translate(float(x0), float(y0), float(z0));
    return m;
}

// Two separated external bridge islands with substantial solid/infill pillars between and around them:
//   - Bridge A: x in [12, 30], y in [0, 12] (18 mm span)
//   - Center pillar with sparse infill: x in [30, 46], y in [0, 12]
//   - Bridge B: x in [46, 64], y in [0, 12] (18 mm span)
//   - Outer pillars: x in [0, 12] and x in [64, 76], y in [0, 12]
//   - Continuous roof from Z = 4.0..5.2 mm
TriangleMesh make_two_bridge_islands_mesh()
{
    TriangleMesh m = make_box(0.0, 0.0, 0.0, 12.0, 12.0, 4.0);
    m.merge(make_box(30.0, 0.0, 0.0, 46.0, 12.0, 4.0));
    m.merge(make_box(64.0, 0.0, 0.0, 76.0, 12.0, 4.0));
    m.merge(make_box(0.0, 0.0, 4.0, 76.0, 12.0, 5.2));
    return m;
}

// Single connected stepped-span bridge whose clear span transitions across all 3 tiers
// (Short <= 5 mm, Medium 5..20 mm, Long > 20 mm) along Y:
//   - Left pillar:  x in [0, 8], y in [0, 30], z in [0, 4]
//   - Right stepped pillar:
//       y in [0, 10]:  x in [12, 42] -> 4 mm clear span (Short)
//       y in [10, 20]: x in [20, 42] -> 12 mm clear span (Medium)
//       y in [20, 30]: x in [34, 42] -> 26 mm clear span (Long)
//   - Continuous top deck at z in [4.0, 5.2], x in [0, 42], y in [0, 30]
TriangleMesh make_stepped_tiered_bridge_mesh()
{
    TriangleMesh m = make_box(0.0, 0.0, 0.0, 8.0, 30.0, 4.0);
    m.merge(make_box(12.0, 0.0, 0.0, 42.0, 10.0, 4.0));
    m.merge(make_box(20.0, 10.0, 0.0, 42.0, 20.0, 4.0));
    m.merge(make_box(34.0, 20.0, 0.0, 42.0, 30.0, 4.0));
    m.merge(make_box(0.0, 0.0, 4.0, 42.0, 30.0, 5.2));
    return m;
}

// Solid box with sparse infill underneath a flat top shell so internal bridges are emitted.
TriangleMesh make_internal_bridge_box_mesh()
{
    return make_box(0.0, 0.0, 0.0, 30.0, 30.0, 6.0);
}

std::string extract_executable_gcode(const std::string &gcode)
{
    const size_t start = gcode.find("; EXECUTABLE_BLOCK_START");
    const size_t end   = gcode.find("; EXECUTABLE_BLOCK_END");
    if (start != std::string::npos && end != std::string::npos && end > start)
        return gcode.substr(start, end - start);
    const size_t cfg_pos = gcode.find("; CONFIG_BLOCK_START");
    return cfg_pos == std::string::npos ? gcode : gcode.substr(0, cfg_pos);
}

struct GCodeMoveEvent {
    std::string feature_type;
    bool        extruding = false;
    Vec2d       from{ 0.0, 0.0 };
    Vec2d       to{ 0.0, 0.0 };
    double      z = 0.0;
};

std::vector<GCodeMoveEvent> parse_layer_events(const std::string &gcode, double target_z, double z_tol = 0.05)
{
    std::vector<GCodeMoveEvent> events;
    std::string current_type;
    double cur_x = 0.0, cur_y = 0.0, cur_z = 0.0;
    bool have_xy = false;

    GCodeReader reader;
    reader.parse_buffer(gcode, [&](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        const std::string &raw = line.raw();
        if (raw.rfind(";TYPE:", 0) == 0) {
            current_type = raw.substr(6);
            while (!current_type.empty() && (current_type.back() == '\r' || current_type.back() == ' '))
                current_type.pop_back();
            return;
        }
        if (line.cmd_is("G0") || line.cmd_is("G1")) {
            double next_x = cur_x;
            double next_y = cur_y;
            double next_z = cur_z;
            const bool has_x = line.has('X');
            const bool has_y = line.has('Y');
            const bool has_z = line.has('Z');
            if (has_x) next_x = line.new_X(self);
            if (has_y) next_y = line.new_Y(self);
            if (has_z) next_z = line.new_Z(self);

            const bool moved_xy = (has_x || has_y) && std::hypot(next_x - cur_x, next_y - cur_y) > 1e-5;
            const bool extruding = line.dist_E(self) > 1e-6;

            if (have_xy && moved_xy && std::abs(next_z - target_z) <= z_tol) {
                GCodeMoveEvent ev;
                ev.feature_type = current_type;
                ev.extruding    = extruding;
                ev.from         = Vec2d(cur_x, cur_y);
                ev.to           = Vec2d(next_x, next_y);
                ev.z            = next_z;
                events.push_back(ev);
            }
            cur_x = next_x;
            cur_y = next_y;
            cur_z = next_z;
            if (has_x || has_y)
                have_xy = true;
        }
    });
    return events;
}

bool is_bridge_type(const std::string &t)
{
    return t == "Bridge" || t == "Internal Bridge";
}

} // namespace

TEST_CASE("Bridge print together keeps external bridge islands contiguous and default G-code byte-identical", "[BridgePrintTogether][bridge][gcode]")
{
    const TriangleMesh mesh = make_two_bridge_islands_mesh();

    auto make_base_cfg = []() {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height",                0.2 },
            { "initial_layer_print_height",  0.2 },
            { "wall_loops",                  2 },
            { "sparse_infill_density",       "20%" },
            { "top_shell_layers",            3 },
            { "bottom_shell_layers",         3 },
            { "top_surface_pattern",         "rectilinear" },
            { "enable_support",              0 },
            { "skirt_loops",                 0 },
            { "brim_type",                   "no_brim" },
            { "reduce_infill_retraction",    0 },
        });
        return cfg;
    };

    // 1. Baseline without setting bridge_print_together vs explicitly false -> byte-identical executable G-code.
    DynamicPrintConfig cfg_default = make_base_cfg();
    DynamicPrintConfig cfg_false   = make_base_cfg();
    cfg_false.set_deserialize_strict({ { "bridge_print_together", 0 } });

    std::string gcode_default;
    std::string gcode_false;
    {
        Print print;
        Model model;
        init_print({ mesh }, print, model, cfg_default);
        gcode_default = Test::gcode(print);
    }
    {
        Print print;
        Model model;
        init_print({ mesh }, print, model, cfg_false);
        gcode_false = Test::gcode(print);
    }
    REQUIRE(extract_executable_gcode(gcode_default) == extract_executable_gcode(gcode_false));

    // 2. With bridge_print_together = true: every bridge region's extrusions stay contiguous
    //    (no non-bridge extrusion between first and last strand of a connected bridge island,
    //    and no internal travel jump exceeding the island's bounding-box diagonal).
    DynamicPrintConfig cfg_true = make_base_cfg();
    cfg_true.set_deserialize_strict({ { "bridge_print_together", 1 } });

    Print print_true;
    Model model_true;
    init_print({ mesh }, print_true, model_true, cfg_true);
    const std::string gcode_true = Test::gcode(print_true);

    // Bridge sits on the first roof layer at Z = 4.2 mm.
    const auto events = parse_layer_events(gcode_true, 4.2, 0.06);
    REQUIRE(!events.empty());

    // Partition bridge extrusions into the two spatially separated bridge islands (left vs right of midpoint X).
    double min_bx = std::numeric_limits<double>::max();
    double max_bx = std::numeric_limits<double>::lowest();
    for (const auto &ev : events) {
        if (ev.extruding && ev.feature_type == "Bridge") {
            min_bx = std::min({ min_bx, ev.from.x(), ev.to.x() });
            max_bx = std::max({ max_bx, ev.from.x(), ev.to.x() });
        }
    }
    REQUIRE(max_bx > min_bx + 20.0);
    const double split_x = 0.5 * (min_bx + max_bx);

    for (int side = 0; side < 2; ++side) {
        size_t first_idx = events.size();
        size_t last_idx  = 0;
        BoundingBoxf island_bbox;
        size_t strand_count = 0;

        for (size_t i = 0; i < events.size(); ++i) {
            const auto &ev = events[i];
            if (!ev.extruding || ev.feature_type != "Bridge")
                continue;
            const double mid_x = 0.5 * (ev.from.x() + ev.to.x());
            const bool on_this_side = (side == 0) ? (mid_x < split_x) : (mid_x >= split_x);
            if (!on_this_side)
                continue;
            first_idx = std::min(first_idx, i);
            last_idx  = std::max(last_idx, i);
            island_bbox.merge(ev.from);
            island_bbox.merge(ev.to);
            ++strand_count;
        }

        REQUIRE(strand_count >= 5u);
        REQUIRE(first_idx < last_idx);
        const double diag = island_bbox.size().norm() + 1.0;

        for (size_t i = first_idx; i <= last_idx; ++i) {
            const auto &ev = events[i];
            if (ev.extruding)
                REQUIRE(ev.feature_type == "Bridge");
            else
                REQUIRE((ev.to - ev.from).norm() <= diag);
        }
    }
}

TEST_CASE("Bridge print together keeps length-tiered bridge tiers contiguous", "[BridgePrintTogether][bridge][gcode]")
{
    const TriangleMesh mesh = make_stepped_tiered_bridge_mesh();

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height",                 0.2 },
        { "initial_layer_print_height",   0.2 },
        { "wall_loops",                   2 },
        { "sparse_infill_density",        "20%" },
        { "top_shell_layers",             3 },
        { "bottom_shell_layers",          3 },
        { "top_surface_pattern",          "rectilinear" },
        { "enable_support",               0 },
        { "skirt_loops",                  0 },
        { "brim_type",                    "no_brim" },
        { "enable_length_tiered_bridges", 1 },
        { "bridge_tier_short_max_len",    6.0 },
        { "bridge_tier_medium_max_len",   18.0 },
        { "bridge_short_speed",           75.0 },
        { "bridge_medium_speed",          45.0 },
        { "bridge_long_speed",            25.0 },
        { "bridge_print_together",        1 },
    });

    Print print;
    Model model;
    init_print({ mesh }, print, model, cfg);
    const std::string gcode = Test::gcode(print);

    // Verify in-memory that the stepped bridge layer merged its tiered bridge collections into one atomic no_sort collection.
    const PrintObject *obj = print.objects().front();
    size_t atomic_bridge_collections = 0;
    size_t distinct_tiers_in_atomic  = 0;
    for (const Layer *layer : obj->layers()) {
        if (std::abs(layer->print_z - 4.2) > 0.15)
            continue;
        for (const LayerRegion *layerm : layer->regions()) {
            for (const ExtrusionEntity *ee : layerm->fills.entities) {
                const auto *coll = dynamic_cast<const ExtrusionEntityCollection *>(ee);
                if (!coll || coll->entities.empty())
                    continue;
                bool has_bridge = false;
                bool all_bridge = true;
                bool seen_tier[3] = { false, false, false };
                for (const ExtrusionEntity *child : coll->entities) {
                    if (child->role() == erBridgeInfill) {
                        has_bridge = true;
                        if (const auto *p = dynamic_cast<const ExtrusionPath *>(child)) {
                            if (p->bridge_tier >= 0 && p->bridge_tier <= 2)
                                seen_tier[p->bridge_tier] = true;
                        }
                    } else {
                        all_bridge = false;
                    }
                }
                if (has_bridge && all_bridge) {
                    ++atomic_bridge_collections;
                    REQUIRE(coll->no_sort);
                    size_t cnt = (seen_tier[0] ? 1 : 0) + (seen_tier[1] ? 1 : 0) + (seen_tier[2] ? 1 : 0);
                    distinct_tiers_in_atomic = std::max(distinct_tiers_in_atomic, cnt);
                }
            }
        }
    }
    REQUIRE(atomic_bridge_collections == 1u);
    REQUIRE(distinct_tiers_in_atomic >= 2u);

    // Verify in emitted G-code that all Bridge extrusions on the bridge layer are contiguous (no non-bridge feature interleaved).
    const auto events = parse_layer_events(gcode, 4.2, 0.06);
    size_t first_b = events.size();
    size_t last_b  = 0;
    size_t count_b = 0;
    for (size_t i = 0; i < events.size(); ++i) {
        if (events[i].extruding && events[i].feature_type == "Bridge") {
            first_b = std::min(first_b, i);
            last_b  = std::max(last_b, i);
            ++count_b;
        }
    }
    REQUIRE(count_b >= 10u);
    for (size_t i = first_b; i <= last_b; ++i) {
        if (events[i].extruding)
            REQUIRE(events[i].feature_type == "Bridge");
    }
}

TEST_CASE("Bridge print together keeps internal bridge strands contiguous", "[BridgePrintTogether][bridge][gcode]")
{
    const TriangleMesh mesh = make_internal_bridge_box_mesh();

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height",                0.2 },
        { "initial_layer_print_height",  0.2 },
        { "wall_loops",                  2 },
        { "sparse_infill_density",       "15%" },
        { "top_shell_layers",            3 },
        { "bottom_shell_layers",         3 },
        { "top_surface_pattern",         "rectilinear" },
        { "enable_support",              0 },
        { "skirt_loops",                 0 },
        { "brim_type",                   "no_brim" },
        { "bridge_print_together",       1 },
    });

    Print print;
    Model model;
    init_print({ mesh }, print, model, cfg);
    const std::string gcode = Test::gcode(print);

    // Find the layer that contains Internal Bridge extrusions (first top shell layer over sparse infill).
    bool found_internal_bridge_layer = false;
    for (const Layer *layer : print.objects().front()->layers()) {
        const auto events = parse_layer_events(gcode, layer->print_z, 0.05);
        size_t first_ib = events.size();
        size_t last_ib  = 0;
        size_t count_ib = 0;
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i].extruding && events[i].feature_type == "Internal Bridge") {
                first_ib = std::min(first_ib, i);
                last_ib  = std::max(last_ib, i);
                ++count_ib;
            }
        }
        if (count_ib >= 5u) {
            found_internal_bridge_layer = true;
            for (size_t i = first_ib; i <= last_ib; ++i) {
                if (events[i].extruding)
                    REQUIRE(events[i].feature_type == "Internal Bridge");
            }
        }
    }
    REQUIRE(found_internal_bridge_layer);
}

TEST_CASE("Bridge print together preserves sparse-before-bridge ordering with unsupported_wall_last and narrow bridge slivers", "[BridgePrintTogether][bridge][gcode]")
{
    const TriangleMesh mesh = make_two_bridge_islands_mesh();

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height",                      0.2 },
        { "initial_layer_print_height",        0.2 },
        { "wall_loops",                        2 },
        { "sparse_infill_density",             "20%" },
        { "top_shell_layers",                  3 },
        { "bottom_shell_layers",               3 },
        { "top_surface_pattern",               "rectilinear" },
        { "enable_support",                    0 },
        { "skirt_loops",                       0 },
        { "brim_type",                         "no_brim" },
        { "unsupported_wall_last",             1 },
        { "min_external_bridge_sliver_width",  1.5 },
        { "bridge_print_together",             1 },
    });

    Print print;
    Model model;
    init_print({ mesh }, print, model, cfg);
    const std::string gcode = Test::gcode(print);

    const auto events = parse_layer_events(gcode, 4.2, 0.06);
    size_t last_sparse_idx  = 0;
    bool   saw_sparse       = false;
    size_t first_bridge_idx = events.size();
    bool   saw_bridge       = false;

    for (size_t i = 0; i < events.size(); ++i) {
        if (!events[i].extruding)
            continue;
        if (events[i].feature_type == "Sparse infill") {
            saw_sparse      = true;
            last_sparse_idx = i;
        } else if (is_bridge_type(events[i].feature_type)) {
            saw_bridge       = true;
            first_bridge_idx = std::min(first_bridge_idx, i);
        }
    }

    REQUIRE(saw_bridge);
    if (saw_sparse)
        REQUIRE(last_sparse_idx < first_bridge_idx);
}

TEST_CASE("Bridge print together defaults to false and round-trips through config and 3MF", "[BridgePrintTogether][bridge]")
{
    DynamicPrintConfig defaults = DynamicPrintConfig::full_print_config();
    REQUIRE(defaults.opt_bool("bridge_print_together") == false);

    // Round-trip through ModelObject config & 3MF save/load.
    Model model_out;
    ModelObject *mo = model_out.add_object();
    mo->name = "bridge_cube";
    mo->add_volume(make_box(0.0, 0.0, 0.0, 10.0, 10.0, 10.0));
    mo->add_instance();
    mo->config.set_key_value("bridge_print_together", new ConfigOptionBool(true));

    DynamicPrintConfig project_cfg = DynamicPrintConfig::full_print_config();
    project_cfg.set_deserialize_strict({ { "bridge_print_together", 1 } });

    const boost::filesystem::path tmp_path =
        boost::filesystem::temp_directory_path() / "orca_test_bridge_print_together_roundtrip.3mf";
    const std::string path_str = tmp_path.string();
    boost::system::error_code ec;
    boost::filesystem::remove(tmp_path, ec);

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
    store_params.config          = &project_cfg;
    store_params.strategy        = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(store_params));
    release_PlateData_list(out_plates);

    Model              model_in;
    DynamicPrintConfig loaded_cfg = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext substitutions{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs in_plates;
    std::vector<Preset *> presets;
    bool bbs = false, orca = false;
    Semver version;
    REQUIRE(load_bbs_3mf(path_str.c_str(), &loaded_cfg, &substitutions, &model_in, &in_plates,
                         &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(in_plates);
    boost::filesystem::remove(tmp_path, ec);

    REQUIRE(loaded_cfg.opt_bool("bridge_print_together") == true);
    REQUIRE(model_in.objects.size() == 1u);
    REQUIRE(model_in.objects.front()->config.has("bridge_print_together"));
    REQUIRE(model_in.objects.front()->config.get().opt_bool("bridge_print_together") == true);
}
