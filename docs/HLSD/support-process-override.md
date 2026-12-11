# Dedicated Support Process Preset & Decoupled Support Dynamics — High Level Design

## Purpose and scope

When printing a model with a slow, quality-calibrated Process or Filament
profile, disposable supports (`erSupportMaterial`, `erSupportTransition`,
`erSupportMaterialInterface`) are constrained by four independent limiters:
motion dynamics (acceleration/jerk), filament volumetric speed caps,
`CoolingBuffer` minimum-layer-time slowdown, and shared Process preset settings.

This subsystem decouples support performance from model quality settings via
backward-compatible `PrintObjectConfig` options (usable both globally and per
object, and persisted inside `.3mf` files without requiring external presets)
plus an optional **Support process preset** picker. All new options are inert
at default values and produce byte-identical G-code to stock when unused.

## Decoupled motion & flow overrides (`GCode.cpp`, `CoolingBuffer.cpp`)

1. **Support acceleration & jerk (`GCode.cpp`):**
   - `support_acceleration` (`mm/s²`, default `0` = inherit `default_acceleration`)
     applies to `erSupportMaterial` and `erSupportTransition`.
   - `support_interface_acceleration` (`mm/s²`, default `0` = inherit
     `support_acceleration`, then `default_acceleration`) applies to
     `erSupportMaterialInterface`.
   - `support_jerk` (`mm/s`, default `0` = inherit `default_jerk`) applies to
     support base, transition, and interface extrusions.
   - Layer 0 (`path_on_first_layer`) continues to give precedence to
     `initial_layer_acceleration` and `initial_layer_jerk` so first-layer
     support adhesion is unaffected.
2. **Filament volumetric speed bypass (`GCode.cpp`):**
   - `support_max_volumetric_speed` (`mm³/s`, default `0` = use filament cap)
     substitutes the volumetric speed limit (and bypasses
     `filament_adaptive_volumetric_speed`) for `erSupportMaterial` and
     `erSupportTransition` above Layer 0.
   - `erSupportMaterialInterface` remains under the normal filament volumetric
     limit for clean part contact, and physical machine feedrate limits
     (`machine_max_feedrate_*`) are always enforced.
3. **Cooling slowdown bypass (`GCode.cpp`, `CoolingBuffer.cpp`):**
   - When `dont_slow_down_support` is enabled, `GCode.cpp` appends the internal
     marker `;_SUPPORT_NO_SLOWDOWN` to `erSupportMaterial` and
     `erSupportTransition` cooling comments.
   - `CoolingBuffer` parses this into `CoolingLine::TYPE_SUPPORT_NO_SLOWDOWN`
     and excludes those lines from `CoolingLine::TYPE_ADJUSTABLE`, keeping
     supports at full speed while model extrusions still slow down for minimum
     layer time.
   - All three marker-cleanup paths in `CoolingBuffer.cpp` strip
     `;_SUPPORT_NO_SLOWDOWN` so no internal marker ever leaks into exported
     G-code, and support-only layers safely skip proportional slowdown when no
     adjustable lines exist.

All five override keys invalidate only `psGCodeExport` in `PrintObject.cpp`,
avoiding unnecessary geometry re-slicing.

## Non-destructive slice-time support preset overlay (`SupportPreset.hpp/.cpp`, `PrintApply.cpp`, `GCode.cpp`, `Tab.cpp`)

The Support page in both Global Process (`TabPrint`) and Per-Object
(`TabPrintModel`) exposes `support_process_preset` and
`support_process_preset_scope` with a collapsible read-only **Effective support
values** table (`Setting | Global | Preset | Effective | Source`).

### Selection & snapshot lifecycle

1. **Reference-only UI selection:** Choosing a preset calls
   `select_support_preset_reference()` to record ONLY `support_process_preset`
   (and `support_process_preset_scope`). The user's edited Process preset and
   per-object settings (`support_speed`, `default_acceleration`,
   `outer_wall_speed`, etc.) are never mutated. Resetting calls
   `clear_support_preset_reference()`, clearing only `support_process_preset`.
2. **Thread-safe preset snapshotting:** Before `Print::apply()` runs, GUI
   slicing (`BackgroundSlicingProcess`, `PartPlate`) and Live Preview
   (`LivePreviewService`) call `collect_support_preset_snapshots(bundle, model,
   full_config)` on the UI thread and pass the resulting map via
   `Print::set_support_preset_snapshots(...)`. Resolution searches all presets
   in `bundle.prints` regardless of visibility or printer-compatibility filters
   so cross-printer `.3mf` projects still resolve cleanly.
3. **Slice-time overlay on `PrintObject::support_config()`:** At the end of
   `Print::apply()`, each `PrintObject` builds `m_effective_support_config` via
   `resolve_support_process_overlay(m_full_print_config, &preset_cfg, scope)`
   with strict precedence:
   **explicit per-object override > support preset overlay > global print config**.
   `PrintObject::config()` (`m_config`) is never modified. If a referenced
   preset name is absent from snapshots, `Print::apply()` records a warning in
   `m_missing_support_preset_warnings`, flags `m_support_preset_missing` so
   `generate_support_material()` surfaces a non-critical warning, preserves the
   reference string, and slices cleanly without overlay.
4. **Scoped consumption:**
   - Support geometry and flow (`Flow.cpp`, `SupportParameters.hpp`,
     `SupportMaterial.cpp`, `TreeSupport.cpp`, `TreeSupportCommon.hpp`,
     `PrintObject::update_slicing_parameters`, `PrintObject::_generate_support_material`)
     read `object.support_config()` and
     `object.effective_independent_support_layer_height()`.
   - `GCode` tracks `m_active_support_config` per object via
     `apply_object_print_config()` and reads it ONLY for support extrusion roles
     (`erSupportMaterial`, `erSupportTransition`, `erSupportMaterialInterface`),
     applying overlaid `support_flow_ratio` even when `set_other_flow_ratios` is
     disabled. Model walls, infill, bridges, skirt, brim, and travel continue to
     read untouched `m_config`.
   - `GCode::_do_export()` writes `; support_process_preset = <name> (<scope>)`
     and `; support_effective: ...` before `; EXECUTABLE_BLOCK_START` whenever
     an overlay is active, and omits them when empty for stock byte-identity.

### Scope key filtering

- **`SupportPresetScope::SpeedsAndDynamics` (default):**
  - Overlays `support_speed`, `support_interface_speed`,
    `small_support_perimeter_speed`, `small_support_perimeter_threshold`,
    `support_line_width`, `support_flow_ratio`, `support_max_volumetric_speed`,
    and `dont_slow_down_support`.
  - Maps `support_acceleration` from `preset.support_acceleration` if `> 0`,
    otherwise from `preset.default_acceleration`; maps
    `support_interface_acceleration` from `preset.support_interface_acceleration`
    if `> 0`, otherwise from `preset.default_acceleration`; maps `support_jerk`
    from `preset.support_jerk` if `> 0`, otherwise from `preset.default_jerk`.
  - Preserves user-tuned support geometry (`support_top_z_distance`,
    `support_type`, interface spacing/pattern, tree branch geometry).
- **`SupportPresetScope::FullSupport`:**
  - Overlays all `SpeedsAndDynamics` keys plus `independent_support_layer_height`
    and support/tree/raft geometry keys (including S3 tree/support parameters
    and S4 `support_bridge_*` keys).
  - Explicitly excludes `enable_support`, S5 vertical stability keys
    (`support_vertical_stability`, `support_stability_*`), preset reference keys
    themselves, printer hardware flags (`support_cooling_filter`,
    `support_air_filtration`, `support_chamber_temp_control`,
    `support_multi_bed_types`), and all model wall/infill/travel keys.
