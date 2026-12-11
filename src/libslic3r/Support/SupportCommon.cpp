#include "../ClipperUtils.hpp"
#include "../ExclusionVolumeGeometry.hpp"
#include "../ClipperZUtils.hpp"
#include "../ExtrusionEntityCollection.hpp"
#include "../Layer.hpp"
#include "../Print.hpp"
#include "../Fill/FillBase.hpp"
#include "../MutablePolygon.hpp"
#include "../Geometry.hpp"
#include "../Point.hpp"

#include <cmath>
#include <boost/container/static_vector.hpp>
#include <boost/log/trivial.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <math.h>
#include <initializer_list>
#include <tbb/parallel_for.h>
#include <utility>
#include <vector>
#include <unordered_map>

#include "SupportCommon.hpp"
#include "SupportIslandOverride.hpp"
#include "EngineeredRaft.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/Slicing.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Polyline.hpp"
#include "SupportLayer.hpp"
#include "SupportParameters.hpp"
#include "libslic3r/libslic3r.h"
#include "libslic3r/Surface.hpp"
#include "libslic3r/Utils.hpp"

// #define SLIC3R_DEBUG

// Make assert active if SLIC3R_DEBUG
#ifdef SLIC3R_DEBUG
    #define DEBUG
    #define _DEBUG
    #undef NDEBUG
    #include "../utils.hpp"
    #include "../SVG.hpp"
#endif

#include <cassert>
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Flow.hpp"
#include "libslic3r/MultiMaterialSegmentation.hpp"

namespace Slic3r {

namespace {

int object_layer_id_at_z(const PrintObject &object, const coordf_t print_z)
{
    const ConstLayerPtrsAdaptor layers = object.layers();
    if (layers.empty())
        return -1;
    const auto it = std::lower_bound(layers.begin(), layers.end(), print_z - EPSILON,
        [](const Layer *layer, const coordf_t z) { return layer->print_z < z; });
    return int(it == layers.end() ? layers.size() - 1 : size_t(it - layers.begin()));
}

bool support_layer_uses_interface_material(const SupportGeneratorLayer &layer)
{
    return one_of(layer.layer_type, {
        SupporLayerType::RaftInterface,
        SupporLayerType::BottomContact,
        SupporLayerType::BottomInterface,
        SupporLayerType::TopContact,
        SupporLayerType::TopInterface });
}

void trim_polygons(Polygons &polygons, const Polygons &excluded)
{
    if (!polygons.empty() && !excluded.empty())
        polygons = diff(polygons, excluded, ApplySafetyOffset::Yes);
}

} // namespace

std::vector<unsigned int> support_exclusion_filaments(
    const PrintObject &object,
    const bool interface_material)
{
    const int configured = interface_material ? object.config().support_interface_filament.value :
                                                object.config().support_filament.value;
    if (configured > 0)
        return { unsigned(configured - 1) };

    // "Current filament" is assigned during tool ordering, not from the
    // supported object. It may therefore use a filament from another object,
    // or one selected for flush-into-support, on any particular layer.
    return object.print() == nullptr ? object.object_extruders() : object.print()->extruders(false);
}

std::vector<Polygons> support_exclusion_areas_for_layers(
    const PrintObject &object,
    const std::vector<std::pair<coordf_t, coordf_t>> &layer_z_ranges,
    const bool interface_material)
{
    std::vector<Polygons> result(layer_z_ranges.size());
    if (layer_z_ranges.empty() || object.print() == nullptr)
        return result;

    const Print &print = *object.print();
    // Preserve established support output for legacy bed-exclude areas. Support
    // avoidance is an opt-in property of explicit collision volumes.
    if (!has_bed_exclude_volumes(print.config()))
        return result;

    std::vector<std::vector<BedExcludeRegion>> regions_by_extruder =
        get_bed_excluded_regions_by_extruder(print.config());
    for (std::vector<BedExcludeRegion> &regions : regions_by_extruder)
        regions.erase(std::remove_if(regions.begin(), regions.end(),
            [](const BedExcludeRegion &region) { return !region.is_collision_volume(); }), regions.end());
    if (regions_by_extruder.empty() ||
        std::all_of(regions_by_extruder.begin(), regions_by_extruder.end(),
            [](const std::vector<BedExcludeRegion> &regions) { return regions.empty(); }))
        return result;

    const std::vector<unsigned int> filaments = support_exclusion_filaments(object, interface_material);
    for (size_t idx = 0; idx < layer_z_ranges.size(); ++idx) {
        const auto [z_min, z_max] = layer_z_ranges[idx];
        const int layer_id = object_layer_id_at_z(object, z_max);
        const std::vector<size_t> physical_extruders = bed_exclusion_physical_extruders(
            print, filaments, regions_by_extruder.size(), layer_id);
        result[idx] = to_polygons(active_bed_exclusion_footprints_for_object(
            object, regions_by_extruder, physical_extruders, z_min, z_max, coord_t(SCALED_EPSILON)));
    }
    return result;
}

void trim_support_layers_by_exclusion_volumes(
    const PrintObject                     &object,
    const SupportGeneratorLayersPtr       &raft_layers,
    const SupportGeneratorLayersPtr       &bottom_contacts,
    const SupportGeneratorLayersPtr       &top_contacts,
    const SupportGeneratorLayersPtr       &intermediate_layers,
    const SupportGeneratorLayersPtr       &interface_layers,
    const SupportGeneratorLayersPtr       &base_interface_layers)
{
    SupportGeneratorLayersPtr layers;
    layers.reserve(raft_layers.size() + bottom_contacts.size() + top_contacts.size() +
                   intermediate_layers.size() + interface_layers.size() + base_interface_layers.size());
    for (const SupportGeneratorLayersPtr *source : {
             &raft_layers, &bottom_contacts, &top_contacts, &intermediate_layers,
             &interface_layers, &base_interface_layers })
        append(layers, *source);
    std::sort(layers.begin(), layers.end());
    layers.erase(std::unique(layers.begin(), layers.end()), layers.end());

    for (const bool interface_material : { false, true }) {
        SupportGeneratorLayersPtr selected;
        std::vector<std::pair<coordf_t, coordf_t>> z_ranges;
        for (SupportGeneratorLayer *layer : layers) {
            if (layer != nullptr && support_layer_uses_interface_material(*layer) == interface_material) {
                selected.emplace_back(layer);
                z_ranges.emplace_back(layer->bottom_print_z(), layer->print_z);
            }
        }

        const std::vector<Polygons> excluded =
            support_exclusion_areas_for_layers(object, z_ranges, interface_material);
        for (size_t idx = 0; idx < selected.size(); ++idx) {
            SupportGeneratorLayer &layer = *selected[idx];
            trim_polygons(layer.polygons, excluded[idx]);
            if (layer.contact_polygons)
                trim_polygons(*layer.contact_polygons, excluded[idx]);
            if (layer.overhang_polygons)
                trim_polygons(*layer.overhang_polygons, excluded[idx]);
            if (layer.enforcer_polygons)
                trim_polygons(*layer.enforcer_polygons, excluded[idx]);
        }
    }
}

// how much we extend support around the actual contact area
//FIXME this should be dependent on the nozzle diameter!
#define SUPPORT_MATERIAL_MARGIN 1.5

//#define SUPPORT_SURFACES_OFFSET_PARAMETERS jtMiter, 3.
//#define SUPPORT_SURFACES_OFFSET_PARAMETERS jtMiter, 1.5
#define SUPPORT_SURFACES_OFFSET_PARAMETERS jtSquare, 0.

// Convert some of the intermediate layers into top/bottom interface layers as well as base interface layers.
std::pair<SupportGeneratorLayersPtr, SupportGeneratorLayersPtr> generate_interface_layers(
    const PrintObjectConfig           &config,
    const SupportParameters           &support_params,
    const SupportGeneratorLayersPtr   &bottom_contacts,
    const SupportGeneratorLayersPtr   &top_contacts,
    // Input / output, will be merged with output. Only provided for Organic supports.
    SupportGeneratorLayersPtr         &top_interface_layers,
    SupportGeneratorLayersPtr         &top_base_interface_layers,
    // Input, will be trimmed with the newly created interface layers.
    SupportGeneratorLayersPtr         &intermediate_layers,
    SupportGeneratorLayerStorage      &layer_storage)
{
    std::pair<SupportGeneratorLayersPtr, SupportGeneratorLayersPtr> base_and_interface_layers;

    if (! intermediate_layers.empty() && support_params.has_interfaces()) {
        // For all intermediate layers, collect top contact surfaces, which are not further than support_material_interface_layers.
        BOOST_LOG_TRIVIAL(debug) << "PrintObjectSupportMaterial::generate_interface_layers() in parallel - start";
        const bool                 snug_supports          = support_params.support_style == smsSnug;
        const bool                 smooth_supports        = support_params.support_style != smsGrid;
        SupportGeneratorLayersPtr &interface_layers       = base_and_interface_layers.first;
        SupportGeneratorLayersPtr &base_interface_layers  = base_and_interface_layers.second;
        // Contacts printed separately consume one requested interface layer. Organic
        // bottom contacts are projection seeds and are not printed separately.
        const bool organic_tree = support_params.support_style == smsTreeOrganic;
        const size_t num_top_interface_layers         = support_params.has_top_contacts ?
                                                        support_params.num_top_interface_layers - 1 : 0;
        const size_t num_bottom_interface_layers      = support_params.has_bottom_contacts ?
                                                        support_params.num_bottom_interface_layers - (organic_tree ? 0 : 1) : 0;
        const size_t num_top_base_interface_layers    = std::min(support_params.num_top_base_interface_layers,    num_top_interface_layers);
        const size_t num_bottom_base_interface_layers = std::min(support_params.num_bottom_base_interface_layers, num_bottom_interface_layers);
        const size_t num_top_interface_layers_only    = num_top_interface_layers    - num_top_base_interface_layers;
        const size_t num_bottom_interface_layers_only = num_bottom_interface_layers - num_bottom_base_interface_layers;

        interface_layers.assign(intermediate_layers.size(), nullptr);
        if (support_params.has_base_interfaces())
            base_interface_layers.assign(intermediate_layers.size(), nullptr);
        const auto smoothing_distance    = support_params.support_material_interface_flow.scaled_spacing() * 1.5 * support_params.interface_smoothing_ratio;
        // ORCA: use top/bottom interface densities for smoothing.
        const auto minimum_island_radius_top = support_params.support_material_interface_flow.scaled_spacing() / support_params.top_interface_density;
        const auto minimum_island_radius_bottom = support_params.support_material_interface_flow.scaled_spacing() / support_params.bottom_interface_density;
        const auto closing_distance      = smoothing_distance; // scaled<float>(config.support_material_closing_radius.value);
        const auto bottom_offset_scaled  = scaled<float>(support_params.bottom_offset);
        // Insert a new layer into base_interface_layers, if intersection with base exists.
        // ORCA: regularize top and bottom interfaces with separate minimum island radii.
        auto insert_layer = [&layer_storage, smooth_supports, closing_distance, smoothing_distance, minimum_island_radius_top, minimum_island_radius_bottom, bottom_offset_scaled](
                SupportGeneratorLayer &intermediate_layer, Polygons &bottom, Polygons &&top, SupportGeneratorLayer *top_interface_layer,
                const Polygons *subtract, SupporLayerType type) -> SupportGeneratorLayer* {
            bool has_top_interface = top_interface_layer && ! top_interface_layer->polygons.empty();
            assert(! bottom.empty() || ! top.empty() || has_top_interface);
            if (!bottom.empty() && std::abs(bottom_offset_scaled) > EPSILON)
                bottom = offset(std::move(bottom), bottom_offset_scaled, SUPPORT_SURFACES_OFFSET_PARAMETERS);
            // ORCA: regularize interfaces using the top/bottom radii.
            auto regularize = [&](Polygons polys, coordf_t minimum_island_radius) -> Polygons {
                if (polys.empty())
                    return polys;
                return (smooth_supports && smoothing_distance > EPSILON) ?
                    smooth_outward(closing(std::move(polys), closing_distance + minimum_island_radius, closing_distance, SUPPORT_SURFACES_OFFSET_PARAMETERS), smoothing_distance) :
                    union_safety_offset(std::move(polys));
            };
            // ORCA: apply independent smoothing to bottom vs top.
            const double area_before_mm2 = unscale<double>(unscale<double>(area(bottom) + area(top)));
            Polygons bottom_polys = regularize(std::move(bottom), minimum_island_radius_bottom);
            Polygons top_polys = regularize(std::move(top), minimum_island_radius_top);
            append(bottom_polys, std::move(top_polys));
            bottom = intersection(std::move(bottom_polys), intermediate_layer.polygons);
            if (has_top_interface) {
                // Don't trim the precomputed Organic supports top interface with base layer
                // as the precomputed top interface likely expands over multiple tree tips.
                bottom = union_(std::move(top_interface_layer->polygons), bottom);
                top_interface_layer->polygons.clear();
            }
            if (! bottom.empty()) {
                //FIXME Remove non-printable tiny islands, let them be printed using the base support.
                //bottom = opening(std::move(bottom), minimum_island_radius);
                if (! bottom.empty()) {
                    SupportGeneratorLayer &layer_new = top_interface_layer ? *top_interface_layer : layer_storage.allocate(type);
                    layer_new.polygons   = std::move(bottom);
                    layer_new.print_z    = intermediate_layer.print_z;
                    layer_new.bottom_z   = intermediate_layer.bottom_z;
                    layer_new.height     = intermediate_layer.height;
                    layer_new.bridging   = intermediate_layer.bridging;
                    // Subtract the interface from the base regions.
                    intermediate_layer.polygons = diff(intermediate_layer.polygons, layer_new.polygons);
                    if (subtract) {
                        const double pre_sub_mm2 = unscale<double>(unscale<double>(area(layer_new.polygons)));
                        // Trim the base interface layer with the interface layer.
                        layer_new.polygons = diff(std::move(layer_new.polygons), *subtract);
                        if (layer_new.polygons.empty() && pre_sub_mm2 > 0.0) {
                            BOOST_LOG_TRIVIAL(debug) << "generate_interface_layers: base-interface discarded at print_z="
                                << intermediate_layer.print_z << " (area_before=" << pre_sub_mm2
                                << " mm^2, area_after=0, reason=covered_by_interface_layer)";
                        }
                    }
                    //FIXME filter layer_new.polygons islands by a minimum area?
        //                  $interface_area = [ grep abs($_->area) >= $area_threshold, @$interface_area ];
                    return &layer_new;
                }
            } else if (area_before_mm2 > 0.0) {
                BOOST_LOG_TRIVIAL(debug) << "generate_interface_layers: interface layer discarded at print_z="
                    << intermediate_layer.print_z << " (area_before=" << area_before_mm2
                    << " mm^2, area_after=0, reason=empty_intersection_with_intermediate_layer)";
            }
            return nullptr;
        };
        tbb::parallel_for(tbb::blocked_range<int>(0, int(intermediate_layers.size())),
            [&bottom_contacts, &top_contacts, &top_interface_layers, &top_base_interface_layers, &intermediate_layers, &insert_layer,
             num_top_interface_layers, num_bottom_interface_layers, num_top_base_interface_layers, num_bottom_base_interface_layers,
             num_top_interface_layers_only, num_bottom_interface_layers_only,
             snug_supports, &interface_layers, &base_interface_layers](const tbb::blocked_range<int>& range) {
                // Gather the top / bottom contact layers intersecting with num_interface_layers resp. num_interface_layers_only intermediate layers above / below
                // this intermediate layer.
                // Index of the first top contact layer intersecting the current intermediate layer.
                auto idx_top_contact_first        = -1;
                // Index of the first bottom contact layer intersecting the current intermediate layer.
                auto idx_bottom_contact_first     = -1;
                // Index of the first top interface layer intersecting the current intermediate layer.
                auto idx_top_interface_first      = -1;
                // Index of the first top contact interface layer intersecting the current intermediate layer.
                auto idx_top_base_interface_first = -1;
                auto num_intermediate = int(intermediate_layers.size());
                for (int idx_intermediate_layer = range.begin(); idx_intermediate_layer < range.end(); ++ idx_intermediate_layer) {
                    SupportGeneratorLayer &intermediate_layer = *intermediate_layers[idx_intermediate_layer];
                    Polygons polygons_top_contact_projected_interface;
                    Polygons polygons_top_contact_projected_base;
                    Polygons polygons_bottom_contact_projected_interface;
                    Polygons polygons_bottom_contact_projected_base;
                    if (num_top_interface_layers > 0) {
                        // Top Z coordinate of a slab, over which we are collecting the top / bottom contact surfaces
                        coordf_t top_z              = intermediate_layers[std::min(num_intermediate - 1, idx_intermediate_layer + int(num_top_interface_layers) - 1)]->print_z;
                        coordf_t top_interface_z     = std::numeric_limits<coordf_t>::max();
                        if (num_top_base_interface_layers > 0)
                            // Some top base interface layers will be generated.
                            top_interface_z = num_top_interface_layers_only == 0 ?
                                // Only base interface layers to generate.
                                - std::numeric_limits<coordf_t>::max() :
                                intermediate_layers[std::min(num_intermediate - 1, idx_intermediate_layer + int(num_top_interface_layers_only) - 1)]->print_z;
                        // Move idx_top_contact_first up until above the current print_z.
                        idx_top_contact_first = idx_higher_or_equal(top_contacts, idx_top_contact_first, [&intermediate_layer](const SupportGeneratorLayer *layer){ return layer->print_z >= intermediate_layer.print_z; }); //  - EPSILON
                        // Collect the top contact areas above this intermediate layer, below top_z.
                        for (int idx_top_contact = idx_top_contact_first; idx_top_contact < int(top_contacts.size()); ++ idx_top_contact) {
                            const SupportGeneratorLayer &top_contact_layer = *top_contacts[idx_top_contact];
                            //FIXME maybe this adds one interface layer in excess?
                            if (top_contact_layer.bottom_z - EPSILON > top_z)
                                break;
                            polygons_append(top_contact_layer.bottom_z - EPSILON > top_interface_z ? polygons_top_contact_projected_base : polygons_top_contact_projected_interface,
                                // For snug supports, project the overhang polygons covering the whole overhang, so that they will merge without a gap with support polygons of the other layers.
                                // For grid supports, merging of support regions will be performed by the projection into grid.
                                snug_supports ? *top_contact_layer.overhang_polygons : top_contact_layer.polygons);
                        }
                    }
                    if (num_bottom_interface_layers > 0) {
                        // Bottom Z coordinate of a slab, over which we are collecting the top / bottom contact surfaces
                        coordf_t bottom_z           = intermediate_layers[std::max(0, idx_intermediate_layer - int(num_bottom_interface_layers) + 1)]->bottom_z;
                        coordf_t bottom_interface_z = - std::numeric_limits<coordf_t>::max();
                        if (num_bottom_base_interface_layers > 0)
                            // Some bottom base interface layers will be generated.
                            bottom_interface_z = num_bottom_interface_layers_only == 0 ?
                                // Only base interface layers to generate.
                                std::numeric_limits<coordf_t>::max() :
                                intermediate_layers[std::max(0, idx_intermediate_layer - int(num_bottom_interface_layers_only))]->bottom_z;
                        // Move idx_bottom_contact_first up until touching bottom_z.
                        idx_bottom_contact_first = idx_higher_or_equal(bottom_contacts, idx_bottom_contact_first, [bottom_z](const SupportGeneratorLayer *layer){ return layer->print_z >= bottom_z - EPSILON; });
                        // Collect the top contact areas above this intermediate layer, below top_z.
                        for (int idx_bottom_contact = idx_bottom_contact_first; idx_bottom_contact < int(bottom_contacts.size()); ++ idx_bottom_contact) {
                            const SupportGeneratorLayer &bottom_contact_layer = *bottom_contacts[idx_bottom_contact];
                            if (bottom_contact_layer.print_z - EPSILON > intermediate_layer.bottom_z)
                                break;
                            polygons_append(bottom_contact_layer.print_z - EPSILON > bottom_interface_z ? polygons_bottom_contact_projected_interface : polygons_bottom_contact_projected_base, bottom_contact_layer.polygons);
                        }
                    }
                    auto resolve_same_layer = [](SupportGeneratorLayersPtr &layers, int &idx, coordf_t print_z) -> SupportGeneratorLayer* {
                        if (! layers.empty()) {
                            idx = idx_higher_or_equal(layers, idx, [print_z](const SupportGeneratorLayer *layer) { return layer->print_z > print_z - EPSILON; });
                            if (idx < int(layers.size()) && layers[idx]->print_z < print_z + EPSILON)
                                return layers[idx];
                        }
                        return nullptr;
                    };
                    SupportGeneratorLayer *top_interface_layer      = resolve_same_layer(top_interface_layers, idx_top_interface_first, intermediate_layer.print_z);
                    SupportGeneratorLayer *top_base_interface_layer = resolve_same_layer(top_base_interface_layers, idx_top_base_interface_first, intermediate_layer.print_z);
                    SupportGeneratorLayer *interface_layer          = nullptr;
                    if (! polygons_bottom_contact_projected_interface.empty() || ! polygons_top_contact_projected_interface.empty() ||
                        (top_interface_layer && ! top_interface_layer->polygons.empty())) {
                        interface_layer = insert_layer(
                            intermediate_layer, polygons_bottom_contact_projected_interface, std::move(polygons_top_contact_projected_interface), top_interface_layer,
                            nullptr, polygons_top_contact_projected_interface.empty() ? SupporLayerType::BottomInterface : SupporLayerType::TopInterface);
                        interface_layers[idx_intermediate_layer] = interface_layer;
                    }
                    if (! polygons_bottom_contact_projected_base.empty() || ! polygons_top_contact_projected_base.empty() ||
                        (top_base_interface_layer && ! top_base_interface_layer->polygons.empty()))
                        base_interface_layers[idx_intermediate_layer] = insert_layer(
                            intermediate_layer, polygons_bottom_contact_projected_base, std::move(polygons_top_contact_projected_base), top_base_interface_layer,
                            interface_layer ? &interface_layer->polygons : nullptr, SupporLayerType::Base);
                }
            });

        // Compress contact_out, remove the nullptr items.
        // The parallel_for above may not have merged all the interface and base_interface layers
        // generated by the Organic supports code, do it here.
        auto merge_remove_empty = [](SupportGeneratorLayersPtr &in1, SupportGeneratorLayersPtr &in2) {
            auto remove_empty = [](SupportGeneratorLayersPtr &vec) {
                vec.erase(
                    std::remove_if(vec.begin(), vec.end(), [](const SupportGeneratorLayer *ptr) { return ptr == nullptr || ptr->polygons.empty(); }),
                    vec.end());
            };
            remove_empty(in1);
            remove_empty(in2);
            if (in2.empty())
                return std::move(in1);
            else if (in1.empty())
                return std::move(in2);
            else {
                SupportGeneratorLayersPtr out(in1.size() + in2.size(), nullptr);
                std::merge(in1.begin(), in1.end(), in2.begin(), in2.end(), out.begin(), [](auto* l, auto* r) { return l->print_z < r->print_z; });
                return out;
            }
        };
        interface_layers      = merge_remove_empty(interface_layers,      top_interface_layers);
        base_interface_layers = merge_remove_empty(base_interface_layers, top_base_interface_layers);
        BOOST_LOG_TRIVIAL(debug) << "PrintObjectSupportMaterial::generate_interface_layers() in parallel - end";
    }

    return base_and_interface_layers;
}

SupportGeneratorLayersPtr generate_raft_base(
    const PrintObject                 &object,
    const SupportParameters           &support_params,
	const SlicingParameters			  &slicing_params,
    const SupportGeneratorLayersPtr   &top_contacts,
    const SupportGeneratorLayersPtr   &interface_layers,
    const SupportGeneratorLayersPtr   &base_interface_layers,
    const SupportGeneratorLayersPtr   &base_layers,
    SupportGeneratorLayerStorage      &layer_storage)
{
    // If there is brim to be generated, calculate the trimming regions.
    Polygons brim;
    if (object.has_brim()) {
        // The object does not have a raft.
        // Calculate the area covered by the brim.
        const BrimType brim_type       = object.config().brim_type;
        // btLeadingEdgeOnly only means anything on a belt printer, where this code path
        // does not run; elsewhere it degrades to an outer brim (see Brim.cpp).
        const bool     brim_outer      = brim_type == btOuterOnly || brim_type == btOuterAndInner || brim_type == btLeadingEdgeOnly;
        const bool     brim_inner      = brim_type == btInnerOnly || brim_type == btOuterAndInner;
        // BBS: the pattern of raft and brim are the same, thus the brim can be serpated by support raft.
        const auto     brim_object_gap = scaled<float>(object.config().brim_object_gap.value);
        //const auto     brim_object_gap = scaled<float>(object.config().brim_object_gap.value + object.config().brim_width.value);
        for (const ExPolygon &ex : object.layers().front()->lslices) {
            if (brim_outer && brim_inner)
                polygons_append(brim, offset(ex, brim_object_gap));
            else {
                if (brim_outer)
                    polygons_append(brim, offset(ex.contour, brim_object_gap, jtRound, float(scale_(0.1))));
                else
                    brim.emplace_back(ex.contour);
                if (brim_inner) {
                    Polygons holes = ex.holes;
                    polygons_reverse(holes);
                    holes = shrink(holes, brim_object_gap, jtRound, float(scale_(0.1)));
                    polygons_reverse(holes);
                    polygons_append(brim, std::move(holes));
                } else
                    polygons_append(brim, ex.holes);
            }
        }
        brim = union_(brim);
    }

    // How much to inflate the support columns to be stable. This also applies to the 1st layer, if no raft layers are to be printed.
    const float inflate_factor_fine      = float(scale_((slicing_params.raft_layers() > 1) ? 0.5 : EPSILON));
    // On a belt the first support layer is the leading tip of the support, a sliver
    // where the belt crosses the layer, not a flange on a flat bed: inflating it
    // puts lines in the air ahead of the belt crossing (and into the belt behind
    // it).  The belt brim takes the adhesion role instead.
    const bool  belt_floor_active        = std::abs(slicing_params.belt_floor_shear_factor) > EPSILON;
    const float inflate_factor_1st_layer = belt_floor_active ? 0.f :
        std::max(0.f, float(scale_(object.config().raft_first_layer_expansion)) - inflate_factor_fine);
    SupportGeneratorLayer       *contacts         = top_contacts         .empty() ? nullptr : top_contacts         .front();
    SupportGeneratorLayer       *interfaces       = interface_layers     .empty() ? nullptr : interface_layers     .front();
    SupportGeneratorLayer       *base_interfaces  = base_interface_layers.empty() ? nullptr : base_interface_layers.front();
    SupportGeneratorLayer       *columns_base     = base_layers          .empty() ? nullptr : base_layers          .front();
    if (contacts != nullptr && contacts->print_z > std::max(slicing_params.first_print_layer_height, slicing_params.raft_contact_top_z) + EPSILON)
        // This is not the raft contact layer.
        contacts = nullptr;
    if (interfaces != nullptr && interfaces->bottom_print_z() > slicing_params.raft_interface_top_z + EPSILON)
        // This is not the raft column base layer.
        interfaces = nullptr;
    if (base_interfaces != nullptr && base_interfaces->bottom_print_z() > slicing_params.raft_interface_top_z + EPSILON)
        // This is not the raft column base layer.
        base_interfaces = nullptr;
    if (columns_base != nullptr && columns_base->bottom_print_z() > slicing_params.raft_interface_top_z + EPSILON)
        // This is not the raft interface layer.
        columns_base = nullptr;

    Polygons interface_polygons;
    if (contacts != nullptr && ! contacts->polygons.empty())
        polygons_append(interface_polygons, expand(contacts->polygons, inflate_factor_fine, SUPPORT_SURFACES_OFFSET_PARAMETERS));
    if (interfaces != nullptr && ! interfaces->polygons.empty())
        polygons_append(interface_polygons, expand(interfaces->polygons, inflate_factor_fine, SUPPORT_SURFACES_OFFSET_PARAMETERS));
    if (base_interfaces != nullptr && ! base_interfaces->polygons.empty())
        polygons_append(interface_polygons, expand(base_interfaces->polygons, inflate_factor_fine, SUPPORT_SURFACES_OFFSET_PARAMETERS));

    // Output vector.
    SupportGeneratorLayersPtr raft_layers;

    if (slicing_params.raft_layers() > 1) {
        Polygons base;
        Polygons columns;
        Polygons first_layer;
        if (columns_base != nullptr) {
            if (columns_base->bottom_print_z() > slicing_params.raft_interface_top_z - EPSILON) {
                // Classic supports with colums above the raft interface.
                base = columns_base->polygons;
                columns = base;
                if (! interface_polygons.empty())
                    // Trim the 1st layer columns with the inflated interface polygons.
                    columns = diff(columns, interface_polygons);
            } else {
                // Organic supports with raft on print bed.
                assert(is_approx(columns_base->print_z, slicing_params.first_print_layer_height));
                first_layer = columns_base->polygons;
            }
        }
        if (! interface_polygons.empty()) {
            // Merge the untrimmed columns base with the expanded raft interface, to be used for the support base and interface.
            base = union_(base, interface_polygons);
        }
        // Engineered anti-warp raft shaping (rounded corners or circular footprint).
        const bool   raft_circular     = object.config().raft_circular.value;
        const double raft_corner_r     = object.config().raft_corner_radius.value;
        const bool   shape_raft        = raft_circular || raft_corner_r > EPSILON;
        if (shape_raft) {
            base               = FFFSupport::shape_raft_footprint(base, raft_circular, raft_corner_r);
            interface_polygons = FFFSupport::shape_raft_footprint(interface_polygons, raft_circular, raft_corner_r);
            if (!first_layer.empty())
                first_layer    = FFFSupport::shape_raft_footprint(first_layer, raft_circular, raft_corner_r);
            if (contacts != nullptr && !contacts->polygons.empty())
                contacts->polygons = FFFSupport::shape_raft_footprint(contacts->polygons, raft_circular, raft_corner_r);
        }
        // Do not add the raft contact layer, only add the raft layers below the contact layer.
        // Insert the 1st layer.
        {
            SupportGeneratorLayer &new_layer = layer_storage.allocate(slicing_params.base_raft_layers > 0 ? SupporLayerType::RaftBase : SupporLayerType::RaftInterface);
            raft_layers.push_back(&new_layer);
            new_layer.print_z = slicing_params.first_print_layer_height;
            new_layer.height  = slicing_params.first_print_layer_height;
            new_layer.bottom_z = 0.;
            first_layer = union_(std::move(first_layer), base);
            Polygons layer1_polys = inflate_factor_1st_layer > 0 ? expand(first_layer, inflate_factor_1st_layer) : first_layer;
            if (shape_raft)
                layer1_polys = FFFSupport::shape_raft_footprint(layer1_polys, raft_circular, raft_corner_r);
            // First-layer stress-relief cutouts (Layer 1 ONLY; layers 2+ remain solid and bridge cleanly over).
            if (object.config().raft_first_layer_relief.value != rflrNone) {
                layer1_polys = FFFSupport::apply_raft_first_layer_relief(
                    layer1_polys,
                    object.config().raft_first_layer_relief.value,
                    object.config().raft_first_layer_relief_margin.value,
                    object.config().raft_first_layer_relief_slot_width.value);
            }
            new_layer.polygons = std::move(layer1_polys);
        }
        // Insert the base layers.
        for (size_t i = 1; i < slicing_params.base_raft_layers; ++ i) {
            coordf_t print_z = raft_layers.back()->print_z;
            SupportGeneratorLayer &new_layer  = layer_storage.allocate_unguarded(SupporLayerType::RaftBase);
            raft_layers.push_back(&new_layer);
            new_layer.print_z  = print_z + slicing_params.base_raft_layer_height;
            new_layer.height   = slicing_params.base_raft_layer_height;
            new_layer.bottom_z = print_z;
            new_layer.polygons = base;
        }
        // Insert the interface layers.
        for (size_t i = 1; i < slicing_params.interface_raft_layers; ++ i) {
            coordf_t print_z = raft_layers.back()->print_z;
            SupportGeneratorLayer &new_layer = layer_storage.allocate_unguarded(SupporLayerType::RaftInterface);
            raft_layers.push_back(&new_layer);
            new_layer.print_z = print_z + slicing_params.interface_raft_layer_height;
            new_layer.height  = slicing_params.interface_raft_layer_height;
            new_layer.bottom_z = print_z;
            new_layer.polygons = interface_polygons;
            //FIXME misusing contact_polygons for support columns.
            new_layer.contact_polygons = std::make_unique<Polygons>(columns);
        }
        // Topmost contact layer style (breakaway zipper struts or velcro contact rows),
        // applied AFTER full raft base/interface layers have been built underneath.
        if (contacts != nullptr && !contacts->polygons.empty() && object.config().raft_contact_style.value != rcsStandard) {
            const Polygons model_footprint = object.layers().empty() ? Polygons() : to_polygons(object.layers().front()->lslices);
            contacts->polygons = FFFSupport::apply_raft_contact_style(
                contacts->polygons,
                model_footprint,
                object.config().raft_contact_style.value,
                object.config().raft_strut_width.value,
                object.config().raft_strut_spacing.value);
        }
    } else {
        // Single-layer raft: apply engineered footprint shaping & layer-1 stress relief directly to the single raft contact layer.
        if (slicing_params.raft_layers() == 1 && contacts != nullptr && !contacts->polygons.empty()) {
            const bool   raft_circular = object.config().raft_circular.value;
            const double raft_corner_r = object.config().raft_corner_radius.value;
            if (raft_circular || raft_corner_r > EPSILON)
                contacts->polygons = FFFSupport::shape_raft_footprint(contacts->polygons, raft_circular, raft_corner_r);
            if (object.config().raft_first_layer_relief.value != rflrNone) {
                contacts->polygons = FFFSupport::apply_raft_first_layer_relief(
                    contacts->polygons,
                    object.config().raft_first_layer_relief.value,
                    object.config().raft_first_layer_relief_margin.value,
                    object.config().raft_first_layer_relief_slot_width.value);
            }
        }
        if (columns_base != nullptr) {
            // Expand the bases of the support columns in the 1st layer.
            Polygons &raft     = columns_base->polygons;
            Polygons  trimming;
            // BBS: if first layer of support is intersected with object island, it must have the same function as brim unless in nobrim mode.
            // brim_object_gap is changed to 0 by default, it's no longer appropriate to use it to determine the gap of first layer support.
            trimming = offset(object.layers().front()->lslices, (float) scale_(support_params.gap_xy_first_layer), SUPPORT_SURFACES_OFFSET_PARAMETERS);
            if (inflate_factor_1st_layer > SCALED_EPSILON) {
                // Inflate in multiple steps to avoid leaking of the support 1st layer through object walls.
                auto  nsteps = std::max(5, int(ceil(inflate_factor_1st_layer / support_params.first_layer_flow.scaled_width())));
                float step   = inflate_factor_1st_layer / nsteps;
                for (int i = 0; i < nsteps; ++ i)
                    raft = diff(expand(raft, step), trimming);
            } else
                raft = diff(raft, trimming);
            if (! interface_polygons.empty())
                columns_base->polygons = diff(columns_base->polygons, interface_polygons);
        }
        if (! brim.empty()) {
            if (columns_base)
                columns_base->polygons = diff(columns_base->polygons, brim);
            if (contacts)
                contacts->polygons = diff(contacts->polygons, brim);
            if (interfaces)
                interfaces->polygons = diff(interfaces->polygons, brim);
            if (base_interfaces)
                base_interfaces->polygons = diff(base_interfaces->polygons, brim);
        }
    }

    return raft_layers;
}

static inline void fill_expolygon_generate_paths(
    ExtrusionEntitiesPtr    &dst,
    ExPolygon              &&expolygon,
    Fill                    *filler,
    const FillParams        &fill_params,
    float                    density,
    ExtrusionRole            role,
    const Flow              &flow)
{
    Surface surface(stInternal, std::move(expolygon));
    Polylines polylines;
    try {
        assert(!fill_params.use_arachne);
        polylines = filler->fill_surface(&surface, fill_params);
    } catch (InfillFailedException &) {
    }
    extrusion_entities_append_paths(
        dst,
        std::move(polylines),
        role,
        flow.mm3_per_mm(), flow.width(), flow.height());
}

static inline void fill_expolygons_generate_paths(
    ExtrusionEntitiesPtr    &dst,
    ExPolygons             &&expolygons,
    Fill                    *filler,
    const FillParams        &fill_params,
    float                    density,
    ExtrusionRole            role,
    const Flow              &flow)
{
    for (ExPolygon &expoly : expolygons)
        fill_expolygon_generate_paths(dst, std::move(expoly), filler, fill_params, density, role, flow);
}

static inline void fill_expolygons_generate_paths(
    ExtrusionEntitiesPtr    &dst,
    ExPolygons             &&expolygons,
    Fill                    *filler,
    float                    density,
    ExtrusionRole            role,
    const Flow              &flow)
{
    FillParams fill_params;
    fill_params.density     = density;
    fill_params.dont_adjust = true;
    fill_expolygons_generate_paths(dst, std::move(expolygons), filler, fill_params, density, role, flow);
}

static Polylines draw_perimeters(const ExPolygon &expoly, double clip_length)
{
    // Draw the perimeters.
    Polylines polylines;
    polylines.reserve(expoly.holes.size() + 1);
    for (size_t i = 0; i <= expoly.holes.size();  ++ i) {
        Polyline pl(i == 0 ? expoly.contour.points : expoly.holes[i - 1].points);
        pl.points.emplace_back(pl.points.front());
        if (i > 0)
            // It is a hole, reverse it.
            pl.reverse();
        // so that all contours are CCW oriented.
        pl.clip_end(clip_length);
        polylines.emplace_back(std::move(pl));
    }
    return polylines;
}

void tree_supports_generate_paths(
    ExtrusionEntitiesPtr    &dst,
    const Polygons          &polygons,
    const Flow              &flow,
    const SupportParameters &support_params)
{
    // Offset expolygon inside, returns number of expolygons collected (0 or 1).
    // Vertices of output paths are marked with Z = source contour index of the expoly.
    // Vertices at the intersection of source contours are marked with Z = -1.
    auto shrink_expolygon_with_contour_idx = [](const Slic3r::ExPolygon &expoly, const float delta, JoinType joinType, double miterLimit, ClipperZUtils::ZPaths &out) -> int
    {
        assert(delta > 0);
        auto append_paths_with_z = [](const Polygons &src, coord_t contour_idx, ClipperZUtils::ZPaths &dst) {
            dst.reserve(next_highest_power_of_2(dst.size() + src.size()));
            for (const Polygon &contour : src)
                dst.emplace_back(ClipperZUtils::to_zpath(contour.points, contour_idx));
        };
        // Oriented CCW, the sign of d alone decides between growing and shrinking.
        auto offset_ccw = [joinType, miterLimit](Polygon polygon, float d) {
            if (! polygon.is_counter_clockwise())
                polygon.reverse();
            return offset(polygon, d, joinType, miterLimit);
        };

        // 1) Offset the outer contour.
        ClipperZUtils::ZPaths contours;
        {
            Polygons contours_raw = offset_ccw(expoly.contour, - delta);
            if (contours_raw.empty())
                // No need to try to offset the holes.
                return 0;
            append_paths_with_z(contours_raw, 0, contours);
        }

        if (expoly.holes.empty()) {
            // No need to subtract holes from the offsetted expolygon, we are done.
            append(out, std::move(contours));
        } else {
            // 2) Offset the holes one by one, collect the offsetted holes.
            ClipperZUtils::ZPaths holes;
            for (const Polygon &hole : expoly.holes)
                append_paths_with_z(offset_ccw(hole, delta), 1 + (&hole - expoly.holes.data()), holes);

            // 3) Subtract holes from the contours.
            if (holes.empty()) {
                // No hole remaining after an offset. Just copy the outer contour.
                append(out, std::move(contours));
            } else {
                // Negative offset. There is a chance, that the offsetted hole intersects the outer contour.
                // Subtract the offsetted holes from the offsetted contours.
                ClipperZUtils::ZPaths output = ClipperZUtils::clip_zpaths(ctDifference, contours, false, holes,
                    [](const ClipperZUtils::ZPoint &, const ClipperZUtils::ZPoint &, const ClipperZUtils::ZPoint &, const ClipperZUtils::ZPoint &, ClipperZUtils::ZPoint &pt) {
                        // Just mark the intersection.
                        pt.z() = -1;
                    });
                if (! output.empty()) {
                    append(out, std::move(output));
                } else {
                    // The offsetted holes have eaten up the offsetted outer contour.
                    return 0;
                }
            }
        }

        return 1;
    };

    const double spacing = flow.scaled_spacing();
    // Clip the sheath path to avoid the extruder to get exactly on the first point of the loop.
    const double clip_length = spacing * 0.15;
    const double anchor_length = spacing * 6.;
    ClipperZUtils::ZPaths anchor_candidates;
    for (ExPolygon& expoly : closing_ex(polygons, float(SCALED_EPSILON), float(SCALED_EPSILON + 0.5 * flow.scaled_width()))) {
        std::unique_ptr<ExtrusionEntityCollection> eec;
        ExPolygons                                 regions_to_draw_inner_wall{expoly};
        if (support_params.tree_branch_diameter_double_wall_area_scaled > 0)
            if (double area = expoly.area(); area > support_params.tree_branch_diameter_double_wall_area_scaled) {
                BOOST_LOG_TRIVIAL(debug)<< "TreeSupports: double wall area: " << area<< " > " << support_params.tree_branch_diameter_double_wall_area_scaled;
                eec = std::make_unique<ExtrusionEntityCollection>();
                // Don't reorder internal / external loops of the same island, always start with the internal loop.
                eec->no_sort = true;
                // Make the tree branch stable by adding another perimeter.
                ExPolygons level2 = offset2_ex({expoly}, -1.5 * flow.scaled_width(), 0.5 * flow.scaled_width());
                if (level2.size() > 0) {
                    regions_to_draw_inner_wall = level2;
                    extrusion_entities_append_paths(eec->entities, draw_perimeters(expoly, clip_length), ExtrusionRole::erSupportMaterial, flow.mm3_per_mm(), flow.width(), flow.height(),
                            // Disable reversal of the path, always start with the anchor, always print CCW.
                            false);
                    expoly = level2.front();
                }
            }
        for (ExPolygon &expoly : regions_to_draw_inner_wall)
        {
            // Try to produce one more perimeter to place the seam anchor.
            // First genrate a 2nd perimeter loop as a source for anchor candidates.
            // The anchor candidate points are annotated with an index of the source contour or with -1 if on intersection.
            anchor_candidates.clear();
            shrink_expolygon_with_contour_idx(expoly, flow.scaled_width(), jtMiter, 1.2, anchor_candidates);
            // Orient all contours CW.
            for (auto &path : anchor_candidates)
                if (ClipperZUtils::area(path) > 0) std::reverse(path.begin(), path.end());

            // Draw the perimeters.
            Polylines polylines;
            polylines.reserve(expoly.holes.size() + 1);
            for (int idx_loop = 0; idx_loop < int(expoly.num_contours()); ++idx_loop) {
                // Open the loop with a seam.
                const Polygon &loop = expoly.contour_or_hole(idx_loop);
                Polyline       pl(loop.points);
                // Orient all contours CW, because the anchor will be added to the end of polyline while we want to start a loop with the anchor.
                if (idx_loop == 0)
                    // It is an outer contour.
                    pl.reverse();
                pl.points.emplace_back(pl.points.front());
                pl.clip_end(clip_length);
                if (pl.size() < 2) continue;
                // Find the foot of the seam point on anchor_candidates. Only pick an anchor point that was created by offsetting the source contour.
                ClipperZUtils::ZPath *closest_contour = nullptr;
                Vec2d                 closest_point;
                int                   closest_point_idx = -1;
                double                closest_point_t   = 0.;
                double                d2min             = std::numeric_limits<double>::max();
                Vec2d                 seam_pt           = pl.back().cast<double>();
                for (ClipperZUtils::ZPath &path : anchor_candidates)
                    for (int i = 0; i < int(path.size()); ++i) {
                        int j = next_idx_modulo(i, path);
                        if (path[i].z() == idx_loop || path[j].z() == idx_loop) {
                            Vec2d pi(path[i].x(), path[i].y());
                            Vec2d pj(path[j].x(), path[j].y());
                            Vec2d v  = pj - pi;
                            Vec2d w  = seam_pt - pi;
                            auto  l2 = v.squaredNorm();
                            auto  t  = std::clamp((l2 == 0) ? 0 : v.dot(w) / l2, 0., 1.);
                            if ((path[i].z() == idx_loop || t > EPSILON) && (path[j].z() == idx_loop || t < 1. - EPSILON)) {
                                // Closest point.
                                Vec2d  fp = pi + v * t;
                                double d2 = (fp - seam_pt).squaredNorm();
                                if (d2 < d2min) {
                                    d2min             = d2;
                                    closest_contour   = &path;
                                    closest_point     = fp;
                                    closest_point_idx = i;
                                    closest_point_t   = t;
                                }
                            }
                        }
                    }
                if (d2min < sqr(flow.scaled_width() * 3.)) {
                    // Try to cut an anchor from the closest_contour.
                    // Both closest_contour and pl are CW oriented.
                    pl.points.emplace_back(closest_point.cast<coord_t>());
                    const ClipperZUtils::ZPath &path             = *closest_contour;
                    double                      remaining_length = anchor_length - (seam_pt - closest_point).norm();
                    int                         i                = closest_point_idx;
                    int                         j                = next_idx_modulo(i, *closest_contour);
                    Vec2d                       pi(path[i].x(), path[i].y());
                    Vec2d                       pj(path[j].x(), path[j].y());
                    Vec2d                       v = pj - pi;
                    double                      l = v.norm();
                    if (remaining_length < (1. - closest_point_t) * l) {
                        // Just trim the current line.
                        pl.points.emplace_back((closest_point + v * (remaining_length / l)).cast<coord_t>());
                    } else {
                        // Take the rest of the current line, continue with the other lines.
                        pl.points.emplace_back(path[j].x(), path[j].y());
                        pi = pj;
                        for (i = j; path[i].z() == idx_loop && remaining_length > 0; i = j, pi = pj) {
                            j  = next_idx_modulo(i, path);
                            pj = Vec2d(path[j].x(), path[j].y());
                            v  = pj - pi;
                            l  = v.norm();
                            if (i == closest_point_idx) {
                                // Back at the first segment. Most likely this should not happen and we may end the anchor.
                                break;
                            }
                            if (remaining_length <= l) {
                                pl.points.emplace_back((pi + v * (remaining_length / l)).cast<coord_t>());
                                break;
                            }
                            pl.points.emplace_back(path[j].x(), path[j].y());
                            remaining_length -= l;
                        }
                    }
                }
                // Start with the anchor.
                pl.reverse();
                polylines.emplace_back(std::move(pl));
            }

            ExtrusionEntitiesPtr &out = eec ? eec->entities : dst;
            extrusion_entities_append_paths(out, std::move(polylines), ExtrusionRole::erSupportMaterial, flow.mm3_per_mm(), flow.width(), flow.height(),
                                            // Disable reversal of the path, always start with the anchor, always print CCW.
                                            false);
        }
        if (eec) {
            if (!eec->empty()) {
                std::reverse(eec->entities.begin(), eec->entities.end());
                dst.emplace_back(eec.release());
            }
        }
    }
}

void fill_expolygons_with_sheath_generate_paths(
    ExtrusionEntitiesPtr    &dst,
    const Polygons          &polygons,
    Fill                    *filler,
    float                    density,
    ExtrusionRole            role,
    const Flow              &flow,
    const SupportParameters& support_params,
    bool                     with_sheath,
    bool                     no_sort)
{
    if (polygons.empty())
        return;

    if (with_sheath) {
        if (density == 0) {
            tree_supports_generate_paths(dst, polygons, flow, support_params);
            return;
        }
    }
    else {
        fill_expolygons_generate_paths(dst, closing_ex(polygons, float(SCALED_EPSILON)), filler, density, role, flow);
        return;
    }

    FillParams fill_params;
    fill_params.density     = density;
    fill_params.dont_adjust = true;

    const double spacing = flow.scaled_spacing();
    // Clip the sheath path to avoid the extruder to get exactly on the first point of the loop.
    const double clip_length = spacing * 0.15;

    for (ExPolygon &expoly : closing_ex(polygons, float(SCALED_EPSILON), float(SCALED_EPSILON + 0.5*flow.scaled_width()))) {
        // Don't reorder the skirt and its infills.
        std::unique_ptr<ExtrusionEntityCollection> eec;
        if (no_sort) {
            eec = std::make_unique<ExtrusionEntityCollection>();
            eec->no_sort = true;
        }
        ExtrusionEntitiesPtr &out = no_sort ? eec->entities : dst;
        extrusion_entities_append_paths(out, draw_perimeters(expoly, clip_length), ExtrusionRole::erSupportMaterial, flow.mm3_per_mm(), flow.width(), flow.height());
        // Fill in the rest.
        fill_expolygons_generate_paths(out, offset_ex(expoly, float(-0.4 * spacing)), filler, fill_params, density, role, flow);
        if (no_sort && ! eec->empty())
            dst.emplace_back(eec.release());
    }
}

// Support layers, partially processed.
struct SupportGeneratorLayerExtruded
{
    SupportGeneratorLayerExtruded& operator=(SupportGeneratorLayerExtruded &&rhs) {
        this->layer = rhs.layer;
        this->extrusions = std::move(rhs.extrusions);
        m_polygons_to_extrude = std::move(rhs.m_polygons_to_extrude);
        rhs.layer = nullptr;
        return *this;
    }

    bool empty() const {
        return layer == nullptr || layer->polygons.empty();
    }

    void set_polygons_to_extrude(Polygons &&polygons) {
        if (m_polygons_to_extrude == nullptr)
            m_polygons_to_extrude = std::make_unique<Polygons>(std::move(polygons));
        else
            *m_polygons_to_extrude = std::move(polygons);
    }
    Polygons& polygons_to_extrude() { return (m_polygons_to_extrude == nullptr) ? layer->polygons : *m_polygons_to_extrude; }
    const Polygons& polygons_to_extrude() const { return (m_polygons_to_extrude == nullptr) ? layer->polygons : *m_polygons_to_extrude; }

    bool could_merge(const SupportGeneratorLayerExtruded &other) const {
        return ! this->empty() && ! other.empty() &&
            std::abs(this->layer->height - other.layer->height) < EPSILON &&
            this->layer->bridging == other.layer->bridging;
    }

    // Merge regions, perform boolean union over the merged polygons.
    void merge(SupportGeneratorLayerExtruded &&other) {
        assert(this->could_merge(other));
        // 1) Merge the rest polygons to extrude, if there are any.
        if (other.m_polygons_to_extrude != nullptr) {
            if (m_polygons_to_extrude == nullptr) {
                // This layer has no extrusions generated yet, if it has no m_polygons_to_extrude (its area to extrude was not reduced yet).
                assert(this->extrusions.empty());
                m_polygons_to_extrude = std::make_unique<Polygons>(this->layer->polygons);
            }
            Slic3r::polygons_append(*m_polygons_to_extrude, std::move(*other.m_polygons_to_extrude));
            *m_polygons_to_extrude = union_safety_offset(*m_polygons_to_extrude);
            other.m_polygons_to_extrude.reset();
        } else if (m_polygons_to_extrude != nullptr) {
            assert(other.m_polygons_to_extrude == nullptr);
            // The other layer has no extrusions generated yet, if it has no m_polygons_to_extrude (its area to extrude was not reduced yet).
            assert(other.extrusions.empty());
            Slic3r::polygons_append(*m_polygons_to_extrude, other.layer->polygons);
            *m_polygons_to_extrude = union_safety_offset(*m_polygons_to_extrude);
        }
        // 2) Merge the extrusions.
        this->extrusions.insert(this->extrusions.end(), other.extrusions.begin(), other.extrusions.end());
        other.extrusions.clear();
        // 3) Merge the infill polygons.
        Slic3r::polygons_append(this->layer->polygons, std::move(other.layer->polygons));
        this->layer->polygons = union_safety_offset(this->layer->polygons);
        other.layer->polygons.clear();
    }

    void polygons_append(Polygons &dst) const {
        if (layer != NULL && ! layer->polygons.empty())
            Slic3r::polygons_append(dst, layer->polygons);
    }

    // The source layer. It carries the height and extrusion type (bridging / non bridging, extrusion height).
    SupportGeneratorLayer  *layer { nullptr };
    // Collect extrusions. They will be exported sorted by the bottom height.
    ExtrusionEntitiesPtr                  extrusions;

private:
    // In case the extrusions are non-empty, m_polygons_to_extrude may contain the rest areas yet to be filled by additional support.
    // This is useful mainly for the loop interfaces, which are generated before the zig-zag infills.
    std::unique_ptr<Polygons>             m_polygons_to_extrude;
};

typedef std::vector<SupportGeneratorLayerExtruded*> SupportGeneratorLayerExtrudedPtrs;

struct LoopInterfaceProcessor
{
    LoopInterfaceProcessor(coordf_t circle_r) :
        n_contact_loops(0),
        circle_radius(circle_r),
        circle_distance(circle_r * 3.)
    {
        // Shape of the top contact area.
        circle.points.reserve(6);
        for (size_t i = 0; i < 6; ++ i) {
            double angle = double(i) * M_PI / 3.;
            circle.points.push_back(Point(circle_radius * cos(angle), circle_radius * sin(angle)));
        }
    }

    // Generate loop contacts at the top_contact_layer,
    // trim the top_contact_layer->polygons with the areas covered by the loops.
    void generate(SupportGeneratorLayerExtruded &top_contact_layer, const Flow &interface_flow_src) const;

    int         n_contact_loops;
    coordf_t    circle_radius;
    coordf_t    circle_distance;
    Polygon     circle;
};

void LoopInterfaceProcessor::generate(SupportGeneratorLayerExtruded &top_contact_layer, const Flow &interface_flow_src) const
{
    if (n_contact_loops == 0 || top_contact_layer.empty())
        return;

    Flow flow = interface_flow_src.with_height(top_contact_layer.layer->height);

    Polygons overhang_polygons;
    if (top_contact_layer.layer->overhang_polygons != nullptr)
        overhang_polygons = std::move(*top_contact_layer.layer->overhang_polygons);

    // Generate the outermost loop.
    // Find centerline of the external loop (or any other kind of extrusions should the loop be skipped)
    ExPolygons top_contact_expolygons = offset_ex(union_ex(top_contact_layer.layer->polygons), - 0.5f * flow.scaled_width());

    // Grid size and bit shifts for quick and exact to/from grid coordinates manipulation.
    coord_t circle_grid_resolution = 1;
    coord_t circle_grid_powerof2 = 0;
    {
        // epsilon to account for rounding errors
        coord_t circle_grid_resolution_non_powerof2 = coord_t(2. * circle_distance + 3.);
        while (circle_grid_resolution < circle_grid_resolution_non_powerof2) {
            circle_grid_resolution <<= 1;
            ++ circle_grid_powerof2;
        }
    }

    struct PointAccessor {
        const Point* operator()(const Point &pt) const { return &pt; }
    };
    typedef ClosestPointInRadiusLookup<Point, PointAccessor> ClosestPointLookupType;

    Polygons loops0;
    {
        // find centerline of the external loop of the contours
        // Only consider the loops facing the overhang.
        Polygons external_loops;
        // Holes in the external loops.
        Polygons circles;
        Polygons overhang_with_margin = offset(union_ex(overhang_polygons), 0.5f * flow.scaled_width());
        for (ExPolygons::iterator it_contact_expoly = top_contact_expolygons.begin(); it_contact_expoly != top_contact_expolygons.end(); ++ it_contact_expoly) {
            // Store the circle centers placed for an expolygon into a regular grid, hashed by the circle centers.
            ClosestPointLookupType circle_centers_lookup(coord_t(circle_distance - SCALED_EPSILON));
            Points circle_centers;
            Point  center_last;
            // For each contour of the expolygon, start with the outer contour, continue with the holes.
            for (size_t i_contour = 0; i_contour <= it_contact_expoly->holes.size(); ++ i_contour) {
                Polygon     &contour = (i_contour == 0) ? it_contact_expoly->contour : it_contact_expoly->holes[i_contour - 1];
                const Point *seg_current_pt = nullptr;
                coordf_t     seg_current_t  = 0.;
                if (! intersection_pl(contour.split_at_first_point(), overhang_with_margin).empty()) {
                    // The contour is below the overhang at least to some extent.
                    //FIXME ideally one would place the circles below the overhang only.
                    // Walk around the contour and place circles so their centers are not closer than circle_distance from each other.
                    if (circle_centers.empty()) {
                        // Place the first circle.
                        seg_current_pt = &contour.points.front();
                        seg_current_t  = 0.;
                        center_last    = *seg_current_pt;
                        circle_centers_lookup.insert(center_last);
                        circle_centers.push_back(center_last);
                    }
                    for (Points::const_iterator it = contour.points.begin() + 1; it != contour.points.end(); ++it) {
                        // Is it possible to place a circle on this segment? Is it not too close to any of the circles already placed on this contour?
                        const Point &p1 = *(it-1);
                        const Point &p2 = *it;
                        // Intersection of a ray (p1, p2) with a circle placed at center_last, with radius of circle_distance.
                        const Vec2d v_seg(coordf_t(p2(0)) - coordf_t(p1(0)), coordf_t(p2(1)) - coordf_t(p1(1)));
                        const Vec2d v_cntr(coordf_t(p1(0) - center_last(0)), coordf_t(p1(1) - center_last(1)));
                        coordf_t a = v_seg.squaredNorm();
                        coordf_t b = 2. * v_seg.dot(v_cntr);
                        coordf_t c = v_cntr.squaredNorm() - circle_distance * circle_distance;
                        coordf_t disc = b * b - 4. * a * c;
                        if (disc > 0.) {
                            // The circle intersects a ray. Avoid the parts of the segment inside the circle.
                            coordf_t t1 = (-b - sqrt(disc)) / (2. * a);
                            coordf_t t2 = (-b + sqrt(disc)) / (2. * a);
                            coordf_t t0 = (seg_current_pt == &p1) ? seg_current_t : 0.;
                            // Take the lowest t in <t0, 1.>, excluding <t1, t2>.
                            coordf_t t;
                            if (t0 <= t1)
                                t = t0;
                            else if (t2 <= 1.)
                                t = t2;
                            else {
                                // Try the following segment.
                                seg_current_pt = nullptr;
                                continue;
                            }
                            seg_current_pt = &p1;
                            seg_current_t  = t;
                            center_last    = Point(p1(0) + coord_t(v_seg(0) * t), p1(1) + coord_t(v_seg(1) * t));
                            // It has been verified that the new point is far enough from center_last.
                            // Ensure, that it is far enough from all the centers.
                            std::pair<const Point*, coordf_t> circle_closest = circle_centers_lookup.find(center_last);
                            if (circle_closest.first != nullptr) {
                                -- it;
                                continue;
                            }
                        } else {
                            // All of the segment is outside the circle. Take the first point.
                            seg_current_pt = &p1;
                            seg_current_t  = 0.;
                            center_last    = p1;
                        }
                        // Place the first circle.
                        circle_centers_lookup.insert(center_last);
                        circle_centers.push_back(center_last);
                    }
                    external_loops.push_back(std::move(contour));
                    for (const Point &center : circle_centers) {
                        circles.push_back(circle);
                        circles.back().translate(center);
                    }
                }
            }
        }
        // Apply a pattern to the external loops.
        loops0 = diff(external_loops, circles);
    }

    Polylines loop_lines;
    {
        // make more loops
        Polygons loop_polygons = loops0;
        for (int i = 1; i < n_contact_loops; ++ i)
            polygons_append(loop_polygons,
                opening(
                    loops0,
                    i * flow.scaled_spacing() + 0.5f * flow.scaled_spacing(),
                    0.5f * flow.scaled_spacing()));
        // Clip such loops to the side oriented towards the object.
        // Collect split points, so they will be recognized after the clipping.
        // At the split points the clipped pieces will be stitched back together.
        loop_lines.reserve(loop_polygons.size());
        std::unordered_map<Point, int, PointHash> map_split_points;
        for (Polygons::const_iterator it = loop_polygons.begin(); it != loop_polygons.end(); ++ it) {
            assert(map_split_points.find(it->first_point()) == map_split_points.end());
            map_split_points[it->first_point()] = -1;
            loop_lines.push_back(it->split_at_first_point());
        }
        loop_lines = intersection_pl(loop_lines, expand(overhang_polygons, scale_(SUPPORT_MATERIAL_MARGIN)));
        // Because a closed loop has been split to a line, loop_lines may contain continuous segments split to 2 pieces.
        // Try to connect them.
        for (int i_line = 0; i_line < int(loop_lines.size()); ++ i_line) {
            Polyline &polyline = loop_lines[i_line];
            auto it = map_split_points.find(polyline.first_point());
            if (it != map_split_points.end()) {
                // This is a stitching point.
                // If this assert triggers, multiple source polygons likely intersected at this point.
                assert(it->second != -2);
                if (it->second < 0) {
                    // First occurence.
                    it->second = i_line;
                } else {
                    // Second occurence. Join the lines.
                    Polyline &polyline_1st = loop_lines[it->second];
                    assert(polyline_1st.first_point() == it->first || polyline_1st.last_point() == it->first);
                    if (polyline_1st.first_point() == it->first)
                        polyline_1st.reverse();
                    polyline_1st.append(std::move(polyline));
                    it->second = -2;
                }
                continue;
            }
            it = map_split_points.find(polyline.last_point());
            if (it != map_split_points.end()) {
                // This is a stitching point.
                // If this assert triggers, multiple source polygons likely intersected at this point.
                assert(it->second != -2);
                if (it->second < 0) {
                    // First occurence.
                    it->second = i_line;
                } else {
                    // Second occurence. Join the lines.
                    Polyline &polyline_1st = loop_lines[it->second];
                    assert(polyline_1st.first_point() == it->first || polyline_1st.last_point() == it->first);
                    if (polyline_1st.first_point() == it->first)
                        polyline_1st.reverse();
                    polyline.reverse();
                    polyline_1st.append(std::move(polyline));
                    it->second = -2;
                }
            }
        }
        // Remove empty lines.
        remove_degenerate(loop_lines);
    }

    // add the contact infill area to the interface area
    // note that growing loops by $circle_radius ensures no tiny
    // extrusions are left inside the circles; however it creates
    // a very large gap between loops and contact_infill_polygons, so maybe another
    // solution should be found to achieve both goals
    // Store the trimmed polygons into a separate polygon set, so the original infill area remains intact for
    // "modulate by layer thickness".
    top_contact_layer.set_polygons_to_extrude(diff(top_contact_layer.layer->polygons, offset(loop_lines, float(circle_radius * 1.1))));

    // Transform loops into ExtrusionPath objects.
    extrusion_entities_append_paths(
        top_contact_layer.extrusions,
        std::move(loop_lines),
        ExtrusionRole::erSupportMaterialInterface, flow.mm3_per_mm(), flow.width(), flow.height());
}

#ifdef SLIC3R_DEBUG
static std::string dbg_index_to_color(int idx)
{
    if (idx < 0)
        return "yellow";
    idx = idx % 3;
    switch (idx) {
        case 0: return "red";
        case 1: return "green";
        default: return "blue";
    }
}
#endif /* SLIC3R_DEBUG */

// When extruding a bottom interface layer over an object, the bottom interface layer is extruded in a thin air, therefore
// it is being extruded with a bridging flow to not shrink excessively (the die swell effect).
// Tiny extrusions are better avoided and it is always better to anchor the thread to an existing support structure if possible.
// Therefore the bottom interface spots are expanded a bit. The expanded regions may overlap with another bottom interface layers,
// leading to over extrusion, where they overlap. The over extrusion is better avoided as it often makes the interface layers
// to stick too firmly to the object.
//
// Modulate thickness (increase bottom_z) of extrusions_in_out generated for this_layer
// if they overlap with overlapping_layers, whose print_z is above this_layer.bottom_z() and below this_layer.print_z.
static void modulate_extrusion_by_overlapping_layers(
    // Extrusions generated for this_layer.
    ExtrusionEntitiesPtr                               &extrusions_in_out,
    const SupportGeneratorLayer          &this_layer,
    // Multiple layers overlapping with this_layer, sorted bottom up.
    const SupportGeneratorLayersPtr      &overlapping_layers)
{
    size_t n_overlapping_layers = overlapping_layers.size();
    if (n_overlapping_layers == 0 || extrusions_in_out.empty())
        // The extrusions do not overlap with any other extrusion.
        return;

    // S9: Support per-island child ExtrusionEntityCollections cleanly by recursing on each collection.
    bool has_collections = false;
    for (const ExtrusionEntity *ee : extrusions_in_out) {
        if (dynamic_cast<const ExtrusionEntityCollection*>(ee) != nullptr) {
            has_collections = true;
            break;
        }
    }
    if (has_collections) {
        ExtrusionEntitiesPtr flat_paths;
        std::vector<ExtrusionEntityCollection*> child_cols;
        for (ExtrusionEntity *ee : extrusions_in_out) {
            if (auto *col = dynamic_cast<ExtrusionEntityCollection*>(ee))
                child_cols.push_back(col);
            else
                flat_paths.push_back(ee);
        }
        extrusions_in_out.clear();
        if (!flat_paths.empty()) {
            modulate_extrusion_by_overlapping_layers(flat_paths, this_layer, overlapping_layers);
            extrusions_in_out.insert(extrusions_in_out.end(), flat_paths.begin(), flat_paths.end());
        }
        for (ExtrusionEntityCollection *col : child_cols) {
            modulate_extrusion_by_overlapping_layers(col->entities, this_layer, overlapping_layers);
            if (!col->entities.empty())
                extrusions_in_out.push_back(col);
            else
                delete col;
        }
        return;
    }

    // Get the initial extrusion parameters.
    ExtrusionPath *extrusion_path_template = dynamic_cast<ExtrusionPath*>(extrusions_in_out.front());
    assert(extrusion_path_template != nullptr);
    ExtrusionRole extrusion_role  = extrusion_path_template->role();
    float         extrusion_width = extrusion_path_template->width;

    struct ExtrusionPathFragment
    {
        ExtrusionPathFragment() : mm3_per_mm(-1), width(-1), height(-1) {};
        ExtrusionPathFragment(double mm3_per_mm, float width, float height) : mm3_per_mm(mm3_per_mm), width(width), height(height) {};

        Polylines       polylines;
        double          mm3_per_mm;
        float           width;
        float           height;
    };

    // Split the extrusions by the overlapping layers, reduce their extrusion rate.
    // The last path_fragment is from this_layer.
    std::vector<ExtrusionPathFragment> path_fragments(
        n_overlapping_layers + 1,
        ExtrusionPathFragment(extrusion_path_template->mm3_per_mm, extrusion_path_template->width, extrusion_path_template->height));
    // Don't use it, it will be released.
    extrusion_path_template = nullptr;

#ifdef SLIC3R_DEBUG
    static int iRun = 0;
    ++ iRun;
    BoundingBox bbox;
    for (size_t i_overlapping_layer = 0; i_overlapping_layer < n_overlapping_layers; ++ i_overlapping_layer) {
        const SupportGeneratorLayer &overlapping_layer = *overlapping_layers[i_overlapping_layer];
        bbox.merge(get_extents(overlapping_layer.polygons));
    }
    for (ExtrusionEntitiesPtr::const_iterator it = extrusions_in_out.begin(); it != extrusions_in_out.end(); ++ it) {
        ExtrusionPath *path = dynamic_cast<ExtrusionPath*>(*it);
        assert(path != nullptr);
        bbox.merge(get_extents(path->polyline));
    }
    SVG svg(debug_out_path("support-fragments-%d-%lf.svg", iRun, this_layer.print_z).c_str(), bbox);
    const float transparency = 0.5f;
    // Filled polygons for the overlapping regions.
    svg.draw(union_ex(this_layer.polygons), dbg_index_to_color(-1), transparency);
    for (size_t i_overlapping_layer = 0; i_overlapping_layer < n_overlapping_layers; ++ i_overlapping_layer) {
        const SupportGeneratorLayer &overlapping_layer = *overlapping_layers[i_overlapping_layer];
        svg.draw(union_ex(overlapping_layer.polygons), dbg_index_to_color(int(i_overlapping_layer)), transparency);
    }
    // Contours of the overlapping regions.
    svg.draw(to_polylines(this_layer.polygons), dbg_index_to_color(-1), scale_(0.2));
    for (size_t i_overlapping_layer = 0; i_overlapping_layer < n_overlapping_layers; ++ i_overlapping_layer) {
        const SupportGeneratorLayer &overlapping_layer = *overlapping_layers[i_overlapping_layer];
        svg.draw(to_polylines(overlapping_layer.polygons), dbg_index_to_color(int(i_overlapping_layer)), scale_(0.1));
    }
    // Fill extrusion, the source.
    for (ExtrusionEntitiesPtr::const_iterator it = extrusions_in_out.begin(); it != extrusions_in_out.end(); ++ it) {
        ExtrusionPath *path = dynamic_cast<ExtrusionPath*>(*it);
        std::string color_name;
        switch ((it - extrusions_in_out.begin()) % 9) {
            case 0: color_name = "magenta"; break;
            case 1: color_name = "deepskyblue"; break;
            case 2: color_name = "coral"; break;
            case 3: color_name = "goldenrod"; break;
            case 4: color_name = "orange"; break;
            case 5: color_name = "olivedrab"; break;
            case 6: color_name = "blueviolet"; break;
            case 7: color_name = "brown"; break;
            default: color_name = "orchid"; break;
        }
        svg.draw(path->polyline, color_name, scale_(0.2));
    }
#endif /* SLIC3R_DEBUG */

    // End points of the original paths.
    std::vector<std::pair<Point, Point>> path_ends;
    // Collect the paths of this_layer.
    {
        Polylines &polylines = path_fragments.back().polylines;
        for (ExtrusionEntity *ee : extrusions_in_out) {
            ExtrusionPath *path = dynamic_cast<ExtrusionPath*>(ee);
            assert(path != nullptr);
            polylines.emplace_back(path->polyline.to_polyline());
            path_ends.emplace_back(std::pair<Point, Point>(polylines.back().points.front(), polylines.back().points.back()));
            delete path;
        }
    }
    // Destroy the original extrusion paths, their polylines were moved to path_fragments already.
    // This will be the destination for the new paths.
    extrusions_in_out.clear();

    // Fragment the path segments by overlapping layers. The overlapping layers are sorted by an increasing print_z.
    // Trim by the highest overlapping layer first.
    for (int i_overlapping_layer = int(n_overlapping_layers) - 1; i_overlapping_layer >= 0; -- i_overlapping_layer) {
        const SupportGeneratorLayer &overlapping_layer = *overlapping_layers[i_overlapping_layer];
        ExtrusionPathFragment &frag = path_fragments[i_overlapping_layer];
        Polygons polygons_trimming = offset(union_ex(overlapping_layer.polygons), float(scale_(0.5*extrusion_width)));
        frag.polylines = intersection_pl(path_fragments.back().polylines, polygons_trimming);
        path_fragments.back().polylines = diff_pl(path_fragments.back().polylines, polygons_trimming);
        // Adjust the extrusion parameters for a reduced layer height and a non-bridging flow (nozzle_dmr = -1, does not matter).
        assert(this_layer.print_z > overlapping_layer.print_z);
        frag.height = float(this_layer.print_z - overlapping_layer.print_z);
        frag.mm3_per_mm = Flow(frag.width, frag.height, -1.f).mm3_per_mm();
#ifdef SLIC3R_DEBUG
        svg.draw(frag.polylines, dbg_index_to_color(i_overlapping_layer), scale_(0.1));
#endif /* SLIC3R_DEBUG */
    }

#ifdef SLIC3R_DEBUG
    svg.draw(path_fragments.back().polylines, dbg_index_to_color(-1), scale_(0.1));
    svg.Close();
#endif /* SLIC3R_DEBUG */

    // Now chain the split segments using hashing and a nearly exact match, maintaining the order of segments.
    // Create a single ExtrusionPath or ExtrusionEntityCollection per source ExtrusionPath.
    // Map of fragment start/end points to a pair of <i_overlapping_layer, i_polyline_in_layer>
    // Because a non-exact matching is used for the end points, a multi-map is used.
    // As the clipper library may reverse the order of some clipped paths, store both ends into the map.
    struct ExtrusionPathFragmentEnd
    {
        ExtrusionPathFragmentEnd(size_t alayer_idx, size_t apolyline_idx, bool ais_start) :
            layer_idx(alayer_idx), polyline_idx(apolyline_idx), is_start(ais_start) {}
        size_t layer_idx;
        size_t polyline_idx;
        bool   is_start;
    };
    class ExtrusionPathFragmentEndPointAccessor {
    public:
        ExtrusionPathFragmentEndPointAccessor(const std::vector<ExtrusionPathFragment> &path_fragments) : m_path_fragments(path_fragments) {}
        // Return an end point of a fragment, or nullptr if the fragment has been consumed already.
        const Point* operator()(const ExtrusionPathFragmentEnd &fragment_end) const {
            const Polyline &polyline = m_path_fragments[fragment_end.layer_idx].polylines[fragment_end.polyline_idx];
            return polyline.points.empty() ? nullptr :
                (fragment_end.is_start ? &polyline.points.front() : &polyline.points.back());
        }
    private:
        const std::vector<ExtrusionPathFragment> &m_path_fragments;
    };
    const coord_t search_radius = 7;
    ClosestPointInRadiusLookup<ExtrusionPathFragmentEnd, ExtrusionPathFragmentEndPointAccessor> map_fragment_starts(
        search_radius, ExtrusionPathFragmentEndPointAccessor(path_fragments));
    for (size_t i_overlapping_layer = 0; i_overlapping_layer <= n_overlapping_layers; ++ i_overlapping_layer) {
        const Polylines &polylines = path_fragments[i_overlapping_layer].polylines;
        for (size_t i_polyline = 0; i_polyline < polylines.size(); ++ i_polyline) {
            // Map a starting point of a polyline to a pair of <layer, polyline>
            if (polylines[i_polyline].points.size() >= 2) {
                map_fragment_starts.insert(ExtrusionPathFragmentEnd(i_overlapping_layer, i_polyline, true));
                map_fragment_starts.insert(ExtrusionPathFragmentEnd(i_overlapping_layer, i_polyline, false));
            }
        }
    }

    // For each source path:
    for (size_t i_path = 0; i_path < path_ends.size(); ++ i_path) {
        const Point &pt_start = path_ends[i_path].first;
        const Point &pt_end   = path_ends[i_path].second;
        Point pt_current = pt_start;
        // Find a chain of fragments with the original / reduced print height.
        ExtrusionMultiPath multipath;
        for (;;) {
            // Find a closest end point to pt_current.
            std::pair<const ExtrusionPathFragmentEnd*, coordf_t> end_and_dist2 = map_fragment_starts.find(pt_current);
            // There may be a bug in Clipper flipping the order of two last points in a fragment?
            // assert(end_and_dist2.first != nullptr);
            assert(end_and_dist2.first == nullptr || end_and_dist2.second < search_radius * search_radius);
            if (end_and_dist2.first == nullptr) {
                // New fragment connecting to pt_current was not found.
                // Verify that the last point found is close to the original end point of the unfragmented path.
                //const double d2 = (pt_end - pt_current).cast<double>.squaredNorm();
                //assert(d2 < coordf_t(search_radius * search_radius));
                // End of the path.
                break;
            }
            const ExtrusionPathFragmentEnd &fragment_end_min = *end_and_dist2.first;
            // Fragment to consume.
            ExtrusionPathFragment &frag = path_fragments[fragment_end_min.layer_idx];
            Polyline              &frag_polyline = frag.polylines[fragment_end_min.polyline_idx];
            // Path to append the fragment to.
            ExtrusionPath         *path = multipath.paths.empty() ? nullptr : &multipath.paths.back();
            if (path != nullptr) {
                // Verify whether the path is compatible with the current fragment.
                assert(this_layer.layer_type == SupporLayerType::BottomContact || path->height != frag.height || path->mm3_per_mm != frag.mm3_per_mm);
                if (path->height != frag.height || path->mm3_per_mm != frag.mm3_per_mm) {
                    path = nullptr;
                }
                // Merging with the previous path. This can only happen if the current layer was reduced by a base layer, which was split into a base and interface layer.
            }
            if (path == nullptr) {
                // Allocate a new path.
                multipath.paths.push_back(ExtrusionPath(extrusion_role, frag.mm3_per_mm, frag.width, frag.height));
                path = &multipath.paths.back();
            }
            // The Clipper library may flip the order of the clipped polylines arbitrarily.
            // Reverse the source polyline, if connecting to the end.
            if (! fragment_end_min.is_start)
                frag_polyline.reverse();
            // Enforce exact overlap of the end points of successive fragments.
            assert(frag_polyline.points.front() == pt_current);
            frag_polyline.points.front() = pt_current;
            // Don't repeat the first point.
            if (! path->polyline.points.empty())
                path->polyline.points.pop_back();
            // Consume the fragment's polyline, remove it from the input fragments, so it will be ignored the next time.
            path->polyline.append(Polyline3(std::move(frag_polyline)));
            frag_polyline.points.clear();
            const Point3 &pt_back3 = path->polyline.points.back();
            pt_current = Point(pt_back3.x(), pt_back3.y());
            if (pt_current == pt_end) {
                // End of the path.
                break;
            }
        }
        if (!multipath.paths.empty()) {
            if (multipath.paths.size() == 1) {
                // This path was not fragmented.
                extrusions_in_out.push_back(new ExtrusionPath(std::move(multipath.paths.front())));
            } else {
                // This path was fragmented. Copy the collection as a whole object, so the order inside the collection will not be changed
                // during the chaining of extrusions_in_out.
                extrusions_in_out.push_back(new ExtrusionMultiPath(std::move(multipath)));
            }
        }
    }
    // If there are any non-consumed fragments, add them separately.
    //FIXME this shall not happen, if the Clipper works as expected and all paths split to fragments could be re-connected.
    for (auto it_fragment = path_fragments.begin(); it_fragment != path_fragments.end(); ++ it_fragment)
        extrusion_entities_append_paths(extrusions_in_out, std::move(it_fragment->polylines), extrusion_role, it_fragment->mm3_per_mm, it_fragment->width, it_fragment->height);
}

// Support layer that is covered by some form of dense interface.
static constexpr const std::initializer_list<SupporLayerType> support_types_interface{
    SupporLayerType::RaftInterface, SupporLayerType::BottomContact, SupporLayerType::BottomInterface, SupporLayerType::TopContact, SupporLayerType::TopInterface
};

SupportGeneratorLayersPtr generate_support_layers(
    PrintObject                         &object,
    const SupportGeneratorLayersPtr     &raft_layers,
    const SupportGeneratorLayersPtr     &bottom_contacts,
    const SupportGeneratorLayersPtr     &top_contacts,
    const SupportGeneratorLayersPtr     &intermediate_layers,
    const SupportGeneratorLayersPtr     &interface_layers,
    const SupportGeneratorLayersPtr     &base_interface_layers)
{
    // Install support layers into the object.
    // A support layer installed on a PrintObject has a unique print_z.
    SupportGeneratorLayersPtr layers_sorted;
    layers_sorted.reserve(raft_layers.size() + bottom_contacts.size() + top_contacts.size() + intermediate_layers.size() + interface_layers.size() + base_interface_layers.size());
    append(layers_sorted, raft_layers);
    append(layers_sorted, bottom_contacts);
    append(layers_sorted, top_contacts);
    append(layers_sorted, intermediate_layers);
    append(layers_sorted, interface_layers);
    append(layers_sorted, base_interface_layers);
    // remove dupliated layers
    std::sort(layers_sorted.begin(), layers_sorted.end());
    layers_sorted.erase(std::unique(layers_sorted.begin(), layers_sorted.end()), layers_sorted.end());

    // Sort the layers lexicographically by a raising print_z and a decreasing height.
    std::sort(layers_sorted.begin(), layers_sorted.end(), [](auto *l1, auto *l2) { return *l1 < *l2; });
    int layer_id = 0;
    int layer_id_interface = 0;
    assert(object.support_layers().empty());
    for (size_t i = 0; i < layers_sorted.size();) {
        // Find the last layer with roughly the same print_z, find the minimum layer height of all.
        // Due to the floating point inaccuracies, the print_z may not be the same even if in theory they should.
        size_t j = i + 1;
        coordf_t zmax = layers_sorted[i]->print_z + EPSILON;
        for (; j < layers_sorted.size() && layers_sorted[j]->print_z <= zmax; ++j) ;
        // Assign an average print_z to the set of layers with nearly equal print_z.
        coordf_t zavg = 0.5 * (layers_sorted[i]->print_z + layers_sorted[j - 1]->print_z);
        coordf_t height_min = layers_sorted[i]->height;
        bool     empty = true;
        // For snug supports, layers where the direction of the support interface shall change are accounted for.
        size_t   num_interfaces = 0;
        size_t   num_top_contacts = 0;
        double   top_contact_bottom_z = 0;
        for (size_t u = i; u < j; ++u) {
            SupportGeneratorLayer &layer = *layers_sorted[u];
            if (! layer.polygons.empty()) {
                empty             = false;
                const bool is_base_interface = std::find(base_interface_layers.begin(), base_interface_layers.end(), &layer) != base_interface_layers.end();
                num_interfaces += one_of(layer.layer_type, support_types_interface) || is_base_interface;
                if (layer.layer_type == SupporLayerType::TopContact) {
                    ++ num_top_contacts;
                    assert(num_top_contacts <= 1);
                    // All top contact layers sharing this print_z shall also share bottom_z.
                    //assert(num_top_contacts == 1 || (top_contact_bottom_z - layer.bottom_z) < EPSILON);
                    top_contact_bottom_z = layer.bottom_z;
                }
            }
            layer.print_z = zavg;
            height_min = std::min(height_min, layer.height);
        }
        if (! empty) {
            // Here the upper_layer and lower_layer pointers are left to null at the support layers,
            // as they are never used. These pointers are candidates for removal.
            bool   this_layer_contacts_only = num_top_contacts > 0 && num_top_contacts == num_interfaces;
            size_t this_layer_id_interface  = layer_id_interface;
            if (this_layer_contacts_only) {
                // Find a supporting layer for its interface ID.
                for (auto it = object.support_layers().rbegin(); it != object.support_layers().rend(); ++ it)
                    if (const SupportLayer &other_layer = **it; std::abs(other_layer.print_z - top_contact_bottom_z) < EPSILON) {
                        // other_layer supports this top contact layer. Assign a different support interface direction to this layer
                        // from the layer that supports it.
                        this_layer_id_interface = other_layer.interface_id() + 1;
                    }
            }
            object.add_support_layer(layer_id ++, this_layer_id_interface, height_min, zavg);
            if (num_interfaces && ! this_layer_contacts_only)
                ++ layer_id_interface;
        }
        i = j;
    }
    return layers_sorted;
}

std::vector<BridgeRegionInfo> extract_layer_bridge_regions(
    const PrintConfig       &print_config,
    const Layer             &lower_layer,
    const Polygons          &lower_layer_polygons,
    const LayerRegion       &layerm,
    float                    fw,
    Polygons                *out_raw_bridges)
{
    Polygons bridges;
    struct PerimCandidate {
        double angle_rad;
        double length_scaled;
        Point  midpoint;
    };
    std::vector<PerimCandidate> perim_candidates;
    {
        const int outer_wall_ext = std::max(0, int(layerm.region().config().outer_wall_filament_id) - 1);
        Polygons lower_grown_slices = expand(lower_layer_polygons,
            0.5f * float(scale_(print_config.nozzle_diameter.get_at(outer_wall_ext))),
            SUPPORT_SURFACES_OFFSET_PARAMETERS);
        Polylines overhang_perimeters = diff_pl(layerm.perimeters.as_polylines(), lower_grown_slices);

        const PrintObjectConfig &object_config = layerm.layer()->object()->config();
        Flow perimeter_bridge_flow = layerm.bridging_flow(frPerimeter, object_config.thick_bridges);
        const float w = float(0.5 * std::max(perimeter_bridge_flow.scaled_width(), perimeter_bridge_flow.scaled_spacing())) + scaled<float>(0.001);
        for (Polyline &polyline : overhang_perimeters)
            if (polyline.is_straight()) {
                polyline.extend_start(fw);
                polyline.extend_end(fw);
                Point pts[2]       = { polyline.first_point(), polyline.last_point() };
                bool  supported[2] = { false, false };
                for (size_t i = 0; i < lower_layer.lslices.size() && ! (supported[0] && supported[1]); ++ i)
                    for (int j = 0; j < 2; ++ j)
                        if (! supported[j] && lower_layer.lslices_bboxes[i].contains(pts[j]) && lower_layer.lslices[i].contains(pts[j]))
                            supported[j] = true;
                if (supported[0] && supported[1]) {
                    polygons_append(bridges, offset(polyline, w));
                    const Vec2d d = (pts[1] - pts[0]).cast<double>();
                    const double len = d.norm();
                    if (len > EPSILON)
                        perim_candidates.push_back({ std::atan2(d.y(), d.x()), len, Point((pts[0].x() + pts[1].x()) / 2, (pts[0].y() + pts[1].y()) / 2) });
                }
            }
        bridges = union_(bridges);
    }

    struct SurfaceCandidate {
        double           angle_rad;
        const ExPolygon *expoly;
        BoundingBox      bbox;
    };
    std::vector<SurfaceCandidate> surface_candidates;
    for (const Surface &surface : layerm.fill_surfaces.surfaces)
        if (surface.surface_type == stBottomBridge && surface.bridge_angle >= 0.0) {
            polygons_append(bridges, surface.expolygon);
            surface_candidates.push_back({ double(surface.bridge_angle), &surface.expolygon, get_extents(surface.expolygon) });
        }

    if (out_raw_bridges != nullptr)
        *out_raw_bridges = bridges;

    std::vector<BridgeRegionInfo> result;
    if (bridges.empty())
        return result;

    // Close tiny gaps between bridging outer/inner perimeters and stBottomBridge fill surfaces,
    // and snap flush to the region's overhang boundary (bridging perimeter centerlines sit half
    // a wall width inside layerm.slices, leaving a thin sliver if unexpanded).
    const Polygons layerm_overhang = diff(to_polygons(layerm.slices.surfaces), lower_layer_polygons);
    const float bridge_close_dist = std::max<float>(fw * 3.0f, float(scale_(1.5)));
    Polygons closed_bridges = intersection(
        expand(closing(bridges, bridge_close_dist, SUPPORT_SURFACES_OFFSET_PARAMETERS), fw, SUPPORT_SURFACES_OFFSET_PARAMETERS),
        layerm_overhang);
    if (closed_bridges.empty())
        closed_bridges = bridges;

    const float anchor_margin = std::max<float>(fw * 1.5f, float(scale_(1.0)));
    const Polygons lower_anchors = expand(lower_layer_polygons, anchor_margin, SUPPORT_SURFACES_OFFSET_PARAMETERS);
    const coord_t anchor_tol = coord_t(anchor_margin) + scale_(0.5);

    auto is_two_sided_bridge = [&](const Polygon &contour, const Polygons &anchors, double angle_rad, double &out_span_mm) -> bool {
        Polygon rot_contour = contour;
        rot_contour.rotate(-angle_rad);
        const BoundingBox bb = get_extents(rot_contour);
        if (bb.size().x() <= 2 * anchor_tol)
            return false;
        Polygons rot_anchors = anchors;
        for (Polygon &p : rot_anchors)
            p.rotate(-angle_rad);
        const BoundingBox abb = get_extents(rot_anchors);
        if (abb.min.x() > bb.min.x() + anchor_tol || abb.max.x() < bb.max.x() - anchor_tol)
            return false;
        // True bridge must have unsupported open span across its midpoint along angle_rad;
        // a single-sided cantilever anchored along one side edge fails this check when rotated 90 deg.
        const coord_t x_mid = (bb.min.x() + bb.max.x()) / 2;
        const coord_t mid_half = std::max<coord_t>(scale_(0.1), bb.size().x() / 10);
        const coord_t pad_y = scale_(1.0);
        Polygon mid_strip;
        mid_strip.points = {
            Point(x_mid - mid_half, bb.min.y() - pad_y),
            Point(x_mid + mid_half, bb.min.y() - pad_y),
            Point(x_mid + mid_half, bb.max.y() + pad_y),
            Point(x_mid - mid_half, bb.max.y() + pad_y)
        };
        if (! intersection(rot_anchors, Polygons{ mid_strip }).empty())
            return false;
        out_span_mm = unscale<double>(bb.size().x());
        return true;
    };

    ExPolygons islands = union_ex(closed_bridges);
    result.reserve(islands.size());
    for (ExPolygon &island : islands) {
        const Polygons anchors = intersection(to_polygons(island), lower_anchors);
        if (anchors.empty())
            continue;

        const BoundingBox island_bb = get_extents(island.contour);
        double best_angle = 0.0;
        bool   have_angle = false;
        double best_area  = 0.0;
        for (const SurfaceCandidate &sc : surface_candidates) {
            if (! island_bb.overlap(sc.bbox))
                continue;
            const double overlap_area = area(intersection(to_polygons(island), to_polygons(*sc.expoly)));
            if (overlap_area > best_area) {
                best_area  = overlap_area;
                best_angle = sc.angle_rad;
                have_angle = true;
            }
        }
        if (! have_angle) {
            double best_len = 0.0;
            for (const PerimCandidate &pc : perim_candidates) {
                if (island_bb.contains(pc.midpoint) && pc.length_scaled > best_len) {
                    best_len   = pc.length_scaled;
                    best_angle = pc.angle_rad;
                    have_angle = true;
                }
            }
        }

        double span_mm = 0.0;
        if (! is_two_sided_bridge(island.contour, anchors, best_angle, span_mm)) {
            if (is_two_sided_bridge(island.contour, anchors, best_angle + 0.5 * M_PI, span_mm))
                best_angle += 0.5 * M_PI;
            else
                continue; // Single-sided overhang / cantilever, not a true two-sided bridge.
        }
        result.push_back(BridgeRegionInfo{ std::move(island), best_angle, span_mm });
    }
    return result;
}

Polygons generate_bridge_support_ribs(
    const std::vector<BridgeRegionInfo> &bridge_regions,
    double                               rib_spacing_mm,
    double                               rib_width_mm,
    double                               rib_min_span_mm)
{
    if (bridge_regions.empty() || rib_spacing_mm <= EPSILON || rib_width_mm <= EPSILON)
        return {};

    const coord_t half_w = std::max<coord_t>(1, scale_(0.5 * rib_width_mm));
    Polygons all_ribs;
    for (const BridgeRegionInfo &br : bridge_regions) {
        if (br.span_length_mm + EPSILON < rib_min_span_mm)
            continue;
        Polygon rotated_contour = br.area.contour;
        rotated_contour.rotate(-br.bridge_angle_rad);
        const BoundingBox bb = get_extents(rotated_contour);
        const double span_mm = unscale<double>(bb.size().x());
        if (span_mm + EPSILON < rib_min_span_mm)
            continue;

        int n_ribs = int(std::floor(span_mm / rib_spacing_mm));
        if (n_ribs > 1 && (span_mm - double(n_ribs) * rib_spacing_mm) < 0.25 * rib_spacing_mm)
            -- n_ribs;
        if (n_ribs < 1)
            n_ribs = 1;

        const coord_t y0 = bb.min.y() - half_w;
        const coord_t y1 = bb.max.y() + half_w;
        const Polygons area_polys = to_polygons(br.area);
        for (int k = 1; k <= n_ribs; ++ k) {
            const coord_t rx = bb.min.x() + coord_t(std::llround(double(bb.size().x()) * double(k) / double(n_ribs + 1)));
            Polygon rib_rect;
            rib_rect.points = {
                Point(rx - half_w, y0),
                Point(rx + half_w, y0),
                Point(rx + half_w, y1),
                Point(rx - half_w, y1)
            };
            rib_rect.rotate(br.bridge_angle_rad);
            polygons_append(all_ribs, intersection(Polygons{ std::move(rib_rect) }, area_polys));
        }
    }
    return union_(all_ribs);
}

std::vector<Polygons> collect_projected_bridge_regions_for_support_layers(
    const PrintObject      &object,
    const SupportLayerPtrs &support_layers)
{
    const size_t num_obj_layers = object.layer_count();
    if (support_layers.empty() || num_obj_layers < 2)
        return {};

    const PrintConfig &print_config = object.print()->config();
    const PrintObjectConfig &obj_cfg = object.config();
    const bool is_grid_style = !is_tree(obj_cfg.support_type.value) &&
        (obj_cfg.support_style.value == smsGrid || obj_cfg.support_style.value == smsDefault);
    const float grid_margin = is_grid_style ?
        float(scale_(2.0 * (obj_cfg.support_base_pattern_spacing.value + support_material_flow(&object).spacing()))) :
        0.0f;

    std::vector<Polygons> layer_bridges(num_obj_layers);
    tbb::parallel_for(tbb::blocked_range<size_t>(1, num_obj_layers),
        [&object, &print_config, &layer_bridges, grid_margin](const tbb::blocked_range<size_t> &range) {
            for (size_t layer_id = range.begin(); layer_id < range.end(); ++ layer_id) {
                const Layer &layer       = *object.layers()[layer_id];
                const Layer &lower_layer = *object.layers()[layer_id - 1];
                if (layer.regions().empty())
                    continue;
                const Polygons lower_layer_polygons = to_polygons(lower_layer.lslices);
                Polygons combined;
                for (const LayerRegion *layerm : layer.regions()) {
                    const float fw = float(layerm->flow(frExternalPerimeter).scaled_width());
                    std::vector<BridgeRegionInfo> regions = extract_layer_bridge_regions(
                        print_config, lower_layer, lower_layer_polygons, *layerm, fw, nullptr);
                    for (const BridgeRegionInfo &br : regions)
                        polygons_append(combined, to_polygons(br.area));
                }
                if (! combined.empty()) {
                    combined = union_(combined);
                    if (grid_margin > 0.0f) {
                        // Include the grid-style expansion halo belonging to this bridge while never
                        // invading neighboring non-bridge overhangs or lower solid geometry.
                        Polygons non_bridge_overhangs = diff(diff(to_polygons(layer.lslices), lower_layer_polygons), combined);
                        // Ignore sub-extrusion slivers along bridge boundaries.
                        non_bridge_overhangs = opening(non_bridge_overhangs, float(scale_(0.4)), SUPPORT_SURFACES_OFFSET_PARAMETERS);
                        Polygons expanded = expand(combined, grid_margin, SUPPORT_SURFACES_OFFSET_PARAMETERS);
                        if (! non_bridge_overhangs.empty())
                            expanded = diff(expanded, expand(non_bridge_overhangs, grid_margin * 0.5f, SUPPORT_SURFACES_OFFSET_PARAMETERS));
                        combined = union_(combined, diff(expanded, lower_layer_polygons));
                    }
                    layer_bridges[layer_id] = std::move(combined);
                }
            }
        });

    bool any_bridge = false;
    for (const Polygons &p : layer_bridges)
        if (! p.empty()) {
            any_bridge = true;
            break;
        }
    if (! any_bridge)
        return {};

    std::vector<Polygons> projected(support_layers.size());
    Polygons active_bridges;
    int sl_idx = int(support_layers.size()) - 1;
    for (int k = int(num_obj_layers) - 1; k >= 0 && sl_idx >= 0; -- k) {
        const Layer &layer = *object.layers()[k];
        if (! active_bridges.empty())
            active_bridges = diff(active_bridges, to_polygons(layer.lslices));
        if (! layer_bridges[k].empty())
            active_bridges = active_bridges.empty() ? layer_bridges[k] : union_(active_bridges, layer_bridges[k]);

        const coordf_t z_hi = layer.bottom_z() + EPSILON;
        const coordf_t z_lo = (k > 0) ? (object.layers()[k - 1]->bottom_z() + EPSILON) : -1e9;
        while (sl_idx >= 0 && support_layers[sl_idx]->print_z > z_hi)
            -- sl_idx;
        while (sl_idx >= 0 && support_layers[sl_idx]->print_z > z_lo) {
            if (! active_bridges.empty())
                projected[sl_idx] = active_bridges;
            -- sl_idx;
        }
    }
    return projected;
}

static void generate_bridge_zigzag_paths(
    ExtrusionEntitiesPtr    &dst,
    const Polygons          &in_bridge,
    float                    angle_rad,
    const Flow              &flow,
    const SupportParameters &support_params,
    bool                     sheath)
{
    if (in_bridge.empty())
        return;

    Polygons fill_polys = in_bridge;
    if (sheath) {
        ExPolygons expolys = union_safety_offset_ex(in_bridge);
        for (const ExPolygon &ep : expolys) {
            Polygons boundary = to_polygons(ep);
            for (const Polygon &p : boundary) {
                ExtrusionLoop loop;
                loop.paths.emplace_back(ExtrusionRole::erSupportMaterial, float(flow.mm3_per_mm()), float(flow.width()), float(flow.height()));
                loop.paths.back().polyline = Polyline3(p.split_at_first_point());
                if (! loop.paths.back().empty())
                    dst.push_back(new ExtrusionLoop(std::move(loop)));
            }
        }
        Polygons inset_sheath = offset(in_bridge, -float(flow.scaled_width()), SUPPORT_SURFACES_OFFSET_PARAMETERS);
        if (inset_sheath.empty())
            return;
        fill_polys = std::move(inset_sheath);
    }

    Polygons clip_polys = offset(fill_polys, -0.5f * float(flow.scaled_width()), SUPPORT_SURFACES_OFFSET_PARAMETERS);
    if (clip_polys.empty())
        clip_polys = fill_polys;

    Polygons rotated_polys = clip_polys;
    for (Polygon &p : rotated_polys)
        p.rotate(-double(angle_rad));
    const BoundingBox bb = get_extents(rotated_polys);
    if (bb.size().x() <= 0 || bb.size().y() <= 0)
        return;

    const coordf_t spacing_mm = std::max<coordf_t>(flow.spacing(), support_params.bridge.resolved_base_spacing);
    const coord_t  pitch      = std::max<coord_t>(flow.scaled_spacing(), scale_(spacing_mm));
    const coordf_t amp_mm     = support_params.bridge.zigzag_amplitude > EPSILON ?
        support_params.bridge.zigzag_amplitude :
        std::min(0.45 * spacing_mm, 1.5);
    const coord_t  amp        = std::max<coord_t>(scale_(0.05), scale_(amp_mm));
    const coord_t  half_wave  = std::max<coord_t>(scale_(0.5), amp);

    const coord_t start_x = coord_t(std::floor(double(bb.min.x() - amp) / double(pitch))) * pitch;
    const coord_t end_x   = bb.max.x() + amp;
    const coord_t start_y = coord_t(std::floor(double(bb.min.y() - half_wave) / double(2 * half_wave))) * (2 * half_wave);
    const coord_t end_y   = bb.max.y() + half_wave;

    Polylines raw_lines;
    for (coord_t xc = start_x; xc <= end_x; xc += pitch) {
        Polyline pl;
        int parity = 0;
        for (coord_t y = start_y; y <= end_y; y += half_wave, ++ parity)
            pl.points.emplace_back(xc + ((parity & 1) ? amp : -amp), y);
        if (pl.points.size() >= 2) {
            pl.rotate(double(angle_rad));
            raw_lines.push_back(std::move(pl));
        }
    }

    Polylines clipped = intersection_pl(raw_lines, clip_polys);
    Polylines valid;
    valid.reserve(clipped.size());
    for (Polyline &pl : clipped)
        if (pl.size() >= 2 && pl.length() > SCALED_EPSILON)
            valid.push_back(std::move(pl));
    if (! valid.empty())
        extrusion_entities_append_paths(dst, std::move(valid), ExtrusionRole::erSupportMaterial,
            float(flow.mm3_per_mm()), float(flow.width()), float(flow.height()));
}

void fill_bridge_base_paths(
    ExtrusionEntitiesPtr     &dst,
    const Polygons           &in_bridge,
    size_t                    support_layer_id,
    coordf_t                  print_z,
    const BoundingBox        &bbox_object,
    const std::vector<float> &angles,
    const Flow               &flow,
    const SupportParameters  &support_params,
    double                    link_max_length_factor,
    bool                      sheath,
    bool                      no_sort)
{
    if (in_bridge.empty())
        return;

    const auto &bp = support_params.bridge;
    if (bp.pattern == sbpZigZag) {
        generate_bridge_zigzag_paths(dst, in_bridge, support_params.base_angle, flow, support_params, sheath);
        return;
    }

    if (bp.pattern == sbpLines) {
        auto filler = std::unique_ptr<Fill>(Fill::new_from_type(ipRectilinear));
        filler->set_bounding_box(bbox_object);
        filler->layer_id        = support_layer_id;
        filler->z               = print_z;
        filler->angle           = support_params.base_angle;
        filler->spacing         = flow.spacing();
        filler->link_max_length = 0;
        fill_expolygons_generate_paths(
            dst,
            union_safety_offset_ex(in_bridge),
            filler.get(),
            float(bp.resolved_base_density),
            ExtrusionRole::erSupportMaterial,
            flow);
        return;
    }

    auto filler = std::unique_ptr<Fill>(Fill::new_from_type(bp.resolved_base_fill_pattern));
    filler->set_bounding_box(bbox_object);
    filler->layer_id = support_layer_id;
    filler->z        = print_z;
    if (bp.pattern == sbpRectilinearGrid)
        filler->angle = (support_layer_id & 1) ? support_params.interface_angle : support_params.base_angle;
    else if (bp.pattern == sbpRectilinear)
        filler->angle = support_params.base_angle;
    else
        filler->angle = angles[support_layer_id % angles.size()];

    filler->spacing         = flow.spacing();
    const float density     = float(bp.resolved_base_density);
    filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / std::max(1e-4f, density)));
    fill_expolygons_with_sheath_generate_paths(
        dst,
        in_bridge,
        filler.get(),
        density,
        ExtrusionRole::erSupportMaterial,
        flow,
        support_params,
        sheath,
        no_sort);
}

void generate_support_toolpaths(
    SupportLayerPtrs                    &support_layers,
    const PrintObjectConfig             &config,
    const SupportParameters             &support_params,
    const SlicingParameters             &slicing_params,
    const SupportGeneratorLayersPtr     &raft_layers,
    const SupportGeneratorLayersPtr     &bottom_contacts,
    const SupportGeneratorLayersPtr     &top_contacts,
    const SupportGeneratorLayersPtr     &intermediate_layers,
    const SupportGeneratorLayersPtr     &interface_layers,
    const SupportGeneratorLayersPtr     &base_interface_layers,
    const std::vector<Polygons>         *projected_bridge_regions,
    const PrintObject                   *print_object)
{
    // loop_interface_processor with a given circle radius.
    LoopInterfaceProcessor loop_interface_processor(1.5 * support_params.support_material_interface_flow.scaled_width());
    loop_interface_processor.n_contact_loops = config.support_interface_loop_pattern.value ? 1 : 0;

    std::vector<float>      angles { support_params.base_angle };
    if (config.support_base_pattern == smpRectilinearGrid)
        angles.push_back(support_params.interface_angle);

    BoundingBox bbox_object(Point(-scale_(1.), -scale_(1.0)), Point(scale_(1.), scale_(1.)));

//    const coordf_t link_max_length_factor = 3.;
    const coordf_t link_max_length_factor = 0.;

    // Insert the raft base layers.
    auto n_raft_layers = std::min<size_t>(support_layers.size(), std::max(0, int(slicing_params.raft_layers()) - 1));

    tbb::parallel_for(tbb::blocked_range<size_t>(0, n_raft_layers),
        [&support_layers, &raft_layers, &intermediate_layers, &config, &support_params, &slicing_params,
            &bbox_object, link_max_length_factor]
            (const tbb::blocked_range<size_t>& range) {
        for (size_t support_layer_id = range.begin(); support_layer_id < range.end(); ++ support_layer_id)
        {
            assert(support_layer_id < raft_layers.size());
            SupportLayer               &support_layer = *support_layers[support_layer_id];
            assert(support_layer.support_fills.entities.empty());
            SupportGeneratorLayer      &raft_layer    = *raft_layers[support_layer_id];

            std::unique_ptr<Fill> filler_interface = std::unique_ptr<Fill>(Fill::new_from_type(support_params.raft_interface_fill_pattern));
            std::unique_ptr<Fill> filler_support   = std::unique_ptr<Fill>(Fill::new_from_type(support_params.base_fill_pattern));
            filler_interface->set_bounding_box(bbox_object);
            filler_support->set_bounding_box(bbox_object);

            // Print the tree supports cutting through the raft with the exception of the 1st layer, where a full support layer will be printed below
            // both the raft and the trees.
            // Trim the raft layers with the tree polygons.
            const Polygons &tree_polygons =
                support_layer_id > 0 && support_layer_id < intermediate_layers.size() && is_approx(intermediate_layers[support_layer_id]->print_z, support_layer.print_z) ?
                intermediate_layers[support_layer_id]->polygons : Polygons();

            // Print the support base below the support columns, or the support base for the support columns plus the contacts.
            if (support_layer_id > 0) {
                const Polygons &to_infill_polygons = (support_layer_id < slicing_params.base_raft_layers) ?
                    raft_layer.polygons :
                    //FIXME misusing contact_polygons for support columns.
                    ((raft_layer.contact_polygons == nullptr) ? Polygons() : *raft_layer.contact_polygons);
                // Trees may cut through the raft layers down to a print bed.
                Flow flow(float(support_params.support_material_flow.width()), float(raft_layer.height), support_params.support_material_flow.nozzle_diameter());
                assert(!raft_layer.bridging);
                if (! to_infill_polygons.empty()) {
                    Fill *filler = filler_support.get();
                    filler->angle = support_params.raft_angle_base;
                    filler->spacing = support_params.support_material_flow.spacing();
                    filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / support_params.support_density));
                    fill_expolygons_with_sheath_generate_paths(
                        // Destination
                        support_layer.support_fills.entities,
                        // Regions to fill
                        tree_polygons.empty() ? to_infill_polygons : diff(to_infill_polygons, tree_polygons),
                        // Filler and its parameters
                        filler, float(support_params.support_density),
                        // Extrusion parameters
                        ExtrusionRole::erSupportMaterial, flow,
                        support_params, support_params.with_sheath, false);
                }
                if (! tree_polygons.empty())
                    tree_supports_generate_paths(support_layer.support_fills.entities, tree_polygons, flow, support_params);
            }

            Fill *filler = filler_interface.get();
            Flow  flow = support_params.first_layer_flow;
            float density = 0.f;
            if (support_layer_id == 0) {
                // Base flange.
                filler->angle = support_params.raft_angle_1st_layer;
                filler->spacing = support_params.first_layer_flow.spacing();
                density       = float(config.raft_first_layer_density.value * 0.01);
            } else if (support_layer_id >= slicing_params.base_raft_layers) {
                filler->angle = support_params.raft_interface_angle(support_layer.interface_id());
                // We don't use $base_flow->spacing because we need a constant spacing
                // value that guarantees that all layers are correctly aligned.
                filler->spacing = support_params.support_material_flow.spacing();
                assert(! raft_layer.bridging);
                flow          = Flow(float(support_params.raft_interface_flow.width()), float(raft_layer.height), support_params.raft_interface_flow.nozzle_diameter());
                density       = float(support_params.raft_interface_density);
            } else
                continue;
            filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / density));
            fill_expolygons_with_sheath_generate_paths(
                // Destination
                support_layer.support_fills.entities,
                // Regions to fill
                tree_polygons.empty() ? raft_layer.polygons : diff(raft_layer.polygons, tree_polygons),
                // Filler and its parameters
                filler, density,
                // Extrusion parameters
                (support_layer_id < slicing_params.base_raft_layers) ? ExtrusionRole::erSupportMaterial : ExtrusionRole::erSupportMaterialInterface, flow,
                // sheath at first layer
                support_params, support_layer_id == 0, support_layer_id == 0);
        }
    });

    struct LayerCacheItem {
        LayerCacheItem(SupportGeneratorLayerExtruded *layer_extruded = nullptr) : layer_extruded(layer_extruded) {}
        SupportGeneratorLayerExtruded         *layer_extruded;
        std::vector<SupportGeneratorLayer*>    overlapping;
    };
    struct LayerCache {
        SupportGeneratorLayerExtruded                                     bottom_contact_layer;
        SupportGeneratorLayerExtruded                                     top_contact_layer;
        SupportGeneratorLayerExtruded                                     base_layer;
        SupportGeneratorLayerExtruded                                     interface_layer;
        SupportGeneratorLayerExtruded                                     base_interface_layer;
        boost::container::static_vector<LayerCacheItem, 5>  nonempty;

        float    ironing_angle;
        Polygons polys_to_iron;

        void add_nonempty_and_sort() {
            for (SupportGeneratorLayerExtruded *item : { &bottom_contact_layer, &top_contact_layer, &interface_layer, &base_interface_layer, &base_layer })
                if (! item->empty())
                    this->nonempty.emplace_back(item);
            // Sort the layers with the same print_z coordinate by their heights, thickest first.
            std::stable_sort(this->nonempty.begin(), this->nonempty.end(), [](const LayerCacheItem &lc1, const LayerCacheItem &lc2) { return lc1.layer_extruded->layer->height > lc2.layer_extruded->layer->height; });
        }
    };
    std::vector<LayerCache>             layer_caches(support_layers.size());

    // S9: Optional per-island fill/extrusion partitioning when SupportIslandOverrides exist on this object.
    // Fast path: when no island overrides are present, island_masks_by_layer stays empty and stock code runs untouched.
    struct IslandOverrideLayerMasks {
        std::vector<std::pair<uint32_t, Polygons>> masks;
    };
    std::vector<IslandOverrideLayerMasks>        island_masks_by_layer;
    std::map<uint32_t, SupportParameters>        island_support_params;
    std::map<uint32_t, const PrintObjectConfig*> island_configs;
    const bool has_island_overrides = (print_object != nullptr &&
                                       print_object->model_object() != nullptr &&
                                       !print_object->model_object()->support_island_overrides.empty() &&
                                       !print_object->island_support_configs().empty() &&
                                       support_layers.size() > n_raft_layers);
    if (has_island_overrides) {
        std::vector<SupportIslandLayerInput> layer_inputs;
        layer_inputs.reserve(support_layers.size() - n_raft_layers);
        size_t i_bc = size_t(-1), i_tc = size_t(-1), i_in = size_t(-1), i_if = size_t(-1), i_bi = size_t(-1);
        for (size_t sl_id = n_raft_layers; sl_id < support_layers.size(); ++sl_id) {
            const SupportLayer &sl = *support_layers[sl_id];
            auto match_z = [&sl](const SupportGeneratorLayer *l) { return l->print_z >= sl.print_z - EPSILON; };
            i_bc = idx_higher_or_equal(bottom_contacts,       i_bc, match_z);
            i_tc = idx_higher_or_equal(top_contacts,          i_tc, match_z);
            i_in = idx_higher_or_equal(intermediate_layers,   i_in, match_z);
            i_if = idx_higher_or_equal(interface_layers,      i_if, match_z);
            i_bi = idx_higher_or_equal(base_interface_layers, i_bi, match_z);

            SupportIslandLayerInput inp;
            inp.layer_index = sl_id;
            inp.bottom_z    = sl.bottom_z();
            inp.print_z     = sl.print_z;
            auto append_at = [&](const SupportGeneratorLayersPtr &vec, size_t idx) {
                if (idx < vec.size() && vec[idx]->print_z < sl.print_z + EPSILON)
                    polygons_append(inp.polygons, vec[idx]->polygons);
            };
            append_at(bottom_contacts,       i_bc);
            append_at(top_contacts,          i_tc);
            append_at(intermediate_layers,   i_in);
            append_at(interface_layers,      i_if);
            append_at(base_interface_layers, i_bi);
            layer_inputs.emplace_back(std::move(inp));
        }

        const Vec2d center_offset_mm(
            unscale<double>(print_object->center_offset().x()),
            unscale<double>(print_object->center_offset().y()));
        const auto comps = group_support_island_components(layer_inputs, center_offset_mm);
        std::vector<uint32_t> matched_ids;
        const auto comp_to_ov = match_all_support_islands(
            comps, center_offset_mm, print_object->model_object()->support_island_overrides, &matched_ids);
        print_object->set_matched_island_override_ids(std::set<uint32_t>(matched_ids.begin(), matched_ids.end()));

        island_masks_by_layer.resize(support_layers.size());
        std::vector<std::map<uint32_t, Polygons>> per_layer_ov_polys(support_layers.size());
        for (size_t ci = 0; ci < comps.size(); ++ci) {
            const uint32_t ov_id = comp_to_ov[ci];
            if (ov_id == 0)
                continue;
            const PrintObjectConfig *isl_cfg = print_object->island_support_config(ov_id);
            if (!isl_cfg)
                continue;
            if (island_configs.find(ov_id) == island_configs.end()) {
                island_configs[ov_id] = isl_cfg;
                island_support_params.emplace(ov_id, SupportParameters(*print_object, *isl_cfg));
            }
            for (const auto &[sl_id, polys] : comps[ci].polygons_by_layer) {
                if (sl_id < per_layer_ov_polys.size())
                    polygons_append(per_layer_ov_polys[sl_id][ov_id], polys);
            }
        }
        for (size_t sl_id = 0; sl_id < per_layer_ov_polys.size(); ++sl_id) {
            for (auto &[ov_id, polys] : per_layer_ov_polys[sl_id]) {
                if (!polys.empty())
                    island_masks_by_layer[sl_id].masks.emplace_back(ov_id, union_(polys));
            }
        }
    }

    tbb::parallel_for(tbb::blocked_range<size_t>(n_raft_layers, support_layers.size()),
        [&config, &slicing_params, &support_params, &support_layers, &bottom_contacts, &top_contacts, &intermediate_layers, &interface_layers, &base_interface_layers, &layer_caches, &loop_interface_processor,
            &bbox_object, &angles, n_raft_layers, link_max_length_factor, projected_bridge_regions,
            &island_masks_by_layer, &island_support_params, &island_configs]
            (const tbb::blocked_range<size_t>& range) {
        // Indices of the 1st layer in their respective container at the support layer height.
        size_t idx_layer_bottom_contact   = size_t(-1);
        size_t idx_layer_top_contact      = size_t(-1);
        size_t idx_layer_intermediate     = size_t(-1);
        size_t idx_layer_interface        = size_t(-1);
        size_t idx_layer_base_interface   = size_t(-1);
        const auto fill_type_first_layer  = ipRectilinear;
        auto filler_interface       = std::unique_ptr<Fill>(Fill::new_from_type(support_params.contact_fill_pattern));
        // Filler for the 1st layer interface (and optional S3 support_base_thickness dense base layers), if different from filler_interface.
        auto filler_first_layer_ptr = std::unique_ptr<Fill>((range.begin() == 0 || support_params.support_base_thickness > EPSILON) && support_params.contact_fill_pattern != fill_type_first_layer ? Fill::new_from_type(fill_type_first_layer) : nullptr);
        // Pointer to the 1st layer interface filler.
        auto filler_first_layer     = filler_first_layer_ptr ? filler_first_layer_ptr.get() : filler_interface.get();
        // Filler for the 1st layer interface, if different from filler_interface.
        const bool top_interfaces_enabled    = support_params.num_top_interface_layers > 0;
        const bool bottom_interfaces_enabled = support_params.num_bottom_interface_layers > 0;
        const coordf_t base_interface_density = top_interfaces_enabled || !bottom_interfaces_enabled ?
            support_params.top_interface_density : support_params.bottom_interface_density;
        auto filler_raft_contact_ptr = std::unique_ptr<Fill>(range.begin() == n_raft_layers && !top_interfaces_enabled ?
            Fill::new_from_type(support_params.raft_interface_fill_pattern) : nullptr);
        // Pointer to the 1st layer interface filler.
        auto filler_raft_contact     = filler_raft_contact_ptr ? filler_raft_contact_ptr.get() : filler_interface.get();
        // Filler for the base interface (to be used for soluble interface / non soluble base, to produce non soluble interface layer below soluble interface layer).
        auto filler_base_interface  = std::unique_ptr<Fill>(base_interface_layers.empty() ? nullptr :
            Fill::new_from_type(base_interface_density > 0.95 || support_params.with_sheath ? ipRectilinear : ipSupportBase));
        auto filler_support         = std::unique_ptr<Fill>(Fill::new_from_type(support_params.base_fill_pattern));
        // Secondary-axis filler when support_base_xy_spacing_y produces full-density (>95%) fill while primary axis uses ipSupportBase.
        auto filler_support_y       = std::unique_ptr<Fill>(
            support_params.has_custom_spacing_y && support_params.base_fill_pattern == ipSupportBase && support_params.support_density_y > 0.95 ?
            Fill::new_from_type(ipRectilinear) : nullptr);
        filler_interface->set_bounding_box(bbox_object);
        if (filler_first_layer_ptr)
            filler_first_layer_ptr->set_bounding_box(bbox_object);
        if (filler_raft_contact_ptr)
            filler_raft_contact_ptr->set_bounding_box(bbox_object);
        if (filler_base_interface)
            filler_base_interface->set_bounding_box(bbox_object);
        filler_support->set_bounding_box(bbox_object);
        if (filler_support_y)
            filler_support_y->set_bounding_box(bbox_object);
        for (size_t support_layer_id = range.begin(); support_layer_id < range.end(); ++ support_layer_id)
        {
            SupportLayer &support_layer = *support_layers[support_layer_id];
            LayerCache   &layer_cache   = layer_caches[support_layer_id];
            const float   support_interface_angle = support_params.support_interface_angle(support_layer.interface_id());

            // Find polygons with the same print_z.
            SupportGeneratorLayerExtruded &bottom_contact_layer = layer_cache.bottom_contact_layer;
            SupportGeneratorLayerExtruded &top_contact_layer    = layer_cache.top_contact_layer;
            SupportGeneratorLayerExtruded &base_layer           = layer_cache.base_layer;
            SupportGeneratorLayerExtruded &interface_layer      = layer_cache.interface_layer;
            SupportGeneratorLayerExtruded &base_interface_layer = layer_cache.base_interface_layer;
            // Increment the layer indices to find a layer at support_layer.print_z.
            {
                auto fun = [&support_layer](const SupportGeneratorLayer *l){ return l->print_z >= support_layer.print_z - EPSILON; };
                idx_layer_bottom_contact  = idx_higher_or_equal(bottom_contacts,     idx_layer_bottom_contact,  fun);
                idx_layer_top_contact     = idx_higher_or_equal(top_contacts,        idx_layer_top_contact,     fun);
                idx_layer_intermediate    = idx_higher_or_equal(intermediate_layers, idx_layer_intermediate,    fun);
                idx_layer_interface       = idx_higher_or_equal(interface_layers,    idx_layer_interface,       fun);
                idx_layer_base_interface  = idx_higher_or_equal(base_interface_layers, idx_layer_base_interface,fun);
            }
            // Copy polygons from the layers.
            if (idx_layer_bottom_contact < bottom_contacts.size() && bottom_contacts[idx_layer_bottom_contact]->print_z < support_layer.print_z + EPSILON)
                bottom_contact_layer.layer = bottom_contacts[idx_layer_bottom_contact];
            if (idx_layer_top_contact < top_contacts.size() && top_contacts[idx_layer_top_contact]->print_z < support_layer.print_z + EPSILON)
                top_contact_layer.layer = top_contacts[idx_layer_top_contact];
            if (idx_layer_interface < interface_layers.size() && interface_layers[idx_layer_interface]->print_z < support_layer.print_z + EPSILON)
                interface_layer.layer = interface_layers[idx_layer_interface];
            if (idx_layer_base_interface < base_interface_layers.size() && base_interface_layers[idx_layer_base_interface]->print_z < support_layer.print_z + EPSILON)
                base_interface_layer.layer = base_interface_layers[idx_layer_base_interface];
            if (idx_layer_intermediate < intermediate_layers.size() && intermediate_layers[idx_layer_intermediate]->print_z < support_layer.print_z + EPSILON)
                base_layer.layer = intermediate_layers[idx_layer_intermediate];

            // This layer is a raft contact layer. Any contact polygons at this layer are raft contacts.
            bool raft_layer = slicing_params.interface_raft_layers && top_contact_layer.layer && is_approx(top_contact_layer.layer->print_z, slicing_params.raft_contact_top_z);
            // ORCA: Organic tree uses projected contacts to build the interface stack; avoid extra bottom-contact extrusion.
            const bool organic_tree = support_params.support_style == SupportMaterialStyle::smsTreeOrganic;
            const bool top_interfaces = support_params.num_top_interface_layers > 0;
            const bool bottom_interfaces = support_params.num_bottom_interface_layers > 0;
            if (!top_interfaces) {
                // If no top interface layers were requested, we treat the contact layer exactly as a generic base layer.
                // Don't merge the raft contact layer though.
                if (support_params.can_merge_support_regions && ! raft_layer) {
                    if (base_layer.could_merge(top_contact_layer))
                        base_layer.merge(std::move(top_contact_layer));
                    else if (base_layer.empty())
                        base_layer = std::move(top_contact_layer);
                }
            } else {
                if (support_params.ironing && !top_contact_layer.empty()) {
                    // Orca: save the top surface to be ironed later
                    layer_cache.ironing_angle = support_interface_angle; // TODO: should we rotate 90 degrees?
                    layer_cache.polys_to_iron = top_contact_layer.polygons_to_extrude();
                }

                loop_interface_processor.generate(top_contact_layer, support_params.support_material_interface_flow);
                // If no loops are allowed, we treat the contact layer exactly as a generic interface layer.
                // Merge interface_layer into top_contact_layer, as the top_contact_layer is not synchronized and therefore it will be used
                // to trim other layers.
                if (top_contact_layer.could_merge(interface_layer) && ! raft_layer)
                    top_contact_layer.merge(std::move(interface_layer));
            }
            // Orca: Organic bottom contacts are projection seeds, not same-layer toolpaths.
            // Do not merge them into another same-layer support region.
            if (!organic_tree) {
                if (!bottom_interfaces && support_params.can_merge_support_regions) {
                    if (base_layer.could_merge(bottom_contact_layer))
                        base_layer.merge(std::move(bottom_contact_layer));
                    else if (base_layer.empty() && ! bottom_contact_layer.empty() && ! bottom_contact_layer.layer->bridging)
                        base_layer = std::move(bottom_contact_layer);
                } else if (bottom_contact_layer.could_merge(top_contact_layer) && ! raft_layer) {
                    if (top_interfaces && bottom_interfaces) {
                        top_contact_layer.merge(std::move(bottom_contact_layer));
                    } else if (bottom_interfaces) {
                        top_contact_layer.set_polygons_to_extrude(
                            diff(top_contact_layer.polygons_to_extrude(), bottom_contact_layer.polygons_to_extrude()));
                    } else {
                        bottom_contact_layer.set_polygons_to_extrude(
                            diff(bottom_contact_layer.polygons_to_extrude(), top_contact_layer.polygons_to_extrude()));
                    }
                } else if (bottom_contact_layer.could_merge(interface_layer)) {
                    const bool interface_layer_is_bottom = interface_layer.layer->layer_type == SupporLayerType::BottomInterface;
                    if (bottom_interfaces && interface_layer_is_bottom) {
                        bottom_contact_layer.merge(std::move(interface_layer));
                    } else {
                        bottom_contact_layer.set_polygons_to_extrude(
                            diff(bottom_contact_layer.polygons_to_extrude(), interface_layer.polygons_to_extrude()));
                    }
                }
            }

            // Orca: For organic trees the support-material regions are generated from
            // expanded wall polygons. With zero top Z gap and separate interface material,
            // that expansion can overlap same-layer interface-material regions, so trim
            // the support-material regions from those interface footprints here.
            if (organic_tree && support_params.zero_gap_interface_top && !support_params.can_merge_support_regions &&
                (!base_layer.empty() || !base_interface_layer.empty())) {
                Polygons interface_polygons;
                if (!top_contact_layer.empty())
                    polygons_append(interface_polygons, top_contact_layer.polygons_to_extrude());
                if (!interface_layer.empty())
                    polygons_append(interface_polygons, interface_layer.polygons_to_extrude());
                if (!interface_polygons.empty()) {
                    const coord_t trim_margin = std::max(
                        support_params.support_material_flow.scaled_width(),
                        support_params.support_material_interface_flow.scaled_width());
                    Polygons interface_keepout = offset(interface_polygons, trim_margin);
                    if (!base_layer.empty())
                        base_layer.set_polygons_to_extrude(diff(base_layer.polygons_to_extrude(), interface_keepout));
                    if (!base_interface_layer.empty())
                        base_interface_layer.set_polygons_to_extrude(diff(base_interface_layer.polygons_to_extrude(), interface_keepout));
                }
            }

#if 0
            if ( ! interface_layer.empty() && ! base_layer.empty()) {
                // turn base support into interface when it's contained in our holes
                // (this way we get wider interface anchoring)
                //FIXME The intention of the code below is unclear. One likely wanted to just merge small islands of base layers filling in the holes
                // inside interface layers, but the code below fills just too much, see GH #4570
                Polygons islands = top_level_islands(interface_layer.layer->polygons);
                polygons_append(interface_layer.layer->polygons, intersection(base_layer.layer->polygons, islands));
                base_layer.layer->polygons = diff(base_layer.layer->polygons, islands);
            }
#endif

            // S4: Optional projected bridge zone for this support layer (nullptr when override is disabled or layer has no bridge above).
            const Polygons *layer_bridge_polys = (support_params.bridge.override_enabled &&
                projected_bridge_regions != nullptr &&
                support_layer_id < projected_bridge_regions->size() &&
                !(*projected_bridge_regions)[support_layer_id].empty()) ?
                &(*projected_bridge_regions)[support_layer_id] : nullptr;

            // S9: Optional per-island masks for this support layer (nullptr when no overrides apply here).
            const auto *layer_island_masks = (support_layer_id < island_masks_by_layer.size() &&
                !island_masks_by_layer[support_layer_id].masks.empty()) ?
                &island_masks_by_layer[support_layer_id].masks : nullptr;

            // Top and bottom contacts, interface layers.
            enum class InterfaceLayerType { TopContact, BottomContact, RaftContact, Interface, InterfaceAsBase };
            auto extrude_interface = [&](SupportGeneratorLayerExtruded &layer_ex, InterfaceLayerType interface_layer_type) {
                if (! layer_ex.empty() && ! layer_ex.polygons_to_extrude().empty()) {
                    bool interface_as_base = interface_layer_type == InterfaceLayerType::InterfaceAsBase;
                    bool raft_contact      = interface_layer_type == InterfaceLayerType::RaftContact;
                    // ORCA: detect bottom interface layers for density selection.
                    bool bottom_interface  = interface_layer_type == InterfaceLayerType::BottomContact ||
                        (interface_layer_type == InterfaceLayerType::Interface && layer_ex.layer->layer_type == SupporLayerType::BottomInterface);

                    auto extrude_interface_polys = [&](ExtrusionEntitiesPtr &dst_extrusions,
                                                       const Polygons &polys_in,
                                                       const PrintObjectConfig &eff_cfg,
                                                       const SupportParameters &eff_sp,
                                                       const std::vector<float> &eff_angles,
                                                       Fill *eff_filler_override) {
                        if (polys_in.empty())
                            return;
                        std::unique_ptr<Fill> local_filler;
                        Fill *filler = eff_filler_override;
                        if (!filler) {
                            const InfillPattern pat = raft_contact ? eff_sp.raft_interface_fill_pattern : eff_sp.contact_fill_pattern;
                            local_filler = std::unique_ptr<Fill>(Fill::new_from_type(pat));
                            local_filler->set_bounding_box(bbox_object);
                            filler = local_filler.get();
                        }
                        auto interface_flow = layer_ex.layer->bridging ?
                            Flow::bridging_flow(layer_ex.layer->height, eff_sp.support_material_bottom_interface_flow.nozzle_diameter()) :
                            (raft_contact ? &eff_sp.raft_interface_flow :
                             interface_as_base ? &eff_sp.support_material_flow : &eff_sp.support_material_interface_flow)
                                ->with_height(float(layer_ex.layer->height));
                        const float eff_iface_angle = eff_sp.support_interface_angle(support_layer.interface_id());
                        filler->angle = interface_as_base ?
                                eff_angles[support_layer_id % eff_angles.size()] :
                                raft_contact ?
                                    eff_sp.raft_interface_angle(support_layer.interface_id()) :
                                    eff_iface_angle;
                        const bool interface_base_y = interface_as_base && eff_sp.has_custom_spacing_y &&
                            eff_angles.size() > 1 && (support_layer_id % eff_angles.size()) == 1;
                        double density = raft_contact ? eff_sp.raft_interface_density :
                            interface_as_base ? (interface_base_y ? eff_sp.support_density_y : eff_sp.support_density) :
                            bottom_interface ? eff_sp.bottom_interface_density : eff_sp.top_interface_density;
                        if (eff_filler_override != nullptr && interface_base_y && filler_support_y && filler == filler_interface.get() && eff_sp.contact_fill_pattern == ipSupportBase)
                            filler = filler_support_y.get();
                        else if (eff_filler_override == nullptr && interface_base_y && eff_sp.contact_fill_pattern == ipSupportBase && eff_sp.support_density_y > 0.95) {
                            local_filler = std::unique_ptr<Fill>(Fill::new_from_type(ipRectilinear));
                            local_filler->set_bounding_box(bbox_object);
                            local_filler->angle = filler->angle;
                            filler = local_filler.get();
                        }
                        filler->spacing = raft_contact ? eff_sp.raft_interface_flow.spacing() :
                            interface_as_base ? eff_sp.support_material_flow.spacing() : eff_sp.support_material_interface_flow.spacing();
                        filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / density));

                        if (layer_bridge_polys != nullptr && !raft_contact && eff_sp.bridge.override_enabled &&
                            (interface_as_base || eff_sp.bridge.interface_spacing >= 0.0)) {
                            Polygons in_bridge = intersection(polys_in, *layer_bridge_polys);
                            if (! in_bridge.empty()) {
                                Polygons out_bridge = diff(polys_in, *layer_bridge_polys);
                                if (! out_bridge.empty())
                                    fill_expolygons_generate_paths(
                                        dst_extrusions,
                                        union_safety_offset_ex(out_bridge),
                                        filler, float(density),
                                        interface_as_base ? ExtrusionRole::erSupportMaterial : ExtrusionRole::erSupportMaterialInterface, interface_flow);
                                if (interface_as_base) {
                                    fill_bridge_base_paths(
                                        dst_extrusions,
                                        in_bridge,
                                        support_layer_id,
                                        support_layer.print_z,
                                        bbox_object,
                                        eff_angles,
                                        interface_flow,
                                        eff_sp,
                                        link_max_length_factor,
                                        false,
                                        false);
                                } else {
                                    const double bridge_iface_density = eff_sp.bridge.resolved_interface_density;
                                    filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / std::max(1e-4, bridge_iface_density)));
                                    fill_expolygons_generate_paths(
                                        dst_extrusions,
                                        union_safety_offset_ex(in_bridge),
                                        filler, float(bridge_iface_density),
                                        ExtrusionRole::erSupportMaterialInterface, interface_flow);
                                }
                                return;
                            }
                        }

                        fill_expolygons_generate_paths(
                            dst_extrusions,
                            union_safety_offset_ex(polys_in),
                            filler, float(density),
                            interface_as_base ? ExtrusionRole::erSupportMaterial : ExtrusionRole::erSupportMaterialInterface, interface_flow);
                    };

                    if (layer_island_masks == nullptr) {
                        extrude_interface_polys(
                            layer_ex.extrusions,
                            layer_ex.polygons_to_extrude(),
                            config,
                            support_params,
                            angles,
                            raft_contact ? filler_raft_contact : filler_interface.get());
                    } else {
                        Polygons remaining = layer_ex.polygons_to_extrude();
                        for (const auto &[ov_id, mask] : *layer_island_masks) {
                            if (remaining.empty())
                                break;
                            Polygons part = intersection(remaining, mask);
                            if (part.empty())
                                continue;
                            remaining = diff(remaining, part);
                            const SupportParameters &isl_sp  = island_support_params.at(ov_id);
                            const PrintObjectConfig &isl_cfg = *island_configs.at(ov_id);
                            std::vector<float> isl_angles { isl_sp.base_angle };
                            if (isl_cfg.support_base_pattern == smpRectilinearGrid)
                                isl_angles.push_back(isl_sp.interface_angle);
                            auto *isl_col = new ExtrusionEntityCollection();
                            isl_col->support_island_id = ov_id;
                            extrude_interface_polys(isl_col->entities, part, isl_cfg, isl_sp, isl_angles, nullptr);
                            if (!isl_col->entities.empty())
                                layer_ex.extrusions.push_back(isl_col);
                            else
                                delete isl_col;
                        }
                        if (!remaining.empty()) {
                            extrude_interface_polys(
                                layer_ex.extrusions,
                                remaining,
                                config,
                                support_params,
                                angles,
                                raft_contact ? filler_raft_contact : filler_interface.get());
                        }
                    }
                }
            };
            extrude_interface(top_contact_layer,    raft_layer ? InterfaceLayerType::RaftContact : top_interfaces ? InterfaceLayerType::TopContact : InterfaceLayerType::InterfaceAsBase);
            // If a thin top-contact strip (e.g. snug support on a sloped overhang with 1 interface layer)
            // produced zero extrusions because it is narrower than the interface flow width, expand it
            // strictly inside the already-trimmed base support footprint on the same layer so the
            // requested top interface is actually extruded.
            if (top_interfaces && !raft_layer && !top_contact_layer.empty() && !top_contact_layer.polygons_to_extrude().empty() &&
                top_contact_layer.extrusions.empty() && !base_layer.empty() && !base_layer.polygons_to_extrude().empty()) {
                const Polygons &orig_contact = top_contact_layer.polygons_to_extrude();
                const double area_before = unscale<double>(unscale<double>(area(orig_contact)));
                const coord_t min_pattern_width = support_params.top_interface_density > EPSILON ?
                    coord_t(support_params.support_material_interface_flow.scaled_spacing() / support_params.top_interface_density) :
                    support_params.support_material_interface_flow.scaled_width();
                const coord_t expand_dist = std::max(
                    support_params.support_material_interface_flow.scaled_width() * 2,
                    min_pattern_width);
                Polygons available = union_(orig_contact, base_layer.polygons_to_extrude());
                Polygons widened = intersection(offset(orig_contact, float(expand_dist), SUPPORT_SURFACES_OFFSET_PARAMETERS), available);
                if (!widened.empty()) {
                    top_contact_layer.set_polygons_to_extrude(Polygons(widened));
                    extrude_interface(top_contact_layer, InterfaceLayerType::TopContact);
                    if (!top_contact_layer.extrusions.empty()) {
                        base_layer.set_polygons_to_extrude(diff(base_layer.polygons_to_extrude(), widened));
                    } else {
                        BOOST_LOG_TRIVIAL(debug) << "generate_support_toolpaths: top_contact_layer produced 0 extrusions even after widening at print_z="
                            << support_layer.print_z << " (area_before=" << area_before
                            << " mm^2, area_after=" << unscale<double>(unscale<double>(area(widened)))
                            << " mm^2, reason=narrower_than_interface_extrusion_width)";
                    }
                }
            } else if (top_interfaces && !raft_layer && !top_contact_layer.empty() && !top_contact_layer.polygons_to_extrude().empty() &&
                       top_contact_layer.extrusions.empty()) {
                BOOST_LOG_TRIVIAL(debug) << "generate_support_toolpaths: top_contact_layer produced 0 extrusions at print_z="
                    << support_layer.print_z << " (area=" << unscale<double>(unscale<double>(area(top_contact_layer.polygons_to_extrude())))
                    << " mm^2, reason=no_extrusions_generated)";
            }
            if (!organic_tree)
                extrude_interface(bottom_contact_layer, bottom_interfaces ? InterfaceLayerType::BottomContact : InterfaceLayerType::InterfaceAsBase);
            const bool interface_layer_enabled = !interface_layer.empty() &&
                (interface_layer.layer->layer_type == SupporLayerType::BottomInterface ? bottom_interfaces : top_interfaces);
            extrude_interface(interface_layer,      interface_layer_enabled ? InterfaceLayerType::Interface : InterfaceLayerType::InterfaceAsBase);
            if (interface_layer_enabled && !interface_layer.polygons_to_extrude().empty() && interface_layer.extrusions.empty()) {
                BOOST_LOG_TRIVIAL(debug) << "generate_support_toolpaths: interface_layer produced 0 extrusions at print_z="
                    << support_layer.print_z << " (area=" << unscale<double>(unscale<double>(area(interface_layer.polygons_to_extrude())))
                    << " mm^2, reason=no_extrusions_generated)";
            }
            // Base interface layers under soluble interfaces
            if ( ! base_interface_layer.empty() && ! base_interface_layer.polygons_to_extrude().empty()) {
                Fill *filler = filler_base_interface.get();
                //FIXME Bottom interfaces are extruded with the briding flow. Some bridging layers have its height slightly reduced, therefore
                // the bridging flow does not quite apply. Reduce the flow to area of an ellipse? (A = pi * a * b)
                assert(! base_interface_layer.layer->bridging);
                Flow interface_flow = support_params.support_material_flow.with_height(float(base_interface_layer.layer->height));
                filler->angle   = support_interface_angle;
                filler->spacing = support_params.support_material_interface_flow.spacing();
                filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / base_interface_density));
                fill_expolygons_generate_paths(
                    // Destination
                    base_interface_layer.extrusions,
                    //base_layer_interface.extrusions,
                    // Regions to fill
                    union_safety_offset_ex(base_interface_layer.polygons_to_extrude()),
                    // Filler and its parameters
                    filler, float(base_interface_density),
                    // Extrusion parameters
                    ExtrusionRole::erSupportMaterial, interface_flow);
            }

            // Base support or flange.
            if (! base_layer.empty() && ! base_layer.polygons_to_extrude().empty()) {
                // Optional minimum support area filter for non-organic supports (organic filters in TreeSupport3D).
                if (support_params.min_support_area > 0.0 && support_params.support_style != SupportMaterialStyle::smsTreeOrganic) {
                    const double min_area_scaled = scaled<double>(scaled<double>(support_params.min_support_area));
                    Polygons filtered;
                    filtered.reserve(base_layer.polygons_to_extrude().size());
                    for (const Polygon &p : base_layer.polygons_to_extrude())
                        if (std::abs(p.area()) >= min_area_scaled)
                            filtered.push_back(p);
                    base_layer.set_polygons_to_extrude(std::move(filtered));
                }
            }
            if (! base_layer.empty() && ! base_layer.polygons_to_extrude().empty()) {
                auto extrude_base_polys = [&](ExtrusionEntitiesPtr &dst_extrusions,
                                              const Polygons &polys_in,
                                              const PrintObjectConfig &eff_cfg,
                                              const SupportParameters &eff_sp,
                                              const std::vector<float> &eff_angles,
                                              Fill *eff_filler_support,
                                              Fill *eff_filler_support_y,
                                              Fill *eff_filler_first_layer) {
                    if (polys_in.empty())
                        return;
                    std::unique_ptr<Fill> local_filler_sup;
                    std::unique_ptr<Fill> local_filler_sup_y;
                    std::unique_ptr<Fill> local_filler_first;
                    if (!eff_filler_support) {
                        local_filler_sup = std::unique_ptr<Fill>(Fill::new_from_type(eff_sp.base_fill_pattern));
                        local_filler_sup->set_bounding_box(bbox_object);
                        eff_filler_support = local_filler_sup.get();
                    }
                    if (!eff_filler_support_y && eff_sp.has_custom_spacing_y && eff_sp.base_fill_pattern == ipSupportBase && eff_sp.support_density_y > 0.95) {
                        local_filler_sup_y = std::unique_ptr<Fill>(Fill::new_from_type(ipRectilinear));
                        local_filler_sup_y->set_bounding_box(bbox_object);
                        eff_filler_support_y = local_filler_sup_y.get();
                    }
                    const bool use_y_axis_spacing = eff_sp.has_custom_spacing_y && eff_angles.size() > 1 && (support_layer_id % eff_angles.size()) == 1;
                    Fill *filler = (use_y_axis_spacing && eff_filler_support_y) ? eff_filler_support_y : eff_filler_support;
                    filler->angle = eff_angles[support_layer_id % eff_angles.size()];
                    assert(! base_layer.layer->bridging);
                    auto flow = eff_sp.support_material_flow.with_height(float(base_layer.layer->height));
                    filler->spacing = eff_sp.support_material_flow.spacing();
                    float density = float(use_y_axis_spacing ? eff_sp.support_density_y : eff_sp.support_density);
                    filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / density));
                    bool sheath = eff_sp.with_sheath;
                    bool no_sort = false;
                    bool done = false;
                    const bool is_belt_printer = std::abs(slicing_params.belt_floor_shear_factor) > EPSILON;
                    bool is_dense_base = false;
                    if (! is_belt_printer && base_layer.layer->bottom_z < EPSILON) {
                        if (!eff_filler_first_layer) {
                            local_filler_first = std::unique_ptr<Fill>(Fill::new_from_type(fill_type_first_layer));
                            local_filler_first->set_bounding_box(bbox_object);
                            eff_filler_first_layer = local_filler_first.get();
                        }
                        filler = eff_filler_first_layer;
                        filler->angle = Geometry::deg2rad(float(eff_cfg.support_angle.value + 90.));
                        density = float(eff_cfg.raft_first_layer_density.value * 0.01);
                        flow = eff_sp.first_layer_flow;
                        filler->spacing = flow.spacing();
                        filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / density));
                        sheath  = true;
                        no_sort = true;
                        is_dense_base = true;
                    } else if (! is_belt_printer && eff_sp.support_base_thickness > EPSILON &&
                               base_layer.layer->print_z <= eff_sp.support_base_thickness + EPSILON) {
                        if (!eff_filler_first_layer) {
                            local_filler_first = std::unique_ptr<Fill>(Fill::new_from_type(fill_type_first_layer));
                            local_filler_first->set_bounding_box(bbox_object);
                            eff_filler_first_layer = local_filler_first.get();
                        }
                        filler = eff_filler_first_layer;
                        filler->angle = (support_layer_id & 1) ? eff_sp.base_angle : eff_sp.interface_angle;
                        density = float(eff_cfg.raft_first_layer_density.value * 0.01);
                        filler->spacing = flow.spacing();
                        filler->link_max_length = coord_t(scale_(filler->spacing * link_max_length_factor / density));
                        sheath  = true;
                        no_sort = true;
                        is_dense_base = true;
                    } else if (eff_sp.support_style == SupportMaterialStyle::smsTreeOrganic &&
                               (eff_cfg.support_base_pattern == smpNone || eff_cfg.support_base_pattern == smpDefault)) {
                        tree_supports_generate_paths(dst_extrusions, polys_in, flow, eff_sp);
                        done = true;
                    }
                    if (! done && ! is_dense_base && layer_bridge_polys != nullptr && eff_sp.bridge.override_enabled) {
                        Polygons in_bridge = intersection(polys_in, *layer_bridge_polys);
                        if (! in_bridge.empty()) {
                            Polygons out_bridge = diff(polys_in, *layer_bridge_polys);
                            if (! out_bridge.empty())
                                fill_expolygons_with_sheath_generate_paths(
                                    dst_extrusions,
                                    out_bridge,
                                    filler, density,
                                    ExtrusionRole::erSupportMaterial, flow,
                                    eff_sp, sheath, no_sort);
                            fill_bridge_base_paths(
                                dst_extrusions,
                                in_bridge,
                                support_layer_id,
                                support_layer.print_z,
                                bbox_object,
                                eff_angles,
                                flow,
                                eff_sp,
                                link_max_length_factor,
                                sheath,
                                no_sort);
                            done = true;
                        }
                    }
                    if (! done)
                        fill_expolygons_with_sheath_generate_paths(
                            dst_extrusions,
                            polys_in,
                            filler, density,
                            ExtrusionRole::erSupportMaterial, flow,
                            eff_sp, sheath, no_sort);
                };

                if (layer_island_masks == nullptr) {
                    extrude_base_polys(
                        base_layer.extrusions,
                        base_layer.polygons_to_extrude(),
                        config,
                        support_params,
                        angles,
                        filler_support.get(),
                        filler_support_y ? filler_support_y.get() : nullptr,
                        filler_first_layer);
                } else {
                    Polygons remaining = base_layer.polygons_to_extrude();
                    for (const auto &[ov_id, mask] : *layer_island_masks) {
                        if (remaining.empty())
                            break;
                        Polygons part = intersection(remaining, mask);
                        if (part.empty())
                            continue;
                        remaining = diff(remaining, part);
                        const SupportParameters &isl_sp  = island_support_params.at(ov_id);
                        const PrintObjectConfig &isl_cfg = *island_configs.at(ov_id);
                        std::vector<float> isl_angles { isl_sp.base_angle };
                        if (isl_cfg.support_base_pattern == smpRectilinearGrid)
                            isl_angles.push_back(isl_sp.interface_angle);
                        auto *isl_col = new ExtrusionEntityCollection();
                        isl_col->support_island_id = ov_id;
                        extrude_base_polys(isl_col->entities, part, isl_cfg, isl_sp, isl_angles, nullptr, nullptr, nullptr);
                        if (!isl_col->entities.empty())
                            base_layer.extrusions.push_back(isl_col);
                        else
                            delete isl_col;
                    }
                    if (!remaining.empty()) {
                        extrude_base_polys(
                            base_layer.extrusions,
                            remaining,
                            config,
                            support_params,
                            angles,
                            filler_support.get(),
                            filler_support_y ? filler_support_y.get() : nullptr,
                            filler_first_layer);
                    }
                }
            }

            // Merge base_interface_layers to base_layers to avoid unneccessary retractions
            if (! base_layer.empty() && ! base_interface_layer.empty() && ! base_layer.polygons_to_extrude().empty() && ! base_interface_layer.polygons_to_extrude().empty() &&
                base_layer.could_merge(base_interface_layer))
                base_layer.merge(std::move(base_interface_layer));

            layer_cache.add_nonempty_and_sort();

            // Collect the support areas with this print_z into islands, as there is no need
            // for retraction over these islands.
            Polygons polys;
            // Collect the extrusions, sorted by the bottom extrusion height.
            for (LayerCacheItem &layer_cache_item : layer_cache.nonempty) {
                // Collect islands to polys.
                layer_cache_item.layer_extruded->polygons_append(polys);
                // The print_z of the top contact surfaces and bottom_z of the bottom contact surfaces are "free"
                // in a sense that they are not synchronized with other support layers. As the top and bottom contact surfaces
                // are inflated to achieve a better anchoring, it may happen, that these surfaces will at least partially
                // overlap in Z with another support layers, leading to over-extrusion.
                // Mitigate the over-extrusion by modulating the extrusion rate over these regions.
                // The print head will follow the same print_z, but the layer thickness will be reduced
                // where it overlaps with another support layer.
                //FIXME When printing a briging path, what is an equivalent height of the squished extrudate of the same width?
                // Collect overlapping top/bottom surfaces.
                layer_cache_item.overlapping.reserve(20);
                coordf_t bottom_z = layer_cache_item.layer_extruded->layer->bottom_print_z() + EPSILON;
                auto add_overlapping = [&layer_cache_item, bottom_z](const SupportGeneratorLayersPtr &layers, size_t idx_top) {
                    for (int i = int(idx_top) - 1; i >= 0 && layers[i]->print_z > bottom_z; -- i)
                        layer_cache_item.overlapping.push_back(layers[i]);
                };
                add_overlapping(top_contacts, idx_layer_top_contact);
                if (layer_cache_item.layer_extruded->layer->layer_type == SupporLayerType::BottomContact) {
                    // Bottom contact layer may overlap with a base layer, which may be changed to interface layer.
                    add_overlapping(intermediate_layers,   idx_layer_intermediate);
                    add_overlapping(interface_layers,      idx_layer_interface);
                    add_overlapping(base_interface_layers, idx_layer_base_interface);
                }
                // Order the layers by lexicographically by an increasing print_z and a decreasing layer height.
                std::stable_sort(layer_cache_item.overlapping.begin(), layer_cache_item.overlapping.end(), [](auto *l1, auto *l2) { return *l1 < *l2; });
            }
            assert(support_layer.support_islands.empty());
            if (! polys.empty()) {
                support_layer.support_islands = union_ex(polys);
                // support_layer.support_islands_bboxes.reserve(support_layer.support_islands.size());
                // for (const ExPolygon &expoly : support_layer.support_islands)
                //     support_layer.support_islands_bboxes.emplace_back(get_extents(expoly).inflated(SCALED_EPSILON));
            }
        } // for each support_layer_id
    });

    // Now modulate the support layer height in parallel.
    tbb::parallel_for(tbb::blocked_range<size_t>(n_raft_layers, support_layers.size()),
        [&support_layers, &layer_caches, &support_params, &bbox_object]
            (const tbb::blocked_range<size_t>& range) {
        for (size_t support_layer_id = range.begin(); support_layer_id < range.end(); ++ support_layer_id) {
            SupportLayer &support_layer = *support_layers[support_layer_id];
            LayerCache   &layer_cache   = layer_caches[support_layer_id];
            // For all extrusion types at this print_z, ordered by decreasing layer height:
            for (LayerCacheItem &layer_cache_item : layer_cache.nonempty) {
                // Trim the extrusion height from the bottom by the overlapping layers.
                modulate_extrusion_by_overlapping_layers(layer_cache_item.layer_extruded->extrusions, *layer_cache_item.layer_extruded->layer, layer_cache_item.overlapping);
                support_layer.support_fills.append(std::move(layer_cache_item.layer_extruded->extrusions));
            }

            // Orca: Generate iron toolpath for contact layer
            if (!layer_cache.polys_to_iron.empty()) {
                auto f = std::unique_ptr<Fill>(Fill::new_from_type(support_params.ironing_pattern));
                f->set_bounding_box(bbox_object);
                f->layer_id        = support_layer.id();
                f->z               = support_layer.print_z;
                f->overlap         = 0;
                f->angle           = layer_cache.ironing_angle;
                f->spacing         = support_params.ironing_spacing;
                f->link_max_length = (coord_t) scale_(3. * f->spacing);

                ExPolygons polys_to_iron = union_safety_offset_ex(layer_cache.polys_to_iron);
                layer_cache.polys_to_iron.clear();

                // Find the layer above that directly overlaps current layer, clip the overlapped part
                if (support_layer_id < support_layers.size() - 1) {
                    const auto& upper_layer = support_layers[support_layer_id + 1];
                    if (!upper_layer->support_islands.empty() && upper_layer->bottom_z() <= support_layer.print_z + EPSILON) {
                        polys_to_iron = diff_ex(polys_to_iron, upper_layer->support_islands);
                    }
                }

                fill_expolygons_generate_paths(
                    // Destination
                    support_layer.support_fills.entities,
                    // Regions to fill
                    std::move(polys_to_iron),
                    // Filler and its parameters
                    f.get(), 1.f,
                    // Extrusion parameters
                    ExtrusionRole::erIroning, support_params.ironing_flow);
            }
        }
    });

#ifndef NDEBUG
    struct Test {
        static bool verify_nonempty(const ExtrusionEntityCollection *collection) {
            for (const ExtrusionEntity *ee : collection->entities) {
                if (const ExtrusionPath *path = dynamic_cast<const ExtrusionPath*>(ee))
                    assert(! path->empty());
                else if (const ExtrusionMultiPath *multipath = dynamic_cast<const ExtrusionMultiPath*>(ee))
                    assert(! multipath->empty());
                else if (const ExtrusionEntityCollection *eecol = dynamic_cast<const ExtrusionEntityCollection*>(ee)) {
                    assert(! eecol->empty());
                    return verify_nonempty(eecol);
                } else
                    assert(false);
            }
            return true;
        }
    };
    for (const SupportLayer *support_layer : support_layers)
        assert(Test::verify_nonempty(&support_layer->support_fills));
#endif // NDEBUG
}

/*
void PrintObjectSupportMaterial::clip_by_pillars(
    const PrintObject   &object,
    LayersPtr           &bottom_contacts,
    LayersPtr           &top_contacts,
    LayersPtr           &intermediate_contacts);

{
    // this prevents supplying an empty point set to BoundingBox constructor
    if (top_contacts.empty())
        return;

    coord_t pillar_size    = scale_(PILLAR_SIZE);
    coord_t pillar_spacing = scale_(PILLAR_SPACING);

    // A regular grid of pillars, filling the 2D bounding box.
    Polygons grid;
    {
        // Rectangle with a side of 2.5x2.5mm.
        Polygon pillar;
        pillar.points.push_back(Point(0, 0));
        pillar.points.push_back(Point(pillar_size, 0));
        pillar.points.push_back(Point(pillar_size, pillar_size));
        pillar.points.push_back(Point(0, pillar_size));

        // 2D bounding box of the projection of all contact polygons.
        BoundingBox bbox;
        for (LayersPtr::const_iterator it = top_contacts.begin(); it != top_contacts.end(); ++ it)
            bbox.merge(get_extents((*it)->polygons));
        grid.reserve(size_t(ceil(bb.size()(0) / pillar_spacing)) * size_t(ceil(bb.size()(1) / pillar_spacing)));
        for (coord_t x = bb.min(0); x <= bb.max(0) - pillar_size; x += pillar_spacing) {
            for (coord_t y = bb.min(1); y <= bb.max(1) - pillar_size; y += pillar_spacing) {
                grid.push_back(pillar);
                for (size_t i = 0; i < pillar.points.size(); ++ i)
                    grid.back().points[i].translate(Point(x, y));
            }
        }
    }

    // add pillars to every layer
    for my $i (0..n_support_z) {
        $shape->[$i] = [ @$grid ];
    }

    // build capitals
    for my $i (0..n_support_z) {
        my $z = $support_z->[$i];

        my $capitals = intersection(
            $grid,
            $contact->{$z} // [],
        );

        // work on one pillar at time (if any) to prevent the capitals from being merged
        // but store the contact area supported by the capital because we need to make
        // sure nothing is left
        my $contact_supported_by_capitals = [];
        foreach my $capital (@$capitals) {
            // enlarge capital tops
            $capital = offset([$capital], +($pillar_spacing - $pillar_size)/2);
            push @$contact_supported_by_capitals, @$capital;

            for (my $j = $i-1; $j >= 0; $j--) {
                my $jz = $support_z->[$j];
                $capital = offset($capital, -$self->interface_flow->scaled_width/2);
                last if !@$capitals;
                push @{ $shape->[$j] }, @$capital;
            }
        }

        // Capitals will not generally cover the whole contact area because there will be
        // remainders. For now we handle this situation by projecting such unsupported
        // areas to the ground, just like we would do with a normal support.
        my $contact_not_supported_by_capitals = diff(
            $contact->{$z} // [],
            $contact_supported_by_capitals,
        );
        if (@$contact_not_supported_by_capitals) {
            for (my $j = $i-1; $j >= 0; $j--) {
                push @{ $shape->[$j] }, @$contact_not_supported_by_capitals;
            }
        }
    }
}

sub clip_with_shape {
    my ($self, $support, $shape) = @_;

    foreach my $i (keys %$support) {
        // don't clip bottom layer with shape so that we
        // can generate a continuous base flange
        // also don't clip raft layers
        next if $i == 0;
        next if $i < $self->object_config->raft_layers;
        $support->{$i} = intersection(
            $support->{$i},
            $shape->[$i],
        );
    }
}
*/

Vec2d build_plate_tilt_slope(const PrintConfig &print_config)
{
    auto slope = [](double tilt_deg) { return std::tan(Geometry::deg2rad(std::clamp(tilt_deg, -89., 89.))); };
    return { slope(print_config.build_plate_tilt_y.value), slope(print_config.build_plate_tilt_x.value) };
}

} // namespace Slic3r
