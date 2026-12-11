#include "SupportMerge.hpp"

#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../ExPolygon.hpp"
#include "../ExtrusionEntity.hpp"
#include "../Layer.hpp"
#include "../Polyline.hpp"
#include "../Print.hpp"
#include "../libslic3r.h"

#include <boost/log/trivial.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Slic3r {

namespace {

inline bool is_support_base_role(ExtrusionRole role)
{
    return role == ExtrusionRole::erSupportMaterial ||
           role == ExtrusionRole::erSupportTransition;
}

inline bool is_support_interface_role(ExtrusionRole role)
{
    return role == ExtrusionRole::erSupportMaterialInterface;
}

inline bool role_matches(ExtrusionRole role, bool clip_base, bool clip_interface)
{
    return (clip_base && is_support_base_role(role)) ||
           (clip_interface && is_support_interface_role(role));
}

// Collect world-space polygons occupied by support extrusions of matching role(s).
void collect_extrusion_footprint_world(
    const ExtrusionEntityCollection &collection,
    const Point                     &shift,
    bool                             include_base,
    bool                             include_interface,
    Polygons                        &out_world,
    double                          &max_width_mm)
{
    for (const ExtrusionEntity *entity : collection.entities) {
        if (!entity)
            continue;
        if (const auto *sub = dynamic_cast<const ExtrusionEntityCollection*>(entity)) {
            collect_extrusion_footprint_world(*sub, shift, include_base, include_interface, out_world, max_width_mm);
        } else if (const auto *path = dynamic_cast<const ExtrusionPath*>(entity)) {
            if (!role_matches(path->role(), include_base, include_interface) || path->polyline.points.size() < 2)
                continue;
            max_width_mm = std::max(max_width_mm, static_cast<double>(path->width));
            Polyline pl = path->polyline.to_polyline();
            pl.translate(shift);
            const double half_w = std::max(scale_(0.15), scale_(0.5 * static_cast<double>(path->width)));
            Polygons expanded = offset(pl, static_cast<float>(half_w), jtSquare);
            polygons_append(out_world, std::move(expanded));
        } else if (const auto *mp = dynamic_cast<const ExtrusionMultiPath*>(entity)) {
            for (const ExtrusionPath &p : mp->paths) {
                if (!role_matches(p.role(), include_base, include_interface) || p.polyline.points.size() < 2)
                    continue;
                max_width_mm = std::max(max_width_mm, static_cast<double>(p.width));
                Polyline pl = p.polyline.to_polyline();
                pl.translate(shift);
                const double half_w = std::max(scale_(0.15), scale_(0.5 * static_cast<double>(p.width)));
                Polygons expanded = offset(pl, static_cast<float>(half_w), jtSquare);
                polygons_append(out_world, std::move(expanded));
            }
        } else if (const auto *loop = dynamic_cast<const ExtrusionLoop*>(entity)) {
            for (const ExtrusionPath &p : loop->paths) {
                if (!role_matches(p.role(), include_base, include_interface) || p.polyline.points.size() < 2)
                    continue;
                max_width_mm = std::max(max_width_mm, static_cast<double>(p.width));
                Polyline pl = p.polyline.to_polyline();
                pl.translate(shift);
                const double half_w = std::max(scale_(0.15), scale_(0.5 * static_cast<double>(p.width)));
                Polygons expanded = offset(pl, static_cast<float>(half_w), jtSquare);
                polygons_append(out_world, std::move(expanded));
            }
        }
    }
}

void clip_single_path_into(
    const ExtrusionPath &src,
    const Polygons      &keepout_world,
    const Point         &obj_shift,
    ExtrusionEntitiesPtr &out_entities)
{
    if (src.polyline.points.size() < 2)
        return;

    Polyline world_pl = src.polyline.to_polyline();
    world_pl.translate(obj_shift);
    Polylines clipped = diff_pl(world_pl, keepout_world);

    const double min_len = std::max(scale_(0.2), scale_(0.5 * static_cast<double>(src.width)));
    for (Polyline &pl : clipped) {
        if (pl.points.size() < 2 || pl.length() < min_len)
            continue;
        pl.translate(-obj_shift);
        auto *p = new ExtrusionPath(src.role(), src.mm3_per_mm, src.width, src.height);
        p->polyline = Polyline3(std::move(pl));
        out_entities.push_back(p);
    }
}

} // namespace

void clip_support_extrusion_collection(
    ExtrusionEntityCollection &collection,
    const Polygons            &keepout_world,
    const Point               &obj_shift,
    bool                       clip_base,
    bool                       clip_interface)
{
    if (keepout_world.empty() || collection.entities.empty() || (!clip_base && !clip_interface))
        return;

    const BoundingBox keepout_bb = get_extents(keepout_world);
    if (!keepout_bb.defined)
        return;

    ExtrusionEntitiesPtr rebuilt;
    rebuilt.reserve(collection.entities.size());

    for (ExtrusionEntity *entity : collection.entities) {
        if (!entity)
            continue;

        if (auto *sub = dynamic_cast<ExtrusionEntityCollection*>(entity)) {
            clip_support_extrusion_collection(*sub, keepout_world, obj_shift, clip_base, clip_interface);
            if (!sub->empty())
                rebuilt.push_back(sub);
            else
                delete sub;
        } else if (auto *path = dynamic_cast<ExtrusionPath*>(entity)) {
            if (!role_matches(path->role(), clip_base, clip_interface)) {
                rebuilt.push_back(path);
                continue;
            }
            BoundingBox pbb = get_extents(path->polyline.to_polyline());
            pbb.translate(obj_shift);
            if (!pbb.overlap(keepout_bb)) {
                rebuilt.push_back(path);
                continue;
            }
            clip_single_path_into(*path, keepout_world, obj_shift, rebuilt);
            delete path;
        } else if (auto *mp = dynamic_cast<ExtrusionMultiPath*>(entity)) {
            bool any_matches = false;
            for (const ExtrusionPath &p : mp->paths)
                if (role_matches(p.role(), clip_base, clip_interface)) {
                    any_matches = true;
                    break;
                }
            if (!any_matches) {
                rebuilt.push_back(mp);
                continue;
            }
            for (const ExtrusionPath &p : mp->paths) {
                if (!role_matches(p.role(), clip_base, clip_interface)) {
                    rebuilt.push_back(new ExtrusionPath(p));
                } else {
                    clip_single_path_into(p, keepout_world, obj_shift, rebuilt);
                }
            }
            delete mp;
        } else if (auto *loop = dynamic_cast<ExtrusionLoop*>(entity)) {
            bool any_matches = false;
            for (const ExtrusionPath &p : loop->paths)
                if (role_matches(p.role(), clip_base, clip_interface)) {
                    any_matches = true;
                    break;
                }
            if (!any_matches) {
                rebuilt.push_back(loop);
                continue;
            }
            Polygon poly = loop->polygon();
            poly.translate(obj_shift);
            BoundingBox lbb = get_extents(poly);
            if (!lbb.overlap(keepout_bb) || intersection_pl(poly.split_at_first_point(), keepout_world).empty()) {
                rebuilt.push_back(loop);
                continue;
            }
            // Loop actually intersects keepout_world: clip each path segment cleanly into open ExtrusionPaths.
            for (const ExtrusionPath &p : loop->paths) {
                if (!role_matches(p.role(), clip_base, clip_interface)) {
                    rebuilt.push_back(new ExtrusionPath(p));
                } else {
                    clip_single_path_into(p, keepout_world, obj_shift, rebuilt);
                }
            }
            delete loop;
        } else {
            rebuilt.push_back(entity);
        }
    }

    collection.entities = std::move(rebuilt);
}

size_t merge_overlapping_supports_between_objects(
    PrintObjectPtrs &objects,
    bool             enable_merge,
    bool             is_by_object_sequence)
{
    if (!enable_merge || is_by_object_sequence || objects.size() < 2)
        return 0;

    // Collect participating single-instance objects that have support layers and aren't in ByObject mode.
    struct ObjEntry {
        PrintObject *obj   = nullptr;
        Point        shift = Point(0, 0);
        BoundingBox  xy_bb;
    };

    std::vector<ObjEntry> entries;
    entries.reserve(objects.size());
    for (PrintObject *obj : objects) {
        if (!obj || obj->support_layers().empty() || obj->instances().size() != 1)
            continue;
        if (obj->print_config().print_sequence == PrintSequence::ByObject)
            continue;
        const Point shift = obj->instances().front().shift;
        BoundingBox bb;
        for (const SupportLayer *sl : obj->support_layers()) {
            if (!sl || (!sl->has_extrusions() && sl->support_islands.empty()))
                continue;
            BoundingBox lbb = get_extents(sl->support_islands);
            if (!lbb.defined) {
                Polygons tmp;
                double dummy_w = 0.4;
                collect_extrusion_footprint_world(sl->support_fills, Point(0, 0), true, true, tmp, dummy_w);
                lbb = get_extents(tmp);
            }
            if (lbb.defined) {
                lbb.translate(shift);
                bb.merge(lbb);
            }
        }
        if (bb.defined)
            entries.push_back({obj, shift, bb});
    }

    if (entries.size() < 2)
        return 0;

    size_t merged_pairs = 0;

    for (size_t i = 0; i < entries.size(); ++i) {
        for (size_t j = i + 1; j < entries.size(); ++j) {
            if (!entries[i].xy_bb.overlap(entries[j].xy_bb))
                continue;

            auto &layers_i = entries[i].obj->support_layers_mut();
            auto &layers_j = entries[j].obj->support_layers_mut();
            const Point shift_i  = entries[i].shift;
            const Point shift_j  = entries[j].shift;

            for (SupportLayer *sl_i : layers_i) {
                if (!sl_i || !sl_i->has_extrusions())
                    continue;
                const coordf_t bot_i = sl_i->bottom_z();
                const coordf_t top_i = sl_i->print_z;

                for (SupportLayer *sl_j : layers_j) {
                    if (!sl_j || !sl_j->has_extrusions())
                        continue;
                    const coordf_t bot_j = sl_j->bottom_z();
                    const coordf_t top_j = sl_j->print_z;

                    // Only merge support layers that overlap vertically in Z.
                    if (top_j <= bot_i + EPSILON || top_i <= bot_j + EPSILON)
                        continue;

                    // Quick XY bounding-box check on this layer pair.
                    BoundingBox bb_i = get_extents(sl_i->support_islands);
                    BoundingBox bb_j = get_extents(sl_j->support_islands);
                    if (bb_i.defined && bb_j.defined) {
                        bb_i.translate(shift_i);
                        bb_j.translate(shift_j);
                        // Inflate slightly by 1 mm for seam abutment checks.
                        bb_i.offset(scale_(1.0));
                        if (!bb_i.overlap(bb_j))
                            continue;
                    }

                    // Build exact world-space support footprints for both layers.
                    Polygons fp_i_base, fp_i_iface;
                    Polygons fp_j_base, fp_j_iface;
                    double width_i = 0.4, width_j = 0.4;
                    collect_extrusion_footprint_world(sl_i->support_fills, shift_i, true, false, fp_i_base, width_i);
                    collect_extrusion_footprint_world(sl_i->support_fills, shift_i, false, true, fp_i_iface, width_i);
                    collect_extrusion_footprint_world(sl_j->support_fills, shift_j, true, false, fp_j_base, width_j);
                    collect_extrusion_footprint_world(sl_j->support_fills, shift_j, false, true, fp_j_iface, width_j);

                    Polygons fp_i_all = union_(fp_i_base, fp_i_iface);
                    Polygons fp_j_all = union_(fp_j_base, fp_j_iface);
                    if (fp_i_all.empty() || fp_j_all.empty())
                        continue;

                    if (intersection(fp_i_all, fp_j_all).empty())
                        continue;

                    const float seam_margin = static_cast<float>(scale_(0.35 * std::max(width_i, width_j)));

                    // Priority rule: Object j's support interface (directly supporting j's overhang)
                    // takes priority over Object i's support base, so clip i's base around j's interface.
                    if (!fp_j_iface.empty() && !fp_i_base.empty()) {
                        Polygons iface_j_keepout = offset(union_(fp_j_iface), seam_margin, jtMiter);
                        if (!intersection(fp_i_base, iface_j_keepout).empty()) {
                            clip_support_extrusion_collection(sl_i->support_fills, iface_j_keepout, shift_i, true, false);
                            // Refresh fp_i_base / fp_i_all after trimming around j's interface.
                            fp_i_base.clear();
                            collect_extrusion_footprint_world(sl_i->support_fills, shift_i, true, false, fp_i_base, width_i);
                            fp_i_all = union_(fp_i_base, fp_i_iface);
                        }
                    }

                    // Now clip Object j's overlapping support extrusions against Object i's occupied support footprint,
                    // combining the overlapping region into a single collision-free unified support!
                    if (!fp_i_all.empty()) {
                        Polygons keepout_i = offset(fp_i_all, seam_margin, jtMiter);
                        // Clip j's base against all of i; clip j's interface only against i's interface.
                        clip_support_extrusion_collection(sl_j->support_fills, keepout_i, shift_j, true, false);
                        if (!fp_i_iface.empty() && !fp_j_iface.empty()) {
                            Polygons iface_i_keepout = offset(union_(fp_i_iface), seam_margin, jtMiter);
                            clip_support_extrusion_collection(sl_j->support_fills, iface_i_keepout, shift_j, false, true);
                        }

                        // Update support_islands so retraction suppression sees the combined seamless island
                        // and trimmed regions stay accurate.
                        Polygons isl_i_w = to_polygons(sl_i->support_islands);
                        for (Polygon &p : isl_i_w) p.translate(shift_i);
                        Polygons isl_j_w = to_polygons(sl_j->support_islands);
                        for (Polygon &p : isl_j_w) p.translate(shift_j);
                        if (!isl_i_w.empty() && !isl_j_w.empty()) {
                            ExPolygons trimmed_j = diff_ex(isl_j_w, keepout_i);
                            for (ExPolygon &ex : trimmed_j)
                                ex.translate(-shift_j);
                            sl_j->support_islands = std::move(trimmed_j);
                        }
                    }

                    ++merged_pairs;
                }
            }
        }
    }

    if (merged_pairs > 0)
        BOOST_LOG_TRIVIAL(info) << "Combined overlapping supports across objects (" << merged_pairs << " layer pairs merged).";

    return merged_pairs;
}

void merge_support_layer_zones(
    PrintObject                    &object,
    std::vector<ZoneSupportLayers> &zones,
    double                          raft_top_z)
{
    // 1. Order zones by priority: overridden zones (override_id > 0) ascending by ID first,
    //    default Zone 0 (override_id == 0) last.
    std::stable_sort(zones.begin(), zones.end(),
        [](const ZoneSupportLayers &a, const ZoneSupportLayers &b) {
            const bool a_def = (a.override_id == 0);
            const bool b_def = (b.override_id == 0);
            if (a_def != b_def)
                return !a_def;
            return a.override_id < b.override_id;
        });

    // Collect discarded layers to be freed by PrintObject::clear_support_layers()
    // (SupportLayer::~SupportLayer is protected and befriended by PrintObject).
    SupportLayerPtrs discarded;

    // 2. Deduplicate raft layers (keep Zone 0's raft; drop raft layers from overridden zones)
    //    and tag overridden zone extrusions with their support_island_id so GCode::extrude_support()
    //    applies each island's speed/extrusion config.
    for (ZoneSupportLayers &zone : zones) {
        if (zone.override_id == 0)
            continue;

        if (raft_top_z > EPSILON) {
            SupportLayerPtrs kept;
            kept.reserve(zone.layers.size());
            for (SupportLayer *sl : zone.layers) {
                if (sl == nullptr)
                    continue;
                if (sl->print_z <= raft_top_z + EPSILON) {
                    discarded.push_back(sl);
                } else {
                    kept.push_back(sl);
                }
            }
            zone.layers = std::move(kept);
        }

        for (SupportLayer *sl : zone.layers) {
            if (sl == nullptr || sl->support_fills.empty())
                continue;
            auto *tagged = new ExtrusionEntityCollection();
            tagged->no_sort           = sl->support_fills.no_sort;
            tagged->support_island_id = zone.override_id;
            tagged->entities.swap(sl->support_fills.entities);
            sl->support_fills.no_sort = false;
            sl->support_fills.entities.push_back(tagged);
        }
    }

    // 3. Pairwise collision-free XY clipping between vertically overlapping layers of different zones.
    //    Higher-priority zone (hi) keeps its extrusions; lower-priority zone (lo) is clipped around hi,
    //    except lo's support interface takes priority over hi's support base.
    const Point zero_shift(0, 0);
    size_t clipped_pairs = 0;

    for (size_t hi = 0; hi < zones.size(); ++hi) {
        if (zones[hi].layers.empty())
            continue;
        for (size_t lo = hi + 1; lo < zones.size(); ++lo) {
            if (zones[lo].layers.empty())
                continue;

            for (SupportLayer *sl_hi : zones[hi].layers) {
                if (sl_hi == nullptr || sl_hi->support_fills.empty())
                    continue;
                const coordf_t bot_hi = sl_hi->bottom_z();
                const coordf_t top_hi = sl_hi->print_z;

                for (SupportLayer *sl_lo : zones[lo].layers) {
                    if (sl_lo == nullptr || sl_lo->support_fills.empty())
                        continue;
                    const coordf_t bot_lo = sl_lo->bottom_z();
                    const coordf_t top_lo = sl_lo->print_z;

                    const bool same_z = std::abs(top_hi - top_lo) <= EPSILON;
                    if (!same_z && (top_lo <= bot_hi + EPSILON || top_hi <= bot_lo + EPSILON))
                        continue;

                    // Quick XY bounding-box reject via support_islands when defined.
                    BoundingBox bb_hi = get_extents(sl_hi->support_islands);
                    BoundingBox bb_lo = get_extents(sl_lo->support_islands);
                    if (bb_hi.defined && bb_lo.defined) {
                        bb_hi.offset(scale_(1.0));
                        if (!bb_hi.overlap(bb_lo))
                            continue;
                    }

                    Polygons fp_hi_base, fp_hi_iface;
                    Polygons fp_lo_base, fp_lo_iface;
                    double width_hi = 0.4, width_lo = 0.4;
                    collect_extrusion_footprint_world(sl_hi->support_fills, zero_shift, true,  false, fp_hi_base,  width_hi);
                    collect_extrusion_footprint_world(sl_hi->support_fills, zero_shift, false, true,  fp_hi_iface, width_hi);
                    collect_extrusion_footprint_world(sl_lo->support_fills, zero_shift, true,  false, fp_lo_base,  width_lo);
                    collect_extrusion_footprint_world(sl_lo->support_fills, zero_shift, false, true,  fp_lo_iface, width_lo);

                    Polygons fp_hi_all = union_(fp_hi_base, fp_hi_iface);
                    Polygons fp_lo_all = union_(fp_lo_base, fp_lo_iface);
                    if (fp_hi_all.empty() || fp_lo_all.empty())
                        continue;

                    if (intersection(fp_hi_all, fp_lo_all).empty())
                        continue;

                    const float seam_margin = static_cast<float>(scale_(0.35 * std::max(width_hi, width_lo)));

                    // Interface priority: lo's interface directly supporting an overhang takes
                    // priority over hi's sparse base.
                    if (!fp_lo_iface.empty() && !fp_hi_base.empty()) {
                        Polygons iface_lo_keepout = offset(union_(fp_lo_iface), seam_margin, jtMiter);
                        if (!intersection(fp_hi_base, iface_lo_keepout).empty()) {
                            clip_support_extrusion_collection(sl_hi->support_fills, iface_lo_keepout, zero_shift, true, false);
                            fp_hi_base.clear();
                            collect_extrusion_footprint_world(sl_hi->support_fills, zero_shift, true, false, fp_hi_base, width_hi);
                            fp_hi_all = union_(fp_hi_base, fp_hi_iface);
                        }
                    }

                    // Clip lo's base against all of hi; clip lo's interface against hi's interface.
                    if (!fp_hi_all.empty()) {
                        Polygons keepout_hi = offset(fp_hi_all, seam_margin, jtMiter);
                        clip_support_extrusion_collection(sl_lo->support_fills, keepout_hi, zero_shift, true, false);
                        if (!fp_hi_iface.empty() && !fp_lo_iface.empty()) {
                            Polygons iface_hi_keepout = offset(union_(fp_hi_iface), seam_margin, jtMiter);
                            clip_support_extrusion_collection(sl_lo->support_fills, iface_hi_keepout, zero_shift, false, true);
                        }

                        // Trim lo's support_islands to match the surviving footprint.
                        if (!sl_lo->support_islands.empty()) {
                            sl_lo->support_islands = diff_ex(to_polygons(sl_lo->support_islands), keepout_hi);
                        }
                    }

                    ++clipped_pairs;
                }
            }
        }
    }

    // 4. Collect all surviving layers across zones, dropping any emptied layers.
    struct LayerEntry {
        SupportLayer *layer;
        size_t        zone_rank;
    };
    std::vector<LayerEntry> all_layers;
    for (size_t zi = 0; zi < zones.size(); ++zi) {
        for (SupportLayer *sl : zones[zi].layers) {
            if (sl == nullptr)
                continue;
            if (sl->support_fills.empty()) {
                discarded.push_back(sl);
                continue;
            }
            all_layers.push_back({ sl, zi });
        }
        zones[zi].layers.clear();
    }

    // Sort strictly ascending by print_z (tie-break by zone priority).
    std::stable_sort(all_layers.begin(), all_layers.end(),
        [](const LayerEntry &a, const LayerEntry &b) {
            if (std::abs(a.layer->print_z - b.layer->print_z) > EPSILON)
                return a.layer->print_z < b.layer->print_z;
            return a.zone_rank < b.zone_rank;
        });

    // 5. Merge coincident-Z layers (|print_z_a - print_z_b| <= EPSILON) into one SupportLayer.
    SupportLayerPtrs merged;
    merged.reserve(all_layers.size());
    for (LayerEntry &entry : all_layers) {
        SupportLayer *cur = entry.layer;
        if (!merged.empty() && std::abs(merged.back()->print_z - cur->print_z) <= EPSILON) {
            SupportLayer *dst = merged.back();
            // Move cur's entities into dst, preserving cur->support_fills.no_sort if set.
            if (cur->support_fills.no_sort && cur->support_fills.entities.size() > 1) {
                auto *sub = new ExtrusionEntityCollection();
                sub->no_sort           = true;
                sub->support_island_id = cur->support_fills.support_island_id;
                sub->entities.swap(cur->support_fills.entities);
                dst->support_fills.entities.push_back(sub);
            } else {
                dst->support_fills.entities.insert(
                    dst->support_fills.entities.end(),
                    cur->support_fills.entities.begin(),
                    cur->support_fills.entities.end());
                cur->support_fills.entities.clear();
            }
            if (!cur->support_islands.empty()) {
                if (dst->support_islands.empty())
                    dst->support_islands = std::move(cur->support_islands);
                else
                    dst->support_islands = union_ex(dst->support_islands, cur->support_islands);
            }
            dst->height = std::max(dst->height, cur->height);
            discarded.push_back(cur);
        } else {
            merged.push_back(cur);
        }
    }

    // 6. Free any existing & discarded layers via PrintObject::clear_support_layers(),
    //    then store merged layers and re-index sequential id / lower_layer / upper_layer links.
    SupportLayerPtrs &dst_layers = object.support_layers_mut();
    dst_layers.insert(dst_layers.end(), discarded.begin(), discarded.end());
    object.clear_support_layers();
    dst_layers = std::move(merged);
    for (size_t i = 0; i < dst_layers.size(); ++i) {
        dst_layers[i]->set_id(i);
        dst_layers[i]->lower_layer = (i > 0) ? dst_layers[i - 1] : nullptr;
        dst_layers[i]->upper_layer = (i + 1 < dst_layers.size()) ? dst_layers[i + 1] : nullptr;
    }

    if (clipped_pairs > 0)
        BOOST_LOG_TRIVIAL(info) << "S10: Merged " << zones.size()
                                << " support zones into " << dst_layers.size()
                                << " Z-aligned layers (" << clipped_pairs << " overlapping layer pairs clipped).";
}

} // namespace Slic3r
