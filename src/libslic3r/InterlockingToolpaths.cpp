#include "InterlockingToolpaths.hpp"

#include "ClipperUtils.hpp"
#include "ExPolygon.hpp"
#include "ExtrusionEntity.hpp"
#include "ExtrusionEntityCollection.hpp"
#include "Layer.hpp"
#include "Point.hpp"
#include "Print.hpp"
#include "PrintConfig.hpp"
#include "Surface.hpp"
#include "libslic3r.h"

#include <tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace Slic3r {

namespace {

constexpr double kMinAutoStaggerFlow   = 1.02;
constexpr double kMaxAutoStaggerFlow   = 1.05;
constexpr double kMinManualStaggerFlow = 1.00;
constexpr double kMaxManualStaggerFlow = 1.08;
constexpr double kPi                   = 3.14159265358979323846;

bool point_in_expolygons(const Point &pt, const ExPolygons &polys)
{
    for (const ExPolygon &ex : polys) {
        if (ex.contains(pt))
            return true;
    }
    return false;
}

// Check whether every sampled point along a path lies inside `polys`.
bool path_inside_expolygons(const ExtrusionPath &path, const ExPolygons &polys, double max_sample_step_mm = 1.0)
{
    if (polys.empty() || path.polyline.points.empty())
        return false;

    const double step_scaled = scale_(max_sample_step_mm);
    const auto  &pts         = path.polyline.points;
    if (!point_in_expolygons(pts.front().to_point(), polys))
        return false;

    for (size_t i = 1; i < pts.size(); ++i) {
        const Point a = pts[i - 1].to_point();
        const Point b = pts[i].to_point();
        if (!point_in_expolygons(b, polys))
            return false;
        const double len = (b - a).cast<double>().norm();
        if (len > step_scaled) {
            const int n = int(std::ceil(len / step_scaled));
            for (int k = 1; k < n; ++k) {
                const double t = double(k) / double(n);
                const Point  p(coord_t(std::llround(a.x() + t * (b.x() - a.x()))),
                               coord_t(std::llround(a.y() + t * (b.y() - a.y()))));
                if (!point_in_expolygons(p, polys))
                    return false;
            }
        }
    }
    return true;
}

// Check whether any sampled point along a path lies inside `polys`.
bool path_touches_expolygons(const ExtrusionPath &path, const ExPolygons &polys, double max_sample_step_mm = 1.0)
{
    if (polys.empty() || path.polyline.points.empty())
        return false;

    const double step_scaled = scale_(max_sample_step_mm);
    const auto  &pts         = path.polyline.points;
    if (point_in_expolygons(pts.front().to_point(), polys))
        return true;

    for (size_t i = 1; i < pts.size(); ++i) {
        const Point a = pts[i - 1].to_point();
        const Point b = pts[i].to_point();
        if (point_in_expolygons(b, polys))
            return true;
        const double len = (b - a).cast<double>().norm();
        if (len > step_scaled) {
            const int n = int(std::ceil(len / step_scaled));
            for (int k = 1; k < n; ++k) {
                const double t = double(k) / double(n);
                const Point  p(coord_t(std::llround(a.x() + t * (b.x() - a.x()))),
                               coord_t(std::llround(a.y() + t * (b.y() - a.y()))));
                if (point_in_expolygons(p, polys))
                    return true;
            }
        }
    }
    return false;
}

bool entity_has_z_contoured(const ExtrusionEntity &entity)
{
    if (const auto *path = dynamic_cast<const ExtrusionPath *>(&entity))
        return path->z_contoured;
    if (const auto *loop = dynamic_cast<const ExtrusionLoop *>(&entity))
        return std::any_of(loop->paths.begin(), loop->paths.end(), [](const ExtrusionPath &p) { return p.z_contoured; });
    if (const auto *mp = dynamic_cast<const ExtrusionMultiPath *>(&entity))
        return std::any_of(mp->paths.begin(), mp->paths.end(), [](const ExtrusionPath &p) { return p.z_contoured; });
    if (const auto *coll = dynamic_cast<const ExtrusionEntityCollection *>(&entity))
        return std::any_of(coll->entities.begin(), coll->entities.end(),
                           [](const ExtrusionEntity *e) { return e != nullptr && entity_has_z_contoured(*e); });
    return false;
}

bool is_eligible_inner_wall_path(const ExtrusionPath &path, int parent_inset_idx)
{
    // Outer walls, overhangs, bridges, and gap fills must never be modified by Mode A.
    if (path.role() != erPerimeter)
        return false;
    const int inset = path.inset_idx >= 0 ? path.inset_idx : parent_inset_idx;
    if (inset == 0)
        return false;
    if (path.overhang_degree > 0.0)
        return false;
    return true;
}

bool is_eligible_sine_path(const ExtrusionPath &path, int parent_inset_idx, bool is_perimeter_collection)
{
    const ExtrusionRole r = path.role();
    if (r == erExternalPerimeter || r == erTopSolidInfill || r == erBottomSurface ||
        r == erIroning || is_bridge(r) || is_support(r) || path.overhang_degree > 0.0)
        return false;

    if (is_perimeter_collection) {
        if (r != erPerimeter)
            return false;
        const int inset = path.inset_idx >= 0 ? path.inset_idx : parent_inset_idx;
        return inset != 0;
    }
    return r == erInternalInfill || r == erSolidInfill;
}

void shift_path_z(ExtrusionPath &path, coord_t dz_scaled)
{
    for (Point3 &pt : path.polyline.points)
        pt.z() = dz_scaled;
    path.polyline.fitting_result.clear();
    path.z_contoured     = true;
    path.z_preserve_flow = true;
}

void apply_sine_wave_to_path(ExtrusionPath &path, double layer_print_z, double amp_mm, double wavelength_mm, double max_step_mm)
{
    if (path.polyline.points.size() < 2 || amp_mm < 1e-4 || wavelength_mm <= EPSILON)
        return;

    const double two_pi_over_lambda = 2.0 * kPi / wavelength_mm;
    const double step_scaled        = scale_(max_step_mm);
    const double min_allowed_z_diff = 0.15 - layer_print_z;

    auto compute_point = [&](double x_scaled, double y_scaled, double base_z_scaled) -> Point3 {
        const double x_mm    = unscale<double>(x_scaled);
        const double y_mm    = unscale<double>(y_scaled);
        const double base_mm = path.z_contoured ? unscale<double>(base_z_scaled) : 0.0;
        const double dz_mm   = std::max(min_allowed_z_diff,
                                        base_mm + amp_mm * std::sin(two_pi_over_lambda * (x_mm + y_mm)));
        return Point3(coord_t(std::llround(x_scaled)),
                      coord_t(std::llround(y_scaled)),
                      coord_t(scale_(dz_mm)));
    };

    const auto &src = path.polyline.points;
    Points3     dst;
    dst.reserve(src.size() * 2);
    dst.push_back(compute_point(double(src.front().x()), double(src.front().y()), double(src.front().z())));

    for (size_t i = 1; i < src.size(); ++i) {
        const Point3 &a   = src[i - 1];
        const Point3 &b   = src[i];
        const double  dx  = double(b.x() - a.x());
        const double  dy  = double(b.y() - a.y());
        const double  dz  = double(b.z() - a.z());
        const double  len = std::hypot(dx, dy);
        if (len > step_scaled) {
            const int n = int(std::ceil(len / step_scaled));
            for (int k = 1; k < n; ++k) {
                const double t = double(k) / double(n);
                dst.push_back(compute_point(a.x() + t * dx, a.y() + t * dy, a.z() + t * dz));
            }
        }
        dst.push_back(compute_point(double(b.x()), double(b.y()), double(b.z())));
    }

    path.polyline.points = std::move(dst);
    path.polyline.fitting_result.clear();
    path.z_contoured     = true;
    path.z_preserve_flow = true;
}

struct ModeAContext {
    bool              odd_layer          = false;
    bool              whole_top_solid    = false;
    double            layer_height       = 0.0;
    coord_t           z_shift_scaled     = 0;
    std::string       flow_spec;
    const ExPolygons *lower_slices       = nullptr;
    const ExPolygons *upper_slices       = nullptr;
    const ExPolygons *top_solid_zone     = nullptr;
    const ExPolygons *bridge_zone        = nullptr;
};

// Check whether an inner-wall path can safely be Z-shifted on an odd layer:
//  - outside top solid and bridge zones
//  - entire bead width [-w/2, +w/2] supported on lower layer (no overhang in air)
//  - entire bead width [-w/2, +w/2] enclosed by upper layer (no protrusion outside sloped pyramid)
bool can_safely_stagger_path(const ExtrusionPath &path, const ModeAContext &ctx)
{
    if (!ctx.odd_layer || ctx.whole_top_solid || ctx.lower_slices == nullptr || ctx.upper_slices == nullptr)
        return false;
    if (ctx.top_solid_zone && path_touches_expolygons(path, *ctx.top_solid_zone))
        return false;
    if (ctx.bridge_zone && path_touches_expolygons(path, *ctx.bridge_zone))
        return false;

    const float half_w = float(scale_(0.5 * std::max<double>(path.width, 0.1)));
    const ExPolygons lower_safe = offset_ex(*ctx.lower_slices, -half_w);
    if (!path_inside_expolygons(path, lower_safe))
        return false;
    const ExPolygons upper_safe = offset_ex(*ctx.upper_slices, -half_w);
    if (!path_inside_expolygons(path, upper_safe))
        return false;

    return true;
}

bool can_apply_stagger_flow(const ExtrusionPath &path, const ModeAContext &ctx)
{
    if (ctx.whole_top_solid)
        return false;
    if (ctx.top_solid_zone && path_touches_expolygons(path, *ctx.top_solid_zone))
        return false;
    if (ctx.bridge_zone && path_touches_expolygons(path, *ctx.bridge_zone))
        return false;
    if (ctx.lower_slices && !path_inside_expolygons(path, *ctx.lower_slices))
        return false;
    return true;
}

// Process a single loop or multipath for Mode A. Returns true if any path was Z-shifted.
template<typename PathContainer>
bool process_mode_a_paths(PathContainer &paths, int parent_inset_idx, const ModeAContext &ctx)
{
    bool any_shifted = false;

    // For a closed loop, keep Z uniform across the loop so seam splitting and travel stay clean:
    // shift the loop only when every eligible inner-wall path in it is safely supported.
    bool all_eligible = !paths.empty();
    bool all_shiftable = ctx.odd_layer && !paths.empty();
    for (const ExtrusionPath &p : paths) {
        if (!is_eligible_inner_wall_path(p, parent_inset_idx)) {
            all_eligible  = false;
            all_shiftable = false;
            break;
        }
        if (all_shiftable && !can_safely_stagger_path(p, ctx))
            all_shiftable = false;
    }

    if (!all_eligible) {
        // Mixed multipath/loop (e.g. contains an overhang or external segment): only apply flow
        // to non-overhang inner-wall segments; never Z-shift a mixed loop.
        for (ExtrusionPath &p : paths) {
            if (is_eligible_inner_wall_path(p, parent_inset_idx) && can_apply_stagger_flow(p, ctx)) {
                const double mult = resolve_stagger_perimeters_flow(ctx.flow_spec, p.width, ctx.layer_height);
                p.mm3_per_mm *= mult;
            }
        }
        return false;
    }

    for (ExtrusionPath &p : paths) {
        if (can_apply_stagger_flow(p, ctx)) {
            const double mult = resolve_stagger_perimeters_flow(ctx.flow_spec, p.width, ctx.layer_height);
            p.mm3_per_mm *= mult;
        }
        if (all_shiftable) {
            shift_path_z(p, ctx.z_shift_scaled);
            any_shifted = true;
        }
    }
    return any_shifted;
}

bool process_mode_a_collection(ExtrusionEntityCollection &coll, const ModeAContext &ctx)
{
    bool any_direct_shifted = false;
    bool any_nested_shifted = false;

    for (ExtrusionEntity *entity : coll.entities) {
        if (entity == nullptr)
            continue;

        if (auto *sub = dynamic_cast<ExtrusionEntityCollection *>(entity)) {
            if (process_mode_a_collection(*sub, ctx))
                any_nested_shifted = true;
        } else if (auto *loop = dynamic_cast<ExtrusionLoop *>(entity)) {
            if (process_mode_a_paths(loop->paths, loop->inset_idx, ctx))
                any_direct_shifted = true;
        } else if (auto *mp = dynamic_cast<ExtrusionMultiPath *>(entity)) {
            if (process_mode_a_paths(mp->paths, mp->inset_idx, ctx))
                any_direct_shifted = true;
        } else if (auto *path = dynamic_cast<ExtrusionPath *>(entity)) {
            if (is_eligible_inner_wall_path(*path, path->inset_idx)) {
                if (can_apply_stagger_flow(*path, ctx)) {
                    const double mult = resolve_stagger_perimeters_flow(ctx.flow_spec, path->width, ctx.layer_height);
                    path->mm3_per_mm *= mult;
                }
                if (can_safely_stagger_path(*path, ctx)) {
                    shift_path_z(*path, ctx.z_shift_scaled);
                    any_direct_shifted = true;
                }
            }
        }
    }

    // On staggered odd layers, emit unshifted walls (including the outer wall at print_z) before
    // shifted inner walls (at print_z + 0.5h) so every shifted bead lays against already-printed
    // plastic at the matching height and minimizes Z transitions.
    // Note: keep coll.no_sort untouched (false) so GCode::ObjectByExtruder::Island::Region::append
    // flattens its child loops/paths in this exact order rather than pushing the collection itself.
    if (any_direct_shifted && coll.entities.size() > 1) {
        std::stable_partition(coll.entities.begin(), coll.entities.end(),
                              [](const ExtrusionEntity *e) { return e == nullptr || !entity_has_z_contoured(*e); });
    }

    return any_direct_shifted || any_nested_shifted;
}

void process_mode_c_collection(ExtrusionEntityCollection &coll,
                               bool                       is_perimeter_collection,
                               double                     layer_print_z,
                               double                     amp_mm,
                               double                     wavelength_mm,
                               double                     max_step_mm,
                               const ExPolygons          &excluded_zone)
{
    for (ExtrusionEntity *entity : coll.entities) {
        if (entity == nullptr)
            continue;

        if (auto *sub = dynamic_cast<ExtrusionEntityCollection *>(entity)) {
            process_mode_c_collection(*sub, is_perimeter_collection, layer_print_z, amp_mm, wavelength_mm, max_step_mm, excluded_zone);
        } else if (auto *loop = dynamic_cast<ExtrusionLoop *>(entity)) {
            const bool all_ok = !loop->paths.empty() && std::all_of(
                loop->paths.begin(), loop->paths.end(), [&](const ExtrusionPath &p) {
                    return is_eligible_sine_path(p, loop->inset_idx, is_perimeter_collection) &&
                           !path_touches_expolygons(p, excluded_zone);
                });
            if (all_ok) {
                for (ExtrusionPath &p : loop->paths)
                    apply_sine_wave_to_path(p, layer_print_z, amp_mm, wavelength_mm, max_step_mm);
            }
        } else if (auto *mp = dynamic_cast<ExtrusionMultiPath *>(entity)) {
            for (ExtrusionPath &p : mp->paths) {
                if (is_eligible_sine_path(p, mp->inset_idx, is_perimeter_collection) &&
                    !path_touches_expolygons(p, excluded_zone))
                    apply_sine_wave_to_path(p, layer_print_z, amp_mm, wavelength_mm, max_step_mm);
            }
        } else if (auto *path = dynamic_cast<ExtrusionPath *>(entity)) {
            if (is_eligible_sine_path(*path, path->inset_idx, is_perimeter_collection) &&
                !path_touches_expolygons(*path, excluded_zone))
                apply_sine_wave_to_path(*path, layer_print_z, amp_mm, wavelength_mm, max_step_mm);
        }
    }
}

void collect_top_solid_zone(const Layer *layer, int top_shell_layers, int wall_loops, bool &whole_layer_top, ExPolygons &zone)
{
    whole_layer_top = false;
    zone.clear();

    const int lookahead = std::max(1, top_shell_layers);
    ExPolygons raw_tops;
    const Layer *cur = layer;
    for (int k = 0; k < lookahead; ++k) {
        if (cur == nullptr) {
            whole_layer_top = true;
            return;
        }
        for (const LayerRegion *r : cur->regions()) {
            // Check interior fill_surfaces (not raw slices) so narrow step-in rims on sloped
            // pyramids do not falsely classify every body layer as a top solid shell.
            for (const Surface &s : r->fill_surfaces.surfaces) {
                if (s.is_top())
                    raw_tops.push_back(s.expolygon);
            }
        }
        cur = cur->upper_layer;
    }

    if (!raw_tops.empty()) {
        // Expand outward across the region's wall thickness so inner walls framing a true top
        // solid cap stay cleanly on nominal print_z.
        const float expand = float(scale_(std::max(1.2, double(std::max(1, wall_loops)) * 0.55)));
        zone = offset_ex(union_ex(raw_tops), expand);
    }
}

void collect_bridge_and_bottom_zones(const Layer *layer, ExPolygons &bridge_zone, ExPolygons &bottom_zone)
{
    ExPolygons bridges;
    ExPolygons bottoms;
    for (const LayerRegion *r : layer->regions()) {
        for (const Surface &s : r->slices.surfaces) {
            if (s.is_bridge())
                bridges.push_back(s.expolygon);
            if (s.is_bottom())
                bottoms.push_back(s.expolygon);
        }
        for (const Surface &s : r->fill_surfaces.surfaces) {
            if (s.is_bridge())
                bridges.push_back(s.expolygon);
            if (s.is_bottom())
                bottoms.push_back(s.expolygon);
        }
    }
    if (!bridges.empty())
        bridge_zone = offset_ex(union_ex(bridges), float(scale_(1.0)));
    if (!bottoms.empty())
        bottom_zone = offset_ex(union_ex(bottoms), float(scale_(0.6)));
}

} // namespace

double compute_auto_stagger_perimeters_flow(double width_mm, double height_mm)
{
    if (width_mm <= EPSILON || height_mm <= EPSILON)
        return 1.03;

    // Cross-sectional area of a rounded-end stadium bead: w*h - (1 - pi/4)*h^2.
    // Shifting adjacent walls by 0.5*h opens a diamond void of ~0.5*(1 - pi/4)*h^2 per wall.
    const double fillet     = (1.0 - 0.25 * kPi) * height_mm * height_mm;
    const double bead_area  = std::max(width_mm * height_mm - fillet, 0.25 * width_mm * height_mm);
    const double void_ratio = 0.5 * fillet / bead_area;
    return std::clamp(1.0 + void_ratio, kMinAutoStaggerFlow, kMaxAutoStaggerFlow);
}

double resolve_stagger_perimeters_flow(const std::string &spec, double width_mm, double height_mm)
{
    size_t start = 0;
    while (start < spec.size() && std::isspace(static_cast<unsigned char>(spec[start])))
        ++start;
    size_t end = spec.size();
    while (end > start && std::isspace(static_cast<unsigned char>(spec[end - 1])))
        --end;

    std::string trimmed = spec.substr(start, end - start);
    std::string lower   = trimmed;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });

    if (lower.empty() || lower == "auto")
        return compute_auto_stagger_perimeters_flow(width_mm, height_mm);

    char        *parse_end = nullptr;
    const double val       = std::strtod(trimmed.c_str(), &parse_end);
    if (parse_end == trimmed.c_str() || !std::isfinite(val) || val <= 0.0)
        return compute_auto_stagger_perimeters_flow(width_mm, height_mm);

    return std::clamp(val, kMinManualStaggerFlow, kMaxManualStaggerFlow);
}

bool object_needs_interlocking_toolpaths(const PrintObject &object)
{
    if (object.print_config().spiral_mode.value)
        return false;

    for (size_t i = 0; i < object.num_printing_regions(); ++i) {
        const PrintRegionConfig &cfg = object.printing_region(i).config();
        if (cfg.stagger_perimeters.value || cfg.non_planar_sine_interlock.value)
            return true;
    }
    return false;
}

void apply_interlocking_toolpaths(PrintObject &object)
{
    if (!object_needs_interlocking_toolpaths(object))
        return;

    const auto  &layers     = object.layers();
    const size_t first_idx  = size_t(std::max(0, object.config().raft_layers.value));
    if (layers.size() <= first_idx + 1)
        return;

    // Never touch support layers (object.support_layers()) or first/raft layers (id <= first_idx).
    tbb::parallel_for(
        tbb::blocked_range<size_t>(first_idx + 1, layers.size()),
        [&](const tbb::blocked_range<size_t> &range) {
            for (size_t layer_idx = range.begin(); layer_idx < range.end(); ++layer_idx) {
                Layer *layer = layers[layer_idx];
                if (layer == nullptr || layer->upper_layer == nullptr || layer->lower_layer == nullptr)
                    continue;

                ExPolygons bridge_zone;
                ExPolygons bottom_zone;
                collect_bridge_and_bottom_zones(layer, bridge_zone, bottom_zone);

                for (LayerRegion *region : layer->regions()) {
                    const PrintRegionConfig &rcfg = region->region().config();
                    const bool do_mode_a = rcfg.stagger_perimeters.value;
                    const bool do_mode_c = rcfg.non_planar_sine_interlock.value;
                    if (!do_mode_a && !do_mode_c)
                        continue;

                    bool       whole_top_solid = false;
                    ExPolygons top_solid_zone;
                    collect_top_solid_zone(layer, rcfg.top_shell_layers.value, rcfg.wall_loops.value, whole_top_solid, top_solid_zone);

                    const bool apply_perimeters = !region->interlocking_perimeters_applied;

                    // Mode A: Stagger perimeters (inner walls only; outer wall stays on nominal print_z & flow).
                    if (do_mode_a && apply_perimeters) {
                        ModeAContext ctx;
                        ctx.odd_layer       = (layer->id() % 2 == 1);
                        ctx.whole_top_solid = whole_top_solid;
                        ctx.layer_height    = layer->height;
                        ctx.z_shift_scaled  = scale_(0.5 * layer->height);
                        ctx.flow_spec       = rcfg.stagger_perimeters_flow.value;
                        ctx.lower_slices    = &layer->lower_layer->lslices;
                        ctx.upper_slices    = &layer->upper_layer->lslices;
                        ctx.top_solid_zone  = &top_solid_zone;
                        ctx.bridge_zone     = &bridge_zone;

                        process_mode_a_collection(region->perimeters, ctx);
                    }

                    // Mode C: Non-planar sine interlock on inner walls & internal infill (outer wall stays planar).
                    if (do_mode_c && !whole_top_solid) {
                        const double lambda_mm = std::clamp(rcfg.non_planar_sine_wavelength.value, 2.0, 40.0);
                        const double req_amp   = layer->height * std::clamp(rcfg.non_planar_sine_amplitude.value, 0.0, 45.0) / 100.0;
                        // Stay strictly inside layer height, physical nozzle bevel clearance, and safe slope (~8.5 deg).
                        const double max_amp   = std::min({0.45 * layer->height, 0.35, 0.15 * lambda_mm / (2.0 * kPi)});
                        const double ramp_bot  = std::min(1.0, double(layer_idx - first_idx) / 2.0);
                        const double amp_mm    = std::min(req_amp, max_amp) * ramp_bot;
                        const double max_step  = std::clamp(lambda_mm / 12.0, 0.4, 1.5);

                        if (amp_mm >= 0.005) {
                            ExPolygons excluded = top_solid_zone;
                            excluded.insert(excluded.end(), bridge_zone.begin(), bridge_zone.end());
                            excluded.insert(excluded.end(), bottom_zone.begin(), bottom_zone.end());
                            if (!excluded.empty())
                                excluded = union_ex(excluded);

                            if (apply_perimeters)
                                process_mode_c_collection(region->perimeters, true,  layer->print_z, amp_mm, lambda_mm, max_step, excluded);
                            process_mode_c_collection(region->fills,      false, layer->print_z, amp_mm, lambda_mm, max_step, excluded);
                        }
                    }

                    if (apply_perimeters)
                        region->interlocking_perimeters_applied = true;
                }
            }
        });
}

} // namespace Slic3r
