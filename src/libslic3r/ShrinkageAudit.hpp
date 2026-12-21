#pragma once

#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

class DynamicPrintConfig;
class Model;
struct BedTypeHardwareProfile;

struct LegacyXYPostProcessInfo
{
    bool        detected { false };
    int         script_index { -1 };
    std::string raw_entry;
    double      sx { 1.0 };
    double      sy { 1.0 };
    double      skew_deg { 0.0 };
    double      equiv_shrink_x_pct { 100.0 };
    double      equiv_shrink_y_pct { 100.0 };
};

enum class SliceAuditSeverity : int
{
    Info     = 0,
    Warning  = 1,
    Critical = 2
};

struct SliceAuditWarning
{
    SliceAuditSeverity severity { SliceAuditSeverity::Warning };
    std::string        code;
    std::string        title;
    std::string        detail;
};

struct SliceAuditObjectEntry
{
    std::string                                    name;
    bool                                           use_annealed { false };
    double                                         scale_x { 1.0 };
    double                                         scale_y { 1.0 };
    double                                         scale_z { 1.0 };
    double                                         contour_comp_mm { 0.0 };
    double                                         hole_comp_mm { 0.0 };
    double                                         small_hole_boost_mm { 0.0 };
    std::string                                    process_preset_override;
    std::vector<std::pair<std::string, std::string>> explicit_overrides;
};

struct EffectiveSliceAuditReport
{
    // Printer mechanical layer
    double printer_shrink_x_pct { 100.0 };
    double printer_shrink_y_pct { 100.0 };
    double printer_xy_skew_deg { 0.0 };

    // Primary filament layer
    double filament_shrink_xy_pct { 100.0 };
    double filament_shrink_x_pct { 100.0 };
    double filament_shrink_y_pct { 100.0 };
    double filament_shrink_z_pct { 100.0 };
    double filament_ann_shrink_x_pct { 100.0 };
    double filament_ann_shrink_y_pct { 100.0 };
    double filament_ann_shrink_z_pct { 100.0 };

    bool   has_fil_contour_std { false };
    double fil_contour_std_mm { 0.0 };
    bool   has_fil_hole_std { false };
    double fil_hole_std_mm { 0.0 };
    bool   has_fil_contour_ann { false };
    double fil_contour_ann_mm { 0.0 };
    bool   has_fil_hole_ann { false };
    double fil_hole_ann_mm { 0.0 };
    bool   has_fil_small_hole_std { false };
    double fil_small_hole_std_mm { 0.0 };
    bool   has_fil_small_hole_ann { false };
    double fil_small_hole_ann_mm { 0.0 };

    // Process dimensional layer
    bool   global_use_annealed { false };
    double process_contour_mm { 0.0 };
    double process_hole_mm { 0.0 };
    bool   process_small_hole_enabled { false };
    double process_small_hole_boost_mm { 0.0 };
    double elephant_foot_mm { 0.0 };
    int    elephant_foot_layers { 1 };
    double elephant_foot_height_mm { 0.0 };

    // Legacy post_process script layer
    LegacyXYPostProcessInfo legacy_post_process;

    // Combined effective global X/Y/Z scale factors (including post_process if active)
    double effective_scale_x_std { 1.0 };
    double effective_scale_y_std { 1.0 };
    double effective_scale_z_std { 1.0 };
    double effective_scale_x_ann { 1.0 };
    double effective_scale_y_ann { 1.0 };
    double effective_scale_z_ann { 1.0 };
    double effective_total_skew_deg { 0.0 };

    // Z-offset stack
    double      printer_z_offset_mm { 0.0 };
    double      start_gcode_g29_1_z_mm { 0.0 };
    std::string bed_type_profile_label;
    double      bed_type_profile_z_mm { 0.0 };
    bool        bed_type_profile_is_override { false };
    bool        has_plate_z_override { false };
    double      plate_z_offset_mm { 0.0 };
    double      total_effective_z_offset_mm { 0.0 };

    // Active plate & per-object overrides
    std::vector<std::pair<std::string, std::string>> plate_overrides;
    std::vector<SliceAuditObjectEntry>               objects;
    std::vector<SliceAuditWarning>                   warnings;
};

// Scans a Process preset's post_process script list for legacy Python XY scaling / skew scripts.
LegacyXYPostProcessInfo detect_legacy_xy_post_process(const std::vector<std::string> &post_process_scripts);

// Returns a copy of post_process_scripts with all detected legacy XY scaling / skew entries removed.
std::vector<std::string> remove_legacy_xy_post_process_entries(const std::vector<std::string> &post_process_scripts, int *removed_count = nullptr);

// Evaluates the complete stacked dimensional & Z-offset compensation audit and emits conflict warnings.
EffectiveSliceAuditReport compute_effective_slice_audit(
    const DynamicPrintConfig     &full_config,
    const DynamicPrintConfig     *plate_host_config,
    const DynamicPrintConfig     *plate_hw_config,
    const BedTypeHardwareProfile *bed_profile,
    double                        evaluated_start_g29_1_z,
    const Model                  *model);

} // namespace Slic3r
