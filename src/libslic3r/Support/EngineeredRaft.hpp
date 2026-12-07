#pragma once

#include "../Polygon.hpp"
#include "../PrintConfig.hpp"

namespace Slic3r::FFFSupport {

// Shapes a raft footprint to eliminate sharp warping corners:
// - circular == true: encloses each raft island in its minimum enclosing circle.
// - corner_radius_mm > 0: morphologically rounds exterior corners with jtRound.
// When both are inactive, returns footprint unchanged.
Polygons shape_raft_footprint(const Polygons &footprint, bool circular, double corner_radius_mm);

// Applies stress-relief cutouts to raft Layer 1 ONLY (subsequent raft layers bridge solidly over):
// - rflrCenterHollow: removes interior core leaving an outer adhesion ring of margin_mm.
// - rflrCrossX: cuts perpendicular diagonal X slots of width slot_width_mm across each island.
// - rflrCenterAndCross: combines both.
Polygons apply_raft_first_layer_relief(
    const Polygons      &layer1,
    RaftFirstLayerRelief mode,
    double               margin_mm,
    double               slot_width_mm);

// Patterns the topmost raft contact layer directly under the model:
// - rcsBreakawayStruts: places periodic zipper tie-down tabs around the model's perimeter.
// - rcsVelcroRows: generates parallel single-layer contact strips across the footprint.
Polygons apply_raft_contact_style(
    const Polygons  &contact_sheet,
    const Polygons  &model_footprint,
    RaftContactStyle style,
    double           strut_width_mm,
    double           strut_spacing_mm);

} // namespace Slic3r::FFFSupport
