#include "ShrinkageAudit.hpp"

#include "Config.hpp"
#include "Model.hpp"
#include "PlateModifierHost.hpp"
#include "PrintConfig.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <string>
#include <vector>

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>

namespace Slic3r {

namespace {

std::string to_lower_ascii(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim_copy(const std::string &s)
{
    size_t b = 0;
    while (b < s.size() && (std::isspace(static_cast<unsigned char>(s[b])) || s[b] == ';'))
        ++b;
    size_t e = s.size();
    while (e > b && (std::isspace(static_cast<unsigned char>(s[e - 1])) || s[e - 1] == ';'))
        --e;
    return s.substr(b, e - b);
}

bool is_plausible_scale_factor(double v)
{
    return std::isfinite(v) && v >= 0.80 && v <= 1.25;
}

bool is_plausible_skew_deg(double v)
{
    return std::isfinite(v) && v >= -15.0 && v <= 15.0;
}

bool try_parse_trailing_args(const std::string &entry, double &out_sx, double &out_sy, double &out_skew)
{
    static const std::regex re3(
        R"((?:^|\s)([+-]?\d+(?:\.\d+)?)\s+([+-]?\d+(?:\.\d+)?)\s+([+-]?\d+(?:\.\d+)?)\s*;?\s*$)");
    static const std::regex re2(
        R"((?:^|\s)([+-]?\d+(?:\.\d+)?)\s+([+-]?\d+(?:\.\d+)?)\s*;?\s*$)");

    std::smatch m;
    if (std::regex_search(entry, m, re3)) {
        const double a = std::strtod(m[1].str().c_str(), nullptr);
        const double b = std::strtod(m[2].str().c_str(), nullptr);
        const double c = std::strtod(m[3].str().c_str(), nullptr);
        if (is_plausible_scale_factor(a) && is_plausible_scale_factor(b) && is_plausible_skew_deg(c)) {
            out_sx   = a;
            out_sy   = b;
            out_skew = c;
            return true;
        }
    }
    if (std::regex_search(entry, m, re2)) {
        const double a = std::strtod(m[1].str().c_str(), nullptr);
        const double b = std::strtod(m[2].str().c_str(), nullptr);
        if (is_plausible_scale_factor(a) && is_plausible_scale_factor(b)) {
            out_sx   = a;
            out_sy   = b;
            out_skew = 0.0;
            return true;
        }
    }
    return false;
}

bool try_parse_script_file_constants(const std::string &entry, double &out_sx, double &out_sy, double &out_skew)
{
    static const std::regex py_path_re(R"re((?:"([^"]+\.py)"|'([^']+\.py)'|([^\s;"]+\.py)))re", std::regex::icase);
    std::smatch pm;
    if (!std::regex_search(entry, pm, py_path_re))
        return false;

    const std::string py_file = pm[1].matched ? pm[1].str() : (pm[2].matched ? pm[2].str() : pm[3].str());
    try {
        const boost::filesystem::path p(py_file);
        if (!boost::filesystem::exists(p) || !boost::filesystem::is_regular_file(p))
            return false;
        boost::nowide::ifstream ifs(p.string());
        if (!ifs.is_open())
            return false;

        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        static const std::regex sx_re(R"(SCALE_X\s*=\s*([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex sy_re(R"(SCALE_Y\s*=\s*([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex sk_re(R"(SKEW(?:_DEG)?\s*=\s*([+-]?\d+(?:\.\d+)?))", std::regex::icase);

        std::smatch mx, my, mk;
        const bool has_x = std::regex_search(content, mx, sx_re);
        const bool has_y = std::regex_search(content, my, sy_re);
        if (!has_x && !has_y)
            return false;

        const double sx = has_x ? std::strtod(mx[1].str().c_str(), nullptr) : 1.0;
        const double sy = has_y ? std::strtod(my[1].str().c_str(), nullptr) : 1.0;
        const double sk = std::regex_search(content, mk, sk_re) ? std::strtod(mk[1].str().c_str(), nullptr) : 0.0;
        if (is_plausible_scale_factor(sx) && is_plausible_scale_factor(sy) && is_plausible_skew_deg(sk)) {
            out_sx   = sx;
            out_sy   = sy;
            out_skew = sk;
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool parse_single_legacy_xy_entry(const std::string &raw, LegacyXYPostProcessInfo &info)
{
    const std::string trimmed = trim_copy(raw);
    if (trimmed.empty())
        return false;

    const std::string low = to_lower_ascii(trimmed);
    const bool is_inline_studio =
        (low.find("python") != std::string::npos) &&
        (low.find("sys.argv[1]") != std::string::npos) &&
        (low.find("layer_change") != std::string::npos || low.find("change_layer") != std::string::npos);

    const bool is_scale_xy_script =
        (low.find("scale_xy") != std::string::npos) ||
        (low.find("xy_skew") != std::string::npos) ||
        (low.find("califlower") != std::string::npos);

    if (!is_inline_studio && !is_scale_xy_script)
        return false;

    double sx = 1.0, sy = 1.0, skew = 0.0;
    if (!try_parse_trailing_args(trimmed, sx, sy, skew)) {
        static const std::regex flag_sx_re(R"(--sx[=\s]+([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex flag_sy_re(R"(--sy[=\s]+([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex flag_sk_re(R"(--skew[=\s]+([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        std::smatch mx, my, mk;
        const bool fx = std::regex_search(trimmed, mx, flag_sx_re);
        const bool fy = std::regex_search(trimmed, my, flag_sy_re);
        const bool fk = std::regex_search(trimmed, mk, flag_sk_re);
        if (fx || fy || fk) {
            if (fx) sx = std::strtod(mx[1].str().c_str(), nullptr);
            if (fy) sy = std::strtod(my[1].str().c_str(), nullptr);
            if (fk) skew = std::strtod(mk[1].str().c_str(), nullptr);
        } else {
            try_parse_script_file_constants(trimmed, sx, sy, skew);
        }
    }

    if (!is_plausible_scale_factor(sx)) sx = 1.0;
    if (!is_plausible_scale_factor(sy)) sy = 1.0;
    if (!is_plausible_skew_deg(skew))   skew = 0.0;

    info.detected           = true;
    info.raw_entry          = raw;
    info.sx                 = sx;
    info.sy                 = sy;
    info.skew_deg           = skew;
    info.equiv_shrink_x_pct = 100.0 / sx;
    info.equiv_shrink_y_pct = 100.0 / sy;
    return true;
}

std::vector<std::string> split_post_process_commands(const std::string &script)
{
    std::vector<std::string> parts;
    std::string cur;
    bool in_single = false;
    bool in_double = false;
    for (size_t i = 0; i < script.size(); ++i) {
        const char ch = script[i];
        if (ch == '\'' && !in_double && (i == 0 || script[i - 1] != '\\')) {
            in_single = !in_single;
            cur.push_back(ch);
        } else if (ch == '"' && !in_single && (i == 0 || script[i - 1] != '\\')) {
            in_double = !in_double;
            cur.push_back(ch);
        } else if ((ch == ';' || ch == '\n') && !in_single && !in_double) {
            const std::string t = trim_copy(cur);
            if (!t.empty())
                parts.push_back(t);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    const std::string t = trim_copy(cur);
    if (!t.empty())
        parts.push_back(t);
    return parts;
}

double read_pct0(const DynamicPrintConfig &cfg, const char *key, double def_val = 100.0)
{
    if (const auto *opt = cfg.opt<ConfigOptionPercents>(key); opt && !opt->values.empty() && std::isfinite(opt->values.front()))
        return opt->values.front();
    if (const auto *opt1 = cfg.opt<ConfigOptionPercent>(key); opt1 && std::isfinite(opt1->value))
        return opt1->value;
    return def_val;
}

bool read_nullable0(const DynamicPrintConfig &cfg, const char *key, double &out_val)
{
    if (const auto *opt = cfg.opt<ConfigOptionFloatsNullable>(key); opt && !opt->values.empty() && !opt->is_nil(0) && std::isfinite(opt->values.front())) {
        out_val = opt->values.front();
        return true;
    }
    return false;
}

} // namespace

LegacyXYPostProcessInfo detect_legacy_xy_post_process(const std::vector<std::string> &post_process_scripts)
{
    double combined_sx   = 1.0;
    double combined_sy   = 1.0;
    double combined_skew = 0.0;
    int    first_idx     = -1;
    std::string first_raw;

    for (size_t i = 0; i < post_process_scripts.size(); ++i) {
        for (const std::string &part : split_post_process_commands(post_process_scripts[i])) {
            LegacyXYPostProcessInfo sub;
            if (parse_single_legacy_xy_entry(part, sub)) {
                if (first_idx < 0) {
                    first_idx = static_cast<int>(i);
                    first_raw = part;
                }
                combined_sx   *= sub.sx;
                combined_sy   *= sub.sy;
                combined_skew += sub.skew_deg;
            }
        }
    }

    LegacyXYPostProcessInfo out;
    if (first_idx >= 0) {
        out.detected           = true;
        out.script_index       = first_idx;
        out.raw_entry          = first_raw;
        out.sx                 = combined_sx;
        out.sy                 = combined_sy;
        out.skew_deg           = combined_skew;
        out.equiv_shrink_x_pct = 100.0 / combined_sx;
        out.equiv_shrink_y_pct = 100.0 / combined_sy;
    }
    return out;
}

std::vector<std::string> remove_legacy_xy_post_process_entries(const std::vector<std::string> &post_process_scripts, int *removed_count)
{
    int removed = 0;
    std::vector<std::string> cleaned;
    cleaned.reserve(post_process_scripts.size());

    for (const std::string &script : post_process_scripts) {
        std::vector<std::string> kept_parts;
        for (const std::string &part : split_post_process_commands(script)) {
            LegacyXYPostProcessInfo sub;
            if (parse_single_legacy_xy_entry(part, sub))
                ++removed;
            else
                kept_parts.push_back(part);
        }

        if (!kept_parts.empty()) {
            std::string joined;
            for (size_t k = 0; k < kept_parts.size(); ++k) {
                if (k > 0)
                    joined += "; ";
                joined += kept_parts[k];
            }
            cleaned.push_back(std::move(joined));
        }
    }

    if (removed_count)
        *removed_count = removed;
    return cleaned;
}

EffectiveSliceAuditReport compute_effective_slice_audit(
    const DynamicPrintConfig     &full_config,
    const DynamicPrintConfig     *plate_host_config,
    const DynamicPrintConfig     *plate_hw_config,
    const BedTypeHardwareProfile *bed_profile,
    double                        evaluated_start_g29_1_z,
    const Model                  *model)
{
    EffectiveSliceAuditReport r;

    r.printer_shrink_x_pct = read_pct0(full_config, "printer_shrinkage_compensation_x", 100.0);
    r.printer_shrink_y_pct = read_pct0(full_config, "printer_shrinkage_compensation_y", 100.0);
    if (const auto *opt = full_config.opt<ConfigOptionFloat>("printer_xy_skew_deg"))
        r.printer_xy_skew_deg = opt->value;

    r.filament_shrink_xy_pct     = read_pct0(full_config, "filament_shrink", 100.0);
    r.filament_shrink_x_pct      = read_pct0(full_config, "filament_shrinkage_compensation_x", 100.0);
    r.filament_shrink_y_pct      = read_pct0(full_config, "filament_shrinkage_compensation_y", 100.0);
    r.filament_shrink_z_pct      = read_pct0(full_config, "filament_shrinkage_compensation_z", 100.0);
    r.filament_ann_shrink_x_pct  = read_pct0(full_config, "filament_annealed_shrinkage_compensation_x", 100.0);
    r.filament_ann_shrink_y_pct  = read_pct0(full_config, "filament_annealed_shrinkage_compensation_y", 100.0);
    r.filament_ann_shrink_z_pct  = read_pct0(full_config, "filament_annealed_shrinkage_compensation_z", 100.0);

    r.has_fil_contour_std    = read_nullable0(full_config, "filament_xy_contour_compensation", r.fil_contour_std_mm);
    r.has_fil_hole_std       = read_nullable0(full_config, "filament_xy_hole_compensation", r.fil_hole_std_mm);
    r.has_fil_contour_ann    = read_nullable0(full_config, "filament_annealed_xy_contour_compensation", r.fil_contour_ann_mm);
    r.has_fil_hole_ann       = read_nullable0(full_config, "filament_annealed_xy_hole_compensation", r.fil_hole_ann_mm);
    r.has_fil_small_hole_std = read_nullable0(full_config, "filament_small_hole_boost", r.fil_small_hole_std_mm);
    r.has_fil_small_hole_ann = read_nullable0(full_config, "filament_annealed_small_hole_boost", r.fil_small_hole_ann_mm);

    if (const auto *opt = full_config.opt<ConfigOptionBool>("use_annealed_shrinkage"))
        r.global_use_annealed = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionFloat>("xy_contour_compensation"))
        r.process_contour_mm = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionFloat>("xy_hole_compensation"))
        r.process_hole_mm = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionBool>("enable_small_hole_compensation"))
        r.process_small_hole_enabled = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionFloat>("small_hole_compensation_boost"))
        r.process_small_hole_boost_mm = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionFloat>("elefant_foot_compensation"))
        r.elephant_foot_mm = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionInt>("elefant_foot_compensation_layers"))
        r.elephant_foot_layers = opt->value;
    if (const auto *opt = full_config.opt<ConfigOptionFloat>("elefant_foot_compensation_height"))
        r.elephant_foot_height_mm = opt->value;

    if (const auto *pp_opt = full_config.opt<ConfigOptionStrings>("post_process"))
        r.legacy_post_process = detect_legacy_xy_post_process(pp_opt->values);

    const double mx    = 100.0 / r.printer_shrink_x_pct;
    const double my    = 100.0 / r.printer_shrink_y_pct;
    const double pp_sx = r.legacy_post_process.detected ? r.legacy_post_process.sx : 1.0;
    const double pp_sy = r.legacy_post_process.detected ? r.legacy_post_process.sy : 1.0;
    const double pp_sk = r.legacy_post_process.detected ? r.legacy_post_process.skew_deg : 0.0;

    r.effective_scale_x_std    = mx * (100.0 / r.filament_shrink_xy_pct) * (100.0 / r.filament_shrink_x_pct) * pp_sx;
    r.effective_scale_y_std    = my * (100.0 / r.filament_shrink_xy_pct) * (100.0 / r.filament_shrink_y_pct) * pp_sy;
    r.effective_scale_z_std    = (100.0 / r.filament_shrink_z_pct);
    r.effective_scale_x_ann    = mx * (100.0 / r.filament_ann_shrink_x_pct) * pp_sx;
    r.effective_scale_y_ann    = my * (100.0 / r.filament_ann_shrink_y_pct) * pp_sy;
    r.effective_scale_z_ann    = (100.0 / r.filament_ann_shrink_z_pct);
    r.effective_total_skew_deg = r.printer_xy_skew_deg + pp_sk;

    // Z-offset stack resolution
    if (const auto *z_opt = full_config.opt<ConfigOptionFloat>("z_offset"))
        r.printer_z_offset_mm = z_opt->value;
    r.start_gcode_g29_1_z_mm = evaluated_start_g29_1_z;

    if (plate_hw_config) {
        if (const auto *pz = plate_hw_config->opt<ConfigOptionFloat>("plate_z_offset"); pz && std::abs(pz->value) > EPSILON) {
            r.has_plate_z_override = true;
            r.plate_z_offset_mm    = pz->value;
        }
    }
    if (bed_profile) {
        r.bed_type_profile_label       = bed_profile->display_name();
        r.bed_type_profile_z_mm        = bed_profile->z_offset_mm;
        r.bed_type_profile_is_override = (bed_profile->z_offset_mode == BedTypeZOffsetMode::Override);
    }

    double g29_or_plate_z = r.start_gcode_g29_1_z_mm;
    if (r.has_plate_z_override) {
        g29_or_plate_z = r.start_gcode_g29_1_z_mm + r.plate_z_offset_mm;
    } else if (bed_profile && (std::abs(bed_profile->z_offset_mm) > EPSILON || r.bed_type_profile_is_override)) {
        g29_or_plate_z = r.bed_type_profile_is_override
            ? bed_profile->z_offset_mm
            : (r.start_gcode_g29_1_z_mm + bed_profile->z_offset_mm);
    }
    r.total_effective_z_offset_mm = r.printer_z_offset_mm + g29_or_plate_z;

    // Plate host overrides
    if (plate_host_config) {
        for (const std::string &k : plate_host_config->keys()) {
            if (const ConfigOption *opt = plate_host_config->option(k))
                r.plate_overrides.emplace_back(k, opt->serialize());
        }
    }

    // Per-object effective breakdown
    const double eff_contour_std = r.has_fil_contour_std ? r.fil_contour_std_mm : r.process_contour_mm;
    const double eff_hole_std    = r.has_fil_hole_std    ? r.fil_hole_std_mm    : r.process_hole_mm;
    const double eff_contour_ann = r.has_fil_contour_ann ? r.fil_contour_ann_mm : eff_contour_std;
    const double eff_hole_ann    = r.has_fil_hole_ann    ? r.fil_hole_ann_mm    : eff_hole_std;
    const double eff_sh_std      = r.has_fil_small_hole_std ? r.fil_small_hole_std_mm : (r.process_small_hole_enabled ? r.process_small_hole_boost_mm : 0.0);
    const double eff_sh_ann      = r.has_fil_small_hole_ann ? r.fil_small_hole_ann_mm : eff_sh_std;

    bool any_obj_annealed = r.global_use_annealed;
    if (model) {
        for (const ModelObject *mo : model->objects) {
            if (!mo)
                continue;
            const bool printable = std::any_of(mo->instances.begin(), mo->instances.end(), [](const ModelInstance *mi) { return mi && mi->is_printable(); });
            if (!printable)
                continue;

            SliceAuditObjectEntry oe;
            oe.name = mo->name.empty() ? "Object" : mo->name;
            const DynamicPrintConfig &ocfg = mo->config.get();
            oe.use_annealed = ocfg.has("use_annealed_shrinkage") ? ocfg.opt_bool("use_annealed_shrinkage") : r.global_use_annealed;
            any_obj_annealed |= oe.use_annealed;

            oe.scale_x = oe.use_annealed ? r.effective_scale_x_ann : r.effective_scale_x_std;
            oe.scale_y = oe.use_annealed ? r.effective_scale_y_ann : r.effective_scale_y_std;
            oe.scale_z = oe.use_annealed ? r.effective_scale_z_ann : r.effective_scale_z_std;

            oe.contour_comp_mm     = ocfg.has("xy_contour_compensation") ? ocfg.opt_float("xy_contour_compensation") : (oe.use_annealed ? eff_contour_ann : eff_contour_std);
            oe.hole_comp_mm        = ocfg.has("xy_hole_compensation")    ? ocfg.opt_float("xy_hole_compensation")    : (oe.use_annealed ? eff_hole_ann    : eff_hole_std);
            oe.small_hole_boost_mm = ocfg.has("small_hole_compensation_boost") ? ocfg.opt_float("small_hole_compensation_boost") : (oe.use_annealed ? eff_sh_ann : eff_sh_std);
            if (ocfg.has("object_process_preset"))
                oe.process_preset_override = ocfg.opt_string("object_process_preset");

            for (const std::string &k : ocfg.keys()) {
                if (const ConfigOption *opt = ocfg.option(k))
                    oe.explicit_overrides.emplace_back(k, opt->serialize());
            }
            r.objects.push_back(std::move(oe));
        }
    }

    // Conflict & double-stacking warnings
    const bool native_xy_active =
        std::abs(r.printer_shrink_x_pct - 100.0) > 1e-4 ||
        std::abs(r.printer_shrink_y_pct - 100.0) > 1e-4 ||
        std::abs(r.filament_shrink_xy_pct - 100.0) > 1e-4 ||
        std::abs(r.filament_shrink_x_pct - 100.0) > 1e-4 ||
        std::abs(r.filament_shrink_y_pct - 100.0) > 1e-4 ||
        std::abs(r.printer_xy_skew_deg) > 1e-4;

    if (r.legacy_post_process.detected) {
        if (native_xy_active) {
            r.warnings.push_back({
                SliceAuditSeverity::Critical,
                "DOUBLE_STACK_POST_PROCESS",
                "Double-Stacked XY Scaling: Legacy post_process Script + Native Shrinkage/Skew Active!",
                "Both a legacy Python XY scaling script in Process -> post_process and native Filament/Printer shrinkage or skew are active simultaneously. Parts will be double-scaled!"
            });
        } else {
            r.warnings.push_back({
                SliceAuditSeverity::Warning,
                "LEGACY_POST_PROCESS_ACTIVE",
                "Legacy Python XY Scaling Script Active in post_process",
                "An external Python script is scaling X/Y after slicing (invisible in 3D Preview). Migrate it into native Filament/Printer Shrinkage & Skew."
            });
        }
    }

    if (std::abs(r.filament_shrink_xy_pct - 100.0) > 1e-4 &&
        (std::abs(r.filament_shrink_x_pct - 100.0) > 1e-4 || std::abs(r.filament_shrink_y_pct - 100.0) > 1e-4)) {
        r.warnings.push_back({
            SliceAuditSeverity::Warning,
            "ISOTROPIC_AND_AXIS_FILAMENT_SHRINK",
            "Isotropic Shrinkage (XY) and Per-Axis Shrinkage (X/Y) Both Non-100%",
            "Filament 'Shrinkage (XY)' multiplies with 'Shrinkage (X)' and 'Shrinkage (Y)'. Set 'Shrinkage (XY)' to 100% to avoid unintended compounding."
        });
    }

    if (any_obj_annealed &&
        std::abs(r.filament_ann_shrink_x_pct - 100.0) <= 1e-4 &&
        std::abs(r.filament_ann_shrink_y_pct - 100.0) <= 1e-4 &&
        (std::abs(r.filament_shrink_x_pct - 100.0) > 1e-4 || std::abs(r.filament_shrink_y_pct - 100.0) > 1e-4)) {
        r.warnings.push_back({
            SliceAuditSeverity::Warning,
            "ANNEALED_UNSET_100",
            "Annealed Mode Active While Annealed X/Y Shrinkage Is Still 100%",
            "Annealed shrinkage replaces Standard filament shrinkage rather than adding to it, so leaving Annealed X/Y at 100% prints uncompensated."
        });
    }

    if (std::abs(r.printer_z_offset_mm) > 1e-4 &&
        (std::abs(r.start_gcode_g29_1_z_mm) > 1e-4 || r.has_plate_z_override || std::abs(r.bed_type_profile_z_mm) > 1e-4)) {
        r.warnings.push_back({
            SliceAuditSeverity::Warning,
            "STACKED_PRINTER_AND_BED_Z_OFFSET",
            "Printer z_offset Stacked on Top of Start G-code G29.1 / Bed-Type / Plate Z-Offset",
            "Both Printer -> z_offset and Start G-code G29.1 / Bed-Type / Plate Z-offset are non-zero and add together."
        });
    }

    if (r.total_effective_z_offset_mm < -0.15) {
        r.warnings.push_back({
            SliceAuditSeverity::Critical,
            "DEEP_NEGATIVE_Z_OFFSET",
            "Deep Negative Combined Z-Offset (< -0.15 mm) — Nozzle Bed-Scrape Risk!",
            "Total combined Z-offset pushes the nozzle more than 0.15 mm below probed Z=0. Verify before printing on PEI!"
        });
    }

    return r;
}

} // namespace Slic3r
