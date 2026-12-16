# Bambu-Safe Travel-Gated & Deadband-Filtered Adaptive Pressure Advance

## Purpose

Make OrcaSlicer's Adaptive Pressure Advance usable without surface defects on Bambu Lab and Marlin printers whose motion planners drain queued moves on `M900`, while fixing fast-wall feedrate carry-over onto slow islands (such as concave female thread bores and male screws slowed by Features #36/#37).

## Design

### 1. Filament Configuration (`PrintConfig.{hpp,cpp}`, `Preset.cpp`, `Tab.cpp`)
- `adaptive_pa_travel_only` (`ConfigOptionBools`, default `false`): gates PA emission to non-extruding boundaries (`v_e == 0`), disables mid-feature `adaptive_pressure_advance_overhangs` splits in both `GCode.cpp` and UI visibility (`Tab.cpp`), and enables upcoming-island feedrate isolation.
- `adaptive_pa_min_delta` (`ConfigOptionFloats`, default `0.0`): deadband hysteresis threshold suppressing PA updates where `|predicted_pa - m_last_predicted_pa| < max(EPSILON, min_delta)` (always allowing updates on filament/extruder config index change).
- When `adaptive_pa_travel_only == false` and `adaptive_pa_min_delta == 0.0`, execution follows the stock code path byte-for-byte.

### 2. Geometry-Aware Acceleration & Flow Tagging (`GCode.cpp`)
- In `GCode::extrude_path()`, when `requires_segmented_extrusion && !new_points.empty()`, `; PA_CHANGE` propagates `new_points.front().acceleration` (when `> 0`) into `ACCEL:` so geometry-overridden accelerations from Features #36/#37 reach the PA interpolator. Under `adaptive_pa_travel_only`, `new_points.front().flow_multiplier` is similarly applied to `MM3MM:`.

### 3. Travel-Boundary State Machine & Feedrate Isolation (`AdaptivePAProcessor.{hpp,cpp}`)
- `classify_motion_line()` classifies each non-comment G-code line across relative and absolute E modes:
  - `ExtrudingMove`: `G1/G2/G3` with XY/IJ axes and positive E delta outside `WIPE_START..WIPE_END` → sets `m_is_extruding = true`.
  - `NonExtrudingBoundary`: `G0/G1` with X/Y/Z and no E (travel/Z-hop), `G10`, negative E retract, `T<n>`, `WIPE_START`, or `;LAYER_CHANGE` (non-spiral) → sets `m_is_extruding = false`.
  - `Other`: `G1 F...`, `G11`, stationary unretract `G1 E+<val>`, `M204`/`M106`, comments → preserves current boundary state.
- When `adaptive_pa_travel_only == true`:
  - Any `; PA_CHANGE` arriving while `m_is_extruding == true` is suppressed so `M900` is never emitted mid-bead.
  - When `!m_is_extruding`, look-ahead reads the upcoming island's actual feedrates (including inline `F` words and `G1 F...` after intervening `M204`/`M106` lines) and evaluates `adaptive_PA_speed` from `m_max_next_feedrate` directly without `std::max(..., m_current_feedrate)` bleed from prior unrelated features.

## Verification
- `tests/fff_print/test_adaptive_pa_travel_gating.cpp` (`[AdaptivePATravelGating][AdaptivePressureAdvance]`) verifies zero mid-extrusion `M900` emissions, accurate `15 mm/s @ 1500 mm/s²` PA on a concave female bore next to `200 mm/s @ 5000 mm/s²` outer walls, deadband suppression, and byte-identical defaults.
