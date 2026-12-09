# Multi-Wall & Solid Continuous Fermat-Helix Spiral Vase — High Level Design

## Purpose and scope

Standard Spiral Vase mode (`spiral_mode`) extrudes a single outer wall while
ramping `Z` continuously by one layer height per revolution. Multi-wall and
solid Fermat spiral vase mode (`spiral_mode_walls > 1` or `spiral_mode_solid`)
extends that single continuous helix to `N` concentric walls—or all the way to
the center of a single-island cross section—with zero vertical seams, zero
retractions, zero wall-crossing nozzle collisions, and exact
`ΔZ = 1.0 × layer_height` on every wall.

When `spiral_mode` is disabled, or when `spiral_mode_walls == 1` and
`!spiral_mode_solid`, the Fermat generator is not invoked and single-wall spiral
vase behavior is unchanged.

## Config isolation from `wall_loops`

Multiple stock subsystems (`PrintConfig::normalize_fdm`, `normalize_fdm_1`,
`ConfigManipulation::show_spiral_mode_settings_dialog`, and `PartPlate`) assume
that `spiral_mode` forces `wall_loops = 1`. Multi-wall spiral vase therefore
uses three dedicated `PrintConfig` options rather than relaxing `wall_loops`:

- `spiral_mode_walls` (`coInt`, default `1`, range `1–100`)
- `spiral_mode_solid` (`coBool`, default `false`)
- `spiral_mode_blend_length` (`coFloat`, default `4.0` mm, range `0.5–20.0`)

`spiral_mode_smooth` (and `spiral_mode_max_xy_smoothing`) is disabled in both
the UI (`ConfigManipulation.cpp`) and `SpiralVase::process_layer()` whenever
multi-wall spiral is active, because `nearest_point_on_lines()` on single-wall
smoothing would snap outer-wall vertices onto adjacent inner walls.

## Fermat radial ordering invariant

Given `N` nested concentric rings `W_0, W_1, …, W_{N-1}` (`W_0` outermost,
`W_{N-1}` innermost), alternating inward on even layers and outward on odd
layers with continuous `Z` ramp causes `ΔZ` on `W_0` to alternate between `0`
and `2h`. Instead, `fermat_ring_order(N)` visits rings in the same Fermat order
on every spiral layer:

- All even rings inward: `0, 2, 4, …`
- All odd rings outward: `…, 5, 3, 1`
- Final 1-step blend `W_1 → W_0` closing directly into the next layer's `W_0`.

This yields three structural guarantees:

1. **Exact layer height:** Every ring `W_j` is visited at the same phase in
   every cycle, so `Z_{k+1}(W_j, θ) - Z_k(W_j, θ) = h` everywhere.
2. **Collision-free radial crossings:** Every ring prints at a strictly higher
   `Z` than both already-printed neighbors (`W_{j-1}` and `W_{j+1}`), and every
   2-step radial transition (`W_0 → W_2`, `W_3 → W_1`, …) crosses the skipped
   track at least `h / N` above the previously printed bead.
3. **Automatic bottom/top wedges:** `SpiralVase`'s existing `transition_in`
   (scaling `E` by `len / total_layer_length`) and `transition_out` (flat top
   pass scaled by `1 - factor`) produce exact tapered start/end wedges on every
   ring without special-case extrusion math.

## Geometry generation (`SpiralFermat.hpp/.cpp`)

`generate_fermat_spiral_layer()` is a pure, stateless function called from
`LayerRegion::make_perimeters()` on spiral layers (`layer_id >= bottom_shell_layers`
and `print_z >= bottom_shell_thickness - EPSILON`):

1. **Single-loop safety gate:** `W_0` is inset from the largest outer contour by
   `0.5 * ext_perimeter_width`, `W_1` by `0.5 * (ext_perimeter_spacing + perimeter_spacing)`,
   and deeper rings by `perimeter_spacing`. Inset stops immediately (`N_eff = j`)
   if `offset_ex` is empty, splits into `> 1` disconnected islands, introduces
   holes, or drops below `4 * perimeter_spacing` in perimeter. If `N_eff <= 1`,
   it returns an empty `ExtrusionMultiPath` so `LayerRegion::make_perimeters()`
   falls back cleanly to `PerimeterGenerator::process_classic()`.
2. **Stateless TBB-safe phase alignment:** `PrintObject::make_perimeters()`
   processes layers in parallel via TBB, and Clipper2 `offset()` does not
   preserve vertex `0` angle across layers. Every ring is normalized to the
   configured `wall_direction`, and `W_0` is anchored deterministically by
   intersecting a fixed `-Y` ray from `object.bounding_box().center()` with
   `W_0` (subdividing the hit edge), keeping consecutive layers XY-aligned
   without shared mutable state.
3. **Smooth transitions & continuity:** Each ring walks `perimeter - L_blend`
   and blends over `L_blend = min(blend_length_scaled, 0.25 * min(len_cur, len_next))`
   using a `C¹` cosine S-curve `s = 0.5 * (1 - cos(π t))`. The final `W_1 → W_0`
   blend terminates at `W_0[0]`. All segments are packed into one non-reversible
   `ExtrusionMultiPath` (`can_reverse = false`) with exact endpoint continuity
   (`paths[i].last_point() == paths[i+1].first_point()`), assigning
   `erExternalPerimeter` + `ext_perimeter_flow` to `W_0`'s body and
   `erPerimeter` + `perimeter_flow` to inner rings and transitions.

## Pipeline constraints

- **`LayerRegion.cpp` unpacking:** The single `ExtrusionMultiPath` is appended
  into an `ExtrusionEntityCollection` with `no_sort = false` so
  `ObjectByExtruder::Island::Region::append()` unpacks the path directly into
  `region.perimeters` for `GCode::extrude_perimeters()` while keeping
  `perimeters.items_count() == 1` (which activates `result.spiral_vase_enable`).
- **Single-loop fallback (`PerimeterGenerator.cpp`):** On spiral layers where
  Fermat is inactive or returns empty, `PerimeterGenerator::process_classic()`
  clears interior holes, forces `loop_number = 0`, skips thin-wall detection
  and gap fill, and keeps only the largest outer loop whenever
  `offsets.size() + offsets_with_smaller_width.size() > 1`.
- **`GCode.cpp` wipe guard:** `extrude_multi_path()` skips `m_wipe.update_path()`
  when `m_enable_loop_clipping` is false (active spiral layer).
- **`SpiralVase.cpp` state & geometry:** `SpiralVase` owns a copy of the active
  object's `PrintConfig`, resets per-object state between `ByObject` prints,
  uses `LayerResult::is_last_layer` (raft-safe), matches `min_segment_length`
  filtering across length and ramp passes so layers reach exact target `Z`,
  uses `line.new_X(reader)` / `line.new_Y(reader)` with degenerate-segment
  guards in `smooth_spiral`, and preserves the pre-extrusion move at `Z_bottom`
  on the first spiral transition layer.

## Compatibility normalization & Stage B gate

### Precedence (`spiral_mode` wins)

Whenever `spiral_mode` is enabled—globally, on a plate (`PartPlate` /
`PlateModifierHost::apply_to_config`), or on an individual `ModelObject`—
`ensure_spiral_vase_compatible()` and the `PrintApply` region/object/print
normalizers (`normalize_spiral_vase_print_config`,
`normalize_spiral_vase_object_config`, `normalize_spiral_vase_region_config`)
deterministically force the vase-compatible key set (`wall_loops = 1`,
`alternate_extra_wall = false`, `top_shell_layers = 0`,
`sparse_infill_density = 0%`, `enable_support = false`,
`enforce_support_layers = 0`, `detect_thin_wall = false`,
`overhang_reverse = false`, `seam_slope_type = None`, and no layer-change
retraction). Plate-level `spiral_mode` overrides conflicting
`PlateModifierHost` keys, and `PlateModifierHost::apply_to_config()` strips
mirrored `kPlateSyncKeys` before applying `plate_config` so resetting a plate
setting to "Same as Global" never leaks stale host values.

### Unified bottom-shell, brim, and skirt gating

- **Bottom shells (`is_below_spiral_bottom_shell`):** All pipeline stages
  (`PrintObject::detect_surfaces_type`, `discover_vertical_shells`,
  `PrintObjectSlice`, `LayerRegion::make_perimeters`, and `GCode` Stage B)
  share one predicate: when `bottom_shell_layers == 0`, `bottom_shell_thickness`
  does not hold layers out of spiral mode; layer `0` (`first_layer`) always
  remains flat on the bed so `SpiralVase` never starts ramping from `Z = 0`.
- **Brim & bonding collar:** When `brim_bonding_height == 0`, Stage B uses
  `brim_height` only (identical to stock). When `brim_bonding_height > 0`,
  spiral starts after `max(brim_height, brim_bonding_height)` layers by design
  so the bonding collar prints flat before helical climbing begins.
- **Skirt gate:** `skirt_height` only delays spiral when an active skirt is
  actually printed (`skirt_loops > 0 && print.has_skirt()`). Stale
  `skirt_height` values with `skirt_loops == 0` do not block spiral mode.

### No silent disable (Stage B diagnostics)

`GCode::process_layer()` records per-layer Stage B gating and disable reasons
in `GCode::SpiralVaseDiagnostics` (perimeter entity count, fill entity count,
support layers, multi-object/multi-instance layer groups, infinite skirt /
draft shield, toolchange layers, and brim/skirt/bottom-shell height when zero
layers spiraled). After exporting layers, if `spiral_mode` was active on any
object and either zero layers spiraled or eligible spiral layers were disabled,
`GCode::do_export()` logs a warning and emits a single aggregated
`PrintStateBase::SlicingSpiralVaseWarning` notification naming the concrete
causes.
