#include "StabilityButtress.hpp"

#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../Layer.hpp"
#include "../Print.hpp"
#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace Slic3r::FFFSupport {

namespace {

Polygon make_fin_rect(const Vec2d &origin, const Vec2d &dir, const Vec2d &perp, double start_dist, double end_dist, double half_thick)
{
    const Vec2d p0 = origin + dir * start_dist - perp * half_thick;
    const Vec2d p1 = origin + dir * end_dist   - perp * half_thick;
    const Vec2d p2 = origin + dir * end_dist   + perp * half_thick;
    const Vec2d p3 = origin + dir * start_dist + perp * half_thick;

    Polygon poly;
    poly.points.reserve(4);
    const Vec2d pts[4] = { p0, p1, p2, p3 };
    for (const Vec2d &p : pts)
        poly.points.emplace_back(
            static_cast<coord_t>(std::llround(p.x())),
            static_cast<coord_t>(std::llround(p.y())));
    poly.make_counter_clockwise();
    return poly;
}

} // namespace

std::vector<StabilityButtressSpec> analyze_vertical_stability(
    const ExPolygons &base_footprint,
    double            model_height_mm,
    double            min_aspect_ratio,
    double            height_ratio_pct,
    double            buttress_width_mm)
{
    std::vector<StabilityButtressSpec> specs;
    if (base_footprint.empty() || model_height_mm <= EPSILON)
        return specs;

    const double min_ar    = std::max(1.0, min_aspect_ratio);
    const double h_ratio   = std::clamp(height_ratio_pct, 20.0, 95.0) * 0.01;
    const double b_width   = std::clamp(buttress_width_mm, 2.0, 50.0);

    for (const ExPolygon &island : base_footprint) {
        const Points &pts = island.contour.points;
        if (pts.size() < 3)
            continue;

        // Compute centroid and 2x2 covariance matrix to find principal footprint axes.
        Vec2d mean = Vec2d::Zero();
        for (const Point &p : pts)
            mean += p.cast<double>();
        mean /= static_cast<double>(pts.size());

        double cxx = 0.0, cxy = 0.0, cyy = 0.0;
        for (const Point &p : pts) {
            const Vec2d d = p.cast<double>() - mean;
            cxx += d.x() * d.x();
            cxy += d.x() * d.y();
            cyy += d.y() * d.y();
        }
        const double inv_n = 1.0 / static_cast<double>(pts.size());
        cxx *= inv_n;
        cxy *= inv_n;
        cyy *= inv_n;

        // Principal angle of major eigenvector.
        const double theta = 0.5 * std::atan2(2.0 * cxy, cxx - cyy);
        Vec2d axis_a(std::cos(theta), std::sin(theta));
        Vec2d axis_b(-axis_a.y(), axis_a.x());

        double min_a = std::numeric_limits<double>::max(), max_a = std::numeric_limits<double>::lowest();
        double min_b = std::numeric_limits<double>::max(), max_b = std::numeric_limits<double>::lowest();
        for (const Point &p : pts) {
            const Vec2d  d  = p.cast<double>() - mean;
            const double pa = d.dot(axis_a);
            const double pb = d.dot(axis_b);
            min_a = std::min(min_a, pa);
            max_a = std::max(max_a, pa);
            min_b = std::min(min_b, pb);
            max_b = std::max(max_b, pb);
        }

        const double span_a = max_a - min_a;
        const double span_b = max_b - min_b;
        const Vec2d  center = mean + axis_a * (0.5 * (min_a + max_a)) + axis_b * (0.5 * (min_b + max_b));

        Vec2d  weak_axis   = (span_a <= span_b) ? axis_a : axis_b;
        Vec2d  strong_axis = (span_a <= span_b) ? axis_b : axis_a;
        double weak_span   = std::min(span_a, span_b);
        double strong_span = std::max(span_a, span_b);

        const double min_width_mm = unscale<double>(weak_span);
        if (min_width_mm <= EPSILON)
            continue;

        const double aspect_ratio = model_height_mm / min_width_mm;
        if (aspect_ratio < min_ar)
            continue;

        StabilityButtressSpec spec;
        spec.center           = center;
        spec.weak_axis        = weak_axis;
        spec.strong_axis      = strong_axis;
        spec.half_weak_s      = 0.5 * weak_span;
        spec.half_strong_s    = 0.5 * strong_span;
        spec.cruciform        = (strong_span / std::max(weak_span, 1.0)) < 1.25;
        spec.max_z_mm         = model_height_mm * h_ratio;
        spec.base_width_mm    = b_width;
        spec.fin_thickness_mm = std::clamp(min_width_mm * 0.4, 2.0, 4.0);
        specs.emplace_back(std::move(spec));
    }

    return specs;
}

std::vector<StabilityButtressSpec> analyze_vertical_stability(
    const PrintObject       &object,
    const PrintObjectConfig &config)
{
    if (!config.support_vertical_stability.value || object.layers().size() < 2)
        return {};

    const ExPolygons &base_footprint  = object.layers().front()->lslices;
    const double      model_height_mm = object.layers().back()->print_z;
    return analyze_vertical_stability(
        base_footprint,
        model_height_mm,
        config.support_stability_min_aspect_ratio.value,
        config.support_stability_height_ratio.value,
        config.support_stability_buttress_width.value);
}

Polygons generate_buttress_layer_polygons(
    const std::vector<StabilityButtressSpec> &specs,
    double                                    layer_z_mm,
    const Polygons                           &object_layer_polys,
    double                                    xy_gap_mm)
{
    if (specs.empty() || layer_z_mm < 0.0)
        return {};

    Polygons fins;
    for (const StabilityButtressSpec &spec : specs) {
        if (spec.max_z_mm <= EPSILON || layer_z_mm > spec.max_z_mm + EPSILON)
            continue;

        const double frac       = std::clamp(1.0 - (layer_z_mm / spec.max_z_mm), 0.0, 1.0);
        const double reach_s    = scale_(std::max(1.2, spec.base_width_mm * frac));
        // Slight thickening near the bed (bottom 15%) improves build-plate adhesion of the fin.
        const double bed_boost  = (frac > 0.85) ? (1.0 + 0.35 * ((frac - 0.85) / 0.15)) : 1.0;
        const double half_thick = scale_(0.5 * spec.fin_thickness_mm * bed_boost);
        const double inset_s    = scale_(0.5);

        // Two opposing fins bracing along the weakest principal axis.
        const double start_w = std::max(0.0, spec.half_weak_s - inset_s);
        const double end_w   = spec.half_weak_s + reach_s;
        fins.emplace_back(make_fin_rect(spec.center,  spec.weak_axis, spec.strong_axis, start_w, end_w, half_thick));
        fins.emplace_back(make_fin_rect(spec.center, -spec.weak_axis, spec.strong_axis, start_w, end_w, half_thick));

        // Near-circular or square slender columns get 4 cruciform fins for 360-deg stability.
        if (spec.cruciform) {
            const double start_s = std::max(0.0, spec.half_strong_s - inset_s);
            const double end_s   = spec.half_strong_s + reach_s;
            fins.emplace_back(make_fin_rect(spec.center,  spec.strong_axis, spec.weak_axis, start_s, end_s, half_thick));
            fins.emplace_back(make_fin_rect(spec.center, -spec.strong_axis, spec.weak_axis, start_s, end_s, half_thick));
        }
    }

    if (fins.empty())
        return {};

    Polygons combined = union_(fins);
    if (!object_layer_polys.empty()) {
        const float gap_s = scaled<float>(std::max(0.05, xy_gap_mm));
        combined = diff(combined, expand(object_layer_polys, gap_s, jtMiter, 1.5f));
    }
    return combined;
}

} // namespace Slic3r::FFFSupport
