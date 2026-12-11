#ifndef slic3r_SupportParameters_hpp_
#define slic3r_SupportParameters_hpp_

#include <algorithm>
#include <boost/log/trivial.hpp>
#include <cstddef>
#include <cassert>
#include <math.h>
#include <limits>
#include "../libslic3r.h"
#include "../Flow.hpp"
#include "../Layer.hpp"
#include "../Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Slicing.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Geometry.hpp"

namespace Slic3r {

inline int number_of_support_interface_bottom_layers(const PrintObjectConfig& object_config)
{
    return object_config.support_interface_bottom_layers.value < 0 ?
        object_config.support_interface_top_layers.value :
        object_config.support_interface_bottom_layers.value;
}

struct SupportParameters {
    SupportParameters() = delete;
    SupportParameters(const PrintObject& object) : SupportParameters(object, object.support_config()) {}
    SupportParameters(const PrintObject& object, const PrintObjectConfig& object_config)
    {
        const PrintConfig& print_config = object.print_config();
        const SlicingParameters& slicing_params = object.slicing_parameters();

        this->zero_gap_interface_top = slicing_params.zero_gap_interface_top;
        this->zero_gap_interface_bottom = slicing_params.zero_gap_interface_bottom;
        const bool soluble_interface_non_soluble_base =
            // Interface extruder soluble.
            object_config.support_interface_filament.value > 0 && print_config.filament_soluble.get_at(object_config.support_interface_filament.value - 1) &&
            // Base extruder: Either "print with active extruder" not soluble.
            (object_config.support_filament.value == 0 || ! print_config.filament_soluble.get_at(object_config.support_filament.value - 1));
        const bool non_soluble_base_top = this->zero_gap_interface_top && soluble_interface_non_soluble_base;
        const bool non_soluble_base_bottom = this->zero_gap_interface_bottom && soluble_interface_non_soluble_base;

	    {
	        this->num_top_interface_layers    = std::max(0, object_config.support_interface_top_layers.value);
	        this->num_bottom_interface_layers = std::max(0, number_of_support_interface_bottom_layers(object_config));
	        this->has_top_contacts              = num_top_interface_layers    > 0;
	        this->has_bottom_contacts           = num_bottom_interface_layers > 0;
            // BBS: if support interface and support base do not use the same filament, add a base layer to improve their adhesion
            // Note: support materials (such as Supp.W) can't be used as support base now, so support interface and base are still using different filaments even if
            // support_filament==0
            bool different_support_interface_filament = object_config.support_interface_filament != 0 &&
                                                       object_config.support_interface_filament != object_config.support_filament;
 
            if (non_soluble_base_top) { // ORCA: Try to support soluble dense interfaces with non-soluble dense interfaces.
                this->num_top_base_interface_layers = size_t(std::min(int(num_top_interface_layers) / 2, 2));
            } else {
                // Keep at least one configured layer on the interface filament.
                this->num_top_base_interface_layers = different_support_interface_filament && num_top_interface_layers > 1 ? 1 : 0;
            }

            if (non_soluble_base_bottom) { // ORCA: Try to support soluble dense interfaces with non-soluble dense interfaces.
                this->num_bottom_base_interface_layers = size_t(std::min(int(num_bottom_interface_layers) / 2, 2));
            } else {
                // Keep at least one configured layer on the interface filament.
                this->num_bottom_base_interface_layers = different_support_interface_filament && num_bottom_interface_layers > 1 ? 1 : 0;
            }
	    }
        if (&object_config == &object.support_config()) {
            this->first_layer_flow = Slic3r::support_material_1st_layer_flow(&object, float(slicing_params.first_print_layer_height));
            this->support_material_flow = Slic3r::support_material_flow(&object, float(slicing_params.layer_height));
            this->support_material_interface_flow = Slic3r::support_material_interface_flow(&object, float(slicing_params.layer_height));
        } else {
            const auto &first_w = (print_config.initial_layer_line_width.value > 0) ? print_config.initial_layer_line_width : object_config.support_line_width;
            const float sup_nozzle = float(nozzle_diameter_for_filament(print_config, object_config.support_filament, object.print()->is_BBL_printer()));
            const float iface_nozzle = float(nozzle_diameter_for_filament(print_config, object_config.support_interface_filament, object.print()->is_BBL_printer()));
            this->first_layer_flow = Flow::new_from_config_width(
                frSupportMaterial, (first_w.value > 0) ? first_w : object_config.line_width,
                sup_nozzle, float(slicing_params.first_print_layer_height));
            this->support_material_flow = Flow::new_from_config_width(
                frSupportMaterial, (object_config.support_line_width.value > 0) ? object_config.support_line_width : object_config.line_width,
                sup_nozzle, float(slicing_params.layer_height));
            this->support_material_interface_flow = Flow::new_from_config_width(
                frSupportMaterialInterface, (object_config.support_line_width.value > 0) ? object_config.support_line_width : object_config.line_width,
                iface_nozzle, float(slicing_params.layer_height));
        }
    	this->raft_interface_flow                = support_material_interface_flow;

        this->ironing = object_config.support_ironing;
        this->ironing_flow = support_material_interface_flow.with_height(support_material_interface_flow.height() * 0.01 * object_config.support_ironing_flow.value);
        this->ironing_spacing = std::max(IRONING_SPACING_MIN, object_config.support_ironing_spacing.value);
        this->ironing_pattern = object_config.support_ironing_pattern;

        // Calculate a minimum support layer height as a minimum over all extruders, but not smaller than 10um.
        this->support_layer_height_min = scaled<coord_t>(0.01);
        for (auto lh : print_config.min_layer_height.values)
            this->support_layer_height_min = std::min(this->support_layer_height_min, std::max(0.01, lh));
        for (auto layer : object.layers())
            this->support_layer_height_min = std::min(this->support_layer_height_min, std::max(0.01, layer->height));
        
        if (this->num_top_interface_layers == 0 && this->num_bottom_interface_layers == 0) {
            // No interface layers allowed, print everything with the base support pattern.
            this->support_material_interface_flow = this->support_material_flow;
        }
        
        // Evaluate the XY gap between the object outer perimeters and the support structures.
        // Evaluate the XY gap between the object outer perimeters and the support structures.
        coordf_t external_perimeter_width = 0.;
        coordf_t bridge_flow_ratio = 0;
        for (size_t region_id = 0; region_id < object.num_printing_regions(); ++ region_id) {
            const PrintRegion &region = object.printing_region(region_id);
            external_perimeter_width = std::max(external_perimeter_width, coordf_t(region.flow(object, frExternalPerimeter, slicing_params.layer_height).width()));
            bridge_flow_ratio += region.config().bridge_flow;
        }
        this->gap_xy = object_config.support_object_xy_distance.value;
        this->gap_xy_first_layer = object_config.support_object_first_layer_gap.value;
        bridge_flow_ratio /= object.num_printing_regions();

        this->support_material_bottom_interface_flow = this->zero_gap_interface_bottom || !object_config.thick_bridges ?
            this->support_material_interface_flow.with_flow_ratio(bridge_flow_ratio) :
            Flow::bridging_flow(bridge_flow_ratio * this->support_material_interface_flow.nozzle_diameter(), this->support_material_interface_flow.nozzle_diameter());
        
        this->can_merge_support_regions = object_config.support_filament.value == object_config.support_interface_filament.value;
        if (!this->can_merge_support_regions && (object_config.support_filament.value == 0 || object_config.support_interface_filament.value == 0)) {
            // One of the support extruders is of "don't care" type.
            auto object_extruders = object.object_extruders();
            if (object_extruders.size() == 1 &&
                *object_extruders.begin() == std::max<unsigned int>(object_config.support_filament.value, object_config.support_interface_filament.value))
                // Object is printed with the same extruder as the support.
                this->can_merge_support_regions = true;
        }


        this->base_angle = Geometry::deg2rad(float(object_config.support_angle.value));
        this->interface_angle = Geometry::deg2rad(float(object_config.support_angle.value + 90.));
        // ORCA: split top/bottom interface spacing and density, and force solid top when ironing.
        this->top_interface_spacing = (this->ironing ? 0 : object_config.support_interface_spacing.value) + this->support_material_interface_flow.spacing();
        this->top_interface_density = std::min(1., this->support_material_interface_flow.spacing() / this->top_interface_spacing);
        // ORCA: bottom interface spacing/density separated from top settings.
        this->bottom_interface_spacing = object_config.support_bottom_interface_spacing.value + this->support_material_interface_flow.spacing();
        this->bottom_interface_density = std::min(1., this->support_material_interface_flow.spacing() / this->bottom_interface_spacing);
        // ORCA: force solid raft interface when ironing (top spacing).
        double raft_interface_spacing = (this->ironing ? 0 : object_config.support_interface_spacing.value) + this->raft_interface_flow.spacing();
        this->raft_interface_density = std::min(1., this->raft_interface_flow.spacing() / raft_interface_spacing);
        this->support_spacing = object_config.support_base_pattern_spacing.value + this->support_material_flow.spacing();
        this->support_density = std::min(1., this->support_material_flow.spacing() / this->support_spacing);
        if (this->num_top_interface_layers == 0) {
            // No top interface layers allowed; keep unused top interface parameters aligned with base support.
            this->top_interface_spacing = this->support_spacing;
            this->top_interface_density = this->support_density;
        }

        SupportMaterialPattern  support_pattern = object_config.support_base_pattern;
        this->with_sheath = object_config.tree_support_wall_count > 0;
        this->base_fill_pattern =
            support_pattern == smpHoneycomb ? ipHoneycomb :
            this->support_density > 0.95 || this->with_sheath ? ipRectilinear : ipSupportBase;
        this->interface_fill_pattern = (this->top_interface_density > 0.95 ? ipRectilinear : ipSupportBase);
        this->raft_interface_fill_pattern = this->raft_interface_density > 0.95 ? ipRectilinear : ipSupportBase;
        const coordf_t contact_interface_density = this->num_top_interface_layers > 0 ?
            this->top_interface_density : this->bottom_interface_density;
        const bool zero_gap_contact_interface = this->num_top_interface_layers > 0 ?
            this->zero_gap_interface_top : this->zero_gap_interface_bottom;
        if (object_config.support_interface_pattern == smipGrid)
            this->contact_fill_pattern = ipGrid;
        else if (object_config.support_interface_pattern == smipRectilinearInterlaced)
            this->contact_fill_pattern = ipRectilinear;
        else if (object_config.support_interface_pattern == smipSpiralInset)
            this->contact_fill_pattern = ipSpiralInset;
        else
            this->contact_fill_pattern =
            (object_config.support_interface_pattern == smipAuto && zero_gap_contact_interface) ||
            object_config.support_interface_pattern == smipConcentric ?
            ipConcentric :
            (contact_interface_density > 0.95 ? ipRectilinear : ipSupportBase);

        this->raft_angle_1st_layer  = 0.f;
        this->raft_angle_base       = 0.f;
        this->raft_angle_interface  = 0.f;
        if (slicing_params.base_raft_layers > 1) {
            assert(slicing_params.raft_layers() >= 4);
            // There are all raft layer types (1st layer, base, interface & contact layers) available.
            this->raft_angle_1st_layer  = this->interface_angle;
            this->raft_angle_base       = this->base_angle;
            this->raft_angle_interface  = this->interface_angle;
            if ((slicing_params.interface_raft_layers & 1) == 0)
                // Allign the 1st raft interface layer so that the object 1st layer is hatched perpendicularly to the raft contact interface.
                this->raft_angle_interface += float(0.5 * M_PI);
        } else if (slicing_params.base_raft_layers == 1 || slicing_params.interface_raft_layers > 1) {
            assert(slicing_params.raft_layers() == 2 || slicing_params.raft_layers() == 3);
            // 1st layer, interface & contact layers available.
            this->raft_angle_1st_layer  = this->base_angle;
            this->raft_angle_interface  = this->interface_angle + 0.5 * M_PI;
        } else if (slicing_params.interface_raft_layers == 1) {
            // Only the contact raft layer is non-empty, which will be printed as the 1st layer.
            assert(slicing_params.base_raft_layers == 0);
            assert(slicing_params.interface_raft_layers == 1);
            assert(slicing_params.raft_layers() == 1);
            this->raft_angle_1st_layer = float(0.5 * M_PI);
            this->raft_angle_interface = this->raft_angle_1st_layer;
        } else {
            // No raft.
            assert(slicing_params.base_raft_layers == 0);
            assert(slicing_params.interface_raft_layers == 0);
            assert(slicing_params.raft_layers() == 0);
        }

	    const auto     nozzle_diameter = print_config.nozzle_diameter.get_at(object_config.support_interface_filament - 1);
        const coordf_t extrusion_width = object_config.line_width.get_abs_value(nozzle_diameter);
        support_extrusion_width        = object_config.support_line_width.get_abs_value(nozzle_diameter);
        support_extrusion_width        = support_extrusion_width > 0 ? support_extrusion_width : extrusion_width;

        independent_layer_height = object.effective_independent_support_layer_height();

        // force double walls everywhere if wall count is larger than 1        
        tree_branch_diameter_double_wall_area_scaled = object_config.tree_support_wall_count.value > 1  ? 0.1 :
                                                       object_config.tree_support_wall_count.value == 0 ? 0.25 * sqr(scaled<double>(5.0)) * M_PI :
                                                                                                          std::numeric_limits<double>::max();

        support_style = object_config.support_style;
        support_interface_pattern = object_config.support_interface_pattern;
        if (support_style != smsDefault) {
            if ((support_style == smsSnug || support_style == smsGrid) && is_tree(object_config.support_type)) support_style = smsDefault;
            if ((support_style == smsTreeSlim || support_style == smsTreeStrong || support_style == smsTreeHybrid || support_style == smsTreeOrganic) &&
                !is_tree(object_config.support_type))
                support_style = smsDefault;
        }
        if (support_style == smsDefault) {
            if (is_tree(object_config.support_type)) {
                // Orca: use organic as default
                support_style = smsTreeOrganic;
            } else {
                support_style = smsGrid;
            }
        }

        // --- S3: Advanced support tuning ---
        this->support_base_thickness = std::max(0.0, double(object_config.support_base_thickness.value));
        this->has_custom_spacing_y = object_config.support_base_xy_spacing_y.value > 0.0;
        this->support_spacing_y = this->has_custom_spacing_y ?
            (object_config.support_base_xy_spacing_y.value + this->support_material_flow.spacing()) :
            this->support_spacing;
        this->support_density_y = this->has_custom_spacing_y ?
            std::min(1., this->support_material_flow.spacing() / this->support_spacing_y) :
            this->support_density;
        this->tree_support_branch_split_ratio = std::clamp(object_config.tree_support_branch_split_ratio.value * 0.01, 0.1, 3.0);
        this->xy_distance_overhang = object_config.support_xy_distance_overhang.value > 0.0 ?
            double(object_config.support_xy_distance_overhang.value) :
            std::min(this->gap_xy, 0.5 * external_perimeter_width);
        this->interface_skip_height = std::max(0.0, double(object_config.support_interface_skip_height.value));
        this->min_roof_area = std::max(0.0, double(object_config.support_min_roof_area.value));
        this->min_support_area = std::max(0.0, double(object_config.support_min_area.value));
        this->bottom_offset = double(object_config.support_bottom_offset.value);
        this->interface_smoothing_ratio = std::max(0.0, object_config.support_interface_smoothing.value * 0.01);
        this->tree_collision_extra_gap = std::max(0.0, double(object_config.tree_support_collision_extra_gap.value));
        this->tree_smoothing_factor = std::clamp(object_config.tree_support_smoothing_factor.value * 0.01, 0.0, 1.0);

        // --- S4: Bridge-specific support settings ---
        this->bridge.override_enabled  = object_config.support_bridge_override.value;
        this->bridge.pattern           = object_config.support_bridge_pattern.value;
        this->bridge.line_spacing      = std::max(0.0, double(object_config.support_bridge_line_spacing.value));
        this->bridge.zigzag_amplitude  = std::max(0.0, double(object_config.support_bridge_zigzag_amplitude.value));
        this->bridge.interface_spacing = double(object_config.support_bridge_interface_spacing.value);
        this->bridge.rib_spacing       = std::max(0.0, double(object_config.support_bridge_rib_spacing.value));
        this->bridge.rib_width         = std::max(0.0, double(object_config.support_bridge_rib_width.value));
        this->bridge.rib_min_span      = std::max(1.0, double(object_config.support_bridge_rib_min_span.value));
        if (this->bridge.override_enabled) {
            const coordf_t base_gap = this->bridge.line_spacing > EPSILON ?
                this->bridge.line_spacing :
                double(object_config.support_base_pattern_spacing.value);
            this->bridge.resolved_base_spacing = base_gap + this->support_material_flow.spacing();
            this->bridge.resolved_base_density = std::min(1.0, this->support_material_flow.spacing() / this->bridge.resolved_base_spacing);

            if (this->bridge.interface_spacing >= 0.0) {
                this->bridge.resolved_interface_spacing = this->bridge.interface_spacing + this->support_material_interface_flow.spacing();
                this->bridge.resolved_interface_density = std::min(1.0, this->support_material_interface_flow.spacing() / this->bridge.resolved_interface_spacing);
            } else {
                this->bridge.resolved_interface_spacing = this->support_material_interface_flow.spacing() / std::max(EPSILON, this->top_interface_density);
                this->bridge.resolved_interface_density = this->top_interface_density;
            }
            this->bridge.resolved_rib_width = this->bridge.rib_width > EPSILON ?
                this->bridge.rib_width :
                this->support_material_flow.width();
            switch (this->bridge.pattern) {
            case sbpInherit:
                this->bridge.resolved_base_fill_pattern = this->base_fill_pattern;
                break;
            case sbpRectilinear:
            case sbpRectilinearGrid:
            case sbpLines:
                this->bridge.resolved_base_fill_pattern = (this->bridge.resolved_base_density > 0.95 || this->with_sheath) ?
                    ipRectilinear : ipSupportBase;
                break;
            case sbpZigZag:
                this->bridge.resolved_base_fill_pattern = ipSupportBase;
                break;
            }
        }

        // --- S5: Placed vertical stability buttress parameters ---
        this->buttress.height_ratio_pct        = std::clamp(double(object_config.support_stability_height_ratio.value), 5.0, 100.0);
        this->buttress.base_width              = std::clamp(double(object_config.support_stability_buttress_width.value), 0.4, 200.0);
        this->buttress.top_width               = std::clamp(double(object_config.support_stability_top_width.value), 0.0, 100.0);
        this->buttress.taper                   = object_config.support_stability_taper.value;
        this->buttress.extend                  = std::clamp(double(object_config.support_stability_extend.value), 0.0, 50.0);
        this->buttress.thickness               = std::clamp(double(object_config.support_stability_thickness.value), 0.4, 30.0);
        this->buttress.standoff                = std::clamp(double(object_config.support_stability_standoff.value), 0.0, 20.0);
        this->buttress.resolved_standoff       = this->buttress.standoff > EPSILON ? this->buttress.standoff : this->gap_xy;
        this->buttress.inset                   = std::clamp(double(object_config.support_stability_inset.value), 0.0, 10.0);
        this->buttress.min_reach               = std::clamp(double(object_config.support_stability_min_reach.value), 0.4, 20.0);
        this->buttress.base_boost_ratio        = std::clamp(double(object_config.support_stability_base_boost.value), 0.0, 200.0) * 0.01;
        this->buttress.base_boost_height_ratio = std::clamp(double(object_config.support_stability_base_boost_height.value), 0.0, 50.0) * 0.01;
        this->buttress.connector_lines         = std::clamp(object_config.support_stability_connector_lines.value, 0, 3);
        this->buttress.connector_spacing       = std::clamp(double(object_config.support_stability_connector_spacing.value), 0.2, 20.0);
        this->buttress.connector_width         = std::clamp(double(object_config.support_stability_connector_width.value), 0.0, 10.0);
        this->buttress.resolved_connector_width = this->buttress.connector_width > EPSILON ?
            this->buttress.connector_width :
            double(this->support_material_flow.width());
        this->buttress.connector_gap           = std::clamp(double(object_config.support_stability_connector_gap.value), 0.0, 2.0);
        this->buttress.connector_interval      = std::clamp(object_config.support_stability_connector_interval.value, 1, 50);
    }
    // Zero-gap interface flags for top / bottom contact.
    bool                    zero_gap_interface_top;
    bool                    zero_gap_interface_bottom;

    // Is there at least a top contact layer extruded above support base?
    bool                    has_top_contacts;
    // Is there at least a bottom contact layer extruded below support base?
    bool                    has_bottom_contacts;
    // User-configured number of top interface layers, including the contact layer.
    size_t                  num_top_interface_layers;
    // User-configured number of bottom interface layers, including the contact layer.
    size_t                  num_bottom_interface_layers;
    // Number of top base interface layers.
    size_t                  num_top_base_interface_layers;
    // Number of bottom base interface layers.
    size_t                  num_bottom_base_interface_layers;

    bool                    has_contacts() const { return this->has_top_contacts || this->has_bottom_contacts; }
    bool                    has_interfaces() const { return this->num_top_interface_layers + this->num_bottom_interface_layers > 0; }
    bool                    has_base_interfaces() const { return this->num_top_base_interface_layers + this->num_bottom_base_interface_layers > 0; }
    size_t                  num_top_interface_layers_only() const { return this->num_top_interface_layers - this->num_top_base_interface_layers; }
    size_t                  num_bottom_interface_layers_only() const { return this->num_bottom_interface_layers - this->num_bottom_base_interface_layers; }

	// Flow at the 1st print layer.
	Flow 					first_layer_flow;
	// Flow at the support base (neither top, nor bottom interface).
	// Also flow at the raft base with the exception of raft interface and contact layers.
	Flow 					support_material_flow;
	// Flow at the top interface and contact layers.
	Flow 					support_material_interface_flow;
	// Flow at the bottom interfaces and contacts.
	Flow 					support_material_bottom_interface_flow;
	// Flow at raft interface & contact layers.
	Flow    				raft_interface_flow;
    coordf_t support_extrusion_width;
	// Is merging of regions allowed? Could the interface & base support regions be printed with the same extruder?
	bool 					can_merge_support_regions;

    coordf_t 				support_layer_height_min;
//	coordf_t				support_layer_height_max;

    coordf_t	gap_xy;
    coordf_t	gap_xy_first_layer;

    float    				base_angle;
    float    				interface_angle;
    coordf_t 				top_interface_spacing;
    coordf_t 				bottom_interface_spacing;
    coordf_t				support_expansion=0;
    // Density of the top interface and contact layers.
    coordf_t 				top_interface_density;
    // Density of the bottom interface and contact layers.
    coordf_t 				bottom_interface_density;
    // Density of the raft interface and contact layers.
    coordf_t 				raft_interface_density;
    coordf_t 				support_spacing;
    // Density of the base support layers.
    coordf_t 				support_density;
    SupportMaterialStyle    support_style = smsDefault;
    SupportMaterialInterfacePattern support_interface_pattern = smipAuto;

    // Pattern of the sparse infill including sparse raft layers.
    InfillPattern           base_fill_pattern;
    // Pattern of the top / bottom interface and contact layers.
    InfillPattern           interface_fill_pattern;
    // Pattern of the raft interface and contact layers.
    InfillPattern           raft_interface_fill_pattern;
    // Pattern of the contact layers.
    InfillPattern 			contact_fill_pattern;
    // Shall the sparse (base) layers be printed with a single perimeter line (sheath) for robustness?
    bool                    with_sheath;
    // Branches of organic supports with area larger than this threshold will be extruded with double lines.
    double                  tree_branch_diameter_double_wall_area_scaled = 0.25 * sqr(scaled<double>(5.0)) * M_PI;;

    float 					raft_angle_1st_layer;
    float 					raft_angle_base;
    float 					raft_angle_interface;

    // Produce a +/-45deg alternating raft interface angle for a given SupportLayer::interface_id().
    float 					raft_interface_angle(size_t interface_id) const 
    	{ return this->raft_angle_interface + ((interface_id & 1) ? float(- M_PI_4) : float(+ M_PI_4)); }

    // Produce support interface angle for a given SupportLayer::interface_id().
    // Angle will be shifted/rotated based on interface pattern.
    float 					support_interface_angle(size_t interface_id) const 
    	{ 
            float angle;
            
            switch (this->support_interface_pattern) {
                case SupportMaterialInterfacePattern::smipRectilinear:
                    angle = support_style == SupportMaterialStyle::smsSnug ? this->interface_angle - float(M_PI_4) : this->interface_angle;
                    break;
                case SupportMaterialInterfacePattern::smipRectilinearInterlaced:
                    angle = this->interface_angle + ((interface_id & 1) ? float(M_PI_4) : float(-M_PI_4));
                    break;
                case SupportMaterialInterfacePattern::smipGrid:
                    angle = this->base_angle;
                    break;
                default:
                    angle = this->interface_angle;
                    break;
            }

            return angle;
        }
		
    bool independent_layer_height = false;
    const double thresh_big_overhang = Slic3r::sqr(scale_(10));

	bool          ironing;
    Flow          ironing_flow; // Flow at the interface ironing.
    InfillPattern ironing_pattern;
    float         ironing_spacing;

    // --- S3: Advanced support tuning ---
    coordf_t      support_base_thickness          { 0.0 };
    bool          has_custom_spacing_y            { false };
    coordf_t      support_spacing_y               { 0.0 };
    coordf_t      support_density_y               { 0.0 };
    double        tree_support_branch_split_ratio { 1.0 };
    coordf_t      xy_distance_overhang            { 0.0 };
    coordf_t      interface_skip_height           { 0.3 };
    double        min_roof_area                   { 1.0 };
    double        min_support_area                { 0.0 };
    coordf_t      bottom_offset                   { 0.0 };
    double        interface_smoothing_ratio       { 1.0 };
    double        tree_collision_extra_gap        { 0.1 };
    double        tree_smoothing_factor           { 0.5 };

    // --- S4: Bridge-specific support settings ---
    struct BridgeSupportParams {
        bool                 override_enabled           { false };
        SupportBridgePattern pattern                    { sbpInherit };
        coordf_t             line_spacing               { 0.0 };
        coordf_t             zigzag_amplitude           { 0.0 };
        coordf_t             interface_spacing          { -1.0 };
        coordf_t             rib_spacing                { 0.0 };
        coordf_t             rib_width                  { 0.0 };
        coordf_t             rib_min_span               { 15.0 };

        coordf_t             resolved_base_spacing      { 0.0 };
        coordf_t             resolved_base_density      { 0.0 };
        coordf_t             resolved_interface_spacing { 0.0 };
        coordf_t             resolved_interface_density { 0.0 };
        coordf_t             resolved_rib_width         { 0.0 };
        InfillPattern        resolved_base_fill_pattern { ipSupportBase };
    } bridge;

    // --- S5: Placed vertical stability buttress settings ---
    struct ButtressParams {
        double                height_ratio_pct         { 60.0 };
        double                base_width               { 8.0 };
        double                top_width                { 0.0 };
        SupportStabilityTaper taper                    { sstLinear };
        double                extend                   { 0.0 };
        double                thickness                { 1.6 };
        double                standoff                 { 0.0 };
        double                resolved_standoff        { 0.35 };
        double                inset                    { 0.5 };
        double                min_reach                { 1.2 };
        double                base_boost_ratio         { 0.35 };
        double                base_boost_height_ratio  { 0.15 };
        int                   connector_lines          { 1 };
        double                connector_spacing        { 1.5 };
        double                connector_width          { 0.0 };
        double                resolved_connector_width { 0.42 };
        double                connector_gap            { 0.0 };
        int                   connector_interval       { 1 };
    } buttress;
};

} // namespace Slic3r

#endif /* slic3r_SupportParameters_hpp_ */
