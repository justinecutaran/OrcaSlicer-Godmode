#pragma once

#include "../ExPolygon.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"
#include "../Polyline.hpp"
#include "../PrintConfig.hpp"

#include <cstddef>
#include <vector>

namespace Slic3r {
class DynamicPrintConfig;
class Model;
class PrintObject;
struct SupportParameters;
}

namespace Slic3r::FFFSupport {

struct StabilityButtressSpec
{
    Vec2d                 anchor_xy_s           = Vec2d::Zero(); // scaled XY anchor on model wall
    Vec2d                 outward_dir           = Vec2d(1., 0.); // unit XY outward direction of buttress fin
    Vec2d                 perp_dir              = Vec2d(0., 1.); // unit XY perpendicular to outward_dir
    double                z_bottom_mm           = 0.0;           // bottom Z (mm)
    double                z_top_mm              = 0.0;           // top Z (mm, before extend)
    double                extend_mm             = 0.0;           // extra height above z_top_mm (mm)
    double                base_width_mm         = 8.0;           // outward reach at z_bottom (mm)
    double                top_width_mm          = 0.0;           // outward reach at z_top (mm; 0 = taper to min_reach)
    SupportStabilityTaper taper                 = sstLinear;     // Linear or EaseOut
    double                fin_thickness_mm      = 1.6;           // lateral column thickness (mm)
    double                standoff_mm           = 0.0;           // XY standoff from wall (0 = inherit xy_gap_mm)
    double                inset_mm              = 0.5;           // inward projection before standoff trim (mm)
    double                min_reach_mm          = 1.2;           // minimum outward reach (mm)
    double                base_boost_ratio      = 0.35;          // extra base flare fraction (0.35 = +35%)
    double                base_boost_height_pct = 0.15;          // bottom span fraction receiving base flare (0.15 = 15%)
    int                   connector_lines       = 1;             // 0..3 parallel connector lines
    double                connector_spacing_mm  = 1.5;           // center-to-center spacing (mm)
    double                connector_width_mm    = 0.42;          // resolved connector width (mm)
    double                connector_gap_mm      = 0.0;           // XY gap to model wall (0 = literal zero-gap)
    int                   connector_interval    = 1;             // emit connectors every N layers

    struct WallEnvelopeSample
    {
        double z_mm    = 0.0;
        double w_env_s = 0.0; // scaled signed offset along outward_dir from anchor_xy_s of outermost wall at/above z_mm
    };
    // Sorted ascending by z_mm; populated by build_buttress_specs_from_lines() so stepped overhangs
    // maintain a vertically continuous outer column envelope all the way down to z_bottom_mm.
    std::vector<WallEnvelopeSample> wall_envelope;

    double effective_top_z_mm() const { return z_top_mm + std::max(0.0, extend_mm); }
};

struct ButtressLayerGeometry
{
    Polygons  column_polygons;
    Polygons  connector_polygons;
    Polylines connector_centerlines;
    double    connector_width_mm = 0.42;

    bool empty() const { return column_polygons.empty() && connector_polygons.empty(); }
};

// Builds buttress column specs exclusively from placed ModelObject::buttress_lines.
// Returns empty when no vertical buttress lines have been placed (even if legacy support_vertical_stability is true).
std::vector<StabilityButtressSpec> build_buttress_specs_from_lines(
    const PrintObject       &object,
    const PrintObjectConfig &config,
    const SupportParameters *support_params = nullptr);

// Returns true when legacy automatic vertical stability is enabled in global or object config
// while no object in the model has placed vertical buttress lines.
bool has_legacy_vertical_stability_without_lines(
    const Model              &model,
    const DynamicPrintConfig &global_config);

// Evaluates buttress column polygons (trimmed by standoff) and zero-gap connector bands
// (trimmed only by connector_gap) for a single support layer.
ButtressLayerGeometry generate_buttress_layer_geometry(
    const std::vector<StabilityButtressSpec> &specs,
    double                                    layer_z_mm,
    size_t                                    layer_idx,
    const Polygons                           &object_layer_polys,
    double                                    xy_gap_mm);

// Convenience wrapper returning the union of column_polygons and connector_polygons.
Polygons generate_buttress_layer_polygons(
    const std::vector<StabilityButtressSpec> &specs,
    double                                    layer_z_mm,
    size_t                                    layer_idx,
    const Polygons                           &object_layer_polys,
    double                                    xy_gap_mm);

} // namespace Slic3r::FFFSupport
