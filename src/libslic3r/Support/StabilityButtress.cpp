#include "StabilityButtress.hpp"

#include "SupportParameters.hpp"
#include "../ClipperUtils.hpp"
#include "../Config.hpp"
#include "../Layer.hpp"
#include "../Model.hpp"
#include "../Print.hpp"
#include "../VerticalButtressLine.hpp"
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

// Intersects ray (origin + t * dir, t >= 0) with all edges of object_layer_polys.
// Returns the outermost hit point (smallest t >= 0), or fallback if no intersection exists.
Vec2d raycast_wall_contact(
    const Vec2d    &anchor_xy_s,
    const Vec2d    &outward_dir,
    double          ray_standoff_s,
    const Polygons &object_layer_polys,
    bool           *out_found = nullptr)
{
    if (out_found)
        *out_found = false;
    if (object_layer_polys.empty())
        return anchor_xy_s;

    const Vec2d ray_origin = anchor_xy_s + outward_dir * ray_standoff_s;
    const Vec2d ray_dir    = -outward_dir;

    double best_t = std::numeric_limits<double>::max();
    bool   found  = false;

    for (const Polygon &poly : object_layer_polys) {
        const Points &pts = poly.points;
        const size_t  n   = pts.size();
        if (n < 2)
            continue;
        for (size_t i = 0; i < n; ++i) {
            const Vec2d a(double(pts[i].x()), double(pts[i].y()));
            const Vec2d b(double(pts[(i + 1) % n].x()), double(pts[(i + 1) % n].y()));
            const Vec2d seg   = b - a;
            const double denom = ray_dir.x() * seg.y() - ray_dir.y() * seg.x();
            if (std::abs(denom) < 1e-9)
                continue;
            const Vec2d diff = a - ray_origin;
            const double t = (diff.x() * seg.y() - diff.y() * seg.x()) / denom;
            const double u = (diff.x() * ray_dir.y() - diff.y() * ray_dir.x()) / denom;
            if (t >= -1e-6 && u >= -1e-6 && u <= 1.0 + 1e-6) {
                const double tc = std::max(0.0, t);
                if (tc < best_t) {
                    best_t = tc;
                    found  = true;
                }
            }
        }
    }

    if (out_found)
        *out_found = found;
    return found ? (ray_origin + ray_dir * best_t) : anchor_xy_s;
}

} // namespace

std::vector<StabilityButtressSpec> build_buttress_specs_from_lines(
    const PrintObject       &object,
    const PrintObjectConfig &config,
    const SupportParameters *support_params)
{
    std::vector<StabilityButtressSpec> specs;
    const ModelObject *mo = object.model_object();
    if (mo == nullptr || !mo->has_buttress_lines() || object.layers().empty())
        return specs;

    const Transform3d     trafo    = object.trafo_centered();
    const Eigen::Matrix3d lin      = trafo.linear();
    const bool            inv_ok   = std::abs(lin.determinant()) > 1e-12;
    const Eigen::Matrix3d norm_mat = inv_ok ? lin.inverse().transpose() : lin;
    const double          z_base   = object.slicing_parameters().object_print_z_min;

    const double cfg_base_width        = support_params ? support_params->buttress.base_width
                                                        : std::clamp(double(config.support_stability_buttress_width.value), 0.4, 200.0);
    const double cfg_top_width         = support_params ? support_params->buttress.top_width
                                                        : std::clamp(double(config.support_stability_top_width.value), 0.0, 100.0);
    const SupportStabilityTaper cfg_taper = support_params ? support_params->buttress.taper
                                                           : config.support_stability_taper.value;
    const double cfg_extend            = support_params ? support_params->buttress.extend
                                                        : std::clamp(double(config.support_stability_extend.value), 0.0, 50.0);
    const double cfg_thickness         = support_params ? support_params->buttress.thickness
                                                        : std::clamp(double(config.support_stability_thickness.value), 0.4, 30.0);
    const double cfg_standoff          = support_params ? support_params->buttress.resolved_standoff
                                                        : (config.support_stability_standoff.value > EPSILON ? double(config.support_stability_standoff.value)
                                                                                                             : double(config.support_object_xy_distance.value));
    const double cfg_inset             = support_params ? support_params->buttress.inset
                                                        : std::clamp(double(config.support_stability_inset.value), 0.0, 10.0);
    const double cfg_min_reach         = support_params ? support_params->buttress.min_reach
                                                        : std::clamp(double(config.support_stability_min_reach.value), 0.4, 20.0);
    const double cfg_base_boost        = support_params ? support_params->buttress.base_boost_ratio
                                                        : std::clamp(double(config.support_stability_base_boost.value), 0.0, 200.0) * 0.01;
    const double cfg_base_boost_height = support_params ? support_params->buttress.base_boost_height_ratio
                                                        : std::clamp(double(config.support_stability_base_boost_height.value), 0.0, 50.0) * 0.01;
    const int    cfg_conn_lines        = support_params ? support_params->buttress.connector_lines
                                                        : std::clamp(config.support_stability_connector_lines.value, 0, 3);
    const double cfg_conn_spacing      = support_params ? support_params->buttress.connector_spacing
                                                        : std::clamp(double(config.support_stability_connector_spacing.value), 0.2, 20.0);
    const double cfg_conn_width        = support_params ? support_params->buttress.resolved_connector_width
                                                        : (config.support_stability_connector_width.value > EPSILON
                                                            ? double(config.support_stability_connector_width.value)
                                                            : double(Slic3r::support_material_flow(&object, float(object.slicing_parameters().layer_height)).width()));
    const double cfg_conn_gap          = support_params ? support_params->buttress.connector_gap
                                                        : std::clamp(double(config.support_stability_connector_gap.value), 0.0, 2.0);
    const int    cfg_conn_interval     = support_params ? support_params->buttress.connector_interval
                                                        : std::clamp(config.support_stability_connector_interval.value, 1, 50);

    // Pre-extract layer polygons once if any buttress lines exist so we can compute continuous
    // stepped-overhang wall envelopes across all specs in O(layers * specs).
    std::vector<std::pair<double, Polygons>> layer_polys_by_z;
    layer_polys_by_z.reserve(object.layers().size());
    for (const Layer *layer : object.layers()) {
        if (layer && !layer->lslices.empty())
            layer_polys_by_z.emplace_back(layer->print_z, to_polygons(layer->lslices));
    }

    specs.reserve(mo->buttress_lines.size());
    for (const VerticalButtressLine &line : mo->buttress_lines) {
        // z_bottom / z_top are stored in world-Z-up mm above the instance bed min Z.
        const double z_bot_mm = z_base + std::max(0.0, double(line.z_bottom));
        const double z_top_mm = z_base + std::max(0.0, double(line.z_top));
        if (z_top_mm <= z_bot_mm + EPSILON)
            continue;

        const Vec3d anchor_slice = trafo * line.anchor_pos.cast<double>();
        const Vec3d n3 = norm_mat * line.outward_normal_3d().cast<double>();
        const double n3_len = n3.norm();
        Vec2d out_dir(n3.x(), n3.y());
        const double n2_len = out_dir.norm();
        // Skip walls that rotated horizontal (nearly parallel to world +/-Z) instead of emitting a bogus (+1,0) fin.
        if (n3_len > EPSILON && n2_len / n3_len < 0.1)
            continue;
        if (n2_len <= EPSILON)
            out_dir = Vec2d(1.0, 0.0);
        else
            out_dir /= n2_len;

        StabilityButtressSpec spec;
        spec.anchor_xy_s           = Vec2d(scale_(anchor_slice.x()), scale_(anchor_slice.y()));
        spec.outward_dir           = out_dir;
        spec.perp_dir              = Vec2d(-out_dir.y(), out_dir.x());
        spec.z_bottom_mm           = z_bot_mm;
        spec.z_top_mm              = z_top_mm;
        spec.extend_mm             = cfg_extend;
        spec.base_width_mm         = (line.base_width_override > float(EPSILON))
                                        ? std::clamp(double(line.base_width_override), 0.4, 200.0)
                                        : cfg_base_width;
        spec.top_width_mm          = cfg_top_width;
        spec.taper                 = cfg_taper;
        spec.fin_thickness_mm      = cfg_thickness;
        spec.standoff_mm           = cfg_standoff;
        spec.inset_mm              = cfg_inset;
        spec.min_reach_mm          = cfg_min_reach;
        spec.base_boost_ratio      = cfg_base_boost;
        spec.base_boost_height_pct = cfg_base_boost_height;
        spec.connector_lines       = cfg_conn_lines;
        spec.connector_spacing_mm  = cfg_conn_spacing;
        spec.connector_width_mm    = cfg_conn_width;
        spec.connector_gap_mm      = cfg_conn_gap;
        spec.connector_interval    = cfg_conn_interval;

        // Build monotonic top-down outer wall envelope so stepped/overhanging walls (e.g., wide bolt head
        // above narrow shaft) remain vertically continuous from z_bottom_mm to effective_top_z_mm().
        const double eff_top_z      = spec.effective_top_z_mm();
        const double ray_standoff_s = scale_(std::max(spec.base_width_mm, 5.0) + 10.0);
        for (const auto &[lz, lpolys] : layer_polys_by_z) {
            if (lz < spec.z_bottom_mm - EPSILON || lz > eff_top_z + EPSILON)
                continue;
            bool hit = false;
            const Vec2d wall_pt_s = raycast_wall_contact(spec.anchor_xy_s, spec.outward_dir, ray_standoff_s, lpolys, &hit);
            if (hit) {
                const double w_s = (wall_pt_s - spec.anchor_xy_s).dot(spec.outward_dir);
                spec.wall_envelope.push_back({ lz, w_s });
            }
        }
        for (int i = int(spec.wall_envelope.size()) - 2; i >= 0; --i)
            spec.wall_envelope[i].w_env_s = std::max(spec.wall_envelope[i].w_env_s, spec.wall_envelope[i + 1].w_env_s);

        specs.emplace_back(std::move(spec));
    }

    return specs;
}

bool has_legacy_vertical_stability_without_lines(
    const Model              &model,
    const DynamicPrintConfig &global_config)
{
    for (const ModelObject *mo : model.objects) {
        if (mo != nullptr && mo->has_buttress_lines())
            return false;
    }

    if (const auto *opt = global_config.option<ConfigOptionBool>("support_vertical_stability")) {
        if (opt->value)
            return true;
    }

    for (const ModelObject *mo : model.objects) {
        if (mo == nullptr)
            continue;
        if (const auto *opt = mo->config.get().option<ConfigOptionBool>("support_vertical_stability")) {
            if (opt->value)
                return true;
        }
    }

    return false;
}

ButtressLayerGeometry generate_buttress_layer_geometry(
    const std::vector<StabilityButtressSpec> &specs,
    double                                    layer_z_mm,
    size_t                                    layer_idx,
    const Polygons                           &object_layer_polys,
    double                                    xy_gap_mm)
{
    ButtressLayerGeometry out;
    if (specs.empty() || layer_z_mm < 0.0)
        return out;

    out.connector_width_mm = specs.front().connector_width_mm;

    Polygons raw_columns;
    Polygons raw_connectors;
    Polygons raw_tiebars;

    for (const StabilityButtressSpec &spec : specs) {
        const double eff_top_z = spec.effective_top_z_mm();
        if (eff_top_z <= spec.z_bottom_mm + EPSILON)
            continue;
        if (layer_z_mm < spec.z_bottom_mm - EPSILON || layer_z_mm > eff_top_z + EPSILON)
            continue;

        const double span_z = std::max(EPSILON, eff_top_z - spec.z_bottom_mm);
        const double u      = std::clamp((layer_z_mm - spec.z_bottom_mm) / span_z, 0.0, 1.0);
        const double frac   = (spec.taper == sstEaseOut) ? ((1.0 - u) * (1.0 - u)) : (1.0 - u);

        const double raw_reach_mm = (spec.top_width_mm > EPSILON)
            ? (spec.top_width_mm + (spec.base_width_mm - spec.top_width_mm) * frac)
            : (spec.base_width_mm * frac);
        const double reach_mm = std::max(spec.min_reach_mm, raw_reach_mm);

        const double boost_h   = std::clamp(spec.base_boost_height_pct, 0.0, 0.5);
        const double bed_boost = (boost_h > EPSILON && spec.base_boost_ratio > EPSILON && u < boost_h)
            ? (1.0 + spec.base_boost_ratio * ((boost_h - u) / boost_h))
            : 1.0;

        const double half_thick_s = scale_(0.5 * std::max(0.4, spec.fin_thickness_mm) * bed_boost);
        const double inset_s      = scale_(std::max(0.0, spec.inset_mm));
        const double reach_s      = scale_(reach_mm);
        const double eff_standoff = (spec.standoff_mm > EPSILON) ? spec.standoff_mm : std::max(0.0, xy_gap_mm);

        // Intersect ray from outside the wall toward the model to track sloped/tapered/curved walls.
        const double ray_standoff_s = scale_(std::max(spec.base_width_mm, 5.0) + 10.0);
        bool         wall_hit       = false;
        const Vec2d  wall_pt_s      = raycast_wall_contact(spec.anchor_xy_s, spec.outward_dir, ray_standoff_s, object_layer_polys, &wall_hit);
        const double w_wall_s       = wall_hit ? (wall_pt_s - spec.anchor_xy_s).dot(spec.outward_dir) : 0.0;

        // Resolve the outer column envelope at this Z so stepped/overhanging walls above
        // stay continuously supported from below without horizontal air gaps.
        double w_env_s = wall_hit ? std::max(w_wall_s, 0.0) : 0.0;
        if (!spec.wall_envelope.empty()) {
            auto it = std::lower_bound(
                spec.wall_envelope.begin(),
                spec.wall_envelope.end(),
                layer_z_mm - EPSILON,
                [](const StabilityButtressSpec::WallEnvelopeSample &s, double z) { return s.z_mm < z; });
            const double sample_w_s = (it != spec.wall_envelope.end()) ? it->w_env_s : spec.wall_envelope.back().w_env_s;
            w_env_s = wall_hit ? std::max(w_wall_s, sample_w_s) : sample_w_s;
        }

        // Main column fin polygon (trimmed below by standoff).
        const double col_start_s = wall_hit ? (w_wall_s - inset_s) : (w_env_s + scale_(eff_standoff));
        const double col_end_s   = std::max(col_start_s + scale_(0.2), w_env_s + reach_s);
        Polygons spec_col { make_fin_rect(spec.anchor_xy_s, spec.outward_dir, spec.perp_dir, col_start_s, col_end_s, half_thick_s) };
        if (!object_layer_polys.empty() && eff_standoff > EPSILON) {
            const float standoff_s = scaled<float>(eff_standoff);
            spec_col = diff(spec_col, expand(object_layer_polys, standoff_s, jtMiter, 1.5f));
        } else if (!object_layer_polys.empty()) {
            spec_col = diff(spec_col, object_layer_polys);
        }
        polygons_append(raw_columns, std::move(spec_col));

        // Zero-gap connector lines (1..3 parallel bands emitted every connector_interval layers).
        const int n_conn   = std::clamp(spec.connector_lines, 0, 3);
        const int interval = std::max(1, spec.connector_interval);
        if (n_conn > 0 && (layer_idx % size_t(interval)) == 0 && (wall_hit || object_layer_polys.empty())) {
            const double conn_w_mm      = std::max(0.05, spec.connector_width_mm);
            const double conn_half_w_s  = scale_(0.5 * conn_w_mm);
            const double conn_gap_mm    = std::max(0.0, spec.connector_gap_mm);
            const double conn_inner_s   = scale_(std::max(spec.inset_mm, 0.5));
            const double conn_outer_mm  = std::min(reach_mm, eff_standoff + std::max(conn_w_mm * 1.5, 0.8));
            const double conn_outer_s   = scale_(std::max(conn_outer_mm, eff_standoff + 0.1));
            const double conn_spacing_s = scale_(std::max(0.2, spec.connector_spacing_mm));

            Polygons spec_conns;
            double   max_lat_extent_s = 0.0;
            for (int k = 0; k < n_conn; ++k) {
                const double offset_perp_s = (double(k) - 0.5 * double(n_conn - 1)) * conn_spacing_s;
                max_lat_extent_s = std::max(max_lat_extent_s, std::abs(offset_perp_s) + conn_half_w_s);
                const Vec2d conn_origin = wall_pt_s + spec.perp_dir * offset_perp_s;

                // Track the exact wall surface along each connector's lateral line too.
                bool conn_hit = false;
                const Vec2d conn_wall_s = raycast_wall_contact(conn_origin, spec.outward_dir, ray_standoff_s, object_layer_polys, &conn_hit);
                if (!conn_hit && !object_layer_polys.empty())
                    continue;
                const double wall_shift_s = (conn_wall_s - conn_origin).dot(spec.outward_dir);
                const double start_d = wall_shift_s - conn_inner_s;
                const double end_d   = std::max(conn_outer_s, wall_shift_s + scale_(conn_gap_mm + conn_w_mm));

                spec_conns.emplace_back(make_fin_rect(conn_origin, spec.outward_dir, spec.perp_dir, start_d, end_d, conn_half_w_s));

                // Emit centerline for crisp direct single-line ExtrusionPath rendering in toolpath generation.
                const double line_start_d = wall_shift_s + scale_(conn_gap_mm);
                if (end_d > line_start_d + scale_(0.05)) {
                    const Vec2d p_start = conn_origin + spec.outward_dir * line_start_d;
                    const Vec2d p_end   = conn_origin + spec.outward_dir * end_d;
                    Polyline pl;
                    pl.points.emplace_back(static_cast<coord_t>(std::llround(p_start.x())), static_cast<coord_t>(std::llround(p_start.y())));
                    pl.points.emplace_back(static_cast<coord_t>(std::llround(p_end.x())),   static_cast<coord_t>(std::llround(p_end.y())));
                    out.connector_centerlines.emplace_back(std::move(pl));
                }
            }

            if (!object_layer_polys.empty() && !spec_conns.empty()) {
                if (conn_gap_mm > EPSILON)
                    spec_conns = diff(spec_conns, expand(object_layer_polys, scaled<float>(conn_gap_mm), jtMiter, 1.5f));
                else
                    // Literal zero-gap contact: trim strictly against the model wall with ZERO expansion.
                    spec_conns = diff(spec_conns, object_layer_polys);
            }
            polygons_append(raw_connectors, std::move(spec_conns));

            // If multiple connectors span wider than the main column fin, tie them together
            // inside the column zone (strictly outside the standoff zone) so outer connectors stay anchored.
            if (n_conn > 1 && max_lat_extent_s > half_thick_s + scale_(0.05) && reach_mm > eff_standoff + 0.1) {
                const double tie_start_s = w_wall_s + scale_(eff_standoff + 0.05);
                const double tie_end_s   = std::min(col_end_s, std::max(tie_start_s + scale_(conn_w_mm), w_wall_s + conn_outer_s));
                if (tie_end_s > tie_start_s + scale_(0.05)) {
                    Polygons tie { make_fin_rect(spec.anchor_xy_s, spec.outward_dir, spec.perp_dir, tie_start_s, tie_end_s, max_lat_extent_s) };
                    if (!object_layer_polys.empty() && eff_standoff > EPSILON)
                        tie = diff(tie, expand(object_layer_polys, scaled<float>(eff_standoff), jtMiter, 1.5f));
                    polygons_append(raw_tiebars, std::move(tie));
                }
            }
        }
    }

    if (!raw_tiebars.empty())
        polygons_append(raw_columns, std::move(raw_tiebars));

    if (!raw_columns.empty())
        out.column_polygons = union_(raw_columns);
    if (!raw_connectors.empty())
        out.connector_polygons = union_(raw_connectors);

    return out;
}

Polygons generate_buttress_layer_polygons(
    const std::vector<StabilityButtressSpec> &specs,
    double                                    layer_z_mm,
    size_t                                    layer_idx,
    const Polygons                           &object_layer_polys,
    double                                    xy_gap_mm)
{
    ButtressLayerGeometry geom = generate_buttress_layer_geometry(specs, layer_z_mm, layer_idx, object_layer_polys, xy_gap_mm);
    if (geom.column_polygons.empty())
        return geom.connector_polygons;
    if (geom.connector_polygons.empty())
        return geom.column_polygons;
    return union_(geom.column_polygons, geom.connector_polygons);
}

} // namespace Slic3r::FFFSupport
