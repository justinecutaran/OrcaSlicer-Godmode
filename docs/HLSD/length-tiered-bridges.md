# Length-Tiered Bridge Profiles — High Level Design

## Purpose and scope

A single set of bridge parameters (`bridge_speed`, `bridge_flow`, `bridge_density`,
`bridge_line_width`, `bridge_acceleration`, `overhang_fan_speed`, `thick_bridges`)
cannot simultaneously optimize short spans (which barely sag, sit inside accel/decel
ramps, and finish faster than part-cooling fan spin-up) and long spans (which require
tensioned flow, slower extrusion, and aggressive cooling).

When `enable_length_tiered_bridges` is enabled, OrcaSlicer Godmode partitions
unsupported bridge geometry along its bridging scanlines into three span-length
tiers — **Short** (`<= bridge_tier_short_max_len`), **Medium**
(`<= bridge_tier_medium_max_len`), and **Long** (`> bridge_tier_medium_max_len`) —
and applies independent fill, motion, and cooling settings to each tier. When
disabled (default `false`), the pipeline produces byte-identical stock output.

## Scanline partitioning (`BridgeTierPartition`)

`partition_bridge_by_span_length()` in `src/libslic3r/BridgeTierPartition.cpp`
operates on each unsupported `stBottomBridge` (and optionally `stInternalBridge`
when `bridge_tier_apply_to_internal` is enabled) `ExPolygon` before anchor
expansion in `LayerRegion.cpp`:

1. **Axis alignment:** Rotates the unsupported `ExPolygon` by `-bridge_angle_rad`
   so bridge strands run horizontally along `+X` and scanlines step along `Y` at
   `scan_spacing_mm`.
2. **Chord measurement:** Intersects each scanline with the contour and hole edges
   (half-open Y rule) to compute the maximum unsupported chord length on that row.
3. **Hysteresis classification:** Classifies each scanline into tier `0` (Short),
   `1` (Medium), or `2` (Long) with a configurable `hysteresis_mm` deadband so
   tapered or curved bridge borders do not oscillate across tier boundaries.
4. **Band smoothing:** Groups contiguous same-tier scanlines into Y-bands and
   merges any strip narrower than `min_band_width_mm` (`>= 2 * spacing`) into its
   wider adjacent neighbor, then coalesces matching neighbors.
5. **Fast path & clipping:** If the entire bridge falls into one tier, the original
   `ExPolygon` is returned untouched with zero Clipper distortion. Otherwise, each
   band is clipped in rotated space, rotated back to world coordinates, and returned
   as a `TieredBridgeFragment` carrying `{ expolygon, tier, median_span_mm }`.

## Metadata propagation through fill and G-code

- **`Surface` (`src/libslic3r/Surface.hpp`):** Stores `int8_t bridge_tier` (`-1`
  untiered, `0` Short, `1` Medium, `2` Long) and `float bridge_span_mm`.
- **`LayerRegion` & `Fill` (`LayerRegion.cpp`, `Fill.cpp`):**
  - `SurfaceFillParams` keys on `bridge_tier` so fragments from different tiers are
    never merged into a single fill pass.
  - Per-tier `line_width`, `thick_bridges`, `flow`, and `density` resolve through
    `LayerRegion::bridging_flow()` and `Layer::make_fills()`, with `0` falling back
    to the base bridge setting.
  - Emitted `ExtrusionPath` entities inherit `bridge_tier` (`ExtrusionEntity.hpp`).
- **`GCode` (`src/libslic3r/GCode.cpp`):**
  - `extrude_path()` checks `path.bridge_tier` on `erBridgeInfill` (and
    `erInternalBridgeInfill` when `bridge_tier_apply_to_internal` is active) to
    override `speed` and `acceleration` (falling back to base bridge settings when
    a tier value is `0`).
  - Emits parameterized cooling markers `;_BRIDGE_TIER_FAN_START <pct>` and
    `;_BRIDGE_TIER_FAN_END` around tiered bridge extrusions instead of the binary
    overhang fan marker.
  - Detects straight two-pillar free-spanning `erOverhangPerimeter` lintels (`chord >= 0.95 * len`, both endpoints anchored within `max(1.5 * width, 0.75 mm)` of `prev_layer_boundaries`, interior open-air clearance `> max(1.6 * width, 0.85 mm)`), recovers the true clear pillar gap (`chord + nozzle_diameter`), and applies discrete tier or continuous curve speed, flow, acceleration, and `;_BRIDGE_TIER_FAN_START` cooling even on thin walls that contain zero `erBridgeInfill`, while leaving sloped and curved overhangs on overhang profiles.

## Parameterized fan control & lookahead pre-spin (`CoolingBuffer`)

`CoolingBuffer::apply_layer_cooldown()` in `src/libslic3r/GCode/CoolingBuffer.cpp`
parses `TYPE_BRIDGE_TIER_FAN_START` (with `bridge_tier_fan_speed` in `-1..100`)
and `TYPE_BRIDGE_TIER_FAN_END`:

- A value of `-1` (Short tier default) holds the layer's base fan speed (`m_fan_speed`),
  preventing pointless fan-spin spikes on brief spans.
- A value of `0..100` sets the exact requested fan percentage during the bridge.
- When `bridge_fan_prespin_ms > 0`, a lookahead pass scans backward from each
  tiered bridge start that requests a higher fan speed, accumulating move durations
  up to `bridge_fan_prespin_ms` (stopping at toolchanges or other fan markers and
  skipping the bridge's own speed-header line) to issue the `M106` ramp-up early so
  the fan reaches target RPM as the nozzle enters the span.

## Continuous per-strand interpolation (`bridge_tier_interpolate` & `bridge_length_curve`)

When both `enable_length_tiered_bridges` and `bridge_tier_interpolate` are enabled,
the pipeline avoids cutting bridges into 3 coarse polygon bands and instead
interpolates **speed, flow, density (variable scanline pitch), acceleration, and
fan speed** continuously for every individual bridge strand based on its exact
unsupported span length `L_mm`:

1. **Whole-bridge preservation (`LayerRegion.cpp`, `PrintObject.cpp`):** Each
   detected bridge polygon stays whole (no discrete Short/Medium/Long band cuts)
   and stores its pre-expansion unsupported `ExPolygon` in
   `Surface::bridge_unsupported` (`std::shared_ptr<const ExPolygon>`).
2. **Multi-knot curve resolution (`BridgeTierPartition.cpp`):**
   `resolve_bridge_length_curve()` parses `bridge_length_curve` (compact JSON knot
   array `[{"span":5,"speed":...,"flow":...,"density":...,"accel":...,"fan":...}]`
   derived directly from the Contextual GP in Bayesian Parameter Studio via
   **Derive Smooth Curve** / **Apply Smooth Bridge Curve**), or synthesizes a
   3-knot curve from Short/Medium/Long when empty. `eval_bridge_curve()` evaluates
   each parameter with piecewise-linear interpolation and flat endpoint clamping.
3. **Variable-pitch strand synthesis (`generate_interpolated_bridge_infill()`):**
   Invoked from `Layer::make_fills()` (`Fill.cpp`), rotates the expanded bridge
   and overlapping `bridge_unsupported` polygons by `-bridge_angle_rad`, measures
   each strand's exact unsupported chord `L_mm`, evaluates local flow and pitch,
   advances `y` by the local row pitch without squeezing, and emits serpentine
   `ExtrusionPath` leaves tagged with `bridge_span_mm = L_mm`.
4. **Per-strand G-code overrides (`GCode.cpp`):** `GCode::_extrude_piece()` checks
   `is_interp_bridge` (`path.bridge_span_mm >= 0 && enable_length_tiered_bridges && bridge_tier_interpolate`),
   feeds `eval_bridge_curve()` into speed, acceleration, flow, and parameterized
   `;_BRIDGE_TIER_FAN_START` fan markers (reusing `CoolingBuffer` pre-spin), and
   bypasses stock overhang speed/fan clamping (`!is_any_length_bridge`).
   `Plater::calib_bayesian_batch()` explicitly forces `bridge_tier_interpolate = 0`
   and clears `bridge_length_curve` on calibration coupons so previously applied
   curves never override fresh calibration batches.

## Configuration & backward compatibility

All 28 options live in `PrintRegionBridgeTierConfig` (`PrintConfig.hpp/.cpp`,
`Preset.cpp`, `PrintObject.cpp`, `Tab.cpp`, `ConfigManipulation.cpp`):
- Global controls: `enable_length_tiered_bridges`, `bridge_tier_apply_to_internal`,
  `bridge_tier_interpolate`, `bridge_length_curve`,
  `bridge_tier_short_max_len`, `bridge_tier_medium_max_len`, `bridge_fan_prespin_ms`.
- Per-tier (`short`, `medium`, `long`): `bridge_<tier>_speed`, `bridge_<tier>_flow`,
  `bridge_<tier>_density`, `bridge_<tier>_line_width`, `bridge_<tier>_acceleration`,
  `bridge_<tier>_fan_speed`, `bridge_<tier>_thick_bridges`.

All tier options stay disabled in the GUI until `enable_length_tiered_bridges` is
checked, and every default preserves stock OrcaSlicer `2.5.2` slicing output.
