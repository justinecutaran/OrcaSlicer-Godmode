#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "test_support_interface_helpers.hpp"

#include <string>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

SupportExtrusionStats slice_and_collect_support_stats(const TriangleMesh &mesh, const DynamicPrintConfig &cfg)
{
    Print print;
    Model model;
    init_print({ mesh }, print, model, cfg);
    print.process();
    REQUIRE(print.objects().size() == 1u);
    return collect_support_extrusion_stats(*print.objects().front());
}

} // namespace

TEST_CASE("Flat overhang produces configured top interface layers across support styles", "[SupportInterface][support][interface]")
{
    const std::string style = GENERATE(
        std::string("grid"),
        std::string("snug"),
        std::string("tree_slim"),
        std::string("tree_strong"),
        std::string("tree_hybrid"),
        std::string("organic"));
    const int    top_layers = GENERATE(1, 2, 3);
    const bool   indep_lh   = GENERATE(false, true);
    const double top_z      = GENERATE(0.0, 0.2);

    CAPTURE(style, top_layers, indep_lh, top_z);

    TriangleMesh       mesh = make_flat_overhang_slab_mesh();
    DynamicPrintConfig cfg  = make_support_interface_test_config(style, top_layers, 0, indep_lh, top_z, 0.2, false, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    REQUIRE(stats.total_base_entities > 0);
    REQUIRE(stats.total_interface_entities > 0);
    REQUIRE(stats.total_interface_length_mm > 50.0);
    REQUIRE(static_cast<int>(stats.interface_z_layers.size()) == top_layers);
    REQUIRE_THAT(*stats.interface_z_layers.rbegin(), Catch::Matchers::WithinAbs(10.0 - top_z, 0.25));
}

TEST_CASE("Flat overhang retains top interface layers across interface spacing settings", "[SupportInterface][support][interface]")
{
    const std::string style = GENERATE(
        std::string("grid"),
        std::string("snug"),
        std::string("tree_slim"),
        std::string("organic"));
    const double spacing = GENERATE(0.0, 0.2, 0.5);

    CAPTURE(style, spacing);

    TriangleMesh       mesh = make_flat_overhang_slab_mesh();
    DynamicPrintConfig cfg  = make_support_interface_test_config(style, 2, 0, true, 0.2, spacing, false, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    REQUIRE(stats.total_interface_entities > 0);
    REQUIRE(stats.interface_z_layers.size() == 2u);
    REQUIRE(stats.total_interface_length_mm > 50.0);
}

TEST_CASE("Small isolated overhang island retains top interface layers across support styles", "[SupportInterface][support][interface]")
{
    const std::string style = GENERATE(
        std::string("grid"),
        std::string("snug"),
        std::string("tree_slim"),
        std::string("tree_strong"),
        std::string("tree_hybrid"),
        std::string("organic"));
    const int    top_layers = GENERATE(1, 2);
    const double top_z      = GENERATE(0.0, 0.2);

    CAPTURE(style, top_layers, top_z);

    TriangleMesh       mesh = make_small_overhang_island_mesh();
    DynamicPrintConfig cfg  = make_support_interface_test_config(style, top_layers, 0, true, top_z, 0.2, false, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    REQUIRE(stats.total_base_entities > 0);
    REQUIRE(stats.total_interface_entities > 0);
    REQUIRE(stats.total_interface_length_mm > 1.0);
    REQUIRE(static_cast<int>(stats.interface_z_layers.size()) == top_layers);
}

TEST_CASE("Thick bridges keep top support interface layers when independent support layer height is disabled", "[SupportInterface][support][interface][Regression]")
{
    const std::string style      = GENERATE(std::string("snug"), std::string("grid"));
    const int         top_layers = GENERATE(1, 2);

    CAPTURE(style, top_layers);

    TriangleMesh       mesh      = make_long_bridge_mesh();
    DynamicPrintConfig cfg_thin  = make_support_interface_test_config(style, top_layers, 0, false, 0.2, 0.2, false, false);
    DynamicPrintConfig cfg_thick = make_support_interface_test_config(style, top_layers, 0, false, 0.2, 0.2, false, true);

    const SupportExtrusionStats r_thin  = slice_and_collect_support_stats(mesh, cfg_thin);
    const SupportExtrusionStats r_thick = slice_and_collect_support_stats(mesh, cfg_thick);

    REQUIRE(r_thin.total_interface_entities > 0);
    REQUIRE(r_thick.total_interface_entities > 0);
    REQUIRE(static_cast<int>(r_thick.interface_z_layers.size()) >= top_layers);
    // Thick bridge support must retain full bridge span interface coverage rather than losing the bridge contact layer.
    REQUIRE(r_thick.total_interface_length_mm >= r_thin.total_interface_length_mm * 0.9);
}

TEST_CASE("Classic tree support keeps bottom interface layers with independent support layer height", "[SupportInterface][support][interface][Regression]")
{
    const std::string style = GENERATE(
        std::string("tree_slim"),
        std::string("tree_strong"),
        std::string("tree_hybrid"));

    CAPTURE(style);

    TriangleMesh       mesh = make_two_tier_overhang_mesh();
    DynamicPrintConfig cfg  = make_support_interface_test_config(style, 2, 2, true, 0.2, 0.2, false, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    // Lower deck top sits at Z = 4.0 mm; upper overhang bottom sits at Z = 14.0 mm.
    REQUIRE(count_interface_layers_in_z_range(stats, 4.0, 7.0) == 2u);
    REQUIRE(count_interface_layers_in_z_range(stats, 12.0, 14.0) == 2u);
}

TEST_CASE("Classic tree support keeps bottom interface layers with a separate interface filament", "[SupportInterface][support][interface][Regression]")
{
    const std::string style = GENERATE(
        std::string("tree_slim"),
        std::string("tree_strong"),
        std::string("tree_hybrid"));

    CAPTURE(style);

    TriangleMesh       mesh = make_overhang_over_model_surface_mesh();
    DynamicPrintConfig cfg  = make_support_interface_test_config(style, 2, 2, true, 0.2, 0.2, false, false);
    cfg.set_deserialize_strict({
        { "support_filament",           1 },
        { "support_interface_filament", 2 },
    });

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    // Lower floor top sits at Z = 4.0 mm; upper ceiling overhang sits at Z = 13.0 mm.
    REQUIRE(has_interface_in_z_range(stats, 4.0, 7.0));
    REQUIRE(has_interface_in_z_range(stats, 11.0, 13.0));
}

TEST_CASE("Snug support with a single top interface layer extrudes interfaces on sloped overhangs", "[SupportInterface][support][interface][Regression]")
{
    TriangleMesh       mesh = make_sloped_overhang_mesh(30.0);
    DynamicPrintConfig cfg  = make_support_interface_test_config("snug", 1, 0, true, 0.2, 0.2, false, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    REQUIRE(stats.total_base_entities > 0);
    REQUIRE(stats.total_interface_entities > 0);
    REQUIRE(stats.interface_z_layers.size() >= 20u);
    REQUIRE(stats.total_interface_length_mm > 200.0);
}

TEST_CASE("Organic tree support recovers top interface layers on sloped overhangs with non-zero top Z gap", "[SupportInterface][support][interface][Regression]")
{
    const int top_layers = GENERATE(1, 2);
    CAPTURE(top_layers);

    TriangleMesh       mesh = make_sloped_overhang_mesh(30.0);
    DynamicPrintConfig cfg  = make_support_interface_test_config("organic", top_layers, 0, true, 0.2, 0.2, false, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    REQUIRE(stats.total_base_entities > 0);
    REQUIRE(stats.total_interface_entities > 0);
    REQUIRE(stats.interface_z_layers.size() >= 20u);
    REQUIRE(stats.total_interface_length_mm > 200.0);
}

TEST_CASE("Two-tier overhang respects buildplate-only while preserving top interfaces across support styles", "[SupportInterface][support][interface]")
{
    const std::string style = GENERATE(
        std::string("grid"),
        std::string("snug"),
        std::string("tree_slim"),
        std::string("tree_strong"),
        std::string("tree_hybrid"),
        std::string("organic"));
    const bool bp_only = GENERATE(false, true);

    CAPTURE(style, bp_only);

    TriangleMesh       mesh = make_two_tier_overhang_mesh();
    DynamicPrintConfig cfg  = make_support_interface_test_config(style, 2, 2, true, 0.2, 0.2, bp_only, false);

    const SupportExtrusionStats stats = slice_and_collect_support_stats(mesh, cfg);

    REQUIRE(count_interface_layers_in_z_range(stats, 12.0, 14.0) == 2u);
    if (bp_only)
        REQUIRE(count_interface_layers_in_z_range(stats, 4.0, 7.0) == 0u);
    else
        REQUIRE(count_interface_layers_in_z_range(stats, 4.0, 7.0) == 2u);
}
