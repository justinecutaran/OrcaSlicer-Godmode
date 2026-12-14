#pragma once

#include "../AABBTreeLines.hpp"
#include "../ExPolygon.hpp"
#include "../Line.hpp"
#include "../Point.hpp"

#include <cstdint>
#include <vector>

namespace Slic3r {

enum class OverhangGeometryType : uint8_t {
    None     = 0, // Supported segment (below min_overhang_pct threshold)
    Straight = 1, // Straight or gentle-radius overhang (R > max_radius_mm)
    Convex   = 2, // Outward-curving overhang (filament tension pulls toward lower layer)
    Concave  = 3, // Inward-curving overhang (filament tension pulls into open air)
};

struct OverhangGeometryProfile {
    double speed_value      = 0.0;  // mm/s or % (0 = inherit)
    bool   speed_is_percent = false;
    double flow_ratio       = 0.0;  // extrusion multiplier (0 = inherit)
    double acceleration     = 0.0;  // mm/s^2 (0 = inherit)
    int    fan_speed        = -1;   // -1 = inherit; 0..100 = exact fan %
};

struct OverhangGeometryConfig {
    bool   enabled          = false;
    double min_overhang_pct = 25.0; // unsupported percentage threshold (0..100)
    double max_radius_mm    = 25.0; // radius <= max_radius_mm is classified Convex/Concave
    OverhangGeometryProfile straight;
    OverhangGeometryProfile convex;
    OverhangGeometryProfile concave;

    const OverhangGeometryProfile &profile_for(OverhangGeometryType type) const
    {
        switch (type) {
        case OverhangGeometryType::Convex:  return convex;
        case OverhangGeometryType::Concave: return concave;
        case OverhangGeometryType::Straight:
        case OverhangGeometryType::None:
        default:                            return straight;
        }
    }
};

// Classify every segment i (from points[i] to points[i + 1]) of an unscaled 2D/3D polyline
// into None / Straight / Convex / Concave using Menger circumcircle curvature and the
// orientation-invariant signed-distance gradient of the lower layer's boundaries.
//
// `seg_overlaps` has size >= points.size() - 1 (overlap in [0, 1] for each segment).
// Returns a vector of size points.size() where index i stores segment i's classification
// (and the final endpoint copies the last segment's classification).
std::vector<OverhangGeometryType> classify_polyline_overhang_geometry(
    const std::vector<Vec2d>                    &points_mm,
    const std::vector<float>                    &seg_overlaps,
    bool                                         is_overhang_perimeter,
    const AABBTreeLines::LinesDistancer<Linef3> &prev_boundaries,
    double                                       min_overhang_pct,
    double                                       max_radius_mm);

// Classify every segment i (from points[i] to points[i + 1]) of an outer-wall polyline
// into Straight / Convex / Concave regardless of overhang percentage, using Menger
// circumcircle curvature and the signed-distance gradient of the current layer's boundaries.
// Returns a vector of size points.size() where index i stores segment i's classification
// (and the final endpoint copies the last segment's classification).
std::vector<OverhangGeometryType> classify_polyline_wall_geometry(
    const std::vector<Vec2d>                    &points_mm,
    const AABBTreeLines::LinesDistancer<Linef3> &curr_boundaries,
    double                                       max_radius_mm);

// Returns true if any overhanging boundary arc (contour or hole) of `island` curves
// concavely (inward pull directed away from `lower_slices` into empty air) with
// overhang >= `min_overhang_mm` and radius <= `max_radius_mm`.
bool island_has_concave_overhang(
    const ExPolygon  &island,
    const ExPolygons *lower_slices,
    double            min_overhang_mm,
    double            max_radius_mm);

} // namespace Slic3r
