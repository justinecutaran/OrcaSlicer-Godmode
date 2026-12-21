# Visual Preset Diff, Auto-Snapshots & Per-Key Rollback

## Purpose

Iterative tuning across Process, Filament, and Printer presets (including automated writes from Bayesian Parameter Studio, Dimensional Shrinkage Studio, and Bolt/Bearing Clearance Studio) previously overwrote User preset JSON files in-place with no revision history, making it tedious to inspect what changed since an earlier print or revert a single key without losing newer calibrations.

## Architecture

1. **Zero-Config Auto-Snapshot Hook (`Preset::save` + `src/libslic3r/PresetHistory.{hpp,cpp}`):**
   - Whenever any User preset is saved (`Preset::save`), `PresetHistory` writes `<snapshot_id>.preset.json` (the exact OrcaSlicer delta JSON produced by `save_to_json`) and `<snapshot_id>.meta.json` under `<data_dir>/preset_history/<type>/<sanitized_preset_name>/`.
   - When modifying a pre-existing User preset that has no prior history yet, `Preset::save` first snapshots the existing on-disk file as `"Initial baseline before edit"` before writing the new version — giving immediate before/after diffing from the very first edit.
   - Identical consecutive saves are deduplicated automatically; up to `50` snapshots are retained per preset.

2. **Parent-Aware Reconstruction, Diffing & Per-Key Rollback:**
   - `load_preset_snapshot_config` overlays a snapshot's `.preset.json` onto its resolved parent `DynamicPrintConfig` via `ConfigBase::load_from_json` (matching `Preset::reload` semantics for vector and nullable overrides).
   - `compute_preset_config_diff` compares any two configs (`Edited` vs. `Snapshot`, `Saved Disk State`, `Parent Preset`, or `Another Preset`), filters internal bookkeeping keys, and attaches `PrintConfigDef` labels, categories, and parent baseline values.
   - `revert_preset_keys` clones selected `ConfigOption` instances back onto `get_edited_preset().config`, while `PresetHistoryDialog::handle_full_rollback` automatically records a `"Pre-rollback safety backup"` snapshot before applying `rollback_preset_to_config`.
