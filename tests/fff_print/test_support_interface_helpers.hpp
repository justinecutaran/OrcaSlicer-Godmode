#ifndef SLIC3R_TEST_SUPPORT_INTERFACE_HELPERS_HPP
#define SLIC3R_TEST_SUPPORT_INTERFACE_HELPERS_HPP

#include "test_helpers.hpp"

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Slic3r::Test {

struct SupportRoleLayerSummary {
    double print_z { 0.0 };
    double height  { 0.0 };
    size_t base_entities { 0 };
    size_t interface_entities { 0 };
    size_t transition_entities { 0 };
    double base_length_mm { 0.0 };
    double interface_length_mm { 0.0 };
    BoundingBoxf interface_bbox_xy;
    BoundingBoxf base_bbox_xy;
};

struct SupportExtrusionStats {
    size_t total_base_entities { 0 };
    size_t total_interface_entities { 0 };
    size_t total_transition_entities { 0 };
    double total_base_length_mm { 0.0 };
    double total_interface_length_mm { 0.0 };
    std::vector<SupportRoleLayerSummary> layers;
    std::set<double> base_z_layers;
    std::set<double> interface_z_layers;
};

inline void accumulate_support_entity(const ExtrusionEntity *entity, SupportRoleLayerSummary &summary)
{
    if (!entity)
        return;
    if (const auto *eec = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        for (const ExtrusionEntity *child : eec->entities)
            accumulate_support_entity(child, summary);
        return;
    }

    const ExtrusionRole role = entity->role();
    const double len_mm = unscale<double>(entity->length());
    Points pts;
    entity->collect_points(pts);

    auto merge_pts = [&pts](BoundingBoxf &bbox) {
        for (const Point &pt : pts)
            bbox.merge(Vec2d(unscale<double>(pt.x()), unscale<double>(pt.y())));
    };

    if (role == ExtrusionRole::erSupportMaterialInterface) {
        ++summary.interface_entities;
        summary.interface_length_mm += len_mm;
        merge_pts(summary.interface_bbox_xy);
    } else if (role == ExtrusionRole::erSupportMaterial) {
        ++summary.base_entities;
        summary.base_length_mm += len_mm;
        merge_pts(summary.base_bbox_xy);
    } else if (role == ExtrusionRole::erSupportTransition) {
        ++summary.transition_entities;
        summary.base_length_mm += len_mm;
        merge_pts(summary.base_bbox_xy);
    }
}

inline SupportExtrusionStats collect_support_extrusion_stats(const PrintObject &obj)
{
    SupportExtrusionStats stats;
    for (const SupportLayer *layer : obj.support_layers()) {
        if (!layer)
            continue;
        SupportRoleLayerSummary summary;
        summary.print_z = layer->print_z;
        summary.height  = layer->height;
        accumulate_support_entity(&layer->support_fills, summary);
        stats.total_base_entities       += summary.base_entities;
        stats.total_interface_entities  += summary.interface_entities;
        stats.total_transition_entities += summary.transition_entities;
        stats.total_base_length_mm      += summary.base_length_mm;
        stats.total_interface_length_mm += summary.interface_length_mm;
        if (summary.base_entities > 0)
            stats.base_z_layers.insert(summary.print_z);
        if (summary.interface_entities > 0)
            stats.interface_z_layers.insert(summary.print_z);
        stats.layers.push_back(std::move(summary));
    }
    return stats;
}

inline size_t count_interface_layers_in_z_range(const SupportExtrusionStats &stats, double z_min, double z_max)
{
    size_t count = 0;
    for (const SupportRoleLayerSummary &l : stats.layers) {
        if (l.interface_entities > 0 && l.print_z >= z_min - EPSILON && l.print_z <= z_max + EPSILON)
            ++count;
    }
    return count;
}

inline bool has_interface_in_z_range(const SupportExtrusionStats &stats, double z_min, double z_max)
{
    return count_interface_layers_in_z_range(stats, z_min, z_max) > 0;
}

inline bool has_base_in_z_range(const SupportExtrusionStats &stats, double z_min, double z_max)
{
    for (const SupportRoleLayerSummary &l : stats.layers) {
        if (l.base_entities > 0 && l.print_z >= z_min - EPSILON && l.print_z <= z_max + EPSILON)
            return true;
    }
    return false;
}

inline bool has_interface_covering_xy_in_z_range(const SupportExtrusionStats &stats,
                                                 const BoundingBoxf &expected_xy,
                                                 double z_min, double z_max)
{
    for (const SupportRoleLayerSummary &l : stats.layers) {
        if (l.interface_entities > 0 && l.print_z >= z_min - EPSILON && l.print_z <= z_max + EPSILON) {
            if (l.interface_bbox_xy.defined && l.interface_bbox_xy.overlap(expected_xy))
                return true;
        }
    }
    return false;
}

// Flat cantilever overhang slab at Z = 10 mm above build plate (16x16 mm overhang area).
inline TriangleMesh make_flat_overhang_slab_mesh()
{
    TriangleMesh pillar = make_cube(10.0, 16.0, 11.0);
    TriangleMesh slab   = make_cube(26.0, 16.0, 3.0);
    slab.translate(0.f, 0.f, 10.f);
    pillar.merge(slab);
    return pillar;
}

// Small isolated overhang tab (< 2 mm wide, area ~ 3.24 mm^2 >= 1.0 mm^2) at Z = 10 mm.
inline TriangleMesh make_small_overhang_island_mesh()
{
    TriangleMesh pillar = make_cube(12.0, 12.0, 11.0);
    TriangleMesh tab    = make_cube(3.8, 1.8, 3.0);
    // 2.0 mm overlap into pillar + 1.8 mm protruding overhang -> 1.8 x 1.8 mm^2 overhang
    tab.translate(10.f, 5.1f, 10.f);
    pillar.merge(tab);
    return pillar;
}

// Long horizontal bridge spanning 24 mm between two pillars at Z = 10 mm.
inline TriangleMesh make_long_bridge_mesh()
{
    TriangleMesh left_pillar  = make_cube(6.0, 12.0, 11.0);
    TriangleMesh right_pillar = make_cube(6.0, 12.0, 11.0);
    right_pillar.translate(30.f, 0.f, 0.f);
    TriangleMesh deck = make_cube(36.0, 12.0, 3.0);
    deck.translate(0.f, 0.f, 10.f);
    left_pillar.merge(right_pillar);
    left_pillar.merge(deck);
    return left_pillar;
}

// Sloped overhang wing rising from Z = 4 mm to Z = 14 mm at slope_deg from horizontal (30 or 45 deg).
inline TriangleMesh make_sloped_overhang_mesh(double slope_deg)
{
    indexed_triangle_set its;
    const float y0 = 0.f, y1 = 16.f;
    const float dx = float(10.0 / std::tan(slope_deg * M_PI / 180.0));
    its.vertices = {
        { 8.f,       y0, 4.f  }, // 0
        { 10.f,      y0, 4.f  }, // 1
        { 10.f + dx, y0, 14.f }, // 2
        { 8.f,       y0, 14.f }, // 3
        { 8.f,       y1, 4.f  }, // 4
        { 10.f,      y1, 4.f  }, // 5
        { 10.f + dx, y1, 14.f }, // 6
        { 8.f,       y1, 14.f }, // 7
    };
    its.indices = {
        { 0, 1, 2 }, { 0, 2, 3 },
        { 4, 6, 5 }, { 4, 7, 6 },
        { 0, 4, 5 }, { 0, 5, 1 },
        { 3, 2, 6 }, { 3, 6, 7 },
        { 0, 3, 7 }, { 0, 7, 4 },
        { 1, 5, 6 }, { 1, 6, 2 },
    };
    TriangleMesh base = make_cube(10.0, 16.0, 14.0);
    TriangleMesh wing(its);
    base.merge(wing);
    return base;
}

// 45-degree sloped overhang wing rising from Z = 4 mm to Z = 14 mm.
inline TriangleMesh make_45deg_overhang_mesh()
{
    return make_sloped_overhang_mesh(45.0);
}

// Two-tier overhang: lower shelf at Z = 0..4 mm (X = 0..24), upper overhang at Z = 14..17 mm (X = 0..38).
// Overhang portion X = 10..24 rests over the lower deck; X = 24..38 rests over the build plate.
inline TriangleMesh make_two_tier_overhang_mesh()
{
    TriangleMesh lower_deck = make_cube(24.0, 24.0, 4.0);
    TriangleMesh pillar     = make_cube(10.0, 24.0, 15.0);
    TriangleMesh upper_slab = make_cube(38.0, 24.0, 3.0);
    upper_slab.translate(0.f, 0.f, 14.f);
    lower_deck.merge(pillar);
    lower_deck.merge(upper_slab);
    return lower_deck;
}

// Overhang slab at Z = 13 mm resting directly over a lower model top surface at Z = 4 mm.
inline TriangleMesh make_overhang_over_model_surface_mesh()
{
    TriangleMesh lower_plate = make_cube(40.0, 24.0, 4.0);
    TriangleMesh pillar      = make_cube(10.0, 24.0, 14.0);
    TriangleMesh upper_slab  = make_cube(30.0, 24.0, 3.0);
    upper_slab.translate(0.f, 0.f, 13.f);
    lower_plate.merge(pillar);
    lower_plate.merge(upper_slab);
    return lower_plate;
}

inline DynamicPrintConfig make_support_interface_test_config(
    const std::string &style,
    int top_interface_layers,
    int bottom_interface_layers,
    bool independent_support_lh,
    double top_z_distance,
    double interface_spacing,
    bool on_build_plate_only,
    bool thick_bridges)
{
    const bool is_tree_style =
        style == "tree_slim" || style == "tree_strong" || style == "tree_hybrid" || style == "organic";
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "enable_support",                   1 },
        { "support_type",                     is_tree_style ? "tree(auto)" : "normal(auto)" },
        { "support_style",                    style },
        { "support_threshold_angle",          50 },
        { "support_interface_top_layers",     top_interface_layers },
        { "support_interface_bottom_layers",  bottom_interface_layers },
        { "independent_support_layer_height", independent_support_lh ? 1 : 0 },
        { "support_top_z_distance",           top_z_distance },
        { "support_bottom_z_distance",        top_z_distance },
        { "support_interface_spacing",        interface_spacing },
        { "support_bottom_interface_spacing", interface_spacing },
        { "support_on_build_plate_only",      on_build_plate_only ? 1 : 0 },
        { "thick_bridges",                    thick_bridges ? 1 : 0 },
        { "bridge_no_support",                0 },
        { "layer_height",                     0.2 },
        { "initial_layer_print_height",       0.2 },
    });
    return cfg;
}

} // namespace Slic3r::Test

#endif // SLIC3R_TEST_SUPPORT_INTERFACE_HELPERS_HPP
