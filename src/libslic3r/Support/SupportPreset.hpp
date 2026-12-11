#pragma once

#include "../PrintConfig.hpp"

#include <map>
#include <string>
#include <vector>

namespace Slic3r {

class Model;
class PresetBundle;

// Fixed cross-spec API (S8/S9/S10):
// Returns the ordered list of option keys eligible for overlay under `scope`.
// - SpeedsAndDynamics: support speeds, widths, flow, decoupled accel/jerk/MVS/cooling bypass, independent_support_layer_height.
// - FullSupport: all SpeedsAndDynamics keys plus support_*/tree_support_*/raft_* geometry keys (including S3/S4),
//   explicitly EXCLUDING enable_support, support_vertical_stability, support_stability_* (S5),
//   support_process_preset, support_process_preset_scope, and printer hardware flags.
const std::vector<std::string>& support_preset_override_keys(SupportPresetScope scope);

// Pure non-destructive overlay resolver (S8/S9/S10):
// Returns a DynamicPrintConfig containing ONLY the overlaid support keys from `preset_cfg`
// for `scope` (mapping preset `default_acceleration -> support_acceleration` / `support_interface_acceleration`
// and `default_jerk -> support_jerk` when the preset's decoupled support values are 0).
// Returns an empty config when `preset_cfg == nullptr`. Never mutates `base` or includes non-support keys.
DynamicPrintConfig resolve_support_process_overlay(
    const DynamicPrintConfig &base,
    const DynamicPrintConfig *preset_cfg,
    SupportPresetScope        scope);

// Non-destructive reference-only setters (S8):
// Writes ONLY `support_process_preset` and `support_process_preset_scope` on `dst`.
// Never modifies speeds, accelerations, jerks, widths, flows, or model settings.
void select_support_preset_reference(DynamicPrintConfig &dst,
                                     const std::string  &preset_name,
                                     SupportPresetScope  scope);
void clear_support_preset_reference(DynamicPrintConfig &dst);

// Collects thread-safe snapshots of all process presets referenced by `full_config` or any
// object in `model` from `bundle.prints` (ignoring visibility & printer-compatibility filters).
std::map<std::string, DynamicPrintConfig> collect_support_preset_snapshots(
    const PresetBundle       &bundle,
    const Model              &model,
    const DynamicPrintConfig &full_config);

// Row model for the read-only "Effective support values" proof table in GUI and tests.
struct EffectiveSupportParamRow
{
    std::string key;
    std::string label;
    std::string global_val;
    std::string preset_val;
    std::string effective_val;
    std::string source; // "Global", "Preset", "Object", "Island"
};

std::vector<EffectiveSupportParamRow> build_effective_support_summary(
    const DynamicPrintConfig &global_cfg,
    const DynamicPrintConfig *preset_cfg,
    SupportPresetScope        scope,
    const DynamicConfig      *object_overrides = nullptr,
    const DynamicConfig      *island_overrides = nullptr);

// Formats the G-code header proof comments for an active support process preset:
//   ; support_process_preset = <name> (<scope>)
//   ; support_effective: support_speed=..., support_interface_speed=..., ...
std::string format_support_preset_gcode_header(
    const std::string       &preset_name,
    SupportPresetScope       scope,
    const PrintObjectConfig &effective_support_cfg,
    size_t                   nozzle_idx = 0);

// Thin compatibility wrappers preserved for legacy callers/tests.
std::vector<std::string> support_preset_keys_for_scope(const DynamicPrintConfig &src_preset, SupportPresetScope scope);
void apply_support_preset_to_config(DynamicPrintConfig       &dst,
                                    const DynamicPrintConfig &src_preset,
                                    SupportPresetScope        scope,
                                    const std::string        &preset_name = {});
void reset_support_preset_on_config(DynamicPrintConfig &dst);

// Cross-spec key classification tables (S3/S4/S6/S8/S9/S10).
// - support_affecting_keys(): all keys whose change invalidates support geometry or preview.
// - support_island_overridable_keys(): fill/extrusion-level keys overridable per support island.
// - support_island_geometry_keys(): geometry/type-level keys requiring partitioned generator runs.
const std::vector<std::string>& support_affecting_keys();
const std::vector<std::string>& support_island_overridable_keys();
const std::vector<std::string>& support_island_geometry_keys();

} // namespace Slic3r
