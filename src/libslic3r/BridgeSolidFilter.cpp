#include "BridgeSolidFilter.hpp"

#include "ClipperUtils.hpp"
#include "libslic3r.h"

#include <algorithm>

namespace Slic3r {

bool convert_narrow_bridge_slivers_to_solid(
    Surfaces   &surfaces,
    SurfaceType bridge_type,
    float       min_width_scaled,
    float       expansion_min_scaled,
    ExPolygons &solid_zone,
    ExPolygons &sparse_zone)
{
    if (min_width_scaled <= float(SCALED_EPSILON))
        return false;
    if (!std::any_of(surfaces.begin(), surfaces.end(),
                     [bridge_type](const Surface &s) { return s.surface_type == bridge_type; }))
        return false;

    const float half_w = 0.5f * min_width_scaled;
    Surfaces    rebuilt_surfaces;
    rebuilt_surfaces.reserve(surfaces.size());
    ExPolygons  narrow_collars;

    for (Surface &surface : surfaces) {
        if (surface.surface_type != bridge_type) {
            rebuilt_surfaces.emplace_back(std::move(surface));
            continue;
        }
        ExPolygons core = opening_ex(ExPolygons{surface.expolygon}, half_w);
        ExPolygons kept = core.empty()
            ? ExPolygons{}
            : intersection_ex(offset_ex(core, half_w + float(SCALED_EPSILON)), ExPolygons{surface.expolygon});
        ExPolygons slivers = diff_ex(ExPolygons{surface.expolygon}, kept);
        append(narrow_collars, std::move(slivers));
        for (ExPolygon &k : kept) {
            Surface s(surface, std::move(k));
            rebuilt_surfaces.emplace_back(std::move(s));
        }
    }

    // Always restore rebuilt_surfaces because non-bridge surfaces were moved into it
    // regardless of whether any narrow bridge slivers were found.
    surfaces = std::move(rebuilt_surfaces);

    if (narrow_collars.empty())
        return false;

    narrow_collars = union_ex(narrow_collars);

    // Tie the narrow solid collar cleanly into adjacent sparse infill by expansion_min
    // so it forms a solid anchor before deferred overhang walls print.
    if (!sparse_zone.empty() && expansion_min_scaled > float(SCALED_EPSILON)) {
        ExPolygons anchor = intersection_ex(offset_ex(narrow_collars, expansion_min_scaled), sparse_zone);
        if (!anchor.empty()) {
            sparse_zone = diff_ex(sparse_zone, anchor);
            append(narrow_collars, std::move(anchor));
        }
    }
    append(narrow_collars, std::move(solid_zone));
    solid_zone = union_ex(narrow_collars);
    return true;
}

} // namespace Slic3r
