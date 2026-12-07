#pragma once

#include "ExPolygon.hpp"
#include "Surface.hpp"

namespace Slic3r {

// Converts narrow bridge surfaces of `bridge_type` into solidly anchored solid regions
// (unioned into `solid_zone`, with optional sparse-anchor expansion into `sparse_zone`).
// Surfaces of other types are preserved. Returns true if any conversion happened.
//
// Uses geodesic morphological reconstruction:
//   core = opening_ex(bridge, half_w)
//   kept = intersection_ex(offset_ex(core, half_w + SCALED_EPSILON), bridge)
//   slivers = diff_ex(bridge, kept)
bool convert_narrow_bridge_slivers_to_solid(
    Surfaces   &surfaces,
    SurfaceType bridge_type, // stBottomBridge or stInternalBridge
    float       min_width_scaled,
    float       expansion_min_scaled,
    ExPolygons &solid_zone,
    ExPolygons &sparse_zone);

} // namespace Slic3r
