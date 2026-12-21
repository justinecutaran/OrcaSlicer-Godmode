#pragma once

#include "Polygon.hpp"
#include "TriangleMesh.hpp"
#include <string>
#include <vector>

namespace Slic3r {

struct HoleFitObservation
{
    double nominal_diameter_mm { 0.0 };
    double measured_diameter_mm { 0.0 };
    double weight { 1.0 };
};

struct SmallHoleCurveFitResult
{
    bool   valid { false };
    double new_xy_hole_compensation_mm { 0.0 };
    double new_small_hole_boost_mm { 0.0 };
    double delta_base_mm { 0.0 };
    double delta_boost_mm { 0.0 };
    double rmse_mm { 0.0 };
};

struct BoltBearingFeatureSpec
{
    int         id { 0 };
    std::string code;
    std::string label;
    std::string category; // "tap", "clearance", "hex", "bearing"
    double      nominal_mm { 0.0 };
    double      center_x_mm { 0.0 };
    double      center_y_mm { 0.0 };
    bool        is_hex { false };
};

// Rotation-invariant effective hole diameter in mm:
// - Uses hydraulic diameter 4*A/P on circular and polygonal holes (exact for circles, hexagons across flats, and squares).
// - Smoothly blends to exact stadium-slot width (P - sqrt(P^2 - 4*pi*A)) / pi on elongated slots at any orientation.
double effective_hole_diameter_mm(const Polygon &hole_scaled);

// Smooth [0, 1] small-hole taper weight:
// - 1.0 at and below min_diam_mm
// - quadratic decay to 0.0 with zero slope at max_diam_mm
// - strictly 0.0 at and above max_diam_mm
double small_hole_taper_weight(double diameter_mm, double min_diam_mm, double max_diam_mm);

// Extra radial hole compensation (mm) added on top of xy_hole_compensation for a hole of diameter_mm.
double small_hole_extra_compensation_mm(double diameter_mm, double boost_mm, double min_diam_mm, double max_diam_mm);

// Closed-form weighted least-squares fit of xy_hole_compensation + small_hole_compensation_boost
// from measured diameters (or fit-score virtual diameters) chained onto previous baseline settings.
SmallHoleCurveFitResult fit_small_hole_compensation_curve(
    const std::vector<HoleFitObservation> &observations,
    double                                 min_diam_mm,
    double                                 max_diam_mm,
    double                                 prev_base_hole_mm,
    double                                 prev_boost_mm);

// Canonical 17-feature Bolt & Bearing Clearance Gauge Block specification (M2-M8 tap/clearance + M3/M4 hex + MR105/625/608 bearings).
const std::vector<BoltBearingFeatureSpec> &standard_bolt_bearing_features();

// Builds a single watertight manifold TriangleMesh for the Bolt & Bearing Clearance Gauge Block.
TriangleMesh make_bolt_bearing_clearance_plate_mesh(double thickness_mm = 6.0, bool include_bearings = true);

} // namespace Slic3r
