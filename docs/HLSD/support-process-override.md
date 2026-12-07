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

## Support process preset mapping (`SupportPreset.hpp/.cpp`, `Tab.cpp`)

The Support page in both Global Process (`TabPrint`) and Per-Object
(`TabPrintModel`) exposes `support_process_preset` and
`support_process_preset_scope` with **Apply** and **Reset** controls.

`apply_support_preset_to_config(dst, src_preset, scope)` maps keys in a single
undoable operation:

- **`SupportPresetScope::SpeedsAndDynamics` (default):**
  - Copies `support_speed`, `support_interface_speed`,
    `small_support_perimeter_speed`, `small_support_perimeter_threshold`,
    `support_line_width`, `support_flow_ratio`, and
    `independent_support_layer_height`.
  - Sets `support_acceleration` from `src_preset.support_acceleration` if `> 0`,
    otherwise from `src_preset.default_acceleration` (allowing stock fast
    presets to transfer their high support motion dynamics without modifying
    the model's `default_acceleration`).
  - Sets `support_interface_acceleration` from
    `src_preset.support_interface_acceleration` (or `0` to inherit
    `support_acceleration`), and `support_jerk` from `src_preset.support_jerk`
    if `> 0`, otherwise `src_preset.default_jerk`.
  - Preserves user-tuned support geometry (`support_top_z_distance`,
    `support_type`, interface spacing/pattern, tree branch geometry).
- **`SupportPresetScope::FullSupport`:**
  - Copies all `SpeedsAndDynamics` keys plus remaining `support_*`,
    `tree_support_*`, and `raft_*` keys from `src_preset` (excluding
    `enable_support`), still never modifying model wall, infill, or global
    `default_acceleration` / `default_jerk` keys.
- **Reset (`reset_support_preset_on_config`):**
  - Clears `support_process_preset` and resets `support_acceleration`,
    `support_interface_acceleration`, `support_jerk`,
    `support_max_volumetric_speed`, and `dont_slow_down_support` back to
    defaults.
