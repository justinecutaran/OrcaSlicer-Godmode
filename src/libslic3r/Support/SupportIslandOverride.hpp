#pragma once

#include "../BoundingBox.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"
#include "../PrintConfig.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

struct SupportIslandSeed {
    Vec3d        seed_point_obj { Vec3d::Zero() };
    Vec3d        seed_normal_obj { Vec3d::UnitZ() };
    double       z_min { 0.0 };
    double       z_max { 0.0 };
    BoundingBoxf bbox_xy;
    Polygons     overhang_footprint_xy; // stored from S6 SupportIslandInfo (consumed by S10)

    bool operator==(const SupportIslandSeed &rhs) const;
    bool operator!=(const SupportIslandSeed &rhs) const { return !(*this == rhs); }

    template<class Archive> void serialize(Archive &ar) {
        ar(seed_point_obj, seed_normal_obj, z_min, z_max, bbox_xy, overhang_footprint_xy);
    }
};

struct SupportIslandOverride {
    uint32_t                       id { 0 };       // unique non-zero ID per ModelObject
    std::string                    name;           // default "Support Island 1", user-renamable
    std::vector<SupportIslandSeed> seeds;          // 1 island, or multiple via Ctrl+click
    DynamicPrintConfig             config;         // explicitly overridden keys only
    std::string                    support_preset_name;
    SupportPresetScope             support_preset_scope { SupportPresetScope::SpeedsAndDynamics };
    bool                           orphaned { false }; // runtime status only (not serialized)

    bool operator==(const SupportIslandOverride &rhs) const;
    bool operator!=(const SupportIslandOverride &rhs) const { return !(*this == rhs); }

    template<class Archive> void serialize(Archive &ar) {
        ar(id, name, seeds, config, support_preset_name, support_preset_scope);
    }
};

using SupportIslandOverrides = std::vector<SupportIslandOverride>;

// Input layer slice polygons used to build connected 3D support components in SupportCommon.
struct SupportIslandLayerInput {
    size_t   layer_index { 0 };
    double   bottom_z { 0.0 };
    double   print_z { 0.0 };
    Polygons polygons; // in PrintObject slice frame
};

// A connected 3D support island component extracted from support layers.
struct SupportIslandComponent {
    uint32_t                                 component_id { 0 }; // 1-based deterministic order
    double                                   z_min { 0.0 };
    double                                   z_max { 0.0 };
    BoundingBoxf                             bbox_xy;            // in ModelObject XY mm (shifted by center_offset_mm)
    std::vector<std::pair<size_t, Polygons>> polygons_by_layer;  // (layer_index, slice-frame polygons)
};

// Allocates the next unique non-zero override ID for a ModelObject.
uint32_t next_support_island_override_id(const SupportIslandOverrides &overrides);

// Builds a default unique human-readable name ("Support Island 1", "Support Island 2", ...).
std::string make_default_support_island_name(const SupportIslandOverrides &overrides);

// Finds an override by ID (returns nullptr if not found).
const SupportIslandOverride* find_support_island_override(const SupportIslandOverrides &overrides, uint32_t id);
SupportIslandOverride*       find_support_island_override(SupportIslandOverrides &overrides, uint32_t id);

// Groups per-layer support polygons into connected 3D components using the exact same
// XY overlap adjacency and deterministic ordering as S6 Live Preview.
std::vector<SupportIslandComponent> group_support_island_components(
    const std::vector<SupportIslandLayerInput> &layers,
    const Vec2d                                &center_offset_mm = Vec2d::Zero());

// Matches a single connected support component to the best SupportIslandOverride (0 = no match).
// Rule: (1) any layer polygon contains seed_point_obj.xy within 2.0 mm AND Z ranges overlap,
// OR (2) best XY bbox IoU > 0.5 with overlapping Z range. Tie-breaker: lowest override.id.
uint32_t match_support_island_to_override(
    const SupportIslandComponent &comp,
    const Vec2d                  &center_offset_mm,
    const SupportIslandOverrides &overrides);

// Matches all components against `overrides`, returning a vector parallel to `comps` with
// matched `override.id` (0 = unoverridden). Optionally outputs the sorted list of matched override IDs.
std::vector<uint32_t> match_all_support_islands(
    const std::vector<SupportIslandComponent> &comps,
    const Vec2d                               &center_offset_mm,
    const SupportIslandOverrides              &overrides,
    std::vector<uint32_t>                     *matched_override_ids_out = nullptr);

// Resolves a PrintObjectConfig for one SupportIslandOverride with strict S8/S9 precedence:
//   island.config > resolve_support_process_overlay(..., island.preset, island.scope) > object_support_cfg > global.
PrintObjectConfig resolve_effective_island_support_config(
    const DynamicPrintConfig                        &global_full_config,
    const PrintObjectConfig                         &object_effective_support_cfg,
    const SupportIslandOverride                     &island_override,
    const std::map<std::string, DynamicPrintConfig> &preset_snapshots,
    size_t                                           num_extruders = 1);

// Returns true if `ov` (or its referenced preset in FullSupport scope) overrides any
// geometry-level support key from `support_island_geometry_keys()` (used by S9 gating & S10 fast-path).
bool support_island_override_has_geometry_keys(
    const SupportIslandOverride                     &ov,
    const std::map<std::string, DynamicPrintConfig> *preset_snapshots = nullptr);

// S10: Transient overhang inclusion/exclusion mask used to partition support generator runs per island zone.
// All polygons are stored in PrintObject slice-frame scaled coordinates.
struct SupportZoneMask {
    struct Region {
        Polygons area_xy;
        double   z_min { 0.0 };
        double   z_max { 0.0 };
    };

    std::vector<Region> include_regions; // non-empty for geometry-overridden Zone k (k >= 1)
    std::vector<Region> exclude_regions; // non-empty for default Zone 0 (union of Zone 1..K regions)

    bool empty() const { return include_regions.empty() && exclude_regions.empty(); }

    // Filters slice-frame polygons at layer print_z against include/exclude regions.
    Polygons   filter_polygons(const Polygons &polys, double z_mm) const;
    ExPolygons filter_expolygons(const ExPolygons &expolys, double z_mm) const;
    bool       contains_point(const Point &pt_slice, double z_mm) const;
};

// Builds slice-frame SupportZoneMask::Region entries from a SupportIslandOverride's seeds.
// Expands each seed's overhang_footprint_xy (or bbox_xy fallback) by `expand_xy_mm`,
// pads z_min downward by `pad_z_bottom_mm`, and pads z_max upward by `pad_z_top_mm`
// so the overhang layer directly above the support island's top contact is reliably captured.
std::vector<SupportZoneMask::Region> build_support_zone_mask_regions(
    const SupportIslandOverride &ov,
    const Vec2d                 &center_offset_mm,
    double                       expand_xy_mm,
    double                       pad_z_bottom_mm,
    double                       pad_z_top_mm);

} // namespace Slic3r
