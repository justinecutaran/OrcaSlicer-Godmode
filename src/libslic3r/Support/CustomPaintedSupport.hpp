#pragma once

#include "../PaintedSupport.hpp"
#include "../Polygon.hpp"
#include "../TriangleMesh.hpp"
#include "SupportMerge.hpp"

#include <vector>

namespace Slic3r {
class PrintObject;
class PrintObjectConfig;
}

namespace Slic3r::FFFSupport {

inline constexpr uint32_t kCustomPaintedZoneId = 0x40000000u;

// Computes the effective Z-gap when exact_top_z is disabled (layer-snapped to object layer height).
double compute_effective_snapped_top_z_gap(double requested_top_z_gap_mm, double layer_height_mm);

// Generates high-priority ZoneSupportLayers for all custom-geometry PaintedSupportEntity entries
// (SolidLineWall, TriangularFin, WallGusset) attached to `object.model_object()`.
// Pure slicer geometry with zero GUI dependencies.
std::vector<ZoneSupportLayers> generate_custom_painted_support_zones(
    PrintObject             &object,
    const PrintObjectConfig &support_config);

// Builds a lightweight 3D preview triangle mesh (in world coordinates) for a single custom
// PaintedSupportEntity (`SolidLineWall`, `TriangularFin`, or `WallGusset`) for instant
// translucent viewport preview in GLGizmoFdmSupports without running a full slice.
indexed_triangle_set build_painted_support_preview_mesh(
    const PaintedSupportEntity &entity,
    const Transform3d          &instance_trafo,
    double                      build_plate_z = 0.0,
    double                      default_line_width_mm = 0.42);

} // namespace Slic3r::FFFSupport
