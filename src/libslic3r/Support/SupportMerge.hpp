#pragma once

#include "../ExtrusionEntityCollection.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"

#include <cstddef>
#include <vector>

namespace Slic3r {

class PrintObject;
using PrintObjectPtrs = std::vector<PrintObject*>;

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

} // namespace Slic3r
