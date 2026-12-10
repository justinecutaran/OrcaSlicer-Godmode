#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/SupportParameters.hpp"
#include "libslic3r/Support/SupportPreset.hpp"
#include "libslic3r/Support/TreeSupportCommon.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"
#include "test_utils.hpp"

#include <boost/filesystem.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

// Named prior hardcoded constants audited in S3.
constexpr double kPriorSupportBaseThickness              = 0.0;
constexpr double kPriorSupportBaseXySpacingY             = 0.0;
constexpr double kPriorTreeBranchSplitRatio              = 100.0;
constexpr double kPriorSupportXyDistanceOverhang         = 0.0;   // 0 = auto min(xy, 0.5 * ext_perim_width)
constexpr double kPriorSupportInterfaceSkipHeight        = 0.3;   // TreeSupportCommon.hpp:164
constexpr double kPriorSupportMinRoofArea                = 1.0;   // TreeSupportCommon.hpp:180
constexpr double kPriorSupportMinArea                    = 0.0;   // TreeSupportCommon.hpp:208
constexpr double kPriorSupportBottomOffset               = 0.0;   // TreeSupportCommon.hpp:197
constexpr double kPriorSupportInterfaceSmoothing         = 100.0; // 100% of 1.5 * interface_spacing
constexpr double kPriorTreeCollisionExtraGap             = 0.1;   // TreeSupport3D.cpp:3210
constexpr double kPriorTreeSmoothingFactor               = 50.0;  // TreeSupport3D.cpp:3320 (0.5)
constexpr double kPriorTreeBpDiameter                    = 7.5;   // TreeSupportCommon.hpp:272
constexpr double kPriorTreeMinHeightToModel              = 1.0;   // TreeSupportCommon.hpp:268
constexpr double kPriorTreeMaxDiameterIncreaseToModel    = 1.0;   // TreeSupportCommon.hpp:264

TriangleMesh make_box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    TriangleMesh m = make_cube(x1 - x0, y1 - y0, z1 - z0);
    m.translate(float(x0), float(y0), float(z0));
    return m;
}

// Cantilever T-overhang mesh with a wide flat underside at Z = 10 mm so normal and tree supports
// have substantial base columns and interface layers.
TriangleMesh make_overhang_shelf_mesh()
{
    TriangleMesh m = make_box(0.0, 0.0, 0.0, 10.0, 20.0, 10.0);
    m.merge(make_box(0.0, 0.0, 10.0, 32.0, 20.0, 14.0));
    return m;
}

// Tall dual-overhang bridge mesh for tree branch split-height testing:
// two separated horizontal ledges at Z = 22 mm over open bed space so tree branches
// must grow down from separated tips and merge into trunks at some Z height.
TriangleMesh make_dual_overhang_tree_mesh()
{
    TriangleMesh m = make_box(0.0, 0.0, 0.0, 8.0, 14.0, 22.0);
    m.merge(make_box(42.0, 0.0, 0.0, 50.0, 14.0, 22.0));
    m.merge(make_box(0.0, 0.0, 22.0, 50.0, 14.0, 25.0));
    return m;
}

// L-shaped overhang shelf with a crisp 90-degree inner corner for smoothing corner checks.
TriangleMesh make_l_overhang_mesh()
{
    TriangleMesh m = make_box(0.0, 0.0, 0.0, 6.0, 26.0, 8.0);
    m.merge(make_box(0.0, 0.0, 8.0, 26.0, 12.0, 11.0));
    m.merge(make_box(0.0, 12.0, 8.0, 14.0, 26.0, 11.0));
    return m;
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

struct SupportExtrusionStats {
    double total_volume_mm3 = 0.0;
    double base_volume_mm3  = 0.0;
    double iface_volume_mm3 = 0.0;
    size_t base_path_count  = 0;
    size_t iface_path_count = 0;
    double base_length_mm   = 0.0;
};

void accumulate_entity(const ExtrusionEntity *entity, SupportExtrusionStats &out)
{
    if (!entity)
        return;
    if (const auto *col = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        for (const ExtrusionEntity *child : col->entities)
            accumulate_entity(child, out);
        return;
    }
    if (const auto *mp = dynamic_cast<const ExtrusionMultiPath *>(entity)) {
        for (const ExtrusionPath &p : mp->paths)
            accumulate_entity(&p, out);
        return;
    }
    if (const auto *loop = dynamic_cast<const ExtrusionLoop *>(entity)) {
        for (const ExtrusionPath &p : loop->paths)
            accumulate_entity(&p, out);
        return;
    }
    if (const auto *path = dynamic_cast<const ExtrusionPath *>(entity)) {
        const double vol = path->total_volume();
        const double len = unscale<double>(path->length());
        out.total_volume_mm3 += vol;
        if (path->role() == ExtrusionRole::erSupportMaterialInterface) {
            out.iface_volume_mm3 += vol;
            ++out.iface_path_count;
        } else if (path->role() == ExtrusionRole::erSupportMaterial) {
            out.base_volume_mm3 += vol;
            out.base_length_mm += len;
            ++out.base_path_count;
        }
    }
}

SupportExtrusionStats layer_support_stats(const SupportLayer &sl)
{
    SupportExtrusionStats s;
    for (const ExtrusionEntity *e : sl.support_fills.entities)
        accumulate_entity(e, s);
    return s;
}

double total_support_volume(const PrintObject &po, double max_z = 1e9)
{
    double v = 0.0;
    for (const SupportLayer *sl : po.support_layers()) {
        if (sl->print_z <= max_z + EPSILON)
            v += layer_support_stats(*sl).total_volume_mm3;
    }
    return v;
}

size_t count_distinct_support_islands(const SupportLayer &sl)
{
    Polygons polys;
    for (const ExtrusionEntity *e : sl.support_fills.entities) {
        Polylines pls;
        e->collect_polylines(pls);
        for (const Polyline &pl : pls) {
            if (pl.points.size() >= 2) {
                Polygons puffed = offset(pl, float(scale_(0.25)));
                polygons_append(polys, std::move(puffed));
            }
        }
    }
    return union_ex(polys).size();
}

} // namespace

TEST_CASE("Support parameter defaults match audited hardcoded constants", "[SupportParameters][support]")
{
    DynamicPrintConfig defaults = DynamicPrintConfig::full_print_config();

    REQUIRE(defaults.opt_float("support_base_thickness") == Catch::Approx(kPriorSupportBaseThickness));
    REQUIRE(defaults.opt_float("support_base_xy_spacing_y") == Catch::Approx(kPriorSupportBaseXySpacingY));
    REQUIRE(defaults.option<ConfigOptionPercent>("tree_support_branch_split_ratio")->value == Catch::Approx(kPriorTreeBranchSplitRatio));
    REQUIRE(defaults.opt_float("support_xy_distance_overhang") == Catch::Approx(kPriorSupportXyDistanceOverhang));
    REQUIRE(defaults.opt_float("support_interface_skip_height") == Catch::Approx(kPriorSupportInterfaceSkipHeight));
    REQUIRE(defaults.opt_float("support_min_roof_area") == Catch::Approx(kPriorSupportMinRoofArea));
    REQUIRE(defaults.opt_float("support_min_area") == Catch::Approx(kPriorSupportMinArea));
    REQUIRE(defaults.opt_float("support_bottom_offset") == Catch::Approx(kPriorSupportBottomOffset));
    REQUIRE(defaults.option<ConfigOptionPercent>("support_interface_smoothing")->value == Catch::Approx(kPriorSupportInterfaceSmoothing));
    REQUIRE(defaults.opt_float("tree_support_collision_extra_gap") == Catch::Approx(kPriorTreeCollisionExtraGap));
    REQUIRE(defaults.option<ConfigOptionPercent>("tree_support_smoothing_factor")->value == Catch::Approx(kPriorTreeSmoothingFactor));
    REQUIRE(defaults.opt_float("tree_support_bp_diameter") == Catch::Approx(kPriorTreeBpDiameter));
    REQUIRE(defaults.opt_float("tree_support_min_height_to_model") == Catch::Approx(kPriorTreeMinHeightToModel));
    REQUIRE(defaults.opt_float("tree_support_max_diameter_increase_to_model") == Catch::Approx(kPriorTreeMaxDiameterIncreaseToModel));
}

TEST_CASE("Cross-spec support key classification sets are valid and complete", "[SupportParameters][support]")
{
    const auto &affecting = support_affecting_keys();
    const auto &overridable = support_island_overridable_keys();
    const auto &geometry = support_island_geometry_keys();

    REQUIRE_FALSE(affecting.empty());
    REQUIRE_FALSE(overridable.empty());
    REQUIRE_FALSE(geometry.empty());

    auto check_unique_and_registered = [](const std::vector<std::string> &keys) {
        std::set<std::string> seen;
        for (const std::string &k : keys) {
            INFO("Checking support key: " << k);
            REQUIRE(print_config_def.has(k));
            REQUIRE(seen.insert(k).second);
        }
    };
    check_unique_and_registered(affecting);
    check_unique_and_registered(overridable);
    check_unique_and_registered(geometry);

    const std::set<std::string> affecting_set(affecting.begin(), affecting.end());
    for (const std::string &k : overridable)
        REQUIRE(affecting_set.count(k) == 1u);
    for (const std::string &k : geometry)
        REQUIRE(affecting_set.count(k) == 1u);

    const std::set<std::string> overridable_set(overridable.begin(), overridable.end());
    REQUIRE(overridable_set.count("support_base_xy_spacing_y") == 1u);
    REQUIRE(overridable_set.count("support_base_pattern_spacing") == 1u);

    const std::set<std::string> geometry_set(geometry.begin(), geometry.end());
    REQUIRE(geometry_set.count("support_base_thickness") == 1u);
    REQUIRE(geometry_set.count("tree_support_branch_split_ratio") == 1u);
    REQUIRE(geometry_set.count("support_interface_smoothing") == 1u);
    REQUIRE(geometry_set.count("tree_support_collision_extra_gap") == 1u);
    REQUIRE(geometry_set.count("tree_support_smoothing_factor") == 1u);
}

TEST_CASE("Support parameters at defaults produce identical support volume and G-code", "[SupportParameters][support]")
{
    const TriangleMesh mesh = make_overhang_shelf_mesh();

    for (const std::pair<std::string, std::string> &mode : std::vector<std::pair<std::string, std::string>>{
             { "normal(auto)", "grid" },
             { "tree(auto)", "organic" } }) {
        DynamicPrintConfig cfg_base = DynamicPrintConfig::full_print_config();
        cfg_base.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", 1 },
            { "support_type", mode.first },
            { "support_style", mode.second },
            { "support_interface_top_layers", 2 },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
        });

        DynamicPrintConfig cfg_explicit = cfg_base;
        cfg_explicit.set_deserialize_strict({
            { "support_base_thickness", kPriorSupportBaseThickness },
            { "support_base_xy_spacing_y", kPriorSupportBaseXySpacingY },
            { "tree_support_branch_split_ratio", kPriorTreeBranchSplitRatio },
            { "support_xy_distance_overhang", kPriorSupportXyDistanceOverhang },
            { "support_interface_skip_height", kPriorSupportInterfaceSkipHeight },
            { "support_min_roof_area", kPriorSupportMinRoofArea },
            { "support_min_area", kPriorSupportMinArea },
            { "support_bottom_offset", kPriorSupportBottomOffset },
            { "support_interface_smoothing", kPriorSupportInterfaceSmoothing },
            { "tree_support_collision_extra_gap", kPriorTreeCollisionExtraGap },
            { "tree_support_smoothing_factor", kPriorTreeSmoothingFactor },
            { "tree_support_bp_diameter", kPriorTreeBpDiameter },
            { "tree_support_min_height_to_model", kPriorTreeMinHeightToModel },
            { "tree_support_max_diameter_increase_to_model", kPriorTreeMaxDiameterIncreaseToModel },
        });

        Print print_base, print_explicit;
        Model model_base, model_explicit;
        init_print({ mesh }, print_base, model_base, cfg_base);
        init_print({ mesh }, print_explicit, model_explicit, cfg_explicit);

        const std::string gcode_base     = extract_executable_gcode(Test::gcode(print_base));
        const std::string gcode_explicit = extract_executable_gcode(Test::gcode(print_explicit));

        const double vol_base     = total_support_volume(*print_base.objects().front());
        const double vol_explicit = total_support_volume(*print_explicit.objects().front());
        REQUIRE(vol_base > 1.0);
        REQUIRE(vol_explicit == Catch::Approx(vol_base).epsilon(1e-6));
        REQUIRE(gcode_explicit == gcode_base);
    }
}

TEST_CASE("Increasing support_base_thickness increases bottom dense support volume", "[SupportParameters][support]")
{
    const TriangleMesh mesh = make_overhang_shelf_mesh();

    for (const std::pair<std::string, std::string> &mode : std::vector<std::pair<std::string, std::string>>{
             { "normal(auto)", "grid" },
             { "tree(auto)", "organic" } }) {
        DynamicPrintConfig cfg_stock = DynamicPrintConfig::full_print_config();
        cfg_stock.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", 1 },
            { "support_type", mode.first },
            { "support_style", mode.second },
            { "support_base_pattern_spacing", 3.0 },
            { "support_base_thickness", 0.0 },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
        });

        DynamicPrintConfig cfg_thick = cfg_stock;
        cfg_thick.set_deserialize_strict({
            { "support_base_thickness", 1.6 },
        });

        Print print_stock, print_thick;
        Model model_stock, model_thick;
        init_print({ mesh }, print_stock, model_stock, cfg_stock);
        init_print({ mesh }, print_thick, model_thick, cfg_thick);
        print_stock.process();
        print_thick.process();

        const double vol_stock = total_support_volume(*print_stock.objects().front(), 1.65);
        const double vol_thick = total_support_volume(*print_thick.objects().front(), 1.65);
        INFO("Mode: " << mode.first << " / " << mode.second << " stock_vol=" << vol_stock << " thick_vol=" << vol_thick);
        REQUIRE(vol_stock > 0.0);
        REQUIRE(vol_thick > vol_stock * 1.15);
    }
}

TEST_CASE("Changing support_base_xy_spacing_y changes rectilinear-grid Y-axis extrusion volume", "[SupportParameters][support]")
{
    const TriangleMesh mesh = make_overhang_shelf_mesh();

    auto slice_with_spacing_y = [&](double spacing_y) {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", 1 },
            { "support_type", "normal(auto)" },
            { "support_style", "grid" },
            { "support_base_pattern", "rectilinear-grid" },
            { "support_base_pattern_spacing", 2.5 },
            { "support_base_xy_spacing_y", spacing_y },
            { "support_interface_top_layers", 2 },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
        });

        Print print;
        Model model;
        init_print({ mesh }, print, model, cfg);
        print.process();

        double even_len = 0.0;
        double odd_len  = 0.0;
        const PrintObject &po = *print.objects().front();
        const auto &slayers = po.support_layers();
        for (size_t i = 2; i + 4 < slayers.size(); ++i) {
            const SupportExtrusionStats st = layer_support_stats(*slayers[i]);
            if ((i % 2) == 0)
                even_len += st.base_length_mm;
            else
                odd_len += st.base_length_mm;
        }
        return std::make_pair(even_len, odd_len);
    };

    const auto [even_dense, odd_dense]   = slice_with_spacing_y(1.0);
    const auto [even_sparse, odd_sparse] = slice_with_spacing_y(6.0);

    REQUIRE(even_dense > 10.0);
    REQUIRE(odd_dense > 10.0);
    // Primary X-axis layers stay identical while secondary Y-axis layers change substantially.
    REQUIRE(even_dense == Catch::Approx(even_sparse).epsilon(0.02));
    REQUIRE(odd_dense > odd_sparse * 1.4);
}

TEST_CASE("Tree branch split ratio shifts branch merging height and upper-layer branch count", "[SupportParameters][support]")
{
    const TriangleMesh mesh = make_dual_overhang_tree_mesh();

    auto measure_tree = [&](double split_ratio_pct) {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", 1 },
            { "support_type", "tree(auto)" },
            { "support_style", "organic" },
            { "tree_support_branch_angle_organic", 45.0 },
            { "tree_support_angle_slow", 25.0 },
            { "tree_support_branch_split_ratio", split_ratio_pct },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
        });

        Print print;
        Model model;
        init_print({ mesh }, print, model, cfg);
        print.process();

        const PrintObject &po = *print.objects().front();
        // Sum island count across the upper half (Z in [10, 19] mm):
        // lower split ratio (<100%) delays merging -> more separate branches in upper half;
        // higher split ratio (>100%) merges earlier -> fewer separate branches (taller merged trunks).
        size_t upper_islands = 0;
        for (const SupportLayer *sl : po.support_layers()) {
            if (sl->print_z >= 10.0 && sl->print_z <= 19.0)
                upper_islands += count_distinct_support_islands(*sl);
        }
        return std::make_pair(upper_islands, total_support_volume(po));
    };

    const auto [islands_low, vol_low]   = measure_tree(35.0);
    const auto [islands_high, vol_high] = measure_tree(200.0);

    INFO("islands_low(35%)=" << islands_low << " islands_high(200%)=" << islands_high
         << " vol_low=" << vol_low << " vol_high=" << vol_high);
    REQUIRE(islands_low > 0u);
    REQUIRE(islands_high > 0u);
    REQUIRE(islands_low > islands_high);
}

TEST_CASE("Disabling support_interface_smoothing alters snug interface geometry without losing interfaces", "[SupportParameters][support]")
{
    const TriangleMesh mesh = make_l_overhang_mesh();

    auto slice_interface_stats = [&](double smoothing_pct) {
        DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
        cfg.set_deserialize_strict({
            { "layer_height", 0.2 },
            { "initial_layer_print_height", 0.2 },
            { "enable_support", 1 },
            { "support_type", "normal(auto)" },
            { "support_style", "snug" },
            { "support_interface_top_layers", 3 },
            { "support_interface_spacing", 0.5 },
            { "support_interface_smoothing", smoothing_pct },
            { "skirt_loops", 0 },
            { "brim_type", "no_brim" },
        });

        Print print;
        Model model;
        init_print({ mesh }, print, model, cfg);
        const std::string gcode = extract_executable_gcode(Test::gcode(print));

        double iface_vol = 0.0;
        for (const SupportLayer *sl : print.objects().front()->support_layers())
            iface_vol += layer_support_stats(*sl).iface_volume_mm3;
        return std::make_pair(iface_vol, gcode);
    };

    const auto [vol_smooth, gcode_smooth] = slice_interface_stats(100.0);
    const auto [vol_sharp, gcode_sharp]   = slice_interface_stats(0.0);

    REQUIRE(vol_smooth > 1.0);
    REQUIRE(vol_sharp > 1.0);
    // Disabling outward smoothing removes corner rounding/expansion on the inner 90-degree L-corner.
    REQUIRE(gcode_sharp != gcode_smooth);
    REQUIRE(vol_sharp < vol_smooth);
}

TEST_CASE("All new S3 support parameters round-trip through 3MF project and object configs", "[SupportParameters][support]")
{
    Model model_out;
    ModelObject *mo = model_out.add_object();
    mo->name = "s3_support_cube";
    mo->add_volume(make_box(0.0, 0.0, 0.0, 12.0, 12.0, 12.0));
    mo->add_instance();

    mo->config.set_key_value("support_base_thickness", new ConfigOptionFloat(2.4));
    mo->config.set_key_value("support_base_xy_spacing_y", new ConfigOptionFloat(4.2));
    mo->config.set_key_value("tree_support_branch_split_ratio", new ConfigOptionPercent(145.0));
    mo->config.set_key_value("support_xy_distance_overhang", new ConfigOptionFloat(0.35));
    mo->config.set_key_value("support_interface_skip_height", new ConfigOptionFloat(0.2));
    mo->config.set_key_value("support_min_roof_area", new ConfigOptionFloat(2.5));
    mo->config.set_key_value("support_min_area", new ConfigOptionFloat(0.75));
    mo->config.set_key_value("support_bottom_offset", new ConfigOptionFloat(0.4));
    mo->config.set_key_value("support_interface_smoothing", new ConfigOptionPercent(25.0));
    mo->config.set_key_value("tree_support_collision_extra_gap", new ConfigOptionFloat(0.25));
    mo->config.set_key_value("tree_support_smoothing_factor", new ConfigOptionPercent(30.0));
    mo->config.set_key_value("tree_support_bp_diameter", new ConfigOptionFloat(10.0));
    mo->config.set_key_value("tree_support_min_height_to_model", new ConfigOptionFloat(1.8));
    mo->config.set_key_value("tree_support_max_diameter_increase_to_model", new ConfigOptionFloat(2.2));

    DynamicPrintConfig project_cfg = DynamicPrintConfig::full_print_config();
    project_cfg.set_deserialize_strict({
        { "support_base_thickness", 1.8 },
        { "support_base_xy_spacing_y", 3.5 },
        { "tree_support_branch_split_ratio", 75.0 },
        { "support_xy_distance_overhang", 0.25 },
        { "support_interface_skip_height", 0.15 },
        { "support_min_roof_area", 3.0 },
        { "support_min_area", 0.5 },
        { "support_bottom_offset", -0.2 },
        { "support_interface_smoothing", 0.0 },
        { "tree_support_collision_extra_gap", 0.3 },
        { "tree_support_smoothing_factor", 80.0 },
        { "tree_support_bp_diameter", 9.0 },
        { "tree_support_min_height_to_model", 1.5 },
        { "tree_support_max_diameter_increase_to_model", 1.75 },
    });

    const boost::filesystem::path tmp_path =
        boost::filesystem::temp_directory_path() / "orca_test_support_parameters_roundtrip.3mf";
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

    // Project config round-trip
    REQUIRE(loaded_cfg.opt_float("support_base_thickness") == Catch::Approx(1.8));
    REQUIRE(loaded_cfg.opt_float("support_base_xy_spacing_y") == Catch::Approx(3.5));
    REQUIRE(loaded_cfg.option<ConfigOptionPercent>("tree_support_branch_split_ratio")->value == Catch::Approx(75.0));
    REQUIRE(loaded_cfg.opt_float("support_xy_distance_overhang") == Catch::Approx(0.25));
    REQUIRE(loaded_cfg.opt_float("support_interface_skip_height") == Catch::Approx(0.15));
    REQUIRE(loaded_cfg.opt_float("support_min_roof_area") == Catch::Approx(3.0));
    REQUIRE(loaded_cfg.opt_float("support_min_area") == Catch::Approx(0.5));
    REQUIRE(loaded_cfg.opt_float("support_bottom_offset") == Catch::Approx(-0.2));
    REQUIRE(loaded_cfg.option<ConfigOptionPercent>("support_interface_smoothing")->value == Catch::Approx(0.0));
    REQUIRE(loaded_cfg.opt_float("tree_support_collision_extra_gap") == Catch::Approx(0.3));
    REQUIRE(loaded_cfg.option<ConfigOptionPercent>("tree_support_smoothing_factor")->value == Catch::Approx(80.0));
    REQUIRE(loaded_cfg.opt_float("tree_support_bp_diameter") == Catch::Approx(9.0));
    REQUIRE(loaded_cfg.opt_float("tree_support_min_height_to_model") == Catch::Approx(1.5));
    REQUIRE(loaded_cfg.opt_float("tree_support_max_diameter_increase_to_model") == Catch::Approx(1.75));

    // Per-object config round-trip
    REQUIRE(model_in.objects.size() == 1u);
    const DynamicPrintConfig &obj_cfg = model_in.objects.front()->config.get();
    REQUIRE(obj_cfg.opt_float("support_base_thickness") == Catch::Approx(2.4));
    REQUIRE(obj_cfg.opt_float("support_base_xy_spacing_y") == Catch::Approx(4.2));
    REQUIRE(obj_cfg.option<ConfigOptionPercent>("tree_support_branch_split_ratio")->value == Catch::Approx(145.0));
    REQUIRE(obj_cfg.opt_float("support_xy_distance_overhang") == Catch::Approx(0.35));
    REQUIRE(obj_cfg.opt_float("support_interface_skip_height") == Catch::Approx(0.2));
    REQUIRE(obj_cfg.opt_float("support_min_roof_area") == Catch::Approx(2.5));
    REQUIRE(obj_cfg.opt_float("support_min_area") == Catch::Approx(0.75));
    REQUIRE(obj_cfg.opt_float("support_bottom_offset") == Catch::Approx(0.4));
    REQUIRE(obj_cfg.option<ConfigOptionPercent>("support_interface_smoothing")->value == Catch::Approx(25.0));
    REQUIRE(obj_cfg.opt_float("tree_support_collision_extra_gap") == Catch::Approx(0.25));
    REQUIRE(obj_cfg.option<ConfigOptionPercent>("tree_support_smoothing_factor")->value == Catch::Approx(30.0));
    REQUIRE(obj_cfg.opt_float("tree_support_bp_diameter") == Catch::Approx(10.0));
    REQUIRE(obj_cfg.opt_float("tree_support_min_height_to_model") == Catch::Approx(1.8));
    REQUIRE(obj_cfg.opt_float("tree_support_max_diameter_increase_to_model") == Catch::Approx(2.2));
}
