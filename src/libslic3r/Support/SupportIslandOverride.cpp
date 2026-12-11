#include "SupportIslandOverride.hpp"
#include "SupportPreset.hpp"

#include "../ClipperUtils.hpp"
#include "../ExPolygon.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <unordered_map>

namespace Slic3r {

namespace {

constexpr double k_seed_point_tolerance_mm = 2.0;
constexpr double k_z_overlap_tolerance_mm  = 0.5;
constexpr double k_bbox_iou_threshold      = 0.5;

struct IslandDSU {
    std::vector<size_t> parent;
    explicit IslandDSU(size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    size_t find(size_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x         = parent[x];
        }
        return x;
    }
    void unite(size_t a, size_t b) {
        a = find(a);
        b = find(b);
        if (a != b)
            parent[b] = a;
    }
};

bool approx_eq(double a, double b, double eps = 1e-4)
{
    return std::abs(a - b) <= eps;
}

bool z_ranges_overlap(double a_min, double a_max, double b_min, double b_max)
{
    return a_max + k_z_overlap_tolerance_mm >= b_min && b_max + k_z_overlap_tolerance_mm >= a_min;
}

double bbox_xy_iou(const BoundingBoxf &a, const BoundingBoxf &b)
{
    if (!a.defined || !b.defined)
        return 0.0;
    const double ix0 = std::max(a.min.x(), b.min.x());
    const double iy0 = std::max(a.min.y(), b.min.y());
    const double ix1 = std::min(a.max.x(), b.max.x());
    const double iy1 = std::min(a.max.y(), b.max.y());
    if (ix1 <= ix0 || iy1 <= iy0)
        return 0.0;
    const double inter = (ix1 - ix0) * (iy1 - iy0);
    const double area_a = std::max(0.0, (a.max.x() - a.min.x()) * (a.max.y() - a.min.y()));
    const double area_b = std::max(0.0, (b.max.x() - b.min.x()) * (b.max.y() - b.min.y()));
    const double uni = area_a + area_b - inter;
    return (uni > 1e-9) ? (inter / uni) : 0.0;
}

// Returns true if `pt_slice` lies inside or within `tol_scaled` of any polygon in `polys`.
bool point_near_polygons(const Point &pt_slice, const Polygons &polys, coord_t tol_scaled)
{
    const double tol_sq = double(tol_scaled) * double(tol_scaled);
    for (const Polygon &poly : polys) {
        if (poly.empty())
            continue;
        BoundingBox bb = get_extents(poly);
        bb.offset(tol_scaled);
        if (!bb.contains(pt_slice))
            continue;
        if (poly.contains(pt_slice))
            return true;
        // Distance to polygon boundary segments
        const size_t n = poly.points.size();
        for (size_t i = 0; i < n; ++i) {
            const Line seg(poly.points[i], poly.points[(i + 1) % n]);
            if (seg.distance_to_squared(pt_slice) <= tol_sq)
                return true;
        }
    }
    return false;
}

} // namespace

bool SupportIslandSeed::operator==(const SupportIslandSeed &rhs) const
{
    if (!approx_eq(seed_point_obj.x(), rhs.seed_point_obj.x()) ||
        !approx_eq(seed_point_obj.y(), rhs.seed_point_obj.y()) ||
        !approx_eq(seed_point_obj.z(), rhs.seed_point_obj.z()) ||
        !approx_eq(seed_normal_obj.x(), rhs.seed_normal_obj.x()) ||
        !approx_eq(seed_normal_obj.y(), rhs.seed_normal_obj.y()) ||
        !approx_eq(seed_normal_obj.z(), rhs.seed_normal_obj.z()) ||
        !approx_eq(z_min, rhs.z_min) ||
        !approx_eq(z_max, rhs.z_max))
        return false;
    if (bbox_xy.defined != rhs.bbox_xy.defined)
        return false;
    if (bbox_xy.defined &&
        (!approx_eq(bbox_xy.min.x(), rhs.bbox_xy.min.x()) ||
         !approx_eq(bbox_xy.min.y(), rhs.bbox_xy.min.y()) ||
         !approx_eq(bbox_xy.max.x(), rhs.bbox_xy.max.x()) ||
         !approx_eq(bbox_xy.max.y(), rhs.bbox_xy.max.y())))
        return false;
    return overhang_footprint_xy == rhs.overhang_footprint_xy;
}

bool SupportIslandOverride::operator==(const SupportIslandOverride &rhs) const
{
    return id == rhs.id &&
           name == rhs.name &&
           seeds == rhs.seeds &&
           support_preset_name == rhs.support_preset_name &&
           support_preset_scope == rhs.support_preset_scope &&
           config == rhs.config;
}

uint32_t next_support_island_override_id(const SupportIslandOverrides &overrides)
{
    uint32_t max_id = 0;
    for (const SupportIslandOverride &ov : overrides)
        max_id = std::max(max_id, ov.id);
    return max_id + 1;
}

std::string make_default_support_island_name(const SupportIslandOverrides &overrides)
{
    std::set<std::string> existing;
    for (const SupportIslandOverride &ov : overrides)
        existing.insert(ov.name);
    for (size_t n = 1; ; ++n) {
        std::string candidate = "Support Island " + std::to_string(n);
        if (existing.find(candidate) == existing.end())
            return candidate;
    }
}

const SupportIslandOverride* find_support_island_override(const SupportIslandOverrides &overrides, uint32_t id)
{
    for (const SupportIslandOverride &ov : overrides)
        if (ov.id == id)
            return &ov;
    return nullptr;
}

SupportIslandOverride* find_support_island_override(SupportIslandOverrides &overrides, uint32_t id)
{
    for (SupportIslandOverride &ov : overrides)
        if (ov.id == id)
            return &ov;
    return nullptr;
}

std::vector<SupportIslandComponent> group_support_island_components(
    const std::vector<SupportIslandLayerInput> &layers,
    const Vec2d                                &center_offset_mm)
{
    struct LayerComp {
        size_t      layer_pos { 0 };
        size_t      layer_index { 0 };
        double      bottom_z { 0.0 };
        double      print_z { 0.0 };
        ExPolygon   expoly;
        BoundingBox bbox;
    };

    std::vector<LayerComp> components;
    std::vector<std::pair<size_t, size_t>> layer_comp_ranges(layers.size(), { 0, 0 });

    for (size_t li = 0; li < layers.size(); ++li) {
        const auto &L = layers[li];
        if (L.polygons.empty()) {
            layer_comp_ranges[li] = { components.size(), components.size() };
            continue;
        }
        ExPolygons exs = union_ex(L.polygons);
        const size_t start = components.size();
        for (ExPolygon &ex : exs) {
            if (ex.contour.empty() || std::abs(ex.area()) < SCALED_EPSILON)
                continue;
            LayerComp c;
            c.layer_pos   = li;
            c.layer_index = L.layer_index;
            c.bottom_z    = L.bottom_z;
            c.print_z     = L.print_z;
            c.bbox        = get_extents(ex.contour);
            c.expoly      = std::move(ex);
            components.emplace_back(std::move(c));
        }
        layer_comp_ranges[li] = { start, components.size() };
    }

    if (components.empty())
        return {};

    IslandDSU dsu(components.size());
    for (size_t li = 0; li + 1 < layers.size(); ++li) {
        const auto [a0, a1] = layer_comp_ranges[li];
        const auto [b0, b1] = layer_comp_ranges[li + 1];
        if (a0 == a1 || b0 == b1)
            continue;
        for (size_t i = a0; i < a1; ++i) {
            for (size_t j = b0; j < b1; ++j) {
                if (!components[i].bbox.overlap(components[j].bbox))
                    continue;
                if (!intersection(components[i].expoly.contour, components[j].expoly.contour).empty())
                    dsu.unite(i, j);
            }
        }
    }

    std::unordered_map<size_t, std::vector<size_t>> groups;
    for (size_t i = 0; i < components.size(); ++i)
        groups[dsu.find(i)].push_back(i);

    struct CompBuild {
        size_t                 min_layer_pos { 0 };
        SupportIslandComponent comp;
    };
    std::vector<CompBuild> built;
    built.reserve(groups.size());

    for (auto &[root, idxs] : groups) {
        std::sort(idxs.begin(), idxs.end(), [&](size_t a, size_t b) {
            return components[a].layer_pos < components[b].layer_pos;
        });

        CompBuild item;
        item.min_layer_pos = components[idxs.front()].layer_pos;
        item.comp.z_min    = components[idxs.front()].bottom_z;
        item.comp.z_max    = components[idxs.back()].print_z;

        BoundingBox total_bb;
        std::map<size_t, Polygons> by_layer_idx;
        for (size_t idx : idxs) {
            const LayerComp &c = components[idx];
            total_bb.merge(c.bbox);
            polygons_append(by_layer_idx[c.layer_index], to_polygons(c.expoly));
        }

        if (total_bb.defined) {
            item.comp.bbox_xy = BoundingBoxf(
                Vec2d(unscale<double>(total_bb.min.x()) + center_offset_mm.x(),
                      unscale<double>(total_bb.min.y()) + center_offset_mm.y()),
                Vec2d(unscale<double>(total_bb.max.x()) + center_offset_mm.x(),
                      unscale<double>(total_bb.max.y()) + center_offset_mm.y()));
        }

        item.comp.polygons_by_layer.reserve(by_layer_idx.size());
        for (auto &[layer_idx, polys] : by_layer_idx)
            item.comp.polygons_by_layer.emplace_back(layer_idx, std::move(polys));

        built.emplace_back(std::move(item));
    }

    // Deterministic order: (min_layer_pos, bbox_xy.min.x, bbox_xy.min.y) quantized to 1 micron.
    std::sort(built.begin(), built.end(), [](const CompBuild &a, const CompBuild &b) {
        if (a.min_layer_pos != b.min_layer_pos)
            return a.min_layer_pos < b.min_layer_pos;
        const int64_t ax = static_cast<int64_t>(std::llround(a.comp.bbox_xy.min.x() * 1000.0));
        const int64_t bx = static_cast<int64_t>(std::llround(b.comp.bbox_xy.min.x() * 1000.0));
        if (ax != bx)
            return ax < bx;
        const int64_t ay = static_cast<int64_t>(std::llround(a.comp.bbox_xy.min.y() * 1000.0));
        const int64_t by = static_cast<int64_t>(std::llround(b.comp.bbox_xy.min.y() * 1000.0));
        return ay < by;
    });

    std::vector<SupportIslandComponent> out;
    out.reserve(built.size());
    for (size_t i = 0; i < built.size(); ++i) {
        built[i].comp.component_id = static_cast<uint32_t>(i + 1);
        out.emplace_back(std::move(built[i].comp));
    }
    return out;
}

uint32_t match_support_island_to_override(
    const SupportIslandComponent &comp,
    const Vec2d                  &center_offset_mm,
    const SupportIslandOverrides &overrides)
{
    if (overrides.empty() || comp.polygons_by_layer.empty())
        return 0;

    const coord_t tol_scaled = scale_(k_seed_point_tolerance_mm);

    // Criterion 1: seed_point_obj.xy lies within 2.0 mm of any layer polygon AND Z ranges overlap.
    // Deterministic tie-breaker: lowest override.id.
    uint32_t best_point_match_id = 0;
    for (const SupportIslandOverride &ov : overrides) {
        if (ov.id == 0)
            continue;
        if (best_point_match_id != 0 && ov.id >= best_point_match_id)
            continue;
        for (const SupportIslandSeed &seed : ov.seeds) {
            if (!z_ranges_overlap(comp.z_min, comp.z_max, seed.z_min, seed.z_max))
                continue;
            const Point seed_pt_slice(
                scale_(seed.seed_point_obj.x() - center_offset_mm.x()),
                scale_(seed.seed_point_obj.y() - center_offset_mm.y()));
            bool hit = false;
            for (const auto &[layer_idx, polys] : comp.polygons_by_layer) {
                if (point_near_polygons(seed_pt_slice, polys, tol_scaled)) {
                    hit = true;
                    break;
                }
            }
            if (hit) {
                best_point_match_id = ov.id;
                break;
            }
        }
    }
    if (best_point_match_id != 0)
        return best_point_match_id;

    // Criterion 2: best XY bbox IoU > 0.5 with overlapping Z range.
    // Tie-breaker: lowest override.id.
    uint32_t best_iou_id = 0;
    double   best_iou    = k_bbox_iou_threshold;
    for (const SupportIslandOverride &ov : overrides) {
        if (ov.id == 0)
            continue;
        for (const SupportIslandSeed &seed : ov.seeds) {
            if (!z_ranges_overlap(comp.z_min, comp.z_max, seed.z_min, seed.z_max))
                continue;
            const double iou = bbox_xy_iou(comp.bbox_xy, seed.bbox_xy);
            if (iou > best_iou + 1e-9 || (std::abs(iou - best_iou) <= 1e-9 && iou > k_bbox_iou_threshold && (best_iou_id == 0 || ov.id < best_iou_id))) {
                best_iou    = iou;
                best_iou_id = ov.id;
            }
        }
    }
    return best_iou_id;
}

std::vector<uint32_t> match_all_support_islands(
    const std::vector<SupportIslandComponent> &comps,
    const Vec2d                               &center_offset_mm,
    const SupportIslandOverrides              &overrides,
    std::vector<uint32_t>                     *matched_override_ids_out)
{
    std::vector<uint32_t> result(comps.size(), 0);
    std::set<uint32_t>    matched;

    for (size_t i = 0; i < comps.size(); ++i) {
        const uint32_t id = match_support_island_to_override(comps[i], center_offset_mm, overrides);
        result[i]         = id;
        if (id != 0)
            matched.insert(id);
    }

    if (matched_override_ids_out) {
        matched_override_ids_out->assign(matched.begin(), matched.end());
    }
    return result;
}

PrintObjectConfig resolve_effective_island_support_config(
    const DynamicPrintConfig                        &global_full_config,
    const PrintObjectConfig                         &object_effective_support_cfg,
    const SupportIslandOverride                     &island_override,
    const std::map<std::string, DynamicPrintConfig> &preset_snapshots,
    size_t                                           num_extruders)
{
    // Start from object's effective support config (which already incorporates object overrides > S8 preset > global).
    PrintObjectConfig out = object_effective_support_cfg;

    // 1. Apply per-island S8 Support Process Preset overlay (if set & present in snapshots).
    if (!island_override.support_preset_name.empty()) {
        auto it = preset_snapshots.find(island_override.support_preset_name);
        if (it != preset_snapshots.end()) {
            DynamicPrintConfig overlay = resolve_support_process_overlay(
                global_full_config, &it->second, island_override.support_preset_scope);
            if (!overlay.empty())
                out.apply(overlay, true);
        }
    }

    // 2. Apply explicit per-island config keys (highest precedence).
    if (!island_override.config.empty())
        out.apply(island_override.config, true);

    // Normalize nullable per-nozzle vectors to num_extruders so get_at(nozzle) is always well-formed.
    const size_t n_ext = std::max<size_t>(1, num_extruders);
    auto broadcast_nullable = [n_ext](ConfigOptionFloatsNullable &opt) {
        if (!opt.values.empty() && opt.values.size() < n_ext)
            opt.values.resize(n_ext, opt.values.back());
    };
    broadcast_nullable(out.support_speed);
    broadcast_nullable(out.support_interface_speed);
    broadcast_nullable(out.support_acceleration);
    broadcast_nullable(out.support_interface_acceleration);
    broadcast_nullable(out.support_jerk);

    return out;
}

bool support_island_override_has_geometry_keys(
    const SupportIslandOverride                     &ov,
    const std::map<std::string, DynamicPrintConfig> *preset_snapshots)
{
    const auto &geom_keys = support_island_geometry_keys();
    for (const std::string &k : geom_keys) {
        if (ov.config.has(k))
            return true;
    }
    if (ov.support_preset_scope == SupportPresetScope::FullSupport && !ov.support_preset_name.empty()) {
        if (!preset_snapshots)
            return true;
        auto it = preset_snapshots->find(ov.support_preset_name);
        if (it != preset_snapshots->end()) {
            for (const std::string &k : geom_keys) {
                if (it->second.has(k))
                    return true;
            }
        }
    }
    return false;
}

Polygons SupportZoneMask::filter_polygons(const Polygons &polys, double z_mm) const
{
    if (polys.empty() || this->empty())
        return polys;

    Polygons out = polys;

    if (!include_regions.empty()) {
        Polygons inc_mask;
        for (const Region &r : include_regions) {
            if (z_mm + EPSILON >= r.z_min && z_mm - EPSILON <= r.z_max && !r.area_xy.empty())
                polygons_append(inc_mask, r.area_xy);
        }
        if (inc_mask.empty())
            return {};
        out = intersection(out, union_(inc_mask));
        if (out.empty())
            return {};
    }

    if (!exclude_regions.empty()) {
        Polygons exc_mask;
        for (const Region &r : exclude_regions) {
            if (z_mm + EPSILON >= r.z_min && z_mm - EPSILON <= r.z_max && !r.area_xy.empty())
                polygons_append(exc_mask, r.area_xy);
        }
        if (!exc_mask.empty())
            out = diff(out, union_(exc_mask));
    }

    return out;
}

ExPolygons SupportZoneMask::filter_expolygons(const ExPolygons &expolys, double z_mm) const
{
    if (expolys.empty() || this->empty())
        return expolys;

    ExPolygons out = expolys;

    if (!include_regions.empty()) {
        Polygons inc_mask;
        for (const Region &r : include_regions) {
            if (z_mm + EPSILON >= r.z_min && z_mm - EPSILON <= r.z_max && !r.area_xy.empty())
                polygons_append(inc_mask, r.area_xy);
        }
        if (inc_mask.empty())
            return {};
        out = intersection_ex(out, union_(inc_mask));
        if (out.empty())
            return {};
    }

    if (!exclude_regions.empty()) {
        Polygons exc_mask;
        for (const Region &r : exclude_regions) {
            if (z_mm + EPSILON >= r.z_min && z_mm - EPSILON <= r.z_max && !r.area_xy.empty())
                polygons_append(exc_mask, r.area_xy);
        }
        if (!exc_mask.empty())
            out = diff_ex(out, union_(exc_mask));
    }

    return out;
}

bool SupportZoneMask::contains_point(const Point &pt_slice, double z_mm) const
{
    if (this->empty())
        return true;

    if (!include_regions.empty()) {
        bool in_inc = false;
        for (const Region &r : include_regions) {
            if (z_mm + EPSILON < r.z_min || z_mm - EPSILON > r.z_max)
                continue;
            for (const Polygon &p : r.area_xy) {
                if (!p.empty() && p.contains(pt_slice)) {
                    in_inc = true;
                    break;
                }
            }
            if (in_inc)
                break;
        }
        if (!in_inc)
            return false;
    }

    if (!exclude_regions.empty()) {
        for (const Region &r : exclude_regions) {
            if (z_mm + EPSILON < r.z_min || z_mm - EPSILON > r.z_max)
                continue;
            for (const Polygon &p : r.area_xy) {
                if (!p.empty() && p.contains(pt_slice))
                    return false;
            }
        }
    }

    return true;
}

std::vector<SupportZoneMask::Region> build_support_zone_mask_regions(
    const SupportIslandOverride &ov,
    const Vec2d                 &center_offset_mm,
    double                       expand_xy_mm,
    double                       pad_z_bottom_mm,
    double                       pad_z_top_mm)
{
    std::vector<SupportZoneMask::Region> regions;
    regions.reserve(ov.seeds.size());

    const float expand_scaled = float(scale_(std::max(0.0, expand_xy_mm)));

    for (const SupportIslandSeed &seed : ov.seeds) {
        Polygons base_xy;
        if (!seed.overhang_footprint_xy.empty()) {
            base_xy = seed.overhang_footprint_xy;
        } else if (seed.bbox_xy.defined) {
            const Vec2d mn = seed.bbox_xy.min - center_offset_mm;
            const Vec2d mx = seed.bbox_xy.max - center_offset_mm;
            Polygon rect;
            rect.points = {
                Point::new_scale(mn.x(), mn.y()),
                Point::new_scale(mx.x(), mn.y()),
                Point::new_scale(mx.x(), mx.y()),
                Point::new_scale(mn.x(), mx.y()),
            };
            base_xy.push_back(std::move(rect));
        } else {
            const Vec2d pt = seed.seed_point_obj.head<2>() - center_offset_mm;
            const double r = std::max(expand_xy_mm, 3.0);
            Polygon rect;
            rect.points = {
                Point::new_scale(pt.x() - r, pt.y() - r),
                Point::new_scale(pt.x() + r, pt.y() - r),
                Point::new_scale(pt.x() + r, pt.y() + r),
                Point::new_scale(pt.x() - r, pt.y() + r),
            };
            base_xy.push_back(std::move(rect));
        }

        SupportZoneMask::Region reg;
        reg.area_xy = expand_scaled > 0.f ? offset(union_(base_xy), expand_scaled) : union_(base_xy);
        reg.z_min   = std::max(0.0, seed.z_min - std::max(0.0, pad_z_bottom_mm));
        reg.z_max   = seed.z_max + std::max(0.0, pad_z_top_mm);
        if (!reg.area_xy.empty())
            regions.push_back(std::move(reg));
    }

    return regions;
}

} // namespace Slic3r
