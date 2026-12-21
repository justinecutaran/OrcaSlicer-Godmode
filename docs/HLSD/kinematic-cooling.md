# Kinematic Layer-Cooling Estimator & Off-Part Cooling Dwell

## Purpose

Stock `CoolingBuffer` estimates layer duration solely from `line.length / line.feedrate`, ignoring acceleration ramps, junction cornering deceleration, and non-extrusion kinematic overhead — causing `slow_down_layer_time` to overshoot on corner-heavy small layers while still failing to hold minimum layer time on thin upper stems once adjustable moves reach `slow_down_min_speed` under `dont_slow_down_outer_wall`.

## Architecture

1. **Trapezoidal / Triangular Kinematic Segment Estimator (`src/libslic3r/GCode/KinematicCooling.{hpp,cpp}`):**
   - `estimate_trapezoidal_segment_time_sec` computes segment entry/exit junction speed bounds from the cosine of consecutive XY tangent directions (`v_j = min(v_prev, v_cmd, jerk / max(0.05, sqrt(2*(1 - cos_theta))))`) and evaluates exact two-sided trapezoidal or peak-limited triangular motion duration `>= L / F`.
   - `CoolingBuffer::parse_layer_gcode` tracks live print/travel accelerations from `M204 P/T/S` commands (falling back to `default_acceleration` and `travel_acceleration`).
   - On adjustable extrusion blocks, nominal `L / F` stays in `CoolingLine::time` so `new_feedrate_to_reach_time_stretch`'s exact algebraic stretch invariant holds without assertion drift, while acceleration ramp overhead (`t_kin - L/F`) accumulates in `PerExtruderAdjustments::kinematic_overhead_sec`. On non-adjustable moves (`G0` travels, retractions, unadjusted outer walls), `t_kin` populates `CoolingLine::time` directly.

2. **State-Invariant Off-Part Cooling Dwell (`build_off_part_cooling_dwell_gcode`):**
   - When `cooling_dwell_off_part` is enabled and `layer_time_stretched < slow_down_layer_time` after adjustable moves hit `slow_down_min_speed`, `CoolingBuffer::process_layer` parks the nozzle `>= 12 mm` outside the layer's extruded XY bounding box (clamped inside `printable_area`), retracts if unretracted, dwells `G4 P<ms>` up to `cooling_dwell_max_seconds`, returns to the exact prior `(X, Y)`, deretracts, and restores the exact prior `E` (under `M82` or `M83`) and feedrate `F`.
   - Post-dwell effective layer time is passed into `apply_layer_cooldown` so part-cooling fan interpolation reflects true substrate cooling time.
