#include "FillWaveOverhang.hpp"

#include "FillRectilinear.hpp"
#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../ExtrusionEntityCollection.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"
#include "../Surface.hpp"
#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <vector>

namespace Slic3r {

namespace {

void order_wave_polylines(Polylines &wave, Point &last_pt, bool &has_last)
{
    if (wave.empty())
        return;
    if (!has_last) {
        last_pt  = wave.front().last_point();
        has_last = true;
    }

    Polylines ordered;
    ordered.reserve(wave.size());
    std::vector<bool> used(wave.size(), false);

    for (size_t done = 0; done < wave.size(); ++done) {
        size_t best_idx = 0;
        bool   best_rev = false;
        double best_d2  = std::numeric_limits<double>::max();
        for (size_t i = 0; i < wave.size(); ++i) {
            if (used[i] || wave[i].points.size() < 2)
                continue;
            const double d2_fwd = (wave[i].first_point() - last_pt).cast<double>().squaredNorm();
            if (d2_fwd < best_d2) {
                best_d2  = d2_fwd;
                best_idx = i;
                best_rev = false;
            }
            const double d2_rev = (wave[i].last_point() - last_pt).cast<double>().squaredNorm();
            if (d2_rev < best_d2) {
                best_d2  = d2_rev;
                best_idx = i;
                best_rev = true;
            }
        }
        used[best_idx] = true;
        Polyline pl = std::move(wave[best_idx]);
        if (pl.points.size() >= 2) {
            if (best_rev)
                pl.reverse();
            last_pt = pl.last_point();
            ordered.emplace_back(std::move(pl));
        }
    }
    wave = std::move(ordered);
}

void scale_collection_flow(ExtrusionEntity &entity, double flow_ratio)
{
    if (auto *path = dynamic_cast<ExtrusionPath *>(&entity)) {
        path->mm3_per_mm *= flow_ratio;
    } else if (auto *mp = dynamic_cast<ExtrusionMultiPath *>(&entity)) {
        for (ExtrusionPath &p : mp->paths)
            p.mm3_per_mm *= flow_ratio;
    } else if (auto *loop = dynamic_cast<ExtrusionLoop *>(&entity)) {
        for (ExtrusionPath &p : loop->paths)
            p.mm3_per_mm *= flow_ratio;
    } else if (auto *coll = dynamic_cast<ExtrusionEntityCollection *>(&entity)) {
        for (ExtrusionEntity *e : coll->entities)
            if (e != nullptr)
                scale_collection_flow(*e, flow_ratio);
    }
}

} // namespace

void FillWaveOverhang::fill_surface_extrusion(const Surface *surface, const FillParams &params, ExtrusionEntitiesPtr &out)
{
    const size_t before_count = out.size();
    Fill::fill_surface_extrusion(surface, params, out);
    if (std::abs(this->flow_ratio - 1.0) > EPSILON) {
        for (size_t i = before_count; i < out.size(); ++i)
            if (out[i] != nullptr)
                scale_collection_flow(*out[i], this->flow_ratio);
    }
}

void FillWaveOverhang::_fill_surface_single(
    const FillParams              &params,
    unsigned int                   thickness_layers,
    const std::pair<float, Point> &direction,
    ExPolygon                      expolygon,
    Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3)
        return;

    const double base_spacing = std::max(0.05, this->spacing);
    const double ratio        = std::clamp(this->spacing_ratio, 0.4, 1.1);
    const double step_mm      = base_spacing * ratio;
    const float  step_s       = scaled<float>(step_mm);
    const float  tol_s        = scaled<float>(0.04);
    const double min_seg_len  = static_cast<double>(step_s) * 0.25;
    const size_t max_waves    = std::max<size_t>(1, static_cast<size_t>(std::ceil(std::max(1.0, this->max_distance_mm) / step_mm)));

    const ExPolygons domain = { expolygon };
    const BoundingBox dom_bb = get_extents(expolygon);
    const float anchor_reach = std::max(step_s * 2.5f, scaled<float>(1.5));

    // Locate lower-layer supported anchors adjacent to or overlapping this overhang domain.
    Polygons seed;
    if (this->lower_slices != nullptr && !this->lower_slices->empty()) {
        const BoundingBox search_bb = dom_bb.inflated(static_cast<coord_t>(anchor_reach) + SCALED_EPSILON);
        ExPolygons nearby_lower;
        for (const ExPolygon &low : *this->lower_slices) {
            if (get_extents(low).overlap(search_bb))
                nearby_lower.push_back(low);
        }
        if (!nearby_lower.empty()) {
            const Polygons dom_near = offset(domain, anchor_reach, jtRound, tol_s);
            seed = intersection(to_polygons(nearby_lower), dom_near);
        }
    }

    // If no lower-layer anchor touches this surface (e.g. fully floating island), fall back cleanly to rectilinear bridge.
    if (seed.empty()) {
        FillRectilinear fallback;
        fallback.spacing = this->spacing;
        fallback.angle   = this->angle;
        fallback.set_bounding_box(this->bounding_box);
        Surface tmp_surface(stBottomBridge, std::move(expolygon));
        tmp_surface.thickness_layers = thickness_layers;
        Polylines fb_lines = fallback.fill_surface(&tmp_surface, params);
        for (Polyline &pl : fb_lines)
            polylines_out.emplace_back(std::move(pl));
        return;
    }

    // Clip region slightly inset from domain outer boundary so wavefront extraction drops domain wall segments.
    const float wall_eps = std::max(static_cast<float>(SCALED_EPSILON * 4), step_s * 0.12f);
    ExPolygons interior_domain = offset_ex(domain, -wall_eps);
    if (interior_domain.empty())
        interior_domain = domain;

    // Keep track of domain polygons expanded slightly so masked Huygens expansion wraps tightly around concave corners.
    const Polygons domain_mask = offset(domain, step_s * 0.25f, jtRound, tol_s);

    // If perimeters create a small gap between lower_slices and the interior fill surface,
    // advance the seed across that perimeter gap until it contacts domain_mask.
    Polygons reached = union_(seed);
    if (intersection(reached, domain_mask).empty()) {
        const size_t max_pre_steps = static_cast<size_t>(std::ceil(anchor_reach / step_s)) + 1;
        for (size_t pre = 0; pre < max_pre_steps && intersection(reached, domain_mask).empty(); ++pre)
            reached = union_(offset(reached, step_s * 0.5f, jtRound, tol_s));
        seed = reached;
    }

    Point    last_pt = Point::Zero();
    bool     has_last = false;
    size_t   empty_streak = 0;

    for (size_t wave_idx = 0; wave_idx < max_waves; ++wave_idx) {
        Polygons expanded = offset(reached, step_s, jtRound, tol_s);
        // Constrain expansion to the union of seed + overhang domain so waves diffract around concave corners/holes.
        Polygons constrained = union_(seed, intersection(expanded, domain_mask));

        // Extract the advancing wavefront inside the overhang domain:
        // Take boundaries of `constrained`, keep segments inside `interior_domain`, and drop segments still on `reached`.
        Polylines boundary_lines = to_polylines(constrained);
        Polylines in_domain      = intersection_pl(boundary_lines, interior_domain);
        Polylines wave_lines;
        if (!in_domain.empty()) {
            const Polygons prev_guard = offset(reached, wall_eps, jtRound, tol_s);
            wave_lines = diff_pl(in_domain, prev_guard);
        }

        // Filter out tiny numerical slivers.
        Polylines clean_wave;
        clean_wave.reserve(wave_lines.size());
        for (Polyline &pl : wave_lines) {
            if (pl.points.size() >= 2 && pl.length() >= min_seg_len) {
                pl.simplify(scaled<double>(0.015));
                if (pl.points.size() >= 2)
                    clean_wave.emplace_back(std::move(pl));
            }
        }

        if (!clean_wave.empty()) {
            order_wave_polylines(clean_wave, last_pt, has_last);
            for (Polyline &pl : clean_wave)
                polylines_out.emplace_back(std::move(pl));
            empty_streak = 0;
        } else {
            ++empty_streak;
        }

        // Simplify reached polygons slightly to prevent vertex blowup over many waves.
        reached = union_(polygons_simplify(constrained, scaled<double>(0.02)));

        // Stop once the entire overhang domain has been covered or waves stall.
        if (diff_ex(interior_domain, reached).empty() || empty_streak >= 2)
            break;
    }

    (void)direction;
    (void)thickness_layers;
    (void)params;
}

} // namespace Slic3r
