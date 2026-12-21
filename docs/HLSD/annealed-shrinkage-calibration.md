# Annealed Shrinkage Compensation & Dimensional Calibration Studio

## Purpose

Semi-crystalline and fiber-filled engineering filaments (PA6-CF, PET-CF, PPA-CF, PPS-CF, annealed PLA/PETG) exhibit distinct dimensional changes **as-printed** versus **post-annealing** — commonly shrinking in X/Y (`< 100%`) while expanding slightly in Z (`> 100%`). Maintaining duplicate filament presets solely to swap shrinkage percentages causes profile drift across temperatures, cooling, pressure advance, and flow settings, and users frequently need to print both annealed and un-annealed parts on the same build plate.

This subsystem adds:
1. **Per-filament post-annealing X/Y/Z shrinkage overrides** stored alongside standard shrinkage on the same filament preset, plus optional **per-filament standard and annealed X-Y contour/hole compensation overrides** (`filament_xy_contour_compensation`, `filament_xy_hole_compensation`, `filament_annealed_xy_contour_compensation`, `filament_annealed_xy_hole_compensation`) that follow the `use_annealed_shrinkage` toggle.
2. **Native printer-level XY skew compensation (`printer_xy_skew_deg`)** baked directly into `PrintObject` transformations and multi-object bed shifts so toolpath Preview and G-code are square without external Python scripts.
3. **A slice-time `Annealed shrinkage` toggle (`use_annealed_shrinkage`) on `PrintObjectConfig`** under **Others → Special mode**, supporting Global, Per-Plate, and Per-Object overrides so annealed and un-annealed objects can coexist on the same plate.
4. **An integrated Dimensional Shrinkage Calibration Studio** combining the 10-point CaliFlower XY & Skew diagnostic with dual `100 mm` / `50 mm` Z-calibration towers, automatic legacy `post_process` XY scaling script detection & 1-click fold/removal, side-by-side persistent As-Printed + Annealed measurement tables, a locked Printed Baseline snapshot, and one-click preset application.

## Configuration & Slicing Semantics

### Config Keys (`PrintConfig.{hpp,cpp}`, `Preset.cpp`, `Print.{hpp,cpp}`, `PrintObject.cpp`)

| Key | Scope | Type | Default | Range |
|---|---|---|---|---|
| `printer_xy_skew_deg` | Printer preset | `coFloat` | `0.0°` | `-10..+10°` |
| `filament_xy_contour_compensation` | Filament preset (`Setting Overrides`) | `coFloatsNullable` | `nil` (inherit Process) | `-5..+5 mm` |
| `filament_xy_hole_compensation` | Filament preset (`Setting Overrides`) | `coFloatsNullable` | `nil` (inherit Process) | `-5..+5 mm` |
| `filament_annealed_xy_contour_compensation` | Filament preset (`Setting Overrides`) | `coFloatsNullable` | `nil` (inherit Standard/Process) | `-5..+5 mm` |
| `filament_annealed_xy_hole_compensation` | Filament preset (`Setting Overrides`) | `coFloatsNullable` | `nil` (inherit Standard/Process) | `-5..+5 mm` |
| `filament_annealed_shrinkage_compensation_x` | Filament preset | `coPercents` | `100%` | `50–150%` |
| `filament_annealed_shrinkage_compensation_y` | Filament preset | `coPercents` | `100%` | `50–150%` |
| `filament_annealed_shrinkage_compensation_z` | Filament preset | `coPercents` | `100%` | `50–150%` |
| `use_annealed_shrinkage` | `PrintObjectConfig` (Global / Plate / Per-Object `Others → Special mode`) | `coBool` | `false` | `false/true` |

Placing `use_annealed_shrinkage` on `PrintObjectConfig` (`s_Preset_print_options`) exposes it automatically through OrcaSlicer's standard inheritance chain (**Object override → Plate override → Global Process preset**), persists cleanly in `.3mf` project files, and invalidates only affected objects' `posSlice` step when toggled (`PrintObject.cpp`).

### Per-Object Shrinkage Evaluation (`Print::update_shrinkage_compensation` & `Print::shrinkage_compensation_for_object`)

Let \(M_x = 100 / \text{printer\_shrinkage\_compensation\_x}\) and \(M_y = 100 / \text{printer\_shrinkage\_compensation\_y}\).

`Print::update_shrinkage_compensation()` precomputes both standard (`m_shrinkage_compensation`) and annealed (`m_annealed_shrinkage_compensation`) vectors, checking multi-filament uniformity independently for each mode:

- **Standard mode (`obj_cfg.use_annealed_shrinkage == false`):** Behavior is byte-identical to stock + Feature #5:
  \[
  S_x = M_x \cdot \frac{100}{\text{filament\_shrink}} \cdot \frac{100}{\text{filament\_shrinkage\_compensation\_x}}, \quad
  S_y = M_y \cdot \frac{100}{\text{filament\_shrink}} \cdot \frac{100}{\text{filament\_shrinkage\_compensation\_y}}, \quad
  S_z = \frac{100}{\text{filament\_shrinkage\_compensation\_z}}
  \]
- **Annealed mode (`obj_cfg.use_annealed_shrinkage == true`):** Annealed X/Y/Z values completely replace `filament_shrink` and `filament_shrinkage_compensation_{x,y,z}` while preserving printer-level mechanical X/Y multiplication:
  \[
  S_x = M_x \cdot \frac{100}{\text{filament\_annealed\_shrinkage\_compensation\_x}}, \quad
  S_y = M_y \cdot \frac{100}{\text{filament\_annealed\_shrinkage\_compensation\_y}}, \quad
  S_z = \frac{100}{\text{filament\_annealed\_shrinkage\_compensation\_z}}
  \]
  `100%` on any axis is treated as a literal physical value (no fallback to standard shrinkage), and values `> 100%` shrink the sliced dimension to compensate for post-annealing expansion (typical along Z).

Every per-object slicing consumer queries `Print::shrinkage_compensation_for_object(obj_cfg)`:
- Instance XY/Z transform generation (`print_objects_from_model_object` in `PrintApply.cpp`)
- Per-object layer slicing parameters (`PrintObject::update_slicing_parameters` in `PrintObject.cpp`)
- Height-range modifier Z-scaling (`LayerRanges` in `PrintApply.cpp`)
- Max printable height validation (`Print::validate` in `Print.cpp`)

### Native Printer XY Skew & Per-Filament XY Contour/Hole Precedence

- **Native XY Skew (`Geometry::Transformation::get_matrix_with_applied_shrinkage_compensation`):** When `printer_xy_skew_deg != 0`, post-multiplies the shrinkage scale matrix by \(\begin{pmatrix} 1 & \tan\theta_{\text{skew}} \\ 0 & 1 \end{pmatrix}\) and shifts multi-object bed offsets along X by \((y - y_{\text{bed\_center}})\tan\theta_{\text{skew}}\). Disabled (`0°`) produces a bit-for-bit identical transform.
- **XY Contour & Hole Resolution (`apply_filament_xy_compensation_overrides` in `PrintApply.cpp`):** Precedence per object is **Explicit Object override > Explicit Plate override > Filament Annealed override (when `use_annealed_shrinkage` is true) > Filament Standard override > Global Process `xy_contour_compensation` / `xy_hole_compensation`**. When all nullable filament overrides are `nil` (default), behavior is byte-identical to stock.
- **Legacy `post_process` Audit (`ShrinkageAudit.{hpp,cpp}`):** `detect_legacy_xy_post_process()` identifies inline Studio Python scaling scripts and external `scale_xy.py` commands in `post_process`, extracting `sx`, `sy`, `skew_deg`, and equivalent shrinkage percentages so users can fold them into their baseline and strip them in one click without double-compensating.

## Dimensional Shrinkage Calibration Studio (`ShrinkageCalibrationDialog`)

- **UI host:** `ShrinkageCalibrationDialog` (`WebViewHostDialog` subclass) loading `resources/web/dialog/ShrinkageCalibration/index.html`, opened from **Calibration → Dimensional Shrinkage (X / Y / Z & Skew)** (`CalibKind::ShrinkageCalibration`).
- **One-click calibration plate (`Plater::calib_shrinkage_plate`):** Loads bundled `resources/calib/shrinkage/CaliFlower.stl` (`110 × 110 × 5 mm`, scaled in XY by `scale_pct / 100`) alongside procedurally generated `Z_Tower_100mm` (`10 × 10 × 100*scale mm`) and `Z_Tower_50mm` (`10 × 10 × 50*scale mm`) flat-top towers with mid-Z side-embossed height labels (`100` / `50`, leaving top and bottom caliper faces completely flat), optional `6 mm` outer brim on towers, and `enable_arc_fitting = false`.
- **Two-Point Z Slope compensation:** Given average caliper readings \(z_{100}, z_{50}\) and scaled targets \(t_{100}, t_{50}\):
  \[
  r_z = \frac{z_{100} - z_{50}}{t_{100} - t_{50}}, \qquad b_{\text{first-layer}} = z_{50} - r_z \cdot t_{50}
  \]
  Cancels constant first-layer Z-offset squish while reporting the measured first-layer Z bias in mm (with optional direct ratio mode and graceful single-tower fallback).
- **Direct preset application:** Computes chained shrinkage \(\text{newShrink}_i = \text{prevShrink}_i \cdot r_i\) and writes directly into the active Filament preset (Standard X/Y/Z with `filament_shrink` reset to `100%`, or Annealed X/Y/Z), active Printer preset (`printer_shrinkage_compensation_{x,y}`), or active Process preset (`xy_contour_compensation`, `xy_hole_compensation`), refreshing the corresponding `Tab` and marking it dirty for saving.
