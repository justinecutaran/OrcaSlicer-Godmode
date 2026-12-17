#include "LivePreviewGeometry.hpp"

#include "Flow.hpp"
#include "Brim.hpp"
#include "ClipperUtils.hpp"
#include "ExtrusionEntity.hpp"
#include "ExtrusionEntityCollection.hpp"
#include "Fill/FillBase.hpp"
#include "Flow.hpp"
#include "Geometry.hpp"
#include "Layer.hpp"
#include "Model.hpp"
#include "Print.hpp"
#include "Support/CustomPaintedSupport.hpp"
#include "Support/StabilityButtress.hpp"
#include "Support/SupportPreset.hpp"
#include "Surface.hpp"
#include "TriangleMesh.hpp"
#include "TriangleMeshSlicer.hpp"

#include <boost/log/trivial.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <unordered_map>

namespace Slic3r {

namespace {

struct PreviewScratchPrint : public Print {
    PrintTryCancel try_cancel_handle() const { return this->make_try_cancel(); }
};

struct ScratchPrintGuard {
    Print      **slot { nullptr };
    std::mutex  *mtx { nullptr };

    ScratchPrintGuard(Print *p, Print **s, std::mutex *m) : slot(s), mtx(m)
    {
        if (slot && mtx) {
            std::lock_guard<std::mutex> lk(*mtx);
            *slot = p;
        }
    }
    ~ScratchPrintGuard()
    {
        if (slot && mtx) {
            std::lock_guard<std::mutex> lk(*mtx);
            *slot = nullptr;
        }
    }
};

void collect_interface_footprint(const ExtrusionEntity *entity, Polygons &iface_polys)
{
    if (!entity)
        return;
    if (entity->is_collection()) {
        const auto *col = dynamic_cast<const ExtrusionEntityCollection *>(entity);
        if (col) {
            for (const ExtrusionEntity *child : col->entities)
                collect_interface_footprint(child, iface_polys);
        }
        return;
    }
    if (entity->role() == erSupportMaterialInterface) {
        Polygons cov;
        entity->polygons_covered_by_width(cov, float(SCALED_EPSILON));
        polygons_append(iface_polys, std::move(cov));
    }
}

void collect_custom_painted_footprint(const ExtrusionEntity *entity, bool inside_custom, Polygons &custom_polys)
{
    if (!entity)
        return;
    if (entity->is_collection()) {
        const auto *col = dynamic_cast<const ExtrusionEntityCollection *>(entity);
        if (col) {
            const bool is_custom = inside_custom || (col->support_island_id == FFFSupport::kCustomPaintedZoneId);
            for (const ExtrusionEntity *child : col->entities)
                collect_custom_painted_footprint(child, is_custom, custom_polys);
        }
        return;
    }
    if (inside_custom) {
        Polygons cov;
        entity->polygons_covered_by_width(cov, float(SCALED_EPSILON));
        polygons_append(custom_polys, std::move(cov));
    }
}

Polygons collect_all_support_fill_footprint(const SupportLayer &sl)
{
    Polygons out;
    for (const ExtrusionEntity *ee : sl.support_fills.entities) {
        if (!ee)
            continue;
        Polygons cov;
        ee->polygons_covered_by_width(cov, float(SCALED_EPSILON));
        polygons_append(out, std::move(cov));
    }
    return union_(out);
}

Polygons find_object_layer_polys_at_z(const PrintObject &po, double z_mm)
{
    if (po.layers().empty())
        return {};
    const Layer *best = po.layers().front();
    double       best_d = std::abs(best->print_z - z_mm);
    for (const Layer *l : po.layers()) {
        const double d = std::abs(l->print_z - z_mm);
        if (d < best_d) {
            best_d = d;
            best   = l;
        }
    }
    return to_polygons(best->lslices);
}

double polygons_area_unscaled(const Polygons &polys)
{
    double a = 0.0;
    for (const Polygon &p : polys)
        a += p.area();
    return a * SCALING_FACTOR * SCALING_FACTOR;
}

Vec2d polygons_centroid_mm(const Polygons &polys)
{
    double total_area = 0.0;
    double cx = 0.0, cy = 0.0;
    for (const Polygon &p : polys) {
        const double a = std::abs(p.area());
        if (a <= 0.0)
            continue;
        const Point c = p.centroid();
        cx += unscale<double>(c.x()) * a;
        cy += unscale<double>(c.y()) * a;
        total_area += a;
    }
    if (total_area > EPSILON)
        return Vec2d(cx / total_area, cy / total_area);
    const BoundingBox bb = get_extents(polys);
    if (bb.defined) {
        const Point c = bb.center();
        return Vec2d(unscale<double>(c.x()), unscale<double>(c.y()));
    }
    return Vec2d::Zero();
}

// Disjoint-set union for 3D connected component grouping across consecutive support layers.
struct DSU {
    std::vector<size_t> parent;
    explicit DSU(size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    size_t find(size_t x)
    {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x         = parent[x];
        }
        return x;
    }
    void unite(size_t a, size_t b)
    {
        a = find(a);
        b = find(b);
        if (a != b)
            parent[b] = a;
    }
};

// Map whole-object octree infill patterns to deterministic single-layer rough equivalents.
InfillPattern resolve_single_layer_preview_pattern(InfillPattern p)
{
    switch (p) {
    case ipAdaptiveCubic:
    case ipSupportCubic:
        return ipCubic;
    case ipLightning:
        return ipGrid;
    default:
        return p;
    }
}

bool model_or_config_has_brim_or_raft(const Model &model, const DynamicPrintConfig &config)
{
    if (config.opt_int("raft_layers") > 0)
        return true;
    const auto g_btype = config.opt_enum<BrimType>("brim_type");
    if (g_btype == btAutoBrim || (g_btype != btNoBrim && config.opt_float("brim_width") > 0.0) || g_btype == btPainted)
        return true;

    for (const ModelObject *mo : model.objects) {
        if (!mo)
            continue;
        const DynamicPrintConfig &oc = mo->config.get();
        if (oc.has("raft_layers") && oc.opt_int("raft_layers") > 0)
            return true;
        if (oc.has("brim_type")) {
            const auto bt = oc.opt_enum<BrimType>("brim_type");
            if (bt == btAutoBrim || bt == btPainted || (bt != btNoBrim && (oc.has("brim_width") ? oc.opt_float("brim_width") : config.opt_float("brim_width")) > 0.0))
                return true;
        }
        if (oc.has("brim_width") && oc.opt_float("brim_width") > 0.0)
            return true;
        if (!mo->brim_points.empty())
            return true;
    }
    return false;
}

} // namespace

const std::vector<std::string>& brim_affecting_keys()
{
    static const std::vector<std::string> keys = {
        "brim_type",
        "brim_width",
        "brim_object_gap",
        "brim_height",
        "brim_bonding_width",
        "brim_bonding_height",
        "brim_bonding_contour",
        "brim_ears_max_angle",
        "brim_ears_detection_length",
        "brim_ears_outer_only",
        "brim_flow_ratio",
        "brim_use_efc_outline",
        "combine_brims",
        "elefant_foot_compensation",
        "elefant_foot_compensation_layers",
        "initial_layer_line_width",
        "initial_layer_print_height",
        "skirt_loops",
        "skirt_distance",
        "skirt_height",
        "skirt_type",
    };
    return keys;
}

const std::vector<std::string>& raft_affecting_keys()
{
    static const std::vector<std::string> keys = {
        "raft_layers",
        "raft_contact_distance",
        "raft_expansion",
        "raft_first_layer_density",
        "raft_first_layer_expansion",
        "raft_shape",
        "raft_corner_radius",
        "raft_layer1_relief",
        "raft_layer1_relief_gap",
        "raft_interface_struts",
        "raft_interface_strut_width",
        "raft_interface_strut_spacing",
        "raft_interface_strut_angle",
        "initial_layer_print_height",
        "layer_height",
    };
    return keys;
}

const std::vector<std::string>& infill_affecting_keys()
{
    static const std::vector<std::string> keys = {
        "sparse_infill_density",
        "sparse_infill_pattern",
        "sparse_infill_line_width",
        "infill_direction",
        "infill_wall_overlap",
        "infill_anchor",
        "infill_anchor_max",
        "infill_combination",
        "wall_loops",
        "outer_wall_line_width",
        "inner_wall_line_width",
        "line_width",
        "truss_infill_wall_loops",
        "truss_infill_angle",
        "truss_infill_cell_size",
        "truss_infill_chord_ties",
        "truss_infill_boundary_wall",
        "truss_infill_z_shift",
        "layer_height",
        "initial_layer_print_height",
    };
    return keys;
}

uint8_t classify_live_preview_tiers(const t_config_option_keys &changed_keys)
{
    if (changed_keys.empty())
        return 0;

    auto make_set = [](const std::vector<std::string> &v) {
        return std::set<std::string>(v.begin(), v.end());
    };
    static const std::set<std::string> kSupportSet = make_set(support_affecting_keys());
    static const std::set<std::string> kBrimSet    = make_set(brim_affecting_keys());
    static const std::set<std::string> kRaftSet    = make_set(raft_affecting_keys());
    static const std::set<std::string> kInfillSet  = make_set(infill_affecting_keys());

    uint8_t mask = 0;
    for (const std::string &k : changed_keys) {
        if (kSupportSet.count(k))
            mask |= to_tier_mask(LivePreviewTier::Supports);
        if (kBrimSet.count(k) || kRaftSet.count(k))
            mask |= to_tier_mask(LivePreviewTier::BrimRaft);
        if (kInfillSet.count(k))
            mask |= to_tier_mask(LivePreviewTier::Infill);
    }
    return mask;
}

std::vector<SupportIslandInfo> extract_support_islands(
    ObjectID                                     model_object_id,
    const std::vector<LivePreviewLayerPolygons> &layers,
    const Vec2d                                 &center_offset_mm)
{
    struct LayerComponent {
        size_t      layer_idx { 0 };
        double      bottom_z { 0.0 };
        double      print_z { 0.0 };
        ExPolygon   expoly;
        BoundingBox bbox;
        bool        has_interface { false };
    };

    std::vector<LayerComponent> components;
    std::vector<std::pair<size_t, size_t>> layer_comp_ranges(layers.size(), { 0, 0 });

    for (size_t li = 0; li < layers.size(); ++li) {
        const auto &L = layers[li];
        Polygons combined;
        polygons_append(combined, L.base_polygons);
        polygons_append(combined, L.interface_polygons);
        polygons_append(combined, L.buttress_polygons);
        polygons_append(combined, L.custom_painted_polygons);
        if (combined.empty()) {
            layer_comp_ranges[li] = { components.size(), components.size() };
            continue;
        }
        ExPolygons exs = union_ex(combined);
        const size_t start = components.size();
        for (ExPolygon &ex : exs) {
            if (ex.contour.empty() || std::abs(ex.area()) < SCALED_EPSILON)
                continue;
            LayerComponent c;
            c.layer_idx     = li;
            c.bottom_z      = L.bottom_z;
            c.print_z       = L.print_z;
            c.bbox          = get_extents(ex.contour);
            c.has_interface = !L.interface_polygons.empty() && !intersection(to_polygons(ex), L.interface_polygons).empty();
            c.expoly        = std::move(ex);
            components.emplace_back(std::move(c));
        }
        layer_comp_ranges[li] = { start, components.size() };
    }

    if (components.empty())
        return {};

    DSU dsu(components.size());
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

    struct IslandBuild {
        size_t            min_layer_idx { 0 };
        SupportIslandInfo info;
    };
    std::vector<IslandBuild> built;
    built.reserve(groups.size());

    for (auto &[root, idxs] : groups) {
        std::sort(idxs.begin(), idxs.end(), [&](size_t a, size_t b) {
            return components[a].layer_idx < components[b].layer_idx;
        });

        IslandBuild item;
        item.min_layer_idx        = components[idxs.front()].layer_idx;
        item.info.model_object_id = model_object_id;
        item.info.z_min           = components[idxs.front()].bottom_z;
        item.info.z_max           = components[idxs.back()].print_z;

        BoundingBox total_bb;
        std::map<size_t, Polygons> by_layer;
        size_t top_layer_idx = components[idxs.back()].layer_idx;
        Polygons top_contact_polys;

        for (size_t idx : idxs) {
            const LayerComponent &c = components[idx];
            total_bb.merge(c.bbox);
            Polygons ps = to_polygons(c.expoly);
            polygons_append(by_layer[c.layer_idx], ps);
            if (c.layer_idx == top_layer_idx || c.has_interface)
                polygons_append(top_contact_polys, ps);
        }

        if (total_bb.defined) {
            item.info.bbox_xy = BoundingBoxf(
                Vec2d(unscale<double>(total_bb.min.x()) + center_offset_mm.x(),
                      unscale<double>(total_bb.min.y()) + center_offset_mm.y()),
                Vec2d(unscale<double>(total_bb.max.x()) + center_offset_mm.x(),
                      unscale<double>(total_bb.max.y()) + center_offset_mm.y()));
        }

        item.info.polygons_by_layer.reserve(by_layer.size());
        for (auto &[li, polys] : by_layer)
            item.info.polygons_by_layer.emplace_back(layers[li].print_z, std::move(polys));

        item.info.overhang_footprint_xy = union_(top_contact_polys);
        const Vec2d centroid_mm         = polygons_centroid_mm(item.info.overhang_footprint_xy) + center_offset_mm;
        item.info.seed_point_obj        = Vec3d(centroid_mm.x(), centroid_mm.y(), item.info.z_max);
        item.info.seed_normal_obj       = Vec3d(0.0, 0.0, -1.0);

        built.emplace_back(std::move(item));
    }

    // Deterministic sort: (min_z_layer, bbox_xy.min.x, bbox_xy.min.y) quantized to 1 micron.
    std::sort(built.begin(), built.end(), [](const IslandBuild &a, const IslandBuild &b) {
        if (a.min_layer_idx != b.min_layer_idx)
            return a.min_layer_idx < b.min_layer_idx;
        const int64_t ax = static_cast<int64_t>(std::llround(a.info.bbox_xy.min.x() * 1000.0));
        const int64_t bx = static_cast<int64_t>(std::llround(b.info.bbox_xy.min.x() * 1000.0));
        if (ax != bx)
            return ax < bx;
        const int64_t ay = static_cast<int64_t>(std::llround(a.info.bbox_xy.min.y() * 1000.0));
        const int64_t by = static_cast<int64_t>(std::llround(b.info.bbox_xy.min.y() * 1000.0));
        return ay < by;
    });

    std::vector<SupportIslandInfo> out;
    out.reserve(built.size());
    for (size_t i = 0; i < built.size(); ++i) {
        built[i].info.deterministic_id = static_cast<uint32_t>(i + 1);
        out.emplace_back(std::move(built[i].info));
    }
    return out;
}

LivePreviewSupportsResult build_live_preview_supports(
    const Model                                      &model,
    const DynamicPrintConfig                         &config,
    std::function<bool()>                             is_cancelled,
    Print                                           **active_scratch_print_out,
    std::mutex                                       *scratch_mutex,
    const std::map<std::string, DynamicPrintConfig>  *support_preset_snapshots)
{
    LivePreviewSupportsResult result;
    if (model.objects.empty())
        return result;
    if (is_cancelled && is_cancelled()) {
        result.cancelled = true;
        return result;
    }

    try {
        Model scratch_model;
        std::vector<ObjectID> orig_ids;
        orig_ids.reserve(model.objects.size());
        for (const ModelObject *mo : model.objects) {
            if (!mo)
                continue;
            ModelObject *copy = scratch_model.add_object(*mo);
            if (copy)
                orig_ids.push_back(mo->id());
        }
        if (scratch_model.objects.empty())
            return result;

        Print scratch_print;
        ScratchPrintGuard guard(&scratch_print, active_scratch_print_out, scratch_mutex);
        if (is_cancelled && is_cancelled()) {
            result.cancelled = true;
            return result;
        }

        if (support_preset_snapshots && !support_preset_snapshots->empty())
            scratch_print.set_support_preset_snapshots(*support_preset_snapshots);
        scratch_print.apply(scratch_model, config);

        // Map scratch ModelObject::id() -> original ModelObject::id()
        std::unordered_map<size_t, ObjectID> scratch_to_orig;
        for (size_t i = 0; i < scratch_model.objects.size() && i < orig_ids.size(); ++i)
            scratch_to_orig[scratch_model.objects[i]->id().id] = orig_ids[i];

        for (PrintObject *po : scratch_print.objects()) {
            if (!po)
                continue;
            if ((is_cancelled && is_cancelled()) || scratch_print.canceled()) {
                result.cancelled = true;
                return result;
            }
            if (!po->has_support_material())
                continue;

            po->generate_support_preview();
            if ((is_cancelled && is_cancelled()) || scratch_print.canceled()) {
                result.cancelled = true;
                return result;
            }

            LivePreviewObjectSupports obj_res;
            auto it = scratch_to_orig.find(po->model_object()->id().id);
            obj_res.model_object_id  = (it != scratch_to_orig.end()) ? it->second : po->model_object()->id();
            obj_res.center_offset_mm = Vec2d(unscale<double>(po->center_offset().x()),
                                             unscale<double>(po->center_offset().y()));
            for (const PrintInstance &inst : po->instances()) {
                obj_res.instance_shifts_mm.emplace_back(unscale<double>(inst.shift.x()),
                                                        unscale<double>(inst.shift.y()));
            }

            // Optional S5 vertical buttress specs for distinct buttress classification.
            const bool has_buttress = po->model_object()->has_buttress_lines();
            std::vector<FFFSupport::StabilityButtressSpec> buttress_specs;
            if (has_buttress)
                buttress_specs = FFFSupport::build_buttress_specs_from_lines(*po, po->config());

            const double xy_gap = std::max(0.05, double(po->config().support_object_xy_distance.value));

            obj_res.layers.reserve(po->support_layers().size());
            for (size_t li = 0; li < po->support_layers().size(); ++li) {
                const SupportLayer *sl = po->support_layers()[li];
                if (!sl)
                    continue;
                Polygons layer_polys = to_polygons(sl->support_islands);
                if (layer_polys.empty() && !sl->support_fills.empty())
                    layer_polys = collect_all_support_fill_footprint(*sl);
                if (layer_polys.empty())
                    continue;

                LivePreviewLayerPolygons lp;
                lp.bottom_z = sl->bottom_z();
                lp.print_z  = sl->print_z;
                lp.height   = sl->height;

                // Classify interface polygons via extrusion roles.
                Polygons iface_raw;
                for (const ExtrusionEntity *ee : sl->support_fills.entities)
                    collect_interface_footprint(ee, iface_raw);

                Polygons remaining = layer_polys;
                if (!iface_raw.empty()) {
                    Polygons iface_mask   = union_(iface_raw);
                    lp.interface_polygons = intersection(remaining, iface_mask);
                    remaining             = diff(remaining, iface_mask);
                }

                // Classify custom parametric painted support polygons distinctly (Royal Blue).
                Polygons custom_raw;
                for (const ExtrusionEntity *ee : sl->support_fills.entities)
                    collect_custom_painted_footprint(ee, false, custom_raw);
                if (!custom_raw.empty()) {
                    Polygons custom_mask       = union_(custom_raw);
                    lp.custom_painted_polygons = custom_mask;
                    remaining                  = diff(remaining, custom_mask);
                }

                // Classify S5 buttress polygons distinctly when placed lines exist.
                if (!buttress_specs.empty() && !remaining.empty()) {
                    const Polygons obj_polys = find_object_layer_polys_at_z(*po, sl->print_z);
                    FFFSupport::ButtressLayerGeometry bgeom = FFFSupport::generate_buttress_layer_geometry(
                        buttress_specs, sl->print_z, li, obj_polys, xy_gap);
                    Polygons bmask = bgeom.column_polygons;
                    polygons_append(bmask, bgeom.connector_polygons);
                    if (!bmask.empty()) {
                        bmask                = offset(union_(bmask), float(scale_(0.05)));
                        lp.buttress_polygons = intersection(remaining, bmask);
                        remaining            = diff(remaining, bmask);
                    }
                }

                lp.base_polygons = std::move(remaining);
                obj_res.layers.emplace_back(std::move(lp));
            }

            obj_res.islands = extract_support_islands(obj_res.model_object_id, obj_res.layers, obj_res.center_offset_mm);
            result.objects.emplace_back(std::move(obj_res));
        }
    } catch (const CanceledException &) {
        result.cancelled = true;
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "LivePreview Tier 1 (supports) skipped: " << ex.what();
    }

    return result;
}

LivePreviewBrimRaftResult build_live_preview_brim_raft(
    const Model              &model,
    const DynamicPrintConfig &config,
    std::function<bool()>     is_cancelled,
    Print                   **active_scratch_print_out,
    std::mutex               *scratch_mutex)
{
    LivePreviewBrimRaftResult result;
    if (model.objects.empty() || !model_or_config_has_brim_or_raft(model, config))
        return result;
    if (is_cancelled && is_cancelled()) {
        result.cancelled = true;
        return result;
    }

    try {
        Model scratch_model;
        for (const ModelObject *mo : model.objects) {
            if (mo)
                scratch_model.add_object(*mo);
        }
        if (scratch_model.objects.empty())
            return result;

        // Disable general overhang supports on Tier 2's scratch config so raft generation
        // computes only the bottom raft layers without scanning the full model height.
        DynamicPrintConfig tier2_cfg = config;
        tier2_cfg.set_key_value("enable_support", new ConfigOptionBool(false));
        for (ModelObject *mo : scratch_model.objects) {
            if (mo->config.has("enable_support"))
                mo->config.set_key_value("enable_support", new ConfigOptionBool(false));
            mo->buttress_lines.clear();
            mo->painted_supports.clear();
        }

        PreviewScratchPrint scratch_print;
        ScratchPrintGuard guard(&scratch_print, active_scratch_print_out, scratch_mutex);
        if (is_cancelled && is_cancelled()) {
            result.cancelled = true;
            return result;
        }

        scratch_print.apply(scratch_model, tier2_cfg);

        // Slice ONLY the first max(1, raft_layers + brim_layers + 1) layers per object.
        for (PrintObject *po : scratch_print.objects()) {
            if (!po)
                continue;
            if ((is_cancelled && is_cancelled()) || scratch_print.canceled()) {
                result.cancelled = true;
                return result;
            }
            const int raft_n = std::max(0, po->config().raft_layers.value);
            const int brim_n = std::max(std::max(1, po->config().brim_height.value),
                                        std::max(0, po->config().brim_bonding_height.value));
            const size_t max_layers = static_cast<size_t>(std::max(1, raft_n + brim_n + 1));
            po->slice_bottom_layers_for_preview(max_layers);

            if (po->has_raft()) {
                // `posSlice` is already done from `slice_bottom_layers_for_preview()`, so
                // `generate_support_preview()` runs only `generate_support_material()` for the raft.
                po->generate_support_preview();
                if ((is_cancelled && is_cancelled()) || scratch_print.canceled()) {
                    result.cancelled = true;
                    return result;
                }
                const double obj_z_min = po->slicing_parameters().object_print_z_min;
                for (const SupportLayer *sl : po->support_layers()) {
                    if (!sl || sl->bottom_z() >= obj_z_min - EPSILON)
                        continue;
                    Polygons base_polys = to_polygons(sl->support_islands);
                    if (base_polys.empty() && !sl->support_fills.empty())
                        base_polys = collect_all_support_fill_footprint(*sl);
                    if (base_polys.empty())
                        continue;

                    Polygons world_polys;
                    for (const PrintInstance &inst : po->instances()) {
                        for (Polygon p : base_polys) {
                            p.translate(inst.shift);
                            world_polys.emplace_back(std::move(p));
                        }
                    }
                    if (!world_polys.empty()) {
                        LivePreviewFlatLayer fl;
                        fl.z_bottom = sl->bottom_z();
                        fl.z_top    = sl->print_z;
                        fl.polygons = union_(world_polys);
                        fl.is_raft  = true;
                        result.raft_layers.emplace_back(std::move(fl));
                    }
                }
            }
        }

        // Run the real Brim polygon generator (including multi-layer brim & bonding collars).
        if (scratch_print.has_brim()) {
            std::vector<std::pair<ObjectID, unsigned int>> objPrintVec;
            std::vector<unsigned int> printExtruders;
            std::set<unsigned int> ext_set;
            for (const PrintObject *po : scratch_print.objects()) {
                if (!po)
                    continue;
                unsigned int ext_1based = 1;
                if (po->config().brim_type != btNoBrim) {
                    const auto exts = po->object_extruders();
                    if (!exts.empty())
                        ext_1based = exts.front() + 1;
                }
                objPrintVec.emplace_back(po->id(), ext_1based);
                ext_set.insert(ext_1based > 0 ? ext_1based - 1 : 0);
            }
            printExtruders.assign(ext_set.begin(), ext_set.end());

            Polygons islands_area;
            std::map<ObjectID, ExtrusionEntityCollection> brimMap;
            std::map<ObjectInstanceID, ExtrusionEntityCollection> brimMapByInstance;
            std::map<ObjectInstanceID, ExPolygons> brimAreasByInstance;

            make_brim(scratch_print, scratch_print.try_cancel_handle(), islands_area,
                      brimMap, brimMapByInstance, objPrintVec, printExtruders, &brimAreasByInstance);

            if ((is_cancelled && is_cancelled()) || scratch_print.canceled()) {
                result.cancelled = true;
                return result;
            }

            const double first_lh = std::max(0.05, double(scratch_print.config().initial_layer_print_height.value));
            if (!islands_area.empty()) {
                LivePreviewFlatLayer fl;
                fl.z_bottom = 0.0;
                fl.z_top    = first_lh;
                fl.polygons = union_(islands_area);
                fl.is_raft  = false;
                result.brim_layers.emplace_back(std::move(fl));
            }

            // Multi-layer brim height & Square/Sloped bonding collars (mirroring GCode.cpp).
            for (const auto &[inst_id, area_ex] : brimAreasByInstance) {
                const PrintObject *po = scratch_print.get_object(inst_id.object_id);
                if (!po || po->layers().empty() || inst_id.instance_id >= po->instances().size() || area_ex.empty())
                    continue;

                const auto &ocfg = po->config();
                const int H = std::max(1, ocfg.brim_height.value);
                const int B = std::max(0, ocfg.brim_bonding_height.value);
                const int N = (B > 0) ? std::max(H, B) : H;
                if (N <= 1)
                    continue;

                const double lh = std::max(0.05, double(ocfg.layer_height.value));
                ExPolygons object_slices = po->layers().front()->lslices;
                const Point shift = po->instances()[inst_id.instance_id].shift;
                for (ExPolygon &ex : object_slices)
                    ex.translate(shift);

                double W0 = ocfg.brim_width.value;
                {
                    const BoundingBox bb_brim = get_extents(area_ex);
                    const BoundingBox bb_obj  = get_extents(object_slices);
                    if (bb_brim.defined && bb_obj.defined) {
                        const double w0_x = 0.5 * std::max(0.0, unscale<double>(bb_brim.max.x() - bb_brim.min.x()) -
                                                                unscale<double>(bb_obj.max.x() - bb_obj.min.x()));
                        const double w0_y = 0.5 * std::max(0.0, unscale<double>(bb_brim.max.y() - bb_brim.min.y()) -
                                                                unscale<double>(bb_obj.max.y() - bb_obj.min.y()));
                        if (std::max(w0_x, w0_y) > EPSILON)
                            W0 = std::max(w0_x, w0_y);
                    }
                }
                double Wb = ocfg.brim_bonding_width.value;
                if (W0 <= 0.0)
                    W0 = std::max(Wb, 0.4);
                if (Wb > W0)
                    Wb = W0;
                if (Wb <= 0.0)
                    Wb = 0.4;

                for (int layer_k = 2; layer_k <= N; ++layer_k) {
                    ExPolygons collar;
                    if (B <= 0) {
                        collar = area_ex;
                    } else {
                        double collar_w = Wb;
                        if (ocfg.brim_bonding_contour.value == bbcSloped && N > 1) {
                            const double t = double(layer_k - 1) / double(N - 1);
                            collar_w = W0 + (Wb - W0) * t;
                        }
                        const float gap = float(scale_(ocfg.brim_object_gap.value));
                        const float w   = float(scale_(collar_w));
                        collar = intersection_ex(area_ex, offset_ex(object_slices, gap + w));
                    }
                    if (collar.empty())
                        continue;

                    LivePreviewFlatLayer fl;
                    fl.z_bottom = first_lh + (layer_k - 2) * lh;
                    fl.z_top    = fl.z_bottom + lh;
                    fl.polygons = to_polygons(collar);
                    fl.is_raft  = false;
                    result.brim_layers.emplace_back(std::move(fl));
                }
            }
        }
    } catch (const CanceledException &) {
        result.cancelled = true;
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "LivePreview Tier 2 (brim/raft) skipped: " << ex.what();
    }

    return result;
}

LivePreviewInfillResult build_live_preview_infill_slice(
    const Model              &model,
    const DynamicPrintConfig &config,
    double                    slice_z_mm,
    std::function<bool()>     is_cancelled)
{
    LivePreviewInfillResult result;
    result.slice_z = slice_z_mm;
    if (model.objects.empty())
        return result;
    if (is_cancelled && is_cancelled()) {
        result.cancelled = true;
        return result;
    }

    try {
        PrintConfig print_cfg;
        print_cfg.apply(config, true);

        const double nozzle_d = !print_cfg.nozzle_diameter.values.empty()
                                    ? print_cfg.nozzle_diameter.get_at(0)
                                    : 0.4;

        for (const ModelObject *mo : model.objects) {
            if (!mo || mo->instances.empty())
                continue;
            if (is_cancelled && is_cancelled()) {
                result.cancelled = true;
                return result;
            }

            // Assemble effective object & region config for this ModelObject.
            DynamicPrintConfig eff_cfg = config;
            eff_cfg.apply(mo->config.get(), true);

            PrintObjectConfig obj_cfg;
            obj_cfg.apply(eff_cfg, true);
            PrintRegionConfig reg_cfg;
            reg_cfg.apply(eff_cfg, true);

            const double layer_h = std::max(0.05, double(obj_cfg.layer_height.value));
            const int    walls   = std::max(0, reg_cfg.wall_loops.value);
            const double def_lw  = (obj_cfg.line_width.value > 0.0) ? obj_cfg.line_width.value : nozzle_d;
            const double wall_w  = (reg_cfg.outer_wall_line_width.value > 0.0)
                                       ? reg_cfg.outer_wall_line_width.value
                                       : def_lw;
            const double infill_w = (reg_cfg.sparse_infill_line_width.value > 0.0)
                                        ? reg_cfg.sparse_infill_line_width.value
                                        : def_lw;
            const float density   = static_cast<float>(std::clamp(reg_cfg.sparse_infill_density.value * 0.01, 0.0, 1.0));
            const InfillPattern pattern = resolve_single_layer_preview_pattern(reg_cfg.sparse_infill_pattern.value);

            for (const ModelInstance *inst : mo->instances) {
                if (!inst || !inst->printable)
                    continue;
                if (is_cancelled && is_cancelled()) {
                    result.cancelled = true;
                    return result;
                }

                // Slice all MODEL_PART volumes at the single plane `slice_z_mm` in world space.
                ExPolygons inst_slices;
                const Transform3d inst_trafo = inst->get_matrix();
                for (const ModelVolume *vol : mo->volumes) {
                    if (!vol || !vol->is_model_part())
                        continue;
                    indexed_triangle_set its = vol->mesh().its;
                    its_transform(its, inst_trafo * vol->get_matrix());
                    std::vector<ExPolygons> sliced = slice_mesh_ex(its, { static_cast<float>(slice_z_mm) });
                    if (!sliced.empty() && !sliced.front().empty())
                        expolygons_append(inst_slices, std::move(sliced.front()));
                }
                inst_slices = union_ex(inst_slices);
                if (inst_slices.empty())
                    continue;

                expolygons_append(result.slice_contours, inst_slices);

                // Inset by shell walls to get interior infill cavity.
                const float inset = static_cast<float>(scale_(walls * wall_w));
                ExPolygons cavity = (inset > float(SCALED_EPSILON))
                                        ? offset_ex(inst_slices, -inset)
                                        : inst_slices;
                if (cavity.empty())
                    continue;

                expolygons_append(result.infill_region, cavity);

                if (density <= 1e-4f)
                    continue;

                std::unique_ptr<Fill> filler(Fill::new_from_type(pattern));
                if (!filler)
                    continue;

                const Flow flow = Flow::new_from_config_width(
                    frInfill,
                    ConfigOptionFloatOrPercent(infill_w, false),
                    static_cast<float>(nozzle_d),
                    static_cast<float>(layer_h));

                filler->layer_id            = static_cast<size_t>(std::max(0.0, std::round(slice_z_mm / layer_h)));
                filler->z                   = slice_z_mm;
                filler->spacing             = flow.spacing();
                filler->angle               = static_cast<float>(Geometry::deg2rad(reg_cfg.infill_direction.value));
                filler->print_config        = &print_cfg;
                filler->print_object_config = &obj_cfg;
                filler->set_bounding_box(get_extents(inst_slices));

                FillParams params;
                params.density                    = density;
                params.dont_adjust                = false;
                params.layer_height               = static_cast<float>(layer_h);
                params.resolution                 = 0.05;
                params.anchor_length              = 0.0f;
                params.anchor_length_max          = 0.0f;
                params.flow                       = flow;
                params.pattern                    = pattern;
                params.config                     = &reg_cfg;
                params.truss_infill_wall_loops    = reg_cfg.truss_infill_wall_loops.value;
                params.truss_infill_angle         = static_cast<float>(reg_cfg.truss_infill_angle.value);
                params.truss_infill_cell_size     = static_cast<float>(reg_cfg.truss_infill_cell_size.value);
                params.truss_infill_chord_ties    = reg_cfg.truss_infill_chord_ties.value;
                params.truss_infill_boundary_wall = reg_cfg.truss_infill_boundary_wall.value;
                params.truss_infill_z_shift       = reg_cfg.truss_infill_z_shift.value;

                for (const ExPolygon &ex : cavity) {
                    if (is_cancelled && is_cancelled()) {
                        result.cancelled = true;
                        return result;
                    }
                    Surface surf(stInternal, ex);
                    try {
                        Polylines pls = filler->fill_surface(&surf, params);
                        for (Polyline &pl : pls) {
                            if (pl.size() >= 2)
                                result.infill_polylines.emplace_back(std::move(pl));
                        }
                    } catch (const std::exception &ex_fill) {
                        BOOST_LOG_TRIVIAL(debug) << "LivePreview Tier 3 fill_surface fallback: " << ex_fill.what();
                    }
                }
            }
        }
    } catch (const CanceledException &) {
        result.cancelled = true;
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "LivePreview Tier 3 (infill) skipped: " << ex.what();
    }

    return result;
}

// ============================================================================
// LivePreviewDebouncer
// ============================================================================

LivePreviewDebouncer::LivePreviewDebouncer(std::function<int64_t()> clock_ms,
                                           int64_t                  debounce_ms,
                                           int64_t                  budget_ms)
    : m_clock_ms(std::move(clock_ms))
    , m_debounce_ms(std::max<int64_t>(0, debounce_ms))
    , m_budget_ms(std::max<int64_t>(100, budget_ms))
{
}

size_t LivePreviewDebouncer::tier_index(LivePreviewTier tier)
{
    switch (tier) {
    case LivePreviewTier::Supports: return 0;
    case LivePreviewTier::BrimRaft: return 1;
    case LivePreviewTier::Infill:   return 2;
    default:                        return 0;
    }
}

bool LivePreviewDebouncer::schedule(uint8_t tier_mask, uint64_t config_hash)
{
    // Strip any auto-paused tiers.
    uint8_t filtered = 0;
    if ((tier_mask & to_tier_mask(LivePreviewTier::Supports)) && !m_auto_paused[0])
        filtered |= to_tier_mask(LivePreviewTier::Supports);
    if ((tier_mask & to_tier_mask(LivePreviewTier::BrimRaft)) && !m_auto_paused[1])
        filtered |= to_tier_mask(LivePreviewTier::BrimRaft);
    if ((tier_mask & to_tier_mask(LivePreviewTier::Infill)) && !m_auto_paused[2])
        filtered |= to_tier_mask(LivePreviewTier::Infill);

    const bool had_in_flight = (m_in_flight_generation != 0);
    if (filtered == 0) {
        m_pending.reset();
        return had_in_flight;
    }

    ++m_generation;
    const uint8_t merged_mask = m_pending.has_value() ? static_cast<uint8_t>(m_pending->tier_mask | filtered) : filtered;
    m_pending     = PendingJob{ m_generation, merged_mask, config_hash };
    m_deadline_ms = m_clock_ms() + m_debounce_ms;
    return had_in_flight;
}

std::optional<LivePreviewDebouncer::PendingJob> LivePreviewDebouncer::poll_ready()
{
    if (!m_pending.has_value())
        return std::nullopt;
    if (m_clock_ms() < m_deadline_ms)
        return std::nullopt;
    PendingJob job = *m_pending;
    m_pending.reset();
    m_in_flight_generation = job.generation;
    return job;
}

int64_t LivePreviewDebouncer::ms_until_ready() const
{
    if (!m_pending.has_value())
        return -1;
    const int64_t rem = m_deadline_ms - m_clock_ms();
    return std::max<int64_t>(0, rem);
}

void LivePreviewDebouncer::cancel_all()
{
    ++m_generation;
    m_pending.reset();
    m_in_flight_generation = 0;
}

bool LivePreviewDebouncer::record_tier_timing(uint64_t generation, LivePreviewTier tier, int64_t elapsed_ms)
{
    if (generation != m_in_flight_generation)
        return false;
    const size_t idx = tier_index(tier);
    if (elapsed_ms > 2 * m_budget_ms) {
        ++m_over_budget_streak[idx];
        if (m_over_budget_streak[idx] >= 2) {
            m_auto_paused[idx] = true;
            return true;
        }
    } else {
        m_over_budget_streak[idx] = 0;
    }
    return false;
}

void LivePreviewDebouncer::mark_job_finished(uint64_t generation)
{
    if (generation == m_in_flight_generation)
        m_in_flight_generation = 0;
}

bool LivePreviewDebouncer::is_tier_auto_paused(LivePreviewTier tier) const
{
    return m_auto_paused[tier_index(tier)];
}

void LivePreviewDebouncer::resume_tier(LivePreviewTier tier)
{
    const size_t idx           = tier_index(tier);
    m_auto_paused[idx]         = false;
    m_over_budget_streak[idx]  = 0;
}

void LivePreviewDebouncer::resume_all_tiers()
{
    for (int i = 0; i < 3; ++i) {
        m_auto_paused[i]        = false;
        m_over_budget_streak[i] = 0;
    }
}

} // namespace Slic3r
