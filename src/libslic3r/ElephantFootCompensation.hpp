#ifndef slic3r_ElephantFootCompensation_hpp_
#define slic3r_ElephantFootCompensation_hpp_

#include "ExPolygon.hpp"
#include "PrintConfig.hpp"
#include <cstddef>
#include <vector>

namespace Slic3r {

class Flow;

ExPolygon  elephant_foot_compensation(const ExPolygon  &input, double min_countour_width, const double compensation);
ExPolygons elephant_foot_compensation(const ExPolygons &input, double min_countour_width, const double compensation);
ExPolygon  elephant_foot_compensation(const ExPolygon  &input, const Flow &external_perimeter_flow, const double compensation);
ExPolygons elephant_foot_compensation(const ExPolygons &input, const Flow &external_perimeter_flow, const double compensation);

// Computes the [0, 1] elephant-foot compensation multiplier for a layer.
// When max_height_mm > 0, uses exact layer bottom Z height (strictly 0 for layer_bottom_z >= max_height_mm).
// Otherwise falls back to layer index against max_layers (stock behavior for efpLinear).
double elephant_foot_taper_factor(
    size_t              layer_id,
    double              layer_bottom_z,
    double              max_height_mm,
    int                 max_layers,
    ElephantFootProfile profile);

// Applies independent outer-contour and internal-hole elephant-foot compensation.
// contour_comp_mm > 0 shrinks outer contours inward (thin-wall safe);
// hole_comp_mm > 0 enlarges internal holes outward (0 leaves holes untouched, < 0 shrinks holes).
ExPolygons elephant_foot_compensation_contour_holes(
    const ExPolygons &input,
    double            min_contour_width,
    double            contour_comp_mm,
    double            hole_comp_mm);

ExPolygons elephant_foot_compensation_contour_holes(
    const ExPolygons &input,
    const Flow       &external_perimeter_flow,
    double            contour_comp_mm,
    double            hole_comp_mm);

// Computes the [0, 1] ironing elephant-foot compensation multiplier at depth_layers / depth_z_mm
// below an ironed top surface (depth == 0 at the ironed top surface itself -> 1.0; strictly 0 at/below cutoff).
double ironing_elephant_foot_taper_factor(
    size_t              depth_layers,
    double              depth_z_mm,
    double              max_height_mm,
    int                 max_layers,
    ElephantFootProfile profile);

// Applies ironing elephant-foot compensation ONLY to regions under ironed_top_region,
// leaving continuing walls (continuing_upper) and non-ironed islands completely untouched.
ExPolygons apply_ironing_elephant_foot_compensation(
    const ExPolygons &layer_slices,
    const ExPolygons &ironed_top_region,
    const ExPolygons &continuing_upper,
    double            min_contour_width,
    double            contour_comp_mm,
    double            hole_comp_mm,
    bool              separate_contour_hole);

// Insets layer_boundary for ironing paths with independent outer-edge inset and optional extra hole pullback.
ExPolygons inset_ironing_area_contour_holes(
    const Polygons   &ironing_polys,
    const ExPolygons &layer_boundary,
    double            outer_inset_scaled,
    double            extra_hole_inset_scaled);

} // Slic3r

#endif /* slic3r_ElephantFootCompensation_hpp_ */
