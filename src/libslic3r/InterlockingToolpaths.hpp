#pragma once

#include <string>

namespace Slic3r {

class PrintObject;

// Compute the auto inner-wall flow multiplier for Stagger perimeters from bead width & height.
// Fills the half-layer diamond void between adjacent rounded beads; clamped to [1.02, 1.05].
double compute_auto_stagger_perimeters_flow(double width_mm, double height_mm);

// Parse stagger_perimeters_flow ("auto" or numeric float string) and clamp manual values to [1.00, 1.08].
double resolve_stagger_perimeters_flow(const std::string &spec, double width_mm, double height_mm);

// Returns true if any printing region on the object has Mode A (stagger_perimeters)
// or Mode C (non_planar_sine_interlock) enabled while spiral_mode is off.
bool object_needs_interlocking_toolpaths(const PrintObject &object);

// Apply Mode A (Stagger perimeters) and Mode C (Non-planar sine interlock) in-place to
// the object's generated perimeters and fills. Leaves external perimeters on nominal print_z
// with unchanged flow, width, and centerline, and never modifies support layers.
void apply_interlocking_toolpaths(PrintObject &object);

} // namespace Slic3r
