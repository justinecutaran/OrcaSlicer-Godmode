# Geometry-Aware Overhang Profiles (Straight / Convex / Concave) — High Level Design

## Purpose and scope

Straight overhangs, convex curved overhangs (e.g. external male threads, outer bosses, rounded exterior corners), and concave curved overhangs (e.g. internal female threads, holes, inside fillets) experience opposite filament-tension physics:

- **Convex overhangs:** Circumferential tension in the molten bead pulls radially inward *toward* the solid wall and lower layer, clamping the bead into place.
- **Concave overhangs:** Circumferential tension pulls radially inward *into open air* across the bore (\(F \propto T / R\)). Reduced bridge flow, high speed, and aggressive cooling cause the bead to detach and bowstring as straight chords across the cavity.
- **Straight overhangs:** Zero curvature; governed by vertical sag vs. interlayer bonding.

In stock OrcaSlicer, `LayerRegion::bridging_flow()` feeds straight-bridge `bridge_flow` directly into `erOverhangPerimeter`, `GCode::extrude_path()` defaults `erOverhangPerimeter` speed to `bridge_speed`, and `ExtrusionQualityEstimator` evaluates only 2D overlap distance (`CURVATURE = false`) with no distinction between concave and convex arcs.

When `enable_geometry_overhangs` is enabled, OrcaSlicer Godmode classifies every overhanging perimeter segment into **Straight**, **Convex**, or **Concave** and applies independent speed, flow (decoupled from `bridge_flow`), acceleration, fan speed, and selective `Inner/Outer` wall ordering on concave overhang islands. When disabled (default `false`), the pipeline follows the stock fast path and produces byte-identical executable G-code.

## Orientation-invariant classification (`OverhangGeometry`)

`classify_polyline_overhang_geometry()` in `src/libslic3r/GCode/OverhangGeometry.cpp` classifies each segment \(i\) (`points[i] -> points[i+1]`) of an unscaled perimeter polyline against the lower layer's `AABBTreeLines::LinesDistancer<Linef3>` (`prev->lslices`):

1. **Overhang gate:** Computes `overhang_pct = (1 - clamp(overlap, 0, 1)) * 100`. Segments below `overhang_geometry_min_overhang` return `OverhangGeometryType::None` unless `path.role() == erOverhangPerimeter`.
2. **Midpoint window walk:** From segment midpoint \(M\), walks backward and forward by `half_window = min(1.5 mm, 0.25 * total_len)` along the polyline (wrapping across closed loop seams, clamping at open path endpoints) to obtain \((P_{\text{back}}, M, P_{\text{front}})\).
3. **Exact Menger curvature:** Computes circumcircle curvature \(\kappa = \frac{2 | (M - P_{\text{back}}) \times (P_{\text{front}} - M) |}{a \cdot b \cdot c}\). If \(\kappa < 1 / \text{overhang\_geometry\_max\_radius}\), returns `OverhangGeometryType::Straight`.
4. **Tension-pull direction & signed-distance gradient:** Computes the unit inward-pull vector \(\hat{\delta} = \text{unit}(\hat{u}_2 - \hat{u}_1)\), which points strictly toward the center of curvature and is **100% invariant to loop reversal** (e.g. `overhang_reverse`). Probes the lower-layer signed distance field at \(M \pm \varepsilon \hat{\delta}\) (\(\varepsilon = 0.05\text{ mm}\), where negative = inside lower layer, positive = air):
   - \(d(M + \varepsilon \hat{\delta}) > d(M - \varepsilon \hat{\delta})\): tension pulls away from lower material into empty air \(\Rightarrow\) **Concave**.
   - \(d(M + \varepsilon \hat{\delta}) < d(M - \varepsilon \hat{\delta})\): tension pulls into lower material \(\Rightarrow\) **Convex**.

## Selective concave `Inner/Outer` wall ordering (`PerimeterGenerator`)

`island_has_concave_overhang()` reuses the same curvature and signed-distance gradient check on island contours and holes (after a fast `diff` reject against expanded `lower_slices`). In both Classic and Arachne perimeter generators (`src/libslic3r/PerimeterGenerator.cpp`), when `enable_geometry_overhangs && overhang_concave_inner_first && overhang_wall_order == owoDefault`, any island containing a concave overhang automatically switches to `WallSequence::InnerOuter` so inner walls print first as a lateral weld anchor, while convex overhang islands (e.g. male screws on the same plate) keep the global `wall_sequence`.

## Per-segment G-code & cooling emission (`ExtrusionProcessor`, `GCode`, `CoolingBuffer`)

- **`ExtrusionProcessor.hpp`:** Extends `ProcessedPoint` with `{ geom_type, flow_multiplier, acceleration, fan_speed }` and invokes `classify_polyline_overhang_geometry()` when `geom_cfg != nullptr && geom_cfg->enabled`.
- **`GCode.cpp`:**
  - Ensures `prepares_overhang_estimator()` and `need_overhang_detection` activate when `enable_geometry_overhangs` is enabled (even if `enable_overhang_speed` is off), and passes `max(fan_overlap_threshold, 1 - min_overhang_pct/100)` so long perimeter spans split cleanly at the overhang threshold.
  - On `erOverhangPerimeter`, divides out `m_config.bridge_flow` before multiplying by `overhang_<g>_flow` only when `!path.unscaled_bridge_flow` (`ExtrusionPath::unscaled_bridge_flow` marks Arachne `thick_bridges = false` overhang paths whose cross-section was built via `Flow::with_width` without `bridge_flow`), ensuring both Classic and Arachne apply exact `overhang_<g>_flow` without inflating Arachne overhangs by `1 / bridge_flow`. Caps absolute geometry speeds against wall speed (not `bridge_speed`), against `point.speed` on extreme cantilevered overhangs (`overlap <= 0.15f`, i.e. `>= 85%` unsupported, so `overhang_4_4_speed` is never overridden upward), and against max volumetric speed (`effective_cap_mvs / (_mm3_per_mm * flow_mult)`).
  - `Wipe::update_path()` truncates non-inward loop wipes and reverse multipath wipes before any `erOverhangPerimeter` or bridge segment so wipe-on-retract never drags across freshly bridged or cantilevered mid-air strands at wipe speed (while preserving `wipe_inward` offsets onto supported inner walls).
  - Emits per-segment `dE * flow_multiplier`, dynamic acceleration transitions, and `;_OVERHANG_GEOM_FAN_START <pct>` / `;_OVERHANG_GEOM_FAN_END` markers (automatically closed whenever leaving a geometry-overhang segment or entering any other path).
- **`CoolingBuffer.cpp`:** Parses `TYPE_OVERHANG_GEOM_FAN_START` / `TYPE_OVERHANG_GEOM_FAN_END`, respects first-layer cooling suppression (`close_fan_the_first_x_layers`), and applies the requested `0–100%` fan speed with priority below `bridge_tier_fan_active` and above binary `TYPE_OVERHANG_FAN_START`.

## Configuration & backward compatibility

All 16 overhang options live in `PrintRegionGeometryOverhangConfig` (`Quality → Overhangs`) and all 14 outer-wall options live in `PrintRegionGeometryOuterWallConfig` (`Quality → Walls and surfaces`), both exposed globally, per-object, per-plate, per-modifier, and in height ranges (`PrintConfig.hpp/.cpp`, `Preset.cpp`, `PrintObject.cpp`, `Tab.cpp`, `ConfigManipulation.cpp`, `GUI_Factories.cpp`).

## Geometry-aware outer wall profiles (overhang-independent)

`classify_polyline_wall_geometry()` reuses the exact Menger curvature + tension-pull signed-distance gradient against the **current layer's** lazily cached boundary tree (`ExtrusionQualityEstimator::current_layer_boundaries(m_layer)`, built once per layer from `m_layer->lslices` only when `enable_outer_wall_geometry` is true). It runs on `erExternalPerimeter` and `erOverhangPerimeter` even when `enable_overhang_speed` and `enable_geometry_overhangs` are disabled or the segment has `0%` overhang:

- **Precedence with `enable_geometry_overhangs`:** On overhanging segments classified by Feature #36, Feature #36 governs flow and fan (falling back to the outer-wall profile when Feature #36 leaves a field inherited) while speed and acceleration enforce the stricter (lower) cap across both profiles. On `0%`-overhang supported arcs of the same bore or helical thread, the outer-wall profile caps speed/acceleration/flow/fan cleanly instead of jumping back to full `outer_wall_speed`.
- Changing any of the per-geometry speed/flow/acceleration/fan options invalidates only `psGCodeExport` for instant reslicing.
