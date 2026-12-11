#include "SupportPreset.hpp"

#include "../Config.hpp"

#include <algorithm>
#include <cstring>

namespace Slic3r {

namespace {

bool floats_option_has_positive(const ConfigOption *opt)
{
    if (const auto *fn = dynamic_cast<const ConfigOptionFloatsNullable *>(opt)) {
        for (size_t i = 0; i < fn->size(); ++i)
            if (!fn->is_nil(i) && fn->get_at(i) > 0.0)
                return true;
    } else if (const auto *f = dynamic_cast<const ConfigOptionFloats *>(opt)) {
        for (double v : f->values)
            if (v > 0.0)
                return true;
    } else if (const auto *s = dynamic_cast<const ConfigOptionFloat *>(opt)) {
        return s->value > 0.0;
    }
    return false;
}

std::unique_ptr<ConfigOptionFloatsNullable> extract_floats_nullable(const ConfigOption *opt)
{
    auto out = std::make_unique<ConfigOptionFloatsNullable>();
    if (const auto *fn = dynamic_cast<const ConfigOptionFloatsNullable *>(opt)) {
        out->values = fn->values;
        return out;
    }
    if (const auto *f = dynamic_cast<const ConfigOptionFloats *>(opt)) {
        out->values = f->values;
        return out;
    }
    if (const auto *s = dynamic_cast<const ConfigOptionFloat *>(opt)) {
        out->values = { s->value };
        return out;
    }
    return nullptr;
}

bool starts_with(const std::string &s, const char *prefix)
{
    const size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

bool is_support_geometry_key(const std::string &key)
{
    if (key == "enable_support" ||
        key == "support_vertical_stability" ||
        starts_with(key, "support_stability_") ||
        key == "support_process_preset" ||
        key == "support_process_preset_scope" ||
        key == "support_acceleration" ||
        key == "support_interface_acceleration" ||
        key == "support_jerk" ||
        key == "support_max_volumetric_speed" ||
        key == "dont_slow_down_support")
        return false;

    return starts_with(key, "support_") ||
           starts_with(key, "tree_support_") ||
           starts_with(key, "raft_");
}

} // namespace

std::vector<std::string> support_preset_keys_for_scope(const DynamicPrintConfig &src_preset, SupportPresetScope scope)
{
    std::vector<std::string> keys = {
        "support_speed",
        "support_interface_speed",
        "small_support_perimeter_speed",
        "small_support_perimeter_threshold",
        "support_line_width",
        "support_flow_ratio",
        "independent_support_layer_height",
    };
    if (scope == SupportPresetScope::FullSupport) {
        for (const std::string &k : src_preset.keys()) {
            if (is_support_geometry_key(k) &&
                std::find(keys.begin(), keys.end(), k) == keys.end())
                keys.push_back(k);
        }
    }
    return keys;
}

void apply_support_preset_to_config(DynamicPrintConfig       &dst,
                                    const DynamicPrintConfig &src_preset,
                                    SupportPresetScope        scope,
                                    const std::string        &preset_name)
{
    // 1. Copy direct speed/width/flow keys (and support geometry keys if FullSupport)
    for (const std::string &key : support_preset_keys_for_scope(src_preset, scope)) {
        if (const ConfigOption *opt = src_preset.option(key))
            dst.set_key_value(key, opt->clone());
    }

    // 2. Decoupled support acceleration:
    //    Use src_preset.support_acceleration if > 0, else fall back to src_preset.default_acceleration
    //    so pairing a calibrated slow model preset with a fast stock preset automatically unlocks
    //    fast support acceleration without altering dst.default_acceleration!
    const ConfigOption *src_sup_accel = src_preset.option("support_acceleration");
    const ConfigOption *src_def_accel = src_preset.option("default_acceleration");
    if (floats_option_has_positive(src_sup_accel)) {
        if (auto opt = extract_floats_nullable(src_sup_accel))
            dst.set_key_value("support_acceleration", opt.release());
    } else if (floats_option_has_positive(src_def_accel)) {
        if (auto opt = extract_floats_nullable(src_def_accel))
            dst.set_key_value("support_acceleration", opt.release());
    }

    // 3. Support interface acceleration:
    //    Use src_preset.support_interface_acceleration if > 0, else src_preset.default_acceleration.
    const ConfigOption *src_iface_accel = src_preset.option("support_interface_acceleration");
    if (floats_option_has_positive(src_iface_accel)) {
        if (auto opt = extract_floats_nullable(src_iface_accel))
            dst.set_key_value("support_interface_acceleration", opt.release());
    } else if (floats_option_has_positive(src_def_accel)) {
        if (auto opt = extract_floats_nullable(src_def_accel))
            dst.set_key_value("support_interface_acceleration", opt.release());
    }

    // 4. Support jerk:
    //    Use src_preset.support_jerk if > 0, else src_preset.default_jerk.
    const ConfigOption *src_sup_jerk = src_preset.option("support_jerk");
    const ConfigOption *src_def_jerk = src_preset.option("default_jerk");
    if (floats_option_has_positive(src_sup_jerk)) {
        if (auto opt = extract_floats_nullable(src_sup_jerk))
            dst.set_key_value("support_jerk", opt.release());
    } else if (floats_option_has_positive(src_def_jerk)) {
        if (auto opt = extract_floats_nullable(src_def_jerk))
            dst.set_key_value("support_jerk", opt.release());
    }

    // 5. Carry over optional MVS / cooling bypass if the chosen support preset explicitly specifies them.
    if (const auto *src_mvs = src_preset.option<ConfigOptionFloat>("support_max_volumetric_speed")) {
        if (src_mvs->value > 0.0)
            dst.set_key_value("support_max_volumetric_speed", src_mvs->clone());
    }
    if (const auto *src_noslow = src_preset.option<ConfigOptionBool>("dont_slow_down_support")) {
        if (src_noslow->value)
            dst.set_key_value("dont_slow_down_support", src_noslow->clone());
    }

    dst.set_key_value("support_process_preset", new ConfigOptionString(preset_name));
    dst.set_key_value("support_process_preset_scope", new ConfigOptionEnum<SupportPresetScope>(scope));
}

void reset_support_preset_on_config(DynamicPrintConfig &dst)
{
    dst.set_key_value("support_process_preset", new ConfigOptionString(""));
    dst.set_key_value("support_acceleration", new ConfigOptionFloatsNullable{ 0.0 });
    dst.set_key_value("support_interface_acceleration", new ConfigOptionFloatsNullable{ 0.0 });
    dst.set_key_value("support_jerk", new ConfigOptionFloatsNullable{ 0.0 });
    dst.set_key_value("support_max_volumetric_speed", new ConfigOptionFloat(0.0));
    dst.set_key_value("dont_slow_down_support", new ConfigOptionBool(false));
}

const std::vector<std::string>& support_island_overridable_keys()
{
    static const std::vector<std::string> keys = {
        "support_base_pattern",
        "support_base_pattern_spacing",
        "support_base_xy_spacing_y",
        "support_interface_pattern",
        "support_interface_spacing",
        "support_bottom_interface_spacing",
        "support_speed",
        "support_interface_speed",
        "small_support_perimeter_speed",
        "small_support_perimeter_threshold",
        "support_line_width",
        "support_flow_ratio",
        "support_acceleration",
        "support_jerk",
        "support_bridge_override",
        "support_bridge_pattern",
        "support_bridge_line_spacing",
        "support_bridge_zigzag_amplitude",
        "support_bridge_interface_spacing",
    };
    return keys;
}

const std::vector<std::string>& support_island_geometry_keys()
{
    static const std::vector<std::string> keys = {
        "support_type",
        "support_style",
        "support_on_build_plate_only",
        "support_threshold_angle",
        "support_object_xy_distance",
        "support_object_first_layer_gap",
        "support_xy_distance_overhang",
        "support_top_z_distance",
        "support_bottom_z_distance",
        "support_interface_top_layers",
        "support_interface_bottom_layers",
        "support_expansion",
        "support_base_thickness",
        "support_interface_skip_height",
        "support_min_roof_area",
        "support_min_area",
        "support_bottom_offset",
        "support_interface_smoothing",
        "support_bridge_rib_spacing",
        "support_bridge_rib_width",
        "support_bridge_rib_min_span",
        "tree_support_branch_angle",
        "tree_support_branch_angle_organic",
        "tree_support_angle_slow",
        "tree_support_branch_distance",
        "tree_support_branch_distance_organic",
        "tree_support_top_rate",
        "tree_support_tip_diameter",
        "tree_support_branch_diameter",
        "tree_support_branch_diameter_organic",
        "tree_support_branch_diameter_angle",
        "tree_support_wall_count",
        "tree_support_auto_brim",
        "tree_support_brim_width",
        "tree_support_with_infill",
        "tree_support_branch_split_ratio",
        "tree_support_collision_extra_gap",
        "tree_support_smoothing_factor",
        "tree_support_bp_diameter",
        "tree_support_min_height_to_model",
        "tree_support_max_diameter_increase_to_model",
    };
    return keys;
}

const std::vector<std::string>& support_affecting_keys()
{
    static const std::vector<std::string> keys = []() {
        std::vector<std::string> out = {
            "enable_support",
            "support_angle",
            "support_threshold_overlap",
            "support_critical_regions_only",
            "support_remove_small_overhang",
            "support_interface_loop_pattern",
            "support_interface_not_for_body",
            "support_filament",
            "support_interface_filament",
            "support_ironing",
            "support_ironing_pattern",
            "support_ironing_flow",
            "support_ironing_spacing",
            "bridge_no_support",
            "max_bridge_length",
            "independent_support_layer_height",
            "enforce_support_layers",
            "raft_layers",
            "raft_contact_distance",
            "raft_expansion",
            "raft_first_layer_density",
            "raft_first_layer_expansion",
            "raft_corner_radius",
            "raft_circular",
            "raft_first_layer_relief",
            "raft_first_layer_relief_margin",
            "raft_first_layer_relief_slot_width",
            "raft_contact_style",
            "raft_strut_width",
            "raft_strut_spacing",
            "combine_overlapping_supports",
            "support_process_preset",
            "support_process_preset_scope",
            "support_interface_acceleration",
            "support_max_volumetric_speed",
            "dont_slow_down_support",
            "support_stability_height_ratio",
            "support_stability_buttress_width",
            "support_stability_top_width",
            "support_stability_taper",
            "support_stability_extend",
            "support_stability_thickness",
            "support_stability_standoff",
            "support_stability_inset",
            "support_stability_min_reach",
            "support_stability_base_boost",
            "support_stability_base_boost_height",
            "support_stability_connector_lines",
            "support_stability_connector_spacing",
            "support_stability_connector_width",
            "support_stability_connector_gap",
            "support_stability_connector_interval",
        };
        auto append_unique = [&out](const std::vector<std::string> &src) {
            for (const std::string &k : src)
                if (std::find(out.begin(), out.end(), k) == out.end())
                    out.push_back(k);
        };
        append_unique(support_island_overridable_keys());
        append_unique(support_island_geometry_keys());
        return out;
    }();
    return keys;
}

} // namespace Slic3r
