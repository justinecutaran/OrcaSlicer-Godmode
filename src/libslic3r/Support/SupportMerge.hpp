#pragma once

#include "../ExtrusionEntityCollection.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Slic3r {

class PrintObject;
class SupportLayer;
using PrintObjectPtrs  = std::vector<PrintObject*>;
using SupportLayerPtrs = std::vector<SupportLayer*>;

// Clips support extrusions in `collection` (in object-local coords, shifted to plate
// coordinates by `obj_shift`) against `keepout_world` polygons.
// When `clip_base` is true, erSupportMaterial / erSupportTransition paths are clipped.
// When `clip_interface` is true, erSupportMaterialInterface paths are clipped.
// Surviving loop segments that were partially clipped become ExtrusionPaths so the
// support seamlessly abuts the keepout boundary without double extrusion.
void clip_support_extrusion_collection(
    ExtrusionEntityCollection &collection,
    const Polygons            &keepout_world,
    const Point               &obj_shift,
    bool                       clip_base,
    bool                       clip_interface);

// Combines / merges overlapping supports across distinct PrintObjects on the same plate
// (in ByLayer mode) so overlapping support regions are printed once as a unified support
// instead of double-extruding and triggering G-code path conflicts.
// Returns the number of overlapping support layer pairs merged.
size_t merge_overlapping_supports_between_objects(
    PrintObjectPtrs &objects,
    bool             enable_merge,
    bool             is_by_object_sequence = false);

// S10: Support layers produced by one partitioned zone run on a single PrintObject.
// `override_id == 0` identifies the default zone; `override_id > 0` identifies a
// geometry-overridden SupportIslandOverride zone.
struct ZoneSupportLayers
{
    uint32_t         override_id { 0 };
    SupportLayerPtrs layers;
};

// S10: Collision-free, Z-aligned merge of support layers generated across multiple
// partitioned zones on the same PrintObject.
// Takes ownership of all SupportLayer* in `zones`, resolves XY overlaps between
// vertically overlapping layers (overridden zones have priority over Zone 0; support
// interfaces take priority over support bases), deduplicates raft layers above
// `raft_top_z`, merges coincident-Z layers, and writes the sorted result into
// `object.support_layers_mut()`.
void merge_support_layer_zones(
    PrintObject                    &object,
    std::vector<ZoneSupportLayers> &zones,
    double                          raft_top_z = 0.0);

} // namespace Slic3r
