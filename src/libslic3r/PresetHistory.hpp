#pragma once

#include "Preset.hpp"
#include "PrintConfig.hpp"
#include <string>
#include <vector>

namespace Slic3r {

struct PresetSnapshotMeta
{
    std::string snapshot_id;
    std::string timestamp_iso;
    std::string preset_name;
    std::string preset_type;
    std::string inherits;
    std::string note;
    std::string preset_json_path;
    int         override_key_count = 0;
};

struct PresetDiffEntry
{
    std::string key;
    std::string label;
    std::string category;
    std::string left_value;
    std::string right_value;
    std::string parent_value;
    bool        left_differs_from_parent  = false;
    bool        right_differs_from_parent = false;
};

constexpr size_t kMaxPresetSnapshotsPerPreset = 50;

std::string preset_type_history_slug(Preset::Type type);
std::string sanitize_preset_history_dirname(const std::string &preset_name);
std::string preset_history_directory(Preset::Type type, const std::string &preset_name, const std::string &root_dir = std::string());

// Records a timestamped preset JSON snapshot. When force == false, skips writing if the
// preset JSON is byte-identical to the newest snapshot already on disk.
bool record_preset_snapshot_from_json(
    Preset::Type       type,
    const std::string &preset_name,
    const std::string &inherits_name,
    const std::string &preset_json_content,
    const std::string &note     = "Auto-snapshot on save",
    bool               force    = false,
    const std::string &root_dir = std::string(),
    std::string       *out_id   = nullptr);

// Serializes a live Preset (diffed against parent_cfg when non-null) and records a snapshot.
bool record_live_preset_snapshot(
    const Preset             &preset,
    const DynamicPrintConfig *parent_cfg,
    const std::string        &note     = "Manual checkpoint",
    bool                      force    = true,
    const std::string        &root_dir = std::string(),
    std::string              *out_id   = nullptr);

// Lists snapshots for a preset sorted newest-first.
std::vector<PresetSnapshotMeta> list_preset_snapshots(
    Preset::Type       type,
    const std::string &preset_name,
    const std::string &root_dir = std::string());

// Reconstructs a full DynamicPrintConfig from a snapshot's .preset.json overlaid onto parent_cfg.
bool load_preset_snapshot_config(
    const std::string        &preset_json_path,
    const DynamicPrintConfig *parent_cfg,
    DynamicPrintConfig       &out_cfg);

// Computes all option differences between left_cfg and right_cfg (skipping internal bookkeeping keys),
// annotated with PrintConfigDef labels/categories and optional parent_cfg baseline values.
std::vector<PresetDiffEntry> compute_preset_config_diff(
    const DynamicPrintConfig &left_cfg,
    const DynamicPrintConfig &right_cfg,
    const DynamicPrintConfig *parent_cfg = nullptr);

// Copies the exact ConfigOption values for `keys` from `source_cfg` onto `target_cfg`.
size_t revert_preset_keys(
    DynamicPrintConfig             &target_cfg,
    const DynamicPrintConfig       &source_cfg,
    const std::vector<std::string> &keys);

// Reverts all differing option values on `target_cfg` back to `source_cfg`.
size_t rollback_preset_to_config(
    DynamicPrintConfig       &target_cfg,
    const DynamicPrintConfig &source_cfg);

} // namespace Slic3r
