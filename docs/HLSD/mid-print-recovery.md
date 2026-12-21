# Built-In Mid-Print Recovery Generator (`MidPrintRecovery`)

## Purpose

Recovering a paused, jammed, or power-interrupted long print previously required manually splicing G-code lines in a text editor — risking catastrophic toolhead collisions if full bed-mesh probing (`G29`) or center Z-homing (`G28`) was left intact, or causing layer shifts and under-extrusion if modal state (extruder `T<n>`, temperatures, fan speeds, Pressure Advance, Z-offset, E mode, acceleration, and feedrate) was not reconstructed at the exact resume line.

## Architecture (`src/libslic3r/GCode/MidPrintRecovery.{hpp,cpp}`)

1. **Layer & Cumulative Footprint Indexing (`analyze_gcode_for_recovery`):**
   - Scans sliced `.gcode` once to index every printable layer (`; CHANGE_LAYER` / `;LAYER_CHANGE`), recording nominal `z_mm`, extruding move count, first extrusion coordinates, and the cumulative XY bounding box `[cum_min_x..cum_max_x, cum_min_y..cum_max_y]` of all plastic already on the build plate up through that layer.
   - `snap_caliper_z_to_layer()` maps a caliper-measured part height directly to the nearest sliced layer.
2. **Collision-Free Bare-Bed Z-Homing (`find_safe_bare_bed_home_point`):**
   - Evaluates candidate bare-plate coordinates (`Rear Center`, `Front Center`, `Front-Left`, `Front-Right`, `Rear-Left`, `Rear-Right`) against the printed part's cumulative XY footprint inflated by `toolhead_clearance_mm` (`36 mm`).
   - Automatically falls back to **Top-of-Part Nozzle Touch (`G92 Z<resume_z>`)** with a user warning if the printed footprint covers the entire plate, and warns when `resume_z > 38 mm` so gantry rod clearance is verified.
3. **Exact Modal State Replay & Firmware Preamble Generation (`generate_recovery_gcode`):**
   - Replays G-code from line 0 to the exact `(target_layer_num, target_step_offset)` move to capture active tool `T<n>`, printing nozzle/bed temperatures, part/aux/chamber fan PWMs, Pressure Advance (`M900` / `SET_PRESSURE_ADVANCE`), Z-offset (`G29.1` / `SET_GCODE_OFFSET`), `M83`/`M82` + `current_e`, `M204` acceleration, active `F` feedrate, `M73`, and Bambu `M624` object label.
   - Generates hardware-safe preambles for **Bambu Lab A1 / A1 Mini** (`G380 S2 Z25` lift, `G29.2 S1` saved mesh, left purge-wiper prime/flick, optional front clear-zone prime line), **Klipper** (`BED_MESH_PROFILE LOAD=default`), and **Marlin / RepRap** (`M420 S1`), travels overhead at `safe_lift_z = max(entry_z + clearance, 15.0)` to `(entry_x, entry_y)`, descends gently, unretracts, restores `F`, and appends all remaining G-code through `machine_end_gcode`.
