# Built-In Multi-Patch Z-Offset Calibration (`Calib_Z_Offset`)

## Purpose

Provide a single-plate, fast first-layer Z-offset sweep (**Calibration → Z-Offset (Multi-Patch)**) so users can empirically dial in squish for Smooth PEI, Textured PEI, or aftermarket CryoGrip sheets in one 2–3 minute print and apply the winning offset directly into a Persistent Bed Type Profile or the active plate's `plate_z_offset`.

## Architecture

### 1. Calibration Mode & Geometry (`src/libslic3r/calib.{hpp,cpp}`)
- `CalibMode::Calib_Z_Offset` activates per-patch Z-offset emission in `GCode::do_export()`.
- `Calib_Params` carries `z_offset_safety_floor` (default `-0.20 mm`) and `z_offset_allow_below_floor` (default `false`).
- `compute_z_offset_calib_steps(start, end, step)` produces stepped deltas strictly ordered **descending** (highest `+` Z first, closest `-` Z last) so any dangerously low patch prints last and can be aborted safely.
- `make_z_offset_patch_mesh(patch_size_mm, first_layer_height_mm, embossed_label, delta_mm)` generates a 1-layer square (`initial_layer_print_height` thick) plus an optional 2-layer 7-segment embossed delta tab along the top edge so peeled squares remain identifiable.
- Patch deltas are serialized deterministically into each generated `ModelObject`'s name via `format_z_offset_patch_name()` and parsed back during G-code export via `parse_z_offset_patch_delta()`.

### 2. G-Code Export & Safety Constraints (`src/libslic3r/GCode.{hpp,cpp}`)
- When `calib_mode == CalibMode::Calib_Z_Offset`:
  - `sequence_groups` in `GCode::do_export()` are sorted by descending patch delta before iterating, guaranteeing highest-to-lowest print order even if object indices change.
  - Each patch's total effective Z-offset (`baseline + delta`) is clamped via `clamp_z_offset_calib_total()` to `>= z_offset_safety_floor` (`-0.20 mm`) unless `z_offset_allow_below_floor` is explicitly set.
  - **Bambu Lab (`is_BBL_printer()`):** Emits additive `G29.1 Z<total>` right before each patch (preserving any existing `machine_start_gcode` `G29.1 Z` and active Bed Type / Plate Z-offset baseline) and restores `G29.1 Z<baseline>` before `machine_end_gcode`.
  - **Klipper (`GCodeFlavor::gcfKlipper`):** Emits `SET_GCODE_OFFSET Z=<effective_delta> MOVE=1` per patch and restores `SET_GCODE_OFFSET Z=0 MOVE=1` before `machine_end_gcode`.
  - **Marlin / RepRap / Generic:** Sets `m_calib_z_patch_shift` for the patch, applied inside `GCode::effective_z_offset()` with a `>= 0.05 mm` Z floor, and resets to `0.0` at print end.
- Normal prints (`calib_mode != Calib_Z_Offset`) bypass all Z-offset calibration paths completely.

### 3. GUI & One-Click Apply (`CalibZOffsetDialog.{hpp,cpp}`, `MainFrame.{hpp,cpp}`, `Plater.{hpp,cpp}`)
- `Plater::calib_z_offset_plate()` clears/prepares a calibration plate in `PrintSequence::ByObject` mode with `elefant_foot_compensation = 0`, spawns the generated patch objects, and arranges them cleanly on the bed.
- `CalibZOffsetDialog` previews the exact print sequence, active bed-type baseline, and safety floor clamps live, includes an inline Visual Reading Guide, and offers 1-click Apply into either the persistent active `BedTypeHardwareProfile` or the active plate's `plate_z_offset`.

## Verification
- `tests/fff_print/test_calib_z_offset.cpp` (`[CalibZOffset]`) verifies descending step ordering, mesh geometry, Bambu `G29.1 Z` additive composition + baseline restore, `-0.20 mm` safety floor clamping, Klipper `SET_GCODE_OFFSET` emission + restore, Marlin direct Z-shift, and zero regression on normal prints.
