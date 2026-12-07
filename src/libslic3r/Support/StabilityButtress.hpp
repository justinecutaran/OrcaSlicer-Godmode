#pragma once

#include "../ExPolygon.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"
#include "../PrintConfig.hpp"

#include <vector>

namespace Slic3r {
class PrintObject;
}

namespace Slic3r::FFFSupport {

struct StabilityButtressSpec
{
    Vec2d  center           = Vec2d::Zero(); // scaled coords
    Vec2d  weak_axis        = Vec2d(1., 0.); // unit vector along narrowest footprint axis
    Vec2d  strong_axis      = Vec2d(0., 1.); // unit vector perpendicular to weak_axis
    double half_weak_s      = 0.0;           // half-width of footprint along weak_axis (scaled)
    double half_strong_s    = 0.0;           // half-width of footprint along strong_axis (scaled)
    bool   cruciform        = false;         // true for near-square/circular slender columns (4 radial fins)
    double max_z_mm         = 0.0;           // height up to which the buttress tapers (mm)
    double base_width_mm    = 8.0;           // outward base reach at z = 0 (mm)
    double fin_thickness_mm = 2.4;           // fin wall thickness (mm)
};

// Analyzes footprint islands and total object height to identify tall, slender, vertically unstable bodies.
std::vector<StabilityButtressSpec> analyze_vertical_stability(
    const ExPolygons &base_footprint,
    double            model_height_mm,
    double            min_aspect_ratio,
    double            height_ratio_pct,
    double            buttress_width_mm);

std::vector<StabilityButtressSpec> analyze_vertical_stability(
    const PrintObject       &object,
    const PrintObjectConfig &config);

// Generates tapered buttress fin polygons for a given support layer Z, trimmed by object_layer_polys + xy_gap_mm.
Polygons generate_buttress_layer_polygons(
    const std::vector<StabilityButtressSpec> &specs,
    double                                    layer_z_mm,
    const Polygons                           &object_layer_polys,
    double                                    xy_gap_mm);

} // namespace Slic3r::FFFSupport
