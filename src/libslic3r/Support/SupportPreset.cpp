#include "SupportPreset.hpp"

#include "../Config.hpp"
#include "../Model.hpp"
#include "../PresetBundle.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <set>
#include <sstream>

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
    // Explicitly exclude:
    // - master support enable toggle
    // - S5 stability buttress keys (support_vertical_stability, support_stability_*)
    // - support preset reference keys themselves
    // - printer hardware capability flags (not print/support settings)
    // - decoupled dynamics keys handled in SpeedsAndDynamics
    if (key == "enable_support" ||
        key == "support_vertical_stability" ||
        starts_with(key, "support_stability_") ||
        key == "support_process_preset" ||
        key == "support_process_preset_scope" ||
        key == "support_acceleration" ||
        key == "support_interface_acceleration" ||
        key == "support_jerk" ||
        key == "support_max_volumetric_speed" ||
        key == "dont_slow_down_support" ||
        key == "support_cooling_filter" ||
        key == "support_air_filtration" ||
        key == "support_chamber_temp_control" ||
        key == "support_multi_bed_types")
        return false;

    return starts_with(key, "support_") ||
           starts_with(key, "tree_support_") ||
           starts_with(key, "raft_");
}

std::string format_number_compact(double v)
{
    if (!std::isfinite(v))
        return "-";
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << v;
    std::string s = oss.str();
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0')
            s.pop_back();
        if (!s.empty() && s.back() == '.')
            s.pop_back();
    }
    return s;
}

std::string format_option_value(const ConfigOption *opt)
{
    if (!opt)
        return "-";
    if (const auto *b = dynamic_cast<const ConfigOptionBool *>(opt))
        return b->value ? "true" : "false";
    if (const auto *i = dynamic_cast<const ConfigOptionInt *>(opt))
        return std::to_string(i->value);
    if (const auto *fp = dynamic_cast<const ConfigOptionFloatOrPercent *>(opt))
        return format_number_compact(fp->value) + (fp->percent ? "%" : "");
    if (const auto *f = dynamic_cast<const ConfigOptionFloat *>(opt))
        return format_number_compact(f->value);
    if (const auto *fn = dynamic_cast<const ConfigOptionFloatsNullable *>(opt)) {
        if (fn->empty() || fn->is_nil(0))
            return "-";
        return format_number_compact(fn->get_at(0));
    }
    if (const auto *fv = dynamic_cast<const ConfigOptionFloats *>(opt)) {
        if (fv->empty())
            return "-";
        return format_number_compact(fv->get_at(0));
    }
    if (const auto *pp = dynamic_cast<const ConfigOptionPercentsNullable *>(opt)) {
        if (pp->empty() || pp->is_nil(0))
            return "-";
        return format_number_compact(pp->get_at(0)) + "%";
    }
    if (const auto *fpv = dynamic_cast<const ConfigOptionFloatsOrPercents *>(opt)) {
        if (fpv->empty())
            return "-";
        const auto &v = fpv->values.front();
        return format_number_compact(v.value) + (v.percent ? "%" : "");
    }
    return opt->serialize();
}

} // namespace

const std::vector<std::string>& support_preset_override_keys(SupportPresetScope scope)
{
    static const std::vector<std::string> speeds_keys = {
        "support_speed",
        "support_interface_speed",
        "small_support_perimeter_speed",
        "small_support_perimeter_threshold",
        "support_line_width",
        "support_flow_ratio",
        "support_acceleration",
        "support_interface_acceleration",
        "support_jerk",
        "support_max_volumetric_speed",
        "dont_slow_down_support",
        "independent_support_layer_height",
    };

    if (scope == SupportPresetScope::SpeedsAndDynamics)
        return speeds_keys;

    static const std::vector<std::string> full_keys = []() {
        std::vector<std::string> out = speeds_keys;
        // Include all PrintObjectConfig + PrintConfig support/tree_support/raft geometry keys
        // (including S3 and S4 keys) while strictly excluding S5 support_stability_* and hardware flags.
        const PrintObjectConfig default_obj_cfg;
        for (const std::string &k : default_obj_cfg.keys()) {
            if (is_support_geometry_key(k) &&
                std::find(out.begin(), out.end(), k) == out.end())
                out.push_back(k);
        }
        const PrintConfig default_print_cfg;
        for (const std::string &k : default_print_cfg.keys()) {
            if (is_support_geometry_key(k) &&
                std::find(out.begin(), out.end(), k) == out.end())
                out.push_back(k);
        }
        return out;
    }();
    return full_keys;
}

DynamicPrintConfig resolve_support_process_overlay(
    const DynamicPrintConfig & /*base*/,
    const DynamicPrintConfig *preset_cfg,
    SupportPresetScope        scope)
{
    DynamicPrintConfig overlay;
    if (preset_cfg == nullptr)
        return overlay;

    // 1. Copy direct speed/width/flow/geometry keys allowed by `scope`.
    for (const std::string &key : support_preset_override_keys(scope)) {
        if (key == "support_acceleration" ||
            key == "support_interface_acceleration" ||
            key == "support_jerk" ||
            key == "support_max_volumetric_speed" ||
            key == "dont_slow_down_support")
            continue;
        if (const ConfigOption *opt = preset_cfg->option(key))
            overlay.set_key_value(key, opt->clone());
    }

    // 2. Decoupled support acceleration:
    //    Use preset's support_acceleration if > 0, else map preset's default_acceleration -> support_acceleration.
    const ConfigOption *src_sup_accel = preset_cfg->option("support_acceleration");
    const ConfigOption *src_def_accel = preset_cfg->option("default_acceleration");
    if (floats_option_has_positive(src_sup_accel)) {
        if (auto opt = extract_floats_nullable(src_sup_accel))
            overlay.set_key_value("support_acceleration", opt.release());
    } else if (floats_option_has_positive(src_def_accel)) {
        if (auto opt = extract_floats_nullable(src_def_accel))
            overlay.set_key_value("support_acceleration", opt.release());
    }

    // 3. Support interface acceleration:
    //    Use preset's support_interface_acceleration if > 0, else preset's default_acceleration.
    const ConfigOption *src_iface_accel = preset_cfg->option("support_interface_acceleration");
    if (floats_option_has_positive(src_iface_accel)) {
        if (auto opt = extract_floats_nullable(src_iface_accel))
            overlay.set_key_value("support_interface_acceleration", opt.release());
    } else if (floats_option_has_positive(src_def_accel)) {
        if (auto opt = extract_floats_nullable(src_def_accel))
            overlay.set_key_value("support_interface_acceleration", opt.release());
    }

    // 4. Support jerk:
    //    Use preset's support_jerk if > 0, else preset's default_jerk.
    const ConfigOption *src_sup_jerk = preset_cfg->option("support_jerk");
    const ConfigOption *src_def_jerk = preset_cfg->option("default_jerk");
    if (floats_option_has_positive(src_sup_jerk)) {
        if (auto opt = extract_floats_nullable(src_sup_jerk))
            overlay.set_key_value("support_jerk", opt.release());
    } else if (floats_option_has_positive(src_def_jerk)) {
        if (auto opt = extract_floats_nullable(src_def_jerk))
            overlay.set_key_value("support_jerk", opt.release());
    }

    // 5. Optional MVS / cooling bypass when explicitly enabled on the support preset.
    if (const auto *src_mvs = preset_cfg->option<ConfigOptionFloat>("support_max_volumetric_speed")) {
        if (src_mvs->value > 0.0)
            overlay.set_key_value("support_max_volumetric_speed", src_mvs->clone());
    }
    if (const auto *src_noslow = preset_cfg->option<ConfigOptionBool>("dont_slow_down_support")) {
        if (src_noslow->value)
            overlay.set_key_value("dont_slow_down_support", src_noslow->clone());
    }

    return overlay;
}

void select_support_preset_reference(DynamicPrintConfig &dst,
                                     const std::string  &preset_name,
                                     SupportPresetScope  scope)
{
    dst.set_key_value("support_process_preset", new ConfigOptionString(preset_name));
    dst.set_key_value("support_process_preset_scope", new ConfigOptionEnum<SupportPresetScope>(scope));
}

void clear_support_preset_reference(DynamicPrintConfig &dst)
{
    dst.set_key_value("support_process_preset", new ConfigOptionString(""));
    dst.set_key_value("support_process_preset_scope", new ConfigOptionEnum<SupportPresetScope>(SupportPresetScope::SpeedsAndDynamics));
}

std::map<std::string, DynamicPrintConfig> collect_support_preset_snapshots(
    const PresetBundle       &bundle,
    const Model              &model,
    const DynamicPrintConfig &full_config)
{
    std::set<std::string> wanted;
    if (const auto *opt = full_config.option<ConfigOptionString>("support_process_preset");
        opt && !opt->value.empty())
        wanted.insert(opt->value);

    for (const ModelObject *mo : model.objects) {
        if (!mo)
            continue;
        if (const auto *opt = mo->config.get().option<ConfigOptionString>("support_process_preset");
            opt && !opt->value.empty())
            wanted.insert(opt->value);
        for (const SupportIslandOverride &ov : mo->support_island_overrides) {
            if (!ov.support_preset_name.empty())
                wanted.insert(ov.support_preset_name);
        }
    }

    std::map<std::string, DynamicPrintConfig> snapshots;
    if (wanted.empty())
        return snapshots;

    // Resolve across ALL process presets (user, system, inherited), ignoring
    // visibility and printer-compatibility filters so saved presets never silently vanish.
    for (const Preset &preset : bundle.prints) {
        if (wanted.count(preset.name))
            snapshots[preset.name] = preset.config;
    }
    return snapshots;
}

std::vector<EffectiveSupportParamRow> build_effective_support_summary(
    const DynamicPrintConfig &global_cfg,
    const DynamicPrintConfig *preset_cfg,
    SupportPresetScope        scope,
    const DynamicConfig      *object_overrides,
    const DynamicConfig      *island_overrides)
{
    const DynamicPrintConfig overlay = resolve_support_process_overlay(global_cfg, preset_cfg, scope);

    struct RowDef { const char *key; const char *label; bool full_only; };
    static const std::vector<RowDef> row_defs = {
        { "support_speed",                  "Support speed",          false },
        { "support_interface_speed",        "Interface speed",        false },
        { "support_acceleration",           "Support accel",          false },
        { "support_interface_acceleration", "Interface accel",        false },
        { "support_jerk",                   "Support jerk",           false },
        { "support_line_width",             "Support line width",     false },
        { "support_flow_ratio",             "Support flow ratio",     false },
        { "support_max_volumetric_speed",   "Support MVS",            false },
        { "dont_slow_down_support",         "Don't slow down",        false },
        { "support_base_pattern",           "Base pattern",           true  },
        { "support_base_pattern_spacing",   "Base spacing",           true  },
        { "support_top_z_distance",         "Top Z distance",         true  },
    };

    std::vector<EffectiveSupportParamRow> rows;
    rows.reserve(row_defs.size());

    for (const RowDef &def : row_defs) {
        if (def.full_only && scope != SupportPresetScope::FullSupport)
            continue;

        const ConfigOption *g_opt   = global_cfg.option(def.key);
        const ConfigOption *p_opt   = overlay.option(def.key);
        const ConfigOption *o_opt   = object_overrides ? object_overrides->option(def.key) : nullptr;
        const ConfigOption *i_opt   = island_overrides ? island_overrides->option(def.key) : nullptr;

        const ConfigOption *eff_opt = g_opt;
        std::string         source  = "Global";
        if (p_opt) {
            eff_opt = p_opt;
            source  = "Preset";
        }
        if (o_opt) {
            eff_opt = o_opt;
            source  = "Object";
        }
        if (i_opt) {
            eff_opt = i_opt;
            source  = "Island";
        }

        EffectiveSupportParamRow row;
        row.key           = def.key;
        row.label         = def.label;
        row.global_val    = format_option_value(g_opt);
        row.preset_val    = p_opt ? format_option_value(p_opt) : "-";
        row.effective_val = format_option_value(eff_opt);
        row.source        = source;
        rows.push_back(std::move(row));
    }

    return rows;
}

std::string format_support_preset_gcode_header(
    const std::string       &preset_name,
    SupportPresetScope       scope,
    const PrintObjectConfig &effective_support_cfg,
    size_t                   nozzle_idx)
{
    if (preset_name.empty())
        return {};

    const char *scope_str = (scope == SupportPresetScope::FullSupport)
        ? "full_support"
        : "speeds_and_dynamics";

    auto nullable_at = [nozzle_idx](const ConfigOptionFloatsNullable &opt) -> double {
        if (opt.empty())
            return 0.0;
        const size_t idx = std::min(nozzle_idx, opt.size() - 1);
        return opt.is_nil(idx) ? 0.0 : opt.get_at(idx);
    };

    const double sup_spd   = nullable_at(effective_support_cfg.support_speed);
    const double iface_spd = nullable_at(effective_support_cfg.support_interface_speed);
    const double sup_acc   = nullable_at(effective_support_cfg.support_acceleration);
    const double sup_jerk  = nullable_at(effective_support_cfg.support_jerk);
    const std::string sup_w = format_option_value(&effective_support_cfg.support_line_width);
    const double sup_flow  = effective_support_cfg.support_flow_ratio.value;

    std::ostringstream oss;
    oss << "; support_process_preset = " << preset_name << " (" << scope_str << ")\n"
        << "; support_effective:"
        << " support_speed=" << format_number_compact(sup_spd)
        << ", support_interface_speed=" << format_number_compact(iface_spd)
        << ", support_acceleration=" << format_number_compact(sup_acc)
        << ", support_jerk=" << format_number_compact(sup_jerk)
        << ", support_line_width=" << sup_w
        << ", support_flow_ratio=" << format_number_compact(sup_flow)
        << "\n";
    return oss.str();
}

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
    const DynamicPrintConfig overlay = resolve_support_process_overlay(dst, &src_preset, scope);
    dst.apply(overlay, true);
    select_support_preset_reference(dst, preset_name, scope);
}

void reset_support_preset_on_config(DynamicPrintConfig &dst)
{
    clear_support_preset_reference(dst);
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
