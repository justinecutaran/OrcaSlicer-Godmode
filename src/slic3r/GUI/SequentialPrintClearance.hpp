#pragma once

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ObjectID.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/libslic3r.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r::GUI {

struct SequentialClearanceInstance
{
    double      instance_height;
    BoundingBox bounding_box;
    Polygon     hull_polygon;
    ObjectID    instance_id;
    int         group_id = -1;
};

// PrintApply may group rotated copies in a different order from ModelObject::instances.
// Reorder one object's instances only when validation has assigned all of them an order.
inline void sort_sequential_clearance_instances(
    std::vector<SequentialClearanceInstance>::iterator first, std::vector<SequentialClearanceInstance>::iterator last,
    const std::map<ObjectID, int>& print_order)
{
    if (!std::all_of(first, last, [&print_order](const SequentialClearanceInstance& instance) {
            const auto order = print_order.find(instance.instance_id);
            return order != print_order.end() && order->second > 0;
        }))
        return;

    std::stable_sort(first, last, [&print_order](const SequentialClearanceInstance& lhs, const SequentialClearanceInstance& rhs) {
        return print_order.at(lhs.instance_id) < print_order.at(rhs.instance_id);
    });
}

// Input follows object-list order with validated print order within each object.
inline std::vector<std::pair<Polygon, float>> sequential_clearance_height_polygons(
    const std::vector<SequentialClearanceInstance>& instances, double printable_height, double height_to_lid, double height_to_rod)
{
    std::vector<std::pair<Polygon, float>> height_polygons;
    height_polygons.reserve(instances.size());
    auto eff_group = [&instances](size_t idx) -> int {
        return instances[idx].group_id >= 0 ? instances[idx].group_id : int(idx);
    };
    int max_group = -1;
    for (size_t i = 0; i < instances.size(); ++i)
        max_group = std::max(max_group, eff_group(i));

    for (size_t k = 0; k < instances.size(); ++k) {
        const auto& instance = instances[k];
        const int g_k = eff_group(k);
        double height = (g_k == max_group) ? printable_height : height_to_lid;
        for (size_t i = 0; i < instances.size(); ++i) {
            if (eff_group(i) <= g_k)
                continue;
            const auto& next_bbox = instances[i].bounding_box;
            if (std::min(instance.bounding_box.max.y(), next_bbox.max.y()) >
                std::max(instance.bounding_box.min.y(), next_bbox.min.y())) {
                height = height_to_rod;
                break;
            }
        }
        if (height < instance.instance_height)
            height_polygons.emplace_back(instance.hull_polygon, float(height));
    }
    return height_polygons;
}

struct SequentialOrderCheckItem
{
    int         object_idx = -1;
    std::string name;
    double      instance_height = 0.0;
    BoundingBox bounding_box;
    Polygon     hull_polygon;
    int         group_id = -1;
    Polygons    short_hulls;
    Polygons    full_hulls;
    Polygons    obstacle_short_hulls;
    Polygons    obstacle_full_hulls;
    BoundingBox raw_bounding_box;
    coord_t     rod_y_inflate = 0;
};

struct SequentialOrderValidationResult
{
    bool                                     valid = true;
    bool                                     is_xy_conflict = false;
    bool                                     is_rod_conflict = false;
    std::string                              first_issue_object;
    std::string                              blocking_object;
    double                                   offending_height = 0.0;
    double                                   allowed_height = 0.0;
    Polygons                                 clearance_polygons;
    std::vector<std::pair<Polygon, float>>   height_polygons;
};

// Dynamically validates XY toolhead clearance and print-order-dependent vertical
// gantry/lid clearance for an ordered list of instances on a plate.
inline SequentialOrderValidationResult validate_sequential_print_order(
    const std::vector<SequentialOrderCheckItem>& items,
    double printable_height,
    double height_to_lid,
    double height_to_rod)
{
    SequentialOrderValidationResult res;
    const size_t n = items.size();
    if (n == 0)
        return res;

    auto eff_group = [&items](size_t idx) -> int {
        return items[idx].group_id >= 0 ? items[idx].group_id : int(idx);
    };

    int max_group = -1;
    for (size_t i = 0; i < n; ++i)
        max_group = std::max(max_group, eff_group(i));

    // Precompute bounding boxes for multi-polygon tier hulls when present.
    std::vector<bool>        use_tiered(n, false);
    std::vector<BoundingBox> short_bb(n);
    std::vector<BoundingBox> full_bb(n);
    std::vector<BoundingBox> obs_short_bb(n);
    std::vector<BoundingBox> obs_full_bb(n);
    for (size_t i = 0; i < n; ++i) {
        if (!items[i].short_hulls.empty() || !items[i].full_hulls.empty()) {
            use_tiered[i]   = true;
            short_bb[i]     = get_extents(items[i].short_hulls);
            full_bb[i]      = get_extents(items[i].full_hulls);
            obs_short_bb[i] = get_extents(items[i].obstacle_short_hulls);
            obs_full_bb[i]  = get_extents(items[i].obstacle_full_hulls);
        }
    }

    // Determine visual clearance polygons for each item at the tier it actually participates in.
    std::vector<Polygons> item_visual_polys(n);
    for (size_t k = 0; k < n; ++k) {
        if (!use_tiered[k]) {
            item_visual_polys[k].push_back(items[k].hull_polygon);
            res.clearance_polygons.push_back(items[k].hull_polygon);
            continue;
        }
        const int g_k = eff_group(k);
        bool any_earlier_tall = false;
        for (size_t i = 0; i < n; ++i) {
            if (eff_group(i) < g_k && !items[i].obstacle_full_hulls.empty()) {
                any_earlier_tall = true;
                break;
            }
        }
        if (any_earlier_tall) {
            item_visual_polys[k] = items[k].full_hulls;
        } else if (g_k < max_group && !items[k].obstacle_full_hulls.empty()) {
            if (items[k].obstacle_short_hulls.empty())
                item_visual_polys[k] = items[k].full_hulls;
            else {
                Polygons combined = items[k].obstacle_full_hulls;
                append(combined, items[k].obstacle_short_hulls);
                item_visual_polys[k] = union_(combined);
            }
        } else {
            item_visual_polys[k] = items[k].short_hulls;
        }
        append(res.clearance_polygons, item_visual_polys[k]);
    }

    // 1. Check order-aware XY toolhead clearance between pairs in distinct sequential groups.
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = i + 1; j < n; ++j) {
            const int g_i = eff_group(i);
            const int g_j = eff_group(j);
            if (g_i == g_j)
                continue;

            const size_t early = (g_i < g_j) ? i : j;
            const size_t late  = (g_i < g_j) ? j : i;

            bool conflict = false;
            if (use_tiered[early] && use_tiered[late]) {
                const bool hit_short = !items[early].obstacle_short_hulls.empty()
                    && obs_short_bb[early].overlap(short_bb[late])
                    && !intersection(items[early].obstacle_short_hulls, items[late].short_hulls).empty();
                const bool hit_full = !items[early].obstacle_full_hulls.empty()
                    && obs_full_bb[early].overlap(full_bb[late])
                    && !intersection(items[early].obstacle_full_hulls, items[late].full_hulls).empty();
                conflict = hit_short || hit_full;
            } else {
                conflict = items[early].bounding_box.overlap(items[late].bounding_box)
                    && !intersection(Polygons{ items[early].hull_polygon }, Polygons{ items[late].hull_polygon }).empty();
            }

            if (conflict) {
                res.valid = false;
                if (!res.is_xy_conflict) {
                    res.is_xy_conflict     = true;
                    res.first_issue_object = items[early].name;
                    res.blocking_object    = items[late].name;
                }
            }
        }
    }

    // 2. Check order-dependent vertical clearance (gantry rod vs lid) for each item
    //    against all items in strictly later sequential groups.
    for (size_t k = 0; k < n; ++k) {
        const auto& item = items[k];
        const int g_k = eff_group(k);
        double max_h = (g_k == max_group) ? printable_height : height_to_lid;
        bool rod_hit = false;
        size_t blocker = k;
        for (size_t i = 0; i < n; ++i) {
            if (eff_group(i) > g_k) {
                blocker = i;
                break;
            }
        }

        const BoundingBox& cur_bb = item.raw_bounding_box.defined ? item.raw_bounding_box : item.bounding_box;
        for (size_t i = 0; i < n; ++i) {
            if (eff_group(i) <= g_k)
                continue;
            const BoundingBox& next_raw = items[i].raw_bounding_box.defined ? items[i].raw_bounding_box : items[i].bounding_box;
            const coord_t py1 = next_raw.min.y() - items[i].rod_y_inflate;
            const coord_t py2 = next_raw.max.y() + items[i].rod_y_inflate;
            if (std::min(cur_bb.max.y(), py2) > std::max(cur_bb.min.y(), py1)) {
                max_h   = height_to_rod;
                rod_hit = true;
                blocker = i;
                break;
            }
        }
        if (max_h < item.instance_height) {
            for (const Polygon& poly : item_visual_polys[k])
                res.height_polygons.emplace_back(poly, float(max_h));
            if (res.valid) {
                res.valid              = false;
                res.is_rod_conflict    = rod_hit;
                res.first_issue_object = item.name;
                res.blocking_object    = items[blocker].name;
                res.offending_height   = item.instance_height;
                res.allowed_height     = max_h;
            }
        }
    }
    return res;
}

} // namespace Slic3r::GUI
