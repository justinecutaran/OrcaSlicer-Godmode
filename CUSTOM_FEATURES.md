# OrcaSlicer Godmode — Custom Features Added Over Vanilla OrcaSlicer 2.5.2

> **Upstream Credit:** **OrcaSlicer Godmode** is a community fork maintained by Justine Cutaran ([@justinecutaran](https://github.com/justinecutaran)), built on top of **[vanilla OrcaSlicer 2.5.2](https://github.com/OrcaSlicer/OrcaSlicer)** (`f92a7c06`, `Set the Version to 2.5.2`). Full credit for the core slicer, UI, profiles, calibration engine, and open-source ecosystem goes to SoftFever, OrcaSlicer Pte Ltd, and the OrcaSlicer community (as well as its predecessors Bambu Studio, PrusaSlicer, SuperSlicer, and Slic3r). Licensed under **AGPL-3.0**.
>
> **User Guides:**
> - **Full Markdown Guide:** [`docs/GODMODE_FEATURES_GUIDE.md`](docs/GODMODE_FEATURES_GUIDE.md)
> - **Printable PDF Guide:** [`docs/OrcaSlicer_Godmode_Features_Guide.pdf`](docs/OrcaSlicer_Godmode_Features_Guide.pdf)
> - **Bayesian Calibration Beginner Guide:** [`docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md`](docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md)

All additions below preserve backward compatibility with stock `.3mf` project files and printer/filament/process profiles (existing defaults are unchanged).

---

## Table of Contents

1. [Godmode Visibility Mode, Per-Object Process Preset Overrides & Mixed Print Sequence](#1-godmode-visibility-mode-per-object-process-preset-overrides--mixed-print-sequence)
2. [Custom Print-Order Drag-and-Drop & Order-Aware Toolhead Clearance Validation](#2-custom-print-order-drag-and-drop--order-aware-toolhead-clearance-validation)
3. [Multi-Layer Brim (`brim_height`) + Bonding Collar (`brim_bonding_*`)](#3-multi-layer-brim-brim_height--bonding-collar-brim_bonding_)
4. [True Modifier Seam & Outer Wall Merging (`merge_outer_walls`)](#4-true-modifier-seam--outer-wall-merging-merge_outer_walls)
5. [Separate X and Y Shrinkage Compensation](#5-separate-x-and-y-shrinkage-compensation)
6. [Five Experimental Anti-Bulge / Low-Heat Surface & Ironing Fill Patterns](#6-five-experimental-anti-bulge--low-heat-surface--ironing-fill-patterns)
7. [Engineered Anti-Warp Rafts](#7-engineered-anti-warp-rafts)
8. [Embedded Internal Truss-Wall Infill & Vertical-Stability Buttress Supports](#8-embedded-internal-truss-wall-infill--vertical-stability-buttress-supports)
9. [Wave Overhangs (Support-Free 90° Huygens Wavefronts) & 150% Bridge Density Cap](#9-wave-overhangs-support-free-90-huygens-wavefronts--150-bridge-density-cap)
10. [Granular Overhang Wall Controls (Per-Island Override for `Inner/Outer/Inner`)](#10-granular-overhang-wall-controls-per-island-override-for-innerouterinner)
11. [Profiled Multi-Layer Elephant's Foot Compensation (Independent Contour & Hole)](#11-profiled-multi-layer-elephants-foot-compensation-independent-contour--hole)
12. [Ironing Elephant's Foot Compensation](#12-ironing-elephants-foot-compensation)
13. [Combine Overlapping Supports Between Objects (`combine_overlapping_supports`)](#13-combine-overlapping-supports-between-objects-combine_overlapping_supports)
14. [Bambu Lab A1 Start Sequence Studio & Full 3D Bedslinger Simulator](#14-bambu-lab-a1-start-sequence-studio--full-3d-bedslinger-simulator)
15. [Hardened Unsupported Overhang Wall Deferral & Split Narrow Bridge-to-Solid Thresholds](#15-hardened-unsupported-overhang-wall-deferral--split-narrow-bridge-to-solid-thresholds)
16. [Universal Bayesian Parameter Studio & Contextual Bayesian Optimizer](#16-universal-bayesian-parameter-studio--contextual-bayesian-optimizer)
17. [Bambu Lab A1 / A1 Mini Error Code Catalog & Offline HMS Fallback](#17-bambu-lab-a1--a1-mini-error-code-catalog--offline-hms-fallback)
18. [Currency-Aware Cost Estimation, Printer Power Cost & `"Customer's Order"` View](#18-currency-aware-cost-estimation-printer-power-cost--customers-order-view)
19. [Add/Remove Filament Dialog Fast Load & Responsive Cancellation (`WebGuideDialog`)](#19-addremove-filament-dialog-fast-load--responsive-cancellation-webguidedialog)
20. [Multi-Wall & Solid Continuous Fermat-Helix Spiral Vase Mode](#20-multi-wall--solid-continuous-fermat-helix-spiral-vase-mode)
21. [Customizable 3D Viewport Navigation, Pivot Policies & CAD Presets](#21-customizable-3d-viewport-navigation-pivot-policies--cad-presets)
22. [Dedicated Support Process Preset, Decoupled Support Dynamics & Filament-Throttle Bypass](#22-dedicated-support-process-preset-decoupled-support-dynamics--filament-throttle-bypass)
23. [Physics-Aware Travel Optimization Suite](#23-physics-aware-travel-optimization-suite)
24. [Ironing "Ignore Individual Thin Tops" Filter (`ironing_ignore_thin_tops`)](#24-ironing-ignore-individual-thin-tops-filter-ironing_ignore_thin_tops)
25. [Scanline-Partitioned Length-Tiered Bridge Profiles (`enable_length_tiered_bridges`)](#25-scanline-partitioned-length-tiered-bridge-profiles-enable_length_tiered_bridges)
26. [Cross-Object Modifier Drag-Copy in Objects List](#26-cross-object-modifier-drag-copy-in-objects-list)
27. [Plate-Level Modifiers, Height Ranges & Full Process Overrides](#27-plate-level-modifiers-height-ranges--full-process-overrides)
28. [Preserve Per-Object Overrides on Assemble (`merge(true)`)](#28-preserve-per-object-overrides-on-assemble-mergetrue)
29. [Always Print Bridges Together (`bridge_print_together`)](#29-always-print-bridges-together-bridge_print_together)
30. [Configurable Support & Tree-Support Parameters (`Advanced support tuning`)](#30-configurable-support--tree-support-parameters-advanced-support-tuning)
31. [Bridge-Specific Support Settings (`support_bridge_*`)](#31-bridge-specific-support-settings-support_bridge_)
32. [Live Rough Preview in Prepare (Supports, Brim/Raft, Infill — No Reslice)](#32-live-rough-preview-in-prepare-supports-brimraft-infill--no-reslice)
33. [Per-Support-Island Settings Entities (Fill/Extrusion & Preset Overrides)](#33-per-support-island-settings-entities-fillextrusion--preset-overrides)
34. [Per-Island Support Type & Geometry Overrides (Partitioned Multi-Zone Support Generation)](#34-per-island-support-type--geometry-overrides-partitioned-multi-zone-support-generation)
35. [Manual Support Painting: Underside/Face & Corner/Edge Selection](#35-manual-support-painting-undersideface--corneredge-selection)
36. [Geometry-Aware Overhang Profiles: Straight, Convex & Concave (`enable_geometry_overhangs`)](#36-geometry-aware-overhang-profiles-straight-convex--concave-enable_geometry_overhangs)
37. [Geometry-Aware Outer Wall Profiles: Straight, Convex & Concave (`enable_outer_wall_geometry`)](#37-geometry-aware-outer-wall-profiles-straight-convex--concave-enable_outer_wall_geometry)
38. [Per-Plate & Persistent Per-Bed-Type Z-Offset, Bed Temperature Schedule & Custom Physical Plate Profiles](#38-per-plate--persistent-per-bed-type-z-offset-bed-temperature-schedule--custom-physical-plate-profiles)
39. [Live Object Skipping (`skip_objects`) on Bambu Lab A1 & LAN Mode](#39-live-object-skipping-skip_objects-on-bambu-lab-a1--lan-mode)
40. [Annealed Shrinkage Compensation (X/Y/Z Overrides + Per-Object `Others` Toggle) & Dimensional Shrinkage Calibration Studio](#40-annealed-shrinkage-compensation-xyz-overrides--per-object-others-toggle--dimensional-shrinkage-calibration-studio)
41. [Built-In Multi-Patch Z-Offset Calibration Test (`Calibration → Z-Offset (Multi-Patch)`)](#41-built-in-multi-patch-z-offset-calibration-test-calibration--z-offset-multi-patch)
42. [Bambu-Safe Travel-Gated & Deadband-Filtered Adaptive Pressure Advance (`adaptive_pa_travel_only`, `adaptive_pa_min_delta`)](#42-bambu-safe-travel-gated--deadband-filtered-adaptive-pressure-advance-adaptive_pa_travel_only-adaptive_pa_min_delta)
43. [Unified Typed Support Painting & Parametric Custom Supports](#43-unified-typed-support-painting--parametric-custom-supports-solidlinewall-triangularfin-wallgusset-localized-normaltree)
44. [Process settings by feature (two-column navigation)](#44-process-settings-by-feature-two-column-navigation)
45. [Interlocking Strength Toolpaths (`stagger_perimeters`, `interlocking_solid`, `non_planar_sine_interlock`)](#45-interlocking-strength-toolpaths-stagger_perimeters-interlocking_solid-non_planar_sine_interlock)
46. [Radius-Dependent Small-Hole Compensation & Bolt/Bearing Clearance Studio (`enable_small_hole_compensation`, `BoltBearingStudioDialog`)](#46-radius-dependent-small-hole-compensation--boltbearing-clearance-studio-enable_small_hole_compensation-boltbearingstudiodialog)
47. [Built-In Mid-Print Recovery Generator (`MidPrintRecovery`, `MidPrintRecoveryDialog`)](#47-built-in-mid-print-recovery-generator-midprintrecovery-midprintrecoverydialog)
48. [Bedslinger Z-Height Dynamics Taper (`enable_z_height_dynamics`, `ZDynamicsTaper`)](#48-bedslinger-z-height-dynamics-taper-enable_z_height_dynamics-zdynamicstaper)
49. [Effective Slice Audit & Stacked-Compensation Inspector (`SliceAuditDialog`, `compute_effective_slice_audit`)](#49-effective-slice-audit--stacked-compensation-inspector-sliceauditdialog-compute_effective_slice_audit)
50. [Preview Wall-to-Wall Measurement Caliper & A/B Layer / Slice Diff Overlay (`GCodeViewer`, `PreviewCaliperMath`)](#50-preview-wall-to-wall-measurement-caliper--ab-layer--slice-diff-overlay-gcodeviewer-previewcalipermath)
51. [Automatic Hull-Line (Cross-Section Shrink-Step) & Cold-Weld Mitigation (`enable_hull_line_mitigation`, `HullLineMitigation`)](#51-automatic-hull-line-cross-section-shrink-step--cold-weld-mitigation-enable_hull_line_mitigation-hulllinemitigation)
- [Verified Fixes](#verified-fixes)

---

## 1. Godmode Visibility Mode, Per-Object Process Preset Overrides & Mixed Print Sequence

### Godmode Visibility Tier (`comGodmode`)
- Adds a **Godmode** visibility tier (`comGodmode`) above Expert, toggled from the UI alongside Simple/Advanced/Expert/Develop controls (including SpeedDial & Preferences).
- Key files: `src/libslic3r/Config.hpp`, `src/slic3r/GUI/GUI_App.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/OptionsGroup.cpp`, `src/slic3r/GUI/ParamsPanel.cpp`, `src/slic3r/GUI/Widgets/SwitchButton.cpp`, `src/slic3r/GUI/SpeedDialDialog.cpp`, `resources/web/dialog/SpeedDial/speeddial.js`.

### Per-Object / Assembly Process Preset Override (`object_process_preset`)
- **Setting:** `Others → Process preset override` (`object_process_preset`, string, Godmode)
- Lets each object or assembly on a plate select a **full Process preset** override instead of manually tweaking individual per-object parameters.
- Key files: `src/libslic3r/PrintConfig.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/GUI_ObjectList.cpp`, `src/slic3r/GUI/Plater.cpp`.

### Mixed Print Sequence (`By object` + `By layer` on the Same Plate)
- Allows combining `By object` and `By layer` print sequences within a single plate, updating slicing, tool ordering, and G-code generation so grouped `By layer` objects/assemblies and sequential `By object` objects are scheduled and exported cleanly without collisions or broken layer transitions.
- Key files: `src/libslic3r/Print.hpp`, `src/libslic3r/Print.cpp`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/GCode/ToolOrdering.hpp`, `src/libslic3r/GCode/ToolOrdering.cpp`.
- Tests: `tests/fff_print/test_print.cpp`.

---

## 2. Custom Print-Order Drag-and-Drop & Order-Aware Toolhead Clearance Validation

- Drag-and-drop reordering of objects directly in the **Objects** list panel (`GUI_ObjectList`) to control explicit print order (including a `Short -> tall` sort button).
- **Per-volume assembly footprints:** Computes 2D clearance hulls per model-part volume (`ModelVolume::get_convex_hull_2d`) instead of a single global convex hull across an entire assembly, so concave/L-shaped multi-part `By layer` assemblies do not falsely block empty bed pockets occupied by another assembly.
- **Order-aware & `nozzle_height`-tiered XY/Z clearance:** Evaluates sequential clearance per ordered group pair (`earlier_group < later_group`) across both `Print::sequential_print_clearance_valid()` and live GUI validation/drag overlays (`GUI_ObjectList`, `GLCanvas3D`):
  - Earlier parts strictly below `nozzle_height` (with no tall per-object skirt) are cleared by the toolhead body and require only bare nozzle-cone clearance (`MAX_OUTER_NOZZLE_DIAMETER`) against later groups, allowing tall objects/assemblies printed later to nest closely beside short earlier assemblies.
  - Earlier parts at or above `nozzle_height` continue to require full `extruder_clearance_radius` toolhead-body clearance, and vertical gantry rod/lid clearance is checked per part against strictly later groups (skipping instances sharing a `By layer` group).
- Refreshes live clearance overlays and status automatically on object reorder, 3D drag, `nozzle_height` changes, per-object `print_sequence` overrides, and process preset overrides.
- Key files: `src/libslic3r/Print.cpp`, `src/slic3r/GUI/SequentialPrintClearance.hpp`, `src/slic3r/GUI/GUI_ObjectList.hpp`, `src/slic3r/GUI/GUI_ObjectList.cpp`, `src/slic3r/GUI/Plater.cpp`, `src/slic3r/GUI/GLCanvas3D.hpp`, `src/slic3r/GUI/GLCanvas3D.cpp`, `src/slic3r/GUI/Tab.cpp`.
- Tests: `tests/slic3rutils/test_sequential_clearance.cpp`, `tests/fff_print/test_print.cpp`.

---

## 3. Multi-Layer Brim (`brim_height`) + Bonding Collar (`brim_bonding_*`)

- **Settings (`Others / Support → Brim`):**
  - `Brim height` (`brim_height`, layers, default `1`, range `1–10000`, Advanced) — total apron stack when bonding is off.
  - `Brim bonding height` (`brim_bonding_height`, layers, default `0` = disabled / stock full-width stack)
  - `Brim bonding width` (`brim_bonding_width`, mm, default `3.0`) — object-adjacent collar width on bonding layers
  - `Brim bonding contour` (`brim_bonding_contour`, `Square` | `Sloped`, default `Square`)
- **Behavior:** Layer 1 always uses the full first-layer apron from `Brim.cpp`. When `brim_bonding_height > 0`, total emitted layers are `N = max(brim_height, brim_bonding_height)`; layers `2..N` emit an object-touching bonding collar clipped to the first-layer brim footprint. Square uses constant bonding width; Sloped linearly blends apron width → bonding width so `W(k) = W0 + (Wb - W0) * (k-1)/(N-1)`. In Spiral Vase mode, `brim_bonding_height == 0` behaves identically to stock (`brim_height` only), while `brim_bonding_height > 0` delays spiral start until layer `N` by design (and emits a Stage B diagnostic warning if `N` exceeds model height).
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Brim.hpp`, `src/libslic3r/Brim.cpp`, `src/libslic3r/Print.cpp`, `src/libslic3r/GCode.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`.
- Tests: `tests/fff_print/test_skirt_brim.cpp`.

---

## 4. True Modifier Seam & Outer Wall Merging (`merge_outer_walls`)

- **Setting:** `Strength → Merge outer walls` (`merge_outer_walls`, bool, default `false`, Advanced)
- Eliminates the visible split/seam on outer walls when a modifier mesh overrides wall count (e.g., reinforcing around screw bosses or holes).
- Generates continuous outer perimeters across the merged model boundary while adding the modifier's extra walls internally inside the modifier volume.
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Layer.hpp`, `src/libslic3r/Layer.cpp`, `src/libslic3r/LayerRegion.cpp`, `src/slic3r/GUI/Tab.cpp`.
- Tests: `tests/fff_print/test_perimeters.cpp`.

---

## 5. Separate X and Y Shrinkage Compensation

- Replaces external post-processing scripts (like `scale_xy.py`) with native, independent X and Y dimensional shrinkage compensation at both the **Filament** and **Printer** levels:
  - **Filament settings:**
    - `Shrinkage (X)` (`filament_shrinkage_compensation_x`, `%`, default `100%`, range `50–150%`, Advanced)
    - `Shrinkage (Y)` (`filament_shrinkage_compensation_y`, `%`, default `100%`, range `50–150%`, Advanced)
  - **Printer settings:**
    - `X-axis shrinkage compensation` (`printer_shrinkage_compensation_x`, `%`, default `100%`, range `50–150%`, Advanced)
    - `Y-axis shrinkage compensation` (`printer_shrinkage_compensation_y`, `%`, default `100%`, range `50–150%`, Advanced)
- Multiplies cleanly with existing `Shrinkage (XY)` (`filament_shrink`) and `Shrinkage (Z)` (`filament_shrinkage_compensation_z`) across slicing, supports, and G-code scaling. Leave at `100%` for identical stock behavior.
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/PrintObjectSlice.cpp`, `src/libslic3r/PrintRegion.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/Support/SupportMaterial.cpp`, `src/libslic3r/Support/TreeSupport.cpp`, `src/libslic3r/Support/TreeSupport3D.cpp`, `src/slic3r/GUI/Tab.cpp`.
- Tests: `tests/fff_print/test_print.cpp`.

---

## 6. Five Experimental Anti-Bulge / Low-Heat Surface & Ironing Fill Patterns

All 5 patterns are selectable in:
- **Strength → Top surface pattern** (`top_surface_pattern`)
- **Strength → Bottom surface pattern** (`bottom_surface_pattern`)
- **Quality → Ironing Pattern** (`ironing_pattern`)

Every variant overrides `no_sort() == true` so the G-code path planner preserves the exact thermal / monotonic execution order.

| # | UI Label | Config Key | Enum | Strategy |
|---|---|---|---|---|
| 1 | **Concentric Outward** | `concentric_outward` | `ipConcentricOutward` | Concentric rings unconditionally reversed to run strictly inside-out (`innermost → outermost`), including during ironing, pushing excess outward instead of trapping it at the center. |
| 2 | **Concentric Interleaved** | `concentric_interleaved` | `ipConcentricInterleaved` | Per-depth skip-loop concentric: Pass 1 prints even depths inward (`0, 2, 4, …`), Pass 2 prints odd depths outward (`…, 5, 3, 1`), separating adjacent rings in time for cooling and balancing radial push. |
| 3 | **Corner Wavefront** | `corner_wavefront` | `ipCornerWavefront` | Center-free open quarter-circle arcs expanding monotonically from a bounding-box corner (selectable via fill/ironing angle) with CCW/CW serpentine alternation and zero closed center loops. |
| 4 | **Bilateral Rectilinear** | `bilateral_rectilinear` | `ipBilateralRectilinear` | Rotated linear scanlines reordered inside-out alternating opposite sides (`mid, mid-1, mid+1, mid-2, mid+2, …`) with expanding thermal cooldown gaps and nearest-end serpentine chaining. |
| 5 | **Conformal Monotonic** | `conformal_monotonic` | `ipConformalMonotonic` | **Flagship:** Uses `Geometry::MedialAxis` branch decomposition + one-sided wall-to-wall conformal wavefronts + ladder junction traversal. Aligns strokes along each feature's local long axis (e.g., vertical legs and horizontal rungs with fillet conformance) and sweeps strictly wall-to-wall with zero center seam, weaving into internal rungs on the final hole-adjacent leg pass without double-printing. |

- Also enables `ironing_angle` / `ironing_angle_fixed` in the UI for `Corner Wavefront` and `Bilateral Rectilinear` in addition to `Rectilinear`.
- Key files:
  - `src/libslic3r/Fill/FillAntiBulge.hpp`, `src/libslic3r/Fill/FillAntiBulge.cpp`
  - `src/libslic3r/Fill/FillConformalMonotonic.hpp`, `src/libslic3r/Fill/FillConformalMonotonic.cpp`
  - `src/libslic3r/Fill/FillBase.cpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/Layer.cpp`
  - `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`
  - `src/libslic3r/CMakeLists.txt`
- Tests: `tests/libslic3r/test_conformal_monotonic_fill.cpp` (includes an `#ifdef ORCA_CONFORMAL_FILL_DEBUG_SVG` SVG visualization helper).

---

## 7. Engineered Anti-Warp Rafts

Replaces brittle linear-raster rafts with CAD-grade anti-warp raft geometry under **Support → Raft**:
- **Footprint shaping:**
  - `Raft corner rounding radius` (`raft_corner_radius`, mm, default `0`, max `50`) — morphological `jtRound` rounding of sharp outer raft corners.
  - `Circular raft footprint` (`raft_circular`, bool, default `false`) — encloses each raft island in its minimum enclosing circle (Welzl MEC) to eliminate corner warp stress concentrations.
- **First-layer stress relief** (applied to raft Layer 1 ONLY; layers 2+ bridge solidly over):
  - `Raft first-layer stress relief` (`raft_first_layer_relief`: `none`, `center_hollow`, `cross_x`, `center_and_cross`)
  - `Raft relief rim margin` (`raft_first_layer_relief_margin`, mm, default `4.0`)
  - `Raft relief slot width` (`raft_first_layer_relief_slot_width`, mm, default `1.2`)
- **Topmost contact layer style** (applied after full raft base/interface layers are generated):
  - `Raft contact style` (`raft_contact_style`: `standard`, `breakaway_struts` perimeter zipper tie-downs, `velcro_rows` parallel single-layer strips)
  - `Raft strut / strip width` (`raft_strut_width`, mm, default `1.0`)
  - `Raft strut / strip spacing` (`raft_strut_spacing`, mm, default `4.0`)
- Key files: `src/libslic3r/Support/EngineeredRaft.hpp`, `src/libslic3r/Support/EngineeredRaft.cpp`, `src/libslic3r/Support/SupportCommon.cpp`.

---

## 8. Embedded Internal Truss-Wall Infill & Vertical-Stability Buttress Supports

### Internal Truss-Wall Infill (`truss_wall` / `ipTrussWall`)
- Selectable under **Strength → Sparse infill pattern** (`Truss Wall`), complete with custom `param_truss_wall.svg` icon (plus matching icons for all 5 custom surface/ironing patterns and Start Sequence Studio).
- Builds a boolean-unioned 2D truss rib network and generates **true continuous multi-loop perimeter walls** around every truss rib, void pocket, and optional enclosing internal boundary frame (eliminating crossing blobs while mimicking CAD-cutout internal trusses).
- Fully configurable under **Strength → Infill** (auto-enabled when `Truss Wall` is selected):
  - `Truss wall loops` (`truss_infill_wall_loops`, `1–6`, default `2`)
  - `Truss rib angle` (`truss_infill_angle`, `15–75°`, default `45°`)
  - `Truss cell size` (`truss_infill_cell_size`, mm, `0` = auto from density, max `100`)
  - `Truss horizontal chord ties` (`truss_infill_chord_ties`, bool, default `true`)
  - `Truss internal boundary wall` (`truss_infill_boundary_wall`, bool, default `true`)
  - `Truss 3D Z-climbing shift` (`truss_infill_z_shift`, bool, default `true`)
- Key files: `src/libslic3r/Fill/FillTrussWall.hpp`, `src/libslic3r/Fill/FillTrussWall.cpp`, `src/libslic3r/Fill/FillBase.hpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `resources/images/param_truss_wall.svg`.

### Vertical-Stability Buttress Supports (Placed Vertical Support Tool)
- Dedicated **Vertical support** placement gizmo (`GLGizmoVerticalSupport`, toolbar button right after Support Painting, shortcut `J`, icons `toolbar_vertical_support.svg` / `toolbar_vertical_support_dark.svg`) replaces the legacy automatic heuristic with an explicit vertical line/column placement tool (no freehand brush):
  - Hover on model walls (`|normal.z| <= 0.92`) displays a live vertical guide line and tapered buttress column ghost.
  - Single left-click places a vertical buttress line from the build plate (or lowest surface below) up to the clicked Z (or `height_ratio` when **Auto height ratio** is enabled); left-click + vertical drag sets exact `[z_bottom, z_top]`.
  - Existing lines can be selected, adjusted via draggable top/bottom endpoint handles, slid along the wall perimeter by dragging the stem, removed via right-click or `Delete`/`Backspace`, or mirrored across opposing walls via **Mirror opposing side** (all with full Undo/Redo).
  - Stored per-object in `ModelObject::buttress_lines` (`VerticalButtressLine`) using a unified world-Z-up representation (3D `anchor_pos`, 3D `outward_normal` + `outward_normal_z`, world-Z `[z_bottom, z_top]`), transformed across move/scale/rotate/X-Y-Z flips/mirror/bake/copy/assemble, and persisted losslessly in `.3mf` (`Metadata/vertical_buttress_lines.txt`, `buttress_lines_format_version=1` / `2` for 3D normals, backward-compatible).
  - Precomputes a top-down monotonic outer column envelope across layers (matched by the multi-slice Prepare preview ghost) so stepped/overhanging walls (e.g., narrow shaft under a wider head) print as one vertically continuous column with zero horizontal air gap and grounded bottoms (`z_bottom` automatically anchored to the build plate or lower surface).
  - Legacy `support_vertical_stability` and `support_stability_min_aspect_ratio` remain registered for `.3mf` compatibility, are hidden from the UI, emit zero automatic buttresses, and trigger a one-time notice when loading legacy `.3mf` files without placed lines.
- Settings always visible under **Support → Vertical support** (global & per-object; automatically greyed out when no vertical buttress lines exist on the plate/object):
  - `Buttress base width` (`support_stability_buttress_width`, mm, `0.4–200`, default `8.0`)
  - `Buttress top width` (`support_stability_top_width`, mm, `0–100`, default `0.0` = tapers to `min_reach`)
  - `Buttress taper` (`support_stability_taper`: `Linear`, `EaseOut`, default `Linear`)
  - `Auto height ratio` (`support_stability_height_ratio`, `%`, `5–100%`, default `60%`)
  - `Buttress top extension` (`support_stability_extend`, mm, `0–50`, default `0.0`)
  - `Buttress thickness` (`support_stability_thickness`, mm, `0.4–30`, default `1.6`)
  - `Buttress standoff` (`support_stability_standoff`, mm, `0–20`, default `0.0` = inherit `support_object_xy_distance`)
  - `Buttress wall inset` (`support_stability_inset`, mm, `0–10`, default `0.5`)
  - `Buttress minimum reach` (`support_stability_min_reach`, mm, `0.4–20`, default `1.2`)
  - `Base adhesion flare` (`support_stability_base_boost`, `%`, `0–200%`, default `35%`)
  - `Base flare height` (`support_stability_base_boost_height`, `%`, `0–50%`, default `15%`)
  - `Connector lines` (`support_stability_connector_lines`, `0–3`, default `1` — emits 1–3 parallel connector strips bridging column to wall after standard XY-gap trimming)
  - `Connector spacing` (`support_stability_connector_spacing`, mm, `0.2–20`, default `1.5`)
  - `Connector width` (`support_stability_connector_width`, mm, `0–10`, default `0.0` = `support_line_width`)
  - `Connector wall gap` (`support_stability_connector_gap`, mm, `0–2`, default `0.0` = literal zero-gap contact with the model wall)
  - `Connector layer interval` (`support_stability_connector_interval`, layers, `1–50`, default `1`)
- Tracks sloped/curved walls per layer via ray-polygon intersection and works even on tall parts with zero overhangs and `enable_support = false`.
- Key files: `src/libslic3r/VerticalButtressLine.hpp`, `src/libslic3r/Support/StabilityButtress.{hpp,cpp}`, `src/libslic3r/Support/SupportMaterial.cpp`, `src/libslic3r/Support/SupportParameters.hpp`, `src/libslic3r/Support/SupportPreset.cpp`, `src/libslic3r/Model.{hpp,cpp}`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/Format/bbs_3mf.{hpp,cpp}`, `src/slic3r/GUI/Gizmos/GLGizmoVerticalSupport.{hpp,cpp}`, `src/slic3r/GUI/Gizmos/GLGizmosManager.{hpp,cpp}`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.{hpp,cpp}`, `src/slic3r/GUI/Plater.cpp`, `resources/images/toolbar_vertical_support*.svg`, `docs/HLSD/painted-buttress.md`.
- Tests: `tests/libslic3r/test_vertical_buttress_serialization.cpp` (`[buttress][3mf]`), `tests/libslic3r/test_custom_slicer_features.cpp` (`[StabilityButtress]`), `tests/fff_print/test_painted_buttress.cpp` (`[support][buttress]`).

---

## 9. Wave Overhangs (Support-Free 90° Huygens Wavefronts) & 150% Bridge Density Cap

- Settings under **Quality → Overhangs**:
  - `Wave overhangs (support-free 90°)` (`enable_wave_overhangs`, bool, default `false`)
  - `Wave overhang line spacing` (`wave_overhang_spacing_ratio`, `%`, default `80%`)
  - `Wave overhang max distance` (`wave_overhang_max_distance`, mm, default `25.0`)
  - `Wave overhang flow ratio` (`wave_overhang_flow_ratio`, default `1.0`)
  - `Wave overhang speed` (`wave_overhang_speed`, mm/s, default `10.0`)
- Seeds from supported lower-layer geometry adjacent to external horizontal overhangs (`stBottomBridge`) and expands constrained Huygens wavefronts (`jtRound`) strictly outward (`no_sort() == true`), diffracting around concave corners and holes.
- Also raises `bridge_density` and `internal_bridge_density` max cap from `125%` to `150%`.
- Key files: `src/libslic3r/Fill/FillWaveOverhang.hpp`, `src/libslic3r/Fill/FillWaveOverhang.cpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/Fill/FillBase.cpp`, `src/libslic3r/GCode.cpp`.

---

## 10. Granular Overhang Wall Controls (Per-Island Override for `Inner/Outer/Inner`)

- Settings under **Quality → Overhangs**:
  - `Overhang wall order` (`overhang_wall_order`: `default`, `inner_outer`, `outer_inner`)
  - `Overhang wall min width` (`overhang_wall_min_width`, mm or `%`, default `0%`)
  - `Overhang wall min angle` (`overhang_wall_min_angle`, deg from vertical, default `30°`)
  - `Overhang wall flow ratio` (`overhang_wall_flow_ratio`, default `0` = standard)
- Evaluates each island independently in both Classic and Arachne perimeter generators: islands overhanging beyond `max(min_width, layer_height * tan(min_angle))` switch to the configured wall order (e.g. `Inner/Outer` so inner walls print before outer overhang walls) and flow multiplier, while non-overhanging islands on the same layer keep the global `wall_sequence` (such as `Inner/Outer/Inner`).
- When `wall_sequence == Inner/Outer/Inner` and `overhang_wall_order == default`, enabling `unsupported_wall_last` or `enable_geometry_overhangs` (`overhang_concave_inner_first`) also automatically switches steep overhanging islands (`>= max(0.5 * nozzle_diameter, overhang_wall_threshold_mm)`) to `Inner/Outer` so 2-wall pillars/arches never degrade to mid-air `Outer/Inner`, and `Layer::is_perimeter_compatible()` isolates per-region overhang wall order overrides.
- Scarf joint seams (`GCode::extrude_loop` & `ExtrusionLoopSloped`) clamp their ramp length strictly before any `erOverhangPerimeter` segment (or skip the scarf when `< 1.5 mm` of supported wall precedes open air) so lowered-Z two-pass scarf ramps never double-pass over mid-air overhangs.
- Key files: `src/libslic3r/PerimeterGenerator.hpp`, `src/libslic3r/PerimeterGenerator.cpp`, `src/libslic3r/Layer.cpp`, `src/libslic3r/ExtrusionEntity.cpp`, `src/libslic3r/GCode.cpp`.

---

## 11. Profiled Multi-Layer Elephant's Foot Compensation (Independent Contour & Hole)

- Settings under **Quality → Precision**:
  - `Elephant foot compensation height` (`elefant_foot_compensation_height`, mm, default `0.0`, max `20.0`) — exact Z-height cutoff; strictly `0` at and above this height (leaves the rest of the print completely unaffected).
  - `Separate outer contour and hole compensation` (`elefant_foot_separate_contour_hole`, bool, default `false`)
  - `Elephant foot hole compensation` (`elefant_foot_hole_compensation`, mm, default `0.0`, range `-5.0` to `+5.0`; `0` leaves holes untouched while compensating outer walls).
  - `Elephant foot taper profile` (`elefant_foot_compensation_profile`: `linear`, `quadratic`, `convex`, `uniform`).
- Raises the GUI auto-reset limit on `elefant_foot_compensation` from `1.0 mm` to `5.0 mm` so large multi-layer compensations (e.g. `1.0 mm` horizontal over `2.0 mm` height) are not silently reset to `0`.
- Preserves uncompensated `lslices` for compensated layers so upper layers never misdetect the transition as an overhang.
- Key files: `src/libslic3r/ElephantFootCompensation.hpp`, `src/libslic3r/ElephantFootCompensation.cpp`, `src/libslic3r/PrintObjectSlice.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`.
- Tests: `tests/libslic3r/test_custom_slicer_features.cpp`.

---

## 12. Ironing Elephant's Foot Compensation

Counteracts top-edge mushrooming / lateral bulge and hole shrinkage caused by nozzle pressure and extra flow during ironing, under **Quality → Ironing**:
- `Ironing elephant foot compensation` (`ironing_elefant_foot_compensation`, mm, default `0.0`, max `5.0`) — shrinks outer walls (and holes unless separate mode is enabled) on ironed top layer(s).
- `Ironing elephant foot layers` (`ironing_elefant_foot_layers`, layers, default `1`, max `50`) — number of layers at and below each ironed top surface over which compensation tapers to zero.
- `Ironing elephant foot height` (`ironing_elefant_foot_height`, mm, default `0.0`, max `20.0`) — optional exact Z depth below each ironed top surface overriding layer count; strictly zero below.
- `Separate ironing contour and hole compensation` (`ironing_elefant_foot_separate_contour_hole`, bool, default `false`) & `Ironing elephant foot hole compensation` (`ironing_elefant_foot_hole_compensation`, mm, `-5.0` to `+5.0`, default `0.0`) — independent hole sizing (`0` leaves holes untouched).
- `Ironing elephant foot taper profile` (`ironing_elefant_foot_profile`: `linear`, `quadratic`, `convex`, `uniform`).
- `Ironing hole extra inset` (`ironing_hole_inset`, mm, default `0.0`, max `10.0`) — additional pullback of ironing toolpaths from internal hole rims on top of `Ironing inset`.
- Only compensates regions directly under ironed top surfaces (`TopmostOnly`, `TopSurfaces`, `AllSolid`); continuing vertical walls/towers and all layers below the depth limit stay untouched, `lslices` remain uncompensated so lower layers never generate spurious top slivers, and ironing paths clip cleanly to the compensated wall geometry.
- Key files: `src/libslic3r/ElephantFootCompensation.hpp`, `src/libslic3r/ElephantFootCompensation.cpp`, `src/libslic3r/PrintObjectSlice.cpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`.
- Tests: `tests/libslic3r/test_custom_slicer_features.cpp`.

---

## 13. Combine Overlapping Supports Between Objects (`combine_overlapping_supports`)

- **Setting:** `Support → Support → Combine overlapping supports` (`combine_overlapping_supports`, bool, default `true`, Advanced)
- When supports generated for two or more objects overlap on the same Z band in `By layer` mode, automatically merges and deduplicates the shared support footprint instead of double-extruding and raising G-code path conflict errors.
- Preserves overhang contact priority (a neighboring object's support interface always takes priority over another object's support base) and clips overlapping extrusions cleanly at the abutment seam, while `ConflictChecker` continues to flag all real model-vs-model and model-vs-support collisions.
- Key files: `src/libslic3r/Support/SupportMerge.hpp`, `src/libslic3r/Support/SupportMerge.cpp`, `src/libslic3r/Print.cpp`, `src/libslic3r/Print.hpp`, `src/libslic3r/GCode/ConflictChecker.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/slic3r/GUI/Tab.cpp`.
- Tests: `tests/libslic3r/test_custom_slicer_features.cpp` (`[SupportMerge]`).

---

## 14. Bambu Lab A1 Start Sequence Studio & Full 3D Bedslinger Simulator

- **Entry points:**
  - Top menu **Calibration → Start Sequence Studio & 3D Simulator**
  - **Printer** sidebar titlebar 1-click icon button (`param_start_studio`)
  - `Printer Settings → Machine G-code → Machine start G-code → Sequence Studio & 3D Sim…` (`TabPrinter::open_start_sequence_studio`)
  - SpeedDial action `open_start_sequence_studio`
- **C++ WebView Host (`StartSequenceStudioDialog`):** Inherits from `WebViewHostDialog`, integrates OrcaSlicer dark/light theming, evaluates OrcaSlicer `[placeholder]` / `{if ...}` templates live via `Slic3r::PlaceholderParser::process()`, and writes validated G-code back to `machine_start_gcode`.
- **Self-Contained Zero-CDN Offline Frontend (`resources/web/dialog/StartSequenceStudio/`):** Zero external CDNs; also runs standalone in any desktop browser.
  - **Authentic Stock-Derived Bambu Lab A1 Presets (`a1_presets.js`):** All 5 built-in presets (`Stock Bambu A1`, `Fast Start`, `Fast + Fresh Mesh`, `Silent / Night`, `Minimal Re-Print`) are derived directly from the official Bambu Lab A1 start G-code template — preserving `M211 X0 Y0 Z0` / `M211 S/R` soft endstops, full AMS Lite `M620`/`M621`/`T[...]` handshake, firmware protocols (`G392`, `M9833.2`, `M982.2 S1`, `M975 S1`, `M17`, `M412 S1`, `M620.3 W1`, `G2814`, `M1007 S1`, `G29.4`), exact A1 hardware coordinates (purge wiper `X-48.2 F3000` / `X-28.5`, rear steel scrub tab `X128 Y261 Z-1.01`, rear silicone brush `X20..65 Y260..262.5 Z1.3`, off-bed front prime line `Y-0.5` with `M900 S/C/R` & volumetric speed scaling), Textured PEI `G29.1 Z{-0.02}`, and all 3 slicer checkboxes (`build_plate_detect_flag`, `extrude_cali_flag`, `g29_before_print_flag`).
  - **Full 3D WebGL2 Bambu Lab A1 Bedslinger Renderer (`a1_scene3d.js`):** True bedslinger kinematics (heated PEI plate + extruded prime lines + probe markers move along Y while X carriage & Z gantry stay frame-anchored), left purge wiper with growing/dropping poop blob on rapid X-flicks, cutter lever actuation glow, real-coordinate rear silicone brush (`X20..65`) & rear steel wipe tab (`X112..144`), thermal-glowing nozzle, spinning fan, G29 probe taps, M970/M974 vibration shake, color-coded trails, 5 camera presets (including Follow Nozzle), and 5 layer toggles.
  - **Bidirectional Visual Stage Editor (`a1_parser.js`, `a1_presets.js`, `app.js`):** Lossless enable/disable (`; [STUDIO_DISABLED]`), drag-and-drop reorder, per-stage parameter controls, `+ Add Stage`, Raw & Resolved G-code tabs, time savings readout, and dual-curve Thermal & Z-Height Canvas graph.
  - **Hardware-Aware Safety Linter (`a1_linter.js`):** Detects `E_OOB_X/Y/Z`, `E_SOFT_ENDSTOP_CLAMP` (moving outside `0..256` without `M211 X0 Y0 Z0`), `E_UNHOMED_LOW_Z`, `E_COLD_EXTRUSION`, `E_PLACEHOLDER_SYNTAX`, `W_HOT_BED_PROBE`, `W_WIPER_UNSAFE_Z`, `W_WIPER_OVERSPEED` (slamming wiper faster than `F6000`), `W_COLD_BED_Z_HOME`, `W_LEFT_RELATIVE_XYZ`, `W_MESH_DISABLED`, `W_NO_HOMING`, `I_NO_AMS_HANDSHAKE`, and `I_SEQUENTIAL_HEAT`, with clickable jump-to-time/line and error-gated apply confirmation.
- **Custom Pattern & Feature Icons (`resources/images/`):** Added matching 24×24 Orca-style SVGs (`param_truss_wall.svg`, `param_concentric_outward.svg`, `param_concentric_interleaved.svg`, `param_corner_wavefront.svg`, `param_bilateral_rectilinear.svg`, `param_conformal_monotonic.svg`, `param_start_studio.svg`).
- Key files: `src/slic3r/GUI/StartSequenceStudioDialog.hpp`, `src/slic3r/GUI/StartSequenceStudioDialog.cpp`, `src/slic3r/GUI/Tab.hpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/Plater.cpp`, `src/slic3r/GUI/MainFrame.cpp`, `src/slic3r/GUI/NativeCommands.cpp`, `src/slic3r/CMakeLists.txt`, `resources/web/dialog/StartSequenceStudio/*`.
- Tests: `resources/web/dialog/StartSequenceStudio/start_sequence.test.js` (Node), `tests/slic3rutils/test_start_sequence_studio.cpp` (Catch2).

---

## 15. Hardened Unsupported Overhang Wall Deferral & Split Narrow Bridge-to-Solid Thresholds

- **Settings:**
  - `Quality → Overhangs → Unsupported wall overhang threshold` (`unsupported_wall_threshold`, `%`, default `85%`, range `50–100%`, active when `unsupported_wall_last` is enabled)
  - `Quality → Bridging → Narrow external bridge to solid threshold` (`min_external_bridge_sliver_width`, `mm or %` of line width, default `0` = disabled) — filters `stBottomBridge`
  - `Quality → Bridging → Narrow internal bridge to solid threshold` (`min_internal_bridge_sliver_width`, `mm or %` of line width, default `0` = disabled) — filters `stInternalBridge` (applied in `PrintObject::bridge_over_infill` **before** length-tier partitioning)
  - **Migration:** Legacy `min_bridge_sliver_width` loads into **both** new keys when they are still at default `0`, then is erased.
- **Hardened Overhang Deferral (`ExtrusionEntity.hpp`, `PerimeterGenerator.cpp`, `GCode.cpp`):**
  - Promoted `print_after_infill` from `ExtrusionLoop` up to `ExtrusionEntity` so both closed loops and open Arachne overhang wall paths (`ExtrusionMultiPath` / `ExtrusionPath`) can be deferred until after infill/bridges.
  - Replaced the rigid 100% `std::all_of` check with `entity_overhang_fraction() >= unsupported_wall_threshold` and guarded the anchor flood-fill with meaningful contact-length measurement (`>= 1.5 × spacing`), preventing a tiny grazing corner from un-deferring an entire floating overhang cutout wall stack.
- **Narrow Bridge Collar → Smooth Concentric Solid Infill (`BridgeSolidFilter`, `LayerRegion.cpp`, `PrintObject.cpp`):**
  - Shared geodesic reconstruction helper converts sub-threshold bridge slivers of one surface class into `stInternalSolid` anchored into adjacent sparse infill while leaving wide bridges intact.
  - External and internal thresholds are independent; either at `0` preserves stock behavior for that class.
  - `detect_narrow_internal_solid_infill` routes converted narrow solid collars to `ipConcentricInternal`.
- **Anchor-First Infill Ordering (`GCode.cpp`):**
  - When `unsupported_wall_last` or either bridge-sliver threshold `> 0` is active, `GCode::extrude_infill()` emits sparse infill first and solid/bridge anchor collars second.
- Key files: `src/libslic3r/BridgeSolidFilter.hpp`, `src/libslic3r/BridgeSolidFilter.cpp`, `src/libslic3r/ExtrusionEntity.hpp`, `src/libslic3r/PerimeterGenerator.cpp`, `src/libslic3r/LayerRegion.cpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/Layer.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`.
- Tests: `tests/fff_print/test_overhang_bridge_order.cpp` (`[OverhangBridgeOrder]`).

---

## 16. Universal Bayesian Parameter Studio & Contextual Bayesian Optimizer

- **Entry points:** Top menu **Calibration → Open Bayesian Parameter Studio** and SpeedDial action `calib_top_surface_optimizer`. Runs as a modeless `WebViewHostDialog` so plates can be sliced and inspected alongside the optimizer.
- **Decoupled Hot-Reloadable JS Bayesian Engine (`resources/web/dialog/TopSurfaceOptimizer/bayesian_engine.js`) + C++ Host (`TopSurfaceOptimizerDialog`, `src/libslic3r/BayesianOptimizer.hpp/.cpp`):**
  - Standalone UMD pure-JS N-dimensional mixed-type optimizer executing all 4 math operations (`bo_init_doe`, `bo_fit_and_suggest`, `bo_predict_grid`, `bo_derive_bridge_tiers`) locally in WebView2 (and Node.js for fast CLI tests) with zero IPC overhead and hot-reload without rebuilding `orca-slicer.exe`; supports `continuous`, `integer` (with step quantization), `categorical`, and **Context** (`isContext = true`) axes while OrcaSlicer C++ handles plate specimen spawning, preset writes, session/value-set persistence, and tunable-key discovery.
  - **Dimension-adaptive Initial DoE:** Stratified grid (`D=1`), Central Composite Design (`D=2, n=9`), exact 3-factor Box-Behnken (`D=3, n=13`, preserving the original Top Surface workflow), and deterministic Cranley-Patterson shifted Joe-Kuo Sobol low-discrepancy sequences for all higher dimensions (`D >= 4`).
  - **ARD Matérn-5/2 Gaussian Process with Literature MAP Priors:** Maximizes MAP log marginal likelihood (multi-start projected Adam with analytical gradients) using Hvarfner/BoTorch-calibrated priors on dimension-scaled lengthscales (`log(ell_d) ~ N(log(0.65) + 0.5*log(D), 0.85^2)`, `ell_d ∈ [0.05, 3.0]`), observation noise (`log(sigma_n) ~ N(-2.0, 0.60^2)` so small human-scored plates cannot inflate `sigma_n → 1.0` and flatten real peaks), and outputscale (`log(sigma_f) ~ N(0, 0.50^2)`), with Cholesky jitter escalation (`1e-6..1e-2`), deterministic isotropic fallback, and cached-model heatmap grid evaluation.
  - **Analytic `LogEI`, Decoupled Spacing, Kriging Believer & Auto-Expanding Bounds:** Implements the exact 3-branch numerically stable Analytic `LogEI` (Ament et al., NeurIPS 2023) using `erfcx` + `log1mexp` + asymptotic tail expansion so EI never underflows to `0.0`; seeds acquisition search with Sobol points + GP posterior mean optimum + top observed winners + axial/diagonal local perturbations (`±0.05, ±0.12, ±0.22`) before multi-start coordinate + pairwise diagonal refinement; anchors on noisy-BO plug-in posterior mean incumbents (`mu*` / per-context `mu*_c`) with calibrated `xi ∈ [0.0, 0.12]` and pure exploitation (`xi = 0.0`) guaranteed on Slot 0; decouples tight historical dedup (`0.05` RMS, eliminating the 98% Box-Behnken ridge blackout) from moderate intra-batch spacing (`0.16` RMS, `0.08` weight on 2-level discrete toggles) paired with crisp-variance Kriging Believer fantasization; `adaptBounds()` expands bounds by `+25%` of span (clamped to `PrintConfig` / physical hard caps) strictly on measured edge evidence; plus `optimizeForContext()` / `deriveBridgeTiers()` over the full historical observation envelope.
- **Per-Filament × Process / Layer-Height Calibration Value Sets (`filament_bayesian_sets`, `TopSurfaceOptimizerDialog`):**
  - Automatically syncs with OrcaSlicer's active filament, active process preset, `layer_height`, and `nozzle_diameter` (on open and whenever the dialog regains focus).
  - Bakes saved calibration value sets (design space, all historical samples, scores, and derived bridge tiers) directly into User filament presets via `filament_bayesian_sets` (with a sidecar fallback `data_dir()/bayesian_filament_sets.json` for read-only System presets, staged onto `edited.config` so saving as a User preset bakes them automatically).
  - Granular process/layer-height validation flags each saved set against OrcaSlicer's active process as `Valid` (exact process + layer height + nozzle), `Diff process · same LH`, or `Invalid` (layer height or nozzle mismatch — offering **Load (Inspect)** or **Refine for `<LH>`mm** so prior measurements serve as an intact baseline without overwriting the original set).
- **Generic PrintConfig Bridge (`src/libslic3r/ConfigParamBridge.hpp/.cpp`):**
  - `apply_bo_value_to_config()` safely applies numeric or enum values to any `DynamicPrintConfig` key driven by `print_config_def` (with range clamping), and `list_tunable_print_config_keys()` exposes a live searchable parameter catalog for process, object, and filament settings.
- **6 Built-in Studio Templates & 3 Specimen Generators (`TopSurfaceOptimizerDialog`, `Plater::calib_bayesian_batch()`):**
  - **Templates:** `Top Surface` (3-factor Box-Behnken + ARD GP), `Multi-Length Bridges` (contextual BO over `5, 15, 30, 50 mm` spans with 1-click **Derive & Apply Short/Medium/Long Bridge Tiers**), `Seams & Scarf Joint` (`seam_gap`, `seam_slope_min_length`, `seam_slope_steps`, `outer_wall_speed`), `Ironing` (`ironing_flow`, `ironing_speed`, `ironing_spacing`), `Overhangs` (`overhang_3_4_speed`, `overhang_4_4_speed`, `overhang_fan_speed`), and `Custom` (pick any 1–8 `PrintConfig` parameters).
  - **Specimens:** `FlatTile` (labeled calibration tiles), `MultiSpanBridgeCoupon` (parametric multi-span bridge comb), and `CloneSelectedModel` (clones the selected plate object with per-object overrides).
  - **Bridge batch hardening & span finalization (`Plater::calib_bayesian_batch`, `TopSurfaceOptimizer/app.js`):** Whenever a bridge specimen / `multi_bridge` template / `bridge_*` override is active (including `CloneSelectedModel`), each placed object is forced to `wall_loops = 1`, both `min_external_bridge_sliver_width` / `min_internal_bridge_sliver_width = 0`, and `enable_support = false`, and `bridge_speed` / `bridge_flow` / `bridge_density` / `bridge_fan_speed` are mirrored into per-object `enable_length_tiered_bridges` Short/Medium/Long fields so every specimen gets an independent teal Bridge toolpath and fan/speed/flow/density combo. Per-span checkboxes (`5, 15, 30, 50 mm` or custom spans) plus an `Auto-finalize ≥` score threshold (default `9.0`) and 1-click **Finalize Met** button let users finalize/exclude solved spans from future generated coupons and Kriging Believer BO acquisition targets while retaining all historical span observations in the Contextual GP for Short/Medium/Long tier derivation.
  - Auto-saves sessions to `data_dir()/top_surface_optimizer_session.json` (backward compatible with legacy Top Surface sessions), supports 1-click batch-set deletion (`Batch sets:` pills) and per-specimen row deletion (`×`) alongside saved calibration-set deletion, full 60-step Undo / Redo (`↶ Undo` / `↷ Redo` buttons + `Ctrl+Z` / `Ctrl+Y` / `Ctrl+Shift+Z` shortcuts across scoring, batch/row/set deletion, bound/parameter edits, BO suggestions, and resets), and applies winning parameters directly to the active Process/Filament presets in one click.
- Key files: `src/libslic3r/BayesianOptimizer.hpp`, `src/libslic3r/BayesianOptimizer.cpp`, `src/libslic3r/ConfigParamBridge.hpp`, `src/libslic3r/ConfigParamBridge.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/Print.cpp`, `src/slic3r/GUI/TopSurfaceOptimizerDialog.hpp`, `src/slic3r/GUI/TopSurfaceOptimizerDialog.cpp`, `src/slic3r/GUI/Plater.hpp`, `src/slic3r/GUI/Plater.cpp`, `src/slic3r/GUI/MainFrame.hpp`, `src/slic3r/GUI/MainFrame.cpp`, `src/slic3r/GUI/NativeCommands.cpp`, `src/libslic3r/CMakeLists.txt`, `src/slic3r/CMakeLists.txt`, `resources/web/dialog/TopSurfaceOptimizer/*`, `docs/HLSD/bayesian-optimizer.md`, `docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md`.
- Tests: `resources/web/dialog/TopSurfaceOptimizer/bayesian_engine.test.js` (Node), `resources/web/dialog/TopSurfaceOptimizer/studio_history.test.js` (Node), `resources/web/dialog/TopSurfaceOptimizer/optimizer_math.test.js` (Node), `tests/libslic3r/test_bayesian_optimizer.cpp` (`[BayesianOptimizer]`).

---

## 17. Bambu Lab A1 / A1 Mini Error Code Catalog & Offline HMS Fallback

- **Bundled A1 & A1 Mini Catalogs (`resources/hms/`):** Ships `hms_en_039.json`, `hms_en_030.json`, `hms_action_039.json`, and `hms_action_030.json` containing 5,233 verified HMS codes and 1,089 `device_error` codes (including A1, A1 Mini, and AMS Lite specific entries).
- **Offline & LAN-Only Resolution (`HMS.hpp`, `HMS.cpp`):**
  - Registers serial prefixes `"039"` (Bambu Lab A1) and `"030"` (Bambu Lab A1 Mini) in `package_dev_id_types`.
  - Falls back directly to `resources_dir()/hms/` in `HMSQuery::load_from_local()` so LAN-only / offline setups resolve error labels immediately without cloud sync.
  - Normalizes hex error code lookup (`normalize_error_code()`), falls back to the `"039"` catalog when a printer-specific file lacks an entry, and uses `describe_bambu_code_fallback()` to decode unknown Bambu HMS / `print_error` module, subsystem, and severity hex codes into readable descriptions instead of `"Unknown error."`.
- Key files: `src/slic3r/GUI/HMS.hpp`, `src/slic3r/GUI/HMS.cpp`, `resources/hms/hms_en_039.json`, `resources/hms/hms_en_030.json`, `resources/hms/hms_action_039.json`, `resources/hms/hms_action_030.json`.
- Tests: `tests/slic3rutils/test_start_sequence_studio.cpp` (`[HMS]`).

---

## 18. Currency-Aware Cost Estimation, Printer Power Cost & `"Customer's Order"` View

- **Filament Settings → Notes → Filament Cost:**
  - `filament_cost` (moved into the `Filament Cost` group under **Notes**)
  - `filament_cost_currency` (`coStrings`, editable selector, default `"USD"`, supports `USD`, `EUR`, `PHP`, `GBP`, `JPY`, `CAD`, `AUD`, `CNY`, `CHF`, `KRW`, `INR`, `SGD`, `MYR`, `THB`, `BRL`, `MXN`, or custom codes)
- **Printer Settings → Notes → Electricity & Consumption Cost:**
  - `printer_power_consumption` (`coFloat`, Watts)
  - `printer_electricity_cost` (`coFloat`, cost per kWh)
  - `printer_cost_currency` (`coString`, editable selector, default `"USD"`)
  - Registered as non-slicing options in `Print.cpp` so updating cost or currency values never invalidates sliced G-code.
- **Preferences → Cost Estimation (`PreferencesTab::Cost`):**
  - Pricing & Overhead: `cost_default_currency`, `cost_markup_percent`, `cost_fixed_fee`, `cost_hourly_rate`, `cost_failure_buffer_percent`.
  - Default Preview Views (`Summary`, `Line Type`, `All Plates`): toggle visibility of filament cost, electricity cost, machine/overhead cost, fixed fee, markup, and total cost (`cost_default_show_*`).
  - `"Customer's Order"` View: customizable heading (`cost_order_title`) and row visibility toggles (`cost_order_show_filament_usage`, `cost_order_show_print_time`, `cost_order_show_filament_cost`, `cost_order_show_electricity_cost`, `cost_order_show_wear_cost`, `cost_order_show_fixed_fee`, `cost_order_show_markup`, `cost_order_show_total_price`, `cost_order_show_unit_price`).
- **Preview Color Scheme → `Customer's Order` (`libvgcode::EViewType::CustomerOrder`):**
  - Selectable directly under `Summary` in the G-code preview dropdown (and configurable as the default preview view in Preferences).
  - Renders formatted currency cost breakdowns across `Summary`, `Line Type`, `All Plates Stats`, and `Customer's Order`, with 1-click **Copy Quote** (to clipboard) and **Customize…** (jumps directly to Preferences → Cost Estimation).
  - Always-on ImGui glyph atlas includes Unicode Currency Symbols (`U+20A0..U+20CF`) plus merged Thai Baht (`U+0E3F` from bundled `Sarabun`) so `₱`/`€`/`₩`/`₹`/`฿` render under every UI language (with automatic `ImGuiWrapper::contain_all_glyphs` fallback to `"CODE "` for exotic custom symbols).
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/Print.cpp`, `src/libslic3r/AppConfig.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/Preferences.hpp`, `src/slic3r/GUI/Preferences.cpp`, `src/slic3r/GUI/CostEstimation.hpp`, `src/slic3r/GUI/GCodeViewer.cpp`, `src/slic3r/GUI/ImGuiWrapper.cpp`, `src/libvgcode/include/Types.hpp`, `src/libvgcode/src/ViewerImpl.cpp`.
- Tests: `tests/slic3rutils/test_start_sequence_studio.cpp` (`[CostEstimation]`).

---

## 19. Add/Remove Filament Dialog Fast Load & Responsive Cancellation (`WebGuideDialog`)

- Avoids redundant full-disk vendor scans (`require_all_resource_vendors = false`) in `GuideFrame::BuildProfileDataFromPresetBundle()` when opening `BBL_FILAMENT_ONLY` and `OrcaFilamentLibrary` is already loaded in memory.
- Honors `*m_cancel_token` immediately after `BuildProfileDataFromVendors()` and across every loop of `LoadProfileFamily()` so cancelling or closing the dialog never stalls the UI thread in `m_load_task->join()`.
- Key files: `src/slic3r/GUI/WebGuideDialog.cpp`.

---

## 20. Multi-Wall & Solid Continuous Fermat-Helix Spiral Vase Mode

Extends Spiral Vase mode (`spiral_mode`) with continuous multi-wall and full solid-to-center Fermat-helical extrusion — zero vertical seams, zero retractions, zero wall-crossing collisions, exact \(\Delta Z = 1.0 \times h\) on every wall, and brick-layer vertical staggering — with zero impact when `spiral_mode` is off or `spiral_mode_walls == 1 && !spiral_mode_solid`:
- **Settings (Others → Special mode):**
  - `Spiral vase wall count` (`spiral_mode_walls`, int, default `1`, range `1–100`) — number of continuous concentric Fermat-helical walls (`1` = stock single-wall vase).
  - `Solid spiral to center` (`spiral_mode_solid`, bool, default `false`) — continuously spirals all the way to the center of single-island cross sections, ignoring the wall count cap.
  - `Spiral wall transition length` (`spiral_mode_blend_length`, mm, default `4.0`, range `0.5–20.0`) — tangent cosine S-curve blend distance between adjacent spiral rings.
- **Geometry & Pipeline (`SpiralFermat.hpp/.cpp`, `LayerRegion.cpp`, `SpiralVase.cpp`, `GCode.cpp`):**
  - Visits concentric rings in Fermat radial order (`0, 2, 4, …, 5, 3, 1 → next layer 0`) on every spiral layer so every wall climbs smoothly by exact `layer_height` and every 2-step radial transition clears the skipped track above the previously extruded bead.
  - Enforces a strict single-loop invariant (stops adding deeper rings before any empty/split/hole/tiny contour and falls back cleanly to standard single-wall `PerimeterGenerator::process_classic()` when fewer than 2 rings fit).
  - Uses a stateless, TBB thread-safe geometric ray anchor from the object's XY bounding-box center to align `W_0` phase deterministically across layers (eliminating Clipper vertex-rotation jumps), emits one non-reversible `ExtrusionMultiPath` (`erExternalPerimeter` on `W_0`, `erPerimeter` on inner walls/blends), disables `spiral_mode_smooth` cross-ring snapping, skips wipe-path updates on active spiral layers, and preserves the pre-extrusion move at `Z_bottom` on the first spiral transition layer.
- **Compatibility Enforcement & Non-Silent Stage B Diagnostics (`PrintConfig.hpp/.cpp`, `PrintApply.cpp`, `PerimeterGenerator.cpp`, `GCode.hpp/.cpp`, `PlateModifierHost.hpp`, `ConfigManipulation.cpp`, `PartPlate.cpp`, `Tab.cpp`):**
  - Shared `is_spiral_vase_compatible()` / `ensure_spiral_vase_compatible()` and `PrintApply` object/region/print normalizers enforce vase compatibility everywhere `spiral_mode` is enabled (global, plate, `PlateModifierHost`, object/volume/height-range overrides), with `spiral_mode` winning over conflicting walls/infill/top/support/thin-wall/scarf-seam settings.
  - Stage B (`GCode.cpp`) gates `skirt_height` only when an active skirt is printed (`skirt_loops > 0`), shares `is_below_spiral_bottom_shell()` across all 5 slicing/G-code sites (preventing `bottom_shell_thickness` mismatches and layer-0 bed crashes), and emits an aggregated `SlicingSpiralVaseWarning` naming the concrete cause whenever spiral mode cannot be applied instead of silently producing flat layers.
- Key files: `src/libslic3r/GCode/SpiralFermat.hpp`, `src/libslic3r/GCode/SpiralFermat.cpp`, `src/libslic3r/LayerRegion.cpp`, `src/libslic3r/PerimeterGenerator.cpp`, `src/libslic3r/GCode/SpiralVase.hpp`, `src/libslic3r/GCode/SpiralVase.cpp`, `src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/PrintBase.hpp`, `src/libslic3r/PlateModifierHost.hpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/Print.cpp`, `src/slic3r/GUI/PartPlate.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `docs/HLSD/spiral-fermat-vase.md`.
- Tests: `tests/libslic3r/test_spiral_fermat.cpp` (`[SpiralFermat]`), `tests/fff_print/test_spiral_vase.cpp` (`[SpiralVase]`).

---

## 21. Customizable 3D Viewport Navigation, Pivot Policies & CAD Presets

Replaces hardcoded bare-button viewport mouse mapping with a modifier- and chord-aware CAD camera control system across **Prepare (3D View)**, **Preview (G-Code)**, and **Assemble** canvases, with zero regression on `OrcaSlicer Default` and seamless migration of legacy `AppConfig` keys:
- **Built-in CAD Presets (`Preferences → Control → Camera`):** `OrcaSlicer Default`, `SketchUp`, `Fusion 360`, `Blender`, `SolidWorks`, `Tinkercad`, and `Custom` (plus inline **Reset Preset** button and live auto-`Custom` detection).
- **Modifier & Chord Binding Resolver (`CameraControlConfig.hpp/.cpp`):**
  - Resolves `Left`, `Middle`, `Right`, and chorded `Left+Middle` buttons combined with `Shift`, `Ctrl/Cmd`, and `Alt` by highest specificity (chord → exact `(button, mods)` with no fallback from modified to bare button) to `None`, `Pan`, `Orbit`, `ZoomDolly`, or `BoxSelect`.
  - Supports smooth mid-drag transitions (e.g. SketchUp `MMB` orbit → `Shift+MMB` or `LMB+MMB` pan) without dropping mouse capture or jumping the camera, 3px-threshold Shift-free empty-space `BoxSelect` (preserving single-click selection and right-click context menus), and configurable `Middle Double-Click` actions (`None`, `Zoom to Fit Plate`, `Zoom to Selection or Fit`, `Reset Iso View`).
- **Orbit Pivot, Trackball, Visual Indicator & Focal Zoom (`GLCanvas3D.hpp/.cpp`):**
  - Orbit modes: `Constrained (Turntable Z-up)` and `Free (Trackball)` (using `Camera::rotate_local_with_target()` so free camera respects off-origin pivots), plus `Allow orbiting below build plate`.
  - Orbit pivot policies (`Selection / Plate`, `Cursor Surface Hit`, `Viewport Center Hit`, `Active Plate Center`, `Camera Target`) latched once on orbit start via `m_active_orbit_pivot` for jitter-free orbiting, with optional screen-size-invariant 3D crosshair + dot pivot indicator (depth-tested + X-ray pass) rendered in both Prepare and Preview. Navigation raycasts (orbit pivot, cursor-anchored zoom, and perspective pan depth) filter out modifiers, negatives, support blockers/enforcers, wipe towers, live-preview overlays (`is_preview_overlay`), and SLA pads/supports via `SceneRaycaster::VolumeHitFilter` while keeping modifier picking unchanged.
  - **Preview Sliced-Toolpath Cursor Pivot, Target Sync & Auto-Zoom Recenter Guard (`CameraNavigationMath.hpp`, `Camera.hpp/.cpp`, `GCodeViewer.hpp/.cpp`, `GLCanvas3D.cpp`, `Plater.cpp`):**
    - **Preview toolpath picking:** In `CanvasPreview`, orbit pivot, cursor-anchored zoom, and perspective pan depth query a lazy cached 3D spatial grid (`ToolpathPickGrid`) over currently visible `libvgcode` extrusion segments (clipped to active layer/move sliders, visible extrusion roles, travel toggle, and section-view clipping plane, `12 px` tolerance), falling back cleanly through printable shells -> layer-clamped G-code AABB -> bed.
    - **Zero snap-back after cursor-pivot orbit:** `Camera::sync_target_to_pivot()` synchronizes `m_distance`, `m_target` (on the forward ray at the active working depth), and `m_zenit` after every `rotate_on_sphere_with_target` / `rotate_local_with_target` while preserving Perspective FOV (`m_zoom * m_distance`), and fixes `translate_world`, `recover_from_free_camera`, and `load_camera_view` so subsequent orbits, wheel zooms, `select_view("top")`, or view switches never snap back to the plate center.
    - **Auto-zoom recenter guard:** Tracks manual user navigation (`mark_user_navigated()`) and scene signature (bbox + object IDs) so automatic `requires_zoom_to_*` triggers (background reslices, preview reloads, non-material `bed_shape_changed()`) skip recentering while zoomed in, while explicit user commands (Fit, View shortcuts, double-click, project load, plate switch) always frame immediately.
  - Zoom target modes (`Viewport Center`, `Cursor 3D Position` with bed-plane fallback over empty sky, `Selected Object`), independent `Orbit / Pan / Zoom` speed multipliers (`0.1–5.0`), and 6 independent axis/wheel/drag-zoom inversion flags.
- Key files: `src/slic3r/GUI/CameraControlConfig.hpp`, `src/slic3r/GUI/CameraControlConfig.cpp`, `src/slic3r/GUI/CameraNavigationMath.hpp`, `src/slic3r/GUI/Camera.hpp`, `src/slic3r/GUI/Camera.cpp`, `src/slic3r/GUI/GCodeViewer.hpp`, `src/slic3r/GUI/GCodeViewer.cpp`, `src/slic3r/GUI/GLCanvas3D.hpp`, `src/slic3r/GUI/GLCanvas3D.cpp`, `src/slic3r/GUI/Plater.cpp`, `src/slic3r/GUI/Preferences.hpp`, `src/slic3r/GUI/Preferences.cpp`, `src/libslic3r/AppConfig.cpp`, `src/slic3r/CMakeLists.txt`, `docs/HLSD/camera-controls.md`, `docs/HLSD/camera-navigation.md`.
- Tests: `tests/slic3rutils/test_camera_controls.cpp` (`[CameraControls]`), `tests/libslic3r/test_camera_navigation.cpp` (`[camera]`).

---

## 22. Dedicated Support Process Preset, Decoupled Support Dynamics & Filament-Throttle Bypass

Decouples disposable support printing performance from slow, quality-calibrated model Process and Filament profiles — inert at defaults with byte-identical stock regression:
- **Settings (Speed → Acceleration/Jerk & Support → Support process preset, global and per-object):**
  - `Support acceleration` (`support_acceleration`, mm/s², default `0` = inherit `default_acceleration`) — applies to `erSupportMaterial` and `erSupportTransition`.
  - `Support interface acceleration` (`support_interface_acceleration`, mm/s², default `0` = inherit `support_acceleration` → `default_acceleration`) — applies to `erSupportMaterialInterface`.
  - `Support jerk` (`support_jerk`, mm/s, default `0` = inherit `default_jerk`) — applies to support base, transition, and interface extrusions (preserving Layer 0 `initial_layer_acceleration` / `initial_layer_jerk` precedence).
  - `Support max volumetric speed` (`support_max_volumetric_speed`, mm³/s, default `0` = use filament limit) — overrides conservative filament MVS and adaptive MVS caps on `erSupportMaterial` and `erSupportTransition` while keeping `erSupportMaterialInterface` under the filament cap and respecting physical machine feedrate limits.
  - `Don't slow down supports for layer cooling` (`dont_slow_down_support`, bool, default `false`) — emits internal `;_SUPPORT_NO_SLOWDOWN` cooling markers (stripped cleanly before export) so `CoolingBuffer` exempts support base/transition extrusions from minimum-layer-time throttling without affecting model cooling.
  - `Support process preset` (`support_process_preset`) & `Support preset scope` (`support_process_preset_scope`: `Speeds & Dynamics only` vs `Full Support Profile`) with non-destructive reference selection, incompatible/missing preset resilience, and a collapsible read-only **Effective support values** (`Global | Preset | Effective | Source`) proof panel in both Global Process (`TabPrint`) and Per-Object (`TabPrintModel`) Support tabs.
- **Non-Destructive Slice-Time Overlay & Proof (`SupportPreset.hpp/.cpp`, `Print.hpp`, `PrintApply.cpp`, `Flow.cpp`, `SupportMaterial.cpp`, `TreeSupport.cpp`, `GCode.cpp`, `LivePreview.cpp`):**
  - Selecting a preset writes ONLY `support_process_preset` (and `support_process_preset_scope`); the user's own `support_speed`, `default_acceleration`, `outer_wall_speed`, and other settings are never mutated.
  - Before `Print::apply()`, GUI slicing (`BackgroundSlicingProcess`, `PartPlate`) and Live Preview (`LivePreviewService`) call `collect_support_preset_snapshots()` to snapshot every referenced preset across all print presets (including incompatible-printer or hidden presets).
  - `Print::apply()` resolves `PrintObject::support_config()` with strict precedence **`explicit per-object override > support preset overlay > global print config`** while leaving `PrintObject::config()` untouched. Missing presets log a non-critical warning and slice cleanly without clearing `support_process_preset`.
  - Support geometry, flows, and G-code support roles (`erSupportMaterial`, `erSupportTransition`, `erSupportMaterialInterface`) consume `PrintObject::support_config()` (including `support_flow_ratio` even when `set_other_flow_ratios` is off), while model walls, infill, bridges, skirt, brim, and travel remain on untouched `m_config`. `FullSupport` overlays S3/S4 support keys while excluding `enable_support`, S5 `support_stability_*`, and printer hardware capability flags.
  - Exported G-code headers include `; support_process_preset = <name> (<scope>)` and `; support_effective: support_speed=..., support_interface_speed=..., support_acceleration=..., support_jerk=..., support_line_width=..., support_flow_ratio=...` whenever an overlay is active (omitted when empty for stock byte-identity).
- Key files: `src/libslic3r/Support/SupportPreset.hpp`, `src/libslic3r/Support/SupportPreset.cpp`, `src/libslic3r/Print.hpp`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/Flow.cpp`, `src/libslic3r/Support/SupportParameters.hpp`, `src/libslic3r/Support/SupportMaterial.cpp`, `src/libslic3r/Support/TreeSupport.cpp`, `src/libslic3r/Support/TreeSupportCommon.hpp`, `src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/GCode/CoolingBuffer.cpp`, `src/libslic3r/LivePreviewGeometry.hpp`, `src/libslic3r/LivePreviewGeometry.cpp`, `src/slic3r/GUI/BackgroundSlicingProcess.cpp`, `src/slic3r/GUI/PartPlate.cpp`, `src/slic3r/GUI/LivePreview.hpp`, `src/slic3r/GUI/LivePreview.cpp`, `src/slic3r/GUI/Tab.hpp`, `src/slic3r/GUI/Tab.cpp`, `docs/HLSD/support-process-override.md`.
- Tests: `tests/fff_print/test_support_process_override.cpp` (`[SupportProcessOverride]`, `[support][preset]`).

---

## 23. Physics-Aware Travel Optimization Suite

Upgrades path chaining, cross-layer island ordering, and wall-avoidance detours with opt-in physics-aware travel optimization (zero regression at stock defaults):
- **Settings:**
  - **Speed → Travel speed:**
    - `Travel path optimization` (`travel_opt_mode`: `Distance` [default] / `Time and Retraction`)
    - `Retraction travel penalty` (`travel_opt_retract_penalty`, mm eq., default `40.0`, range `0–500`)
    - `Cross-layer island order` (`travel_opt_layer_continuity`: `Fixed` [default] / `Nearest start` / `Alternating`)
  - **Quality → Walls and surfaces:**
    - `Simplify wall-avoidance detours` (`travel_opt_shortcut_detours`, bool, default `false`)
- **Capabilities:**
  - **Physics `TravelCostModel` (`ShortestPath.hpp/.cpp`):** Replaces raw Euclidean edge cost in both exact subset DP (`n <= 8`) and `improve_chain_by_local_search()` with trapezoidal acceleration travel time (`2 * sqrt(d/a)` for short hops, `d/v + v/a` for cruise), retraction/Z-hop penalties past `retraction_minimum_travel`, infill-containment exemption under `reduce_infill_retraction`, wall-crossing penalty, and sound monotonic lower-bound pruning.
  - **Lookahead Endpoint Steering (`end_near`):** Guides `extrude_support()` toward the first object island and `extrude_infill()` toward the next island in the layer visit plan (or wipe tower before toolchanges) via `end_neighbors` and DP terminal cost, leaving `no_sort` collections untouched.
  - **Cross-Layer Island Continuity (`GCode.cpp`):** Rotates (`NearestStart`) or alternates (`Alternating`, suppressed on thin towers below `slow_down_layer_time`) the layer's local copy of the island visit tour to eliminate full-bed layer-change jumps without mutating `m_ordering_cache` or affecting `ByObject` / `AsObjectList`.
  - **Detour Visibility String-Pulling (`AvoidCrossingPerimeters.cpp`):** `simplify_detour_string_pull()` collapses jagged wall-hugging detour vertices via straight chords verified strictly inside the safe region (`diff_pl` empty).
- Key files: `src/libslic3r/ShortestPath.hpp`, `src/libslic3r/ShortestPath.cpp`, `src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/GCode/AvoidCrossingPerimeters.hpp`, `src/libslic3r/GCode/AvoidCrossingPerimeters.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/Print.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `docs/HLSD/travel-optimization.md`.
- Tests: `tests/libslic3r/test_travel_optimization.cpp` (`[TravelOpt]`).

---

## 24. Ironing "Ignore Individual Thin Tops" Filter (`ironing_ignore_thin_tops`)

Skips ironing narrow standalone top islands (such as thin wall rims, small ribs, or embossed lettering where ironing overheats and smears edges) while preserving ironing across thin arms/tabs that are connected to a wider top surface on the same layer:
- **Settings (Quality → Ironing):**
  - `Ignore individual thin tops` (`ironing_ignore_thin_tops`, bool, default `false`, Advanced)
  - `Minimum individual top width` (`ironing_min_top_width`, mm, default `2.0`, range `0.1–100.0`, Advanced)
- **Algorithm (`Fill.cpp`):**
  - Unions touching top surfaces on the layer into connected islands first (pre-inset), then erodes each island by `-0.5 * ironing_min_top_width` (`jtRound`). Islands whose eroded core is empty or below `0.005 mm²` are skipped; islands containing any wider region remain completely intact and are ironed in full.
- Key files: `src/libslic3r/Fill/Fill.hpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`.
- Tests: `tests/libslic3r/test_ironing_thin_tops.cpp`, `tests/fff_print/test_ironing_thin_tops.cpp`.

---

## 25. Scanline-Partitioned Length-Tiered Bridge Profiles (`enable_length_tiered_bridges`)

Partitions unsupported bridge surfaces along their bridging scanlines into **Short**, **Medium**, and **Long** span tiers so short gaps (`<= 5 mm`), medium spans (`5–20 mm`), and long spans (`> 20 mm`) each print with independent fill, motion, and cooling settings (inert when disabled; 100% stock output at defaults):
- **Global Controls (Quality → Bridging):**
  - `Enable length-tiered bridges` (`enable_length_tiered_bridges`, bool, default `false`)
  - `Apply length tiers to internal bridges` (`bridge_tier_apply_to_internal`, bool, default `false`)
  - `Continuous length interpolation` (`bridge_tier_interpolate`, bool, default `false`) — smoothly interpolates **speed, flow, density (variable scanline pitch), acceleration, and fan speed** per individual bridge strand from its exact unsupported span length `L_mm` instead of cutting polygons into 3 discrete bands.
  - `Bridge length curve (JSON)` (`bridge_length_curve`, string, default `""`) — optional multi-knot piecewise-linear curve `[{"span":5,"speed":...,"flow":...,"density":...,"accel":...,"fan":...}, ...]` auto-populated by Bayesian Parameter Studio's **Derive Smooth Curve** / **Apply Smooth Bridge Curve** button (when empty, automatically synthesizes a smooth 3-knot curve from the Short/Medium/Long settings).
  - `Short bridge max span` (`bridge_tier_short_max_len`, mm, default `5.0`, range `0.5–100.0`)
  - `Medium bridge max span` (`bridge_tier_medium_max_len`, mm, default `20.0`, range `1.0–300.0`)
  - `Bridge tier fan pre-spin` (`bridge_fan_prespin_ms`, ms, default `0`, range `0–1500`) — lookahead fan ramp-up before entering a bridge that requests higher cooling.
- **Per-Tier Settings (`short`, `medium`, `long`):**
  - `bridge_<tier>_speed` (`80` / `50` / `30 mm/s`; `0` = inherit)
  - `bridge_<tier>_flow` (`1.00` / `0.95` / `0.85`; `0` = inherit)
  - `bridge_<tier>_density` (`100%` / `100%` / `95%`, max `150%`; `0` = inherit)
  - `bridge_<tier>_line_width` (`0` = inherit; mm or `%` of nozzle diameter)
  - `bridge_<tier>_acceleration` (`0` = inherit; mm/s²)
  - `bridge_<tier>_fan_speed` (`-1` = keep base layer fan without spike / `80%` / `100%`)
  - `bridge_<tier>_thick_bridges` (`false` / `true` / `true`)
- **Pipeline (`BridgeTierPartition.hpp/.cpp`, `LayerRegion.cpp`, `PrintObject.cpp`, `Fill.cpp`, `GCode.cpp`, `CoolingBuffer.cpp`):**
  - **Discrete 3-tier mode (`bridge_tier_interpolate = false`):** `partition_bridge_by_span_length()` rotates each unsupported bridge by `-bridge_angle`, measures scanline chord lengths with hysteresis and minimum-band-width smoothing (fast-pathing uniform single-tier bridges untouched), tags `Surface::bridge_tier` and `ExtrusionPath::bridge_tier`, and emits parameterized `;_BRIDGE_TIER_FAN_START <pct>` / `;_BRIDGE_TIER_FAN_END` markers with optional lookahead pre-spin in `CoolingBuffer`.
  - **Continuous per-strand mode (`bridge_tier_interpolate = true`):** Retains each bridge polygon whole with its pre-expansion unsupported region (`Surface::bridge_unsupported`), generates serpentine variable-pitch strands directly via `generate_interpolated_bridge_infill()` tagging every leaf `ExtrusionPath::bridge_span_mm`, evaluates `eval_bridge_curve()` per strand in `GCode::_extrude_piece()` for smooth speed/flow/density/accel/fan transitions (bypassing stock overhang speed/fan overrides so interpolated speeds are never clamped to `bridge_speed`), and lets `Plater::calib_bayesian_batch()` force `bridge_tier_interpolate = 0` on calibration coupons so old curves never override new calibration batches.
  - **Free-spanning perimeter bridges (`erOverhangPerimeter` lintels):** Straight two-pillar `erOverhangPerimeter` chords that genuinely cross open air (`chord >= 0.95 * len`, anchored at both ends on `lower_slices`, interior clearance `> max(1.6 * width, 0.85 mm)` — such as thin-walled window/port lintels that contain zero `erBridgeInfill`) recover their true clear pillar-to-pillar span (`chord + nozzle_diameter`) and receive full length-tiered or curve-interpolated speed, flow, acceleration, and `;_BRIDGE_TIER_FAN_START` cooling while sloped/curved overhang walls remain on overhang profiles.
- Key files: `src/libslic3r/BridgeTierPartition.hpp`, `src/libslic3r/BridgeTierPartition.cpp`, `src/libslic3r/Surface.hpp`, `src/libslic3r/ExtrusionEntity.hpp`, `src/libslic3r/LayerRegion.cpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/GCode/CoolingBuffer.cpp`, `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `docs/HLSD/length-tiered-bridges.md`.
- Tests: `tests/libslic3r/test_length_tiered_bridges.cpp`, `tests/fff_print/test_length_tiered_bridges.cpp`.

---

## 26. Cross-Object Modifier Drag-Copy in Objects List

Drag any **Parameter Modifier**, **Negative Part**, **Support Blocker**, or **Support Enforcer** volume in the **Objects** list onto a **different object** (or onto any of its child nodes) to **copy** it into the destination object while leaving the source object untouched:
- **Capabilities:**
  - Uses copy cursor (`wxDragCopy`) and takes a `"Copy modifier"` / `"Copy volume"` Undo/Redo snapshot.
  - Preserves mesh, volume type, config overrides, emboss/SVG metadata, remaps offset to the destination object via shared `remap_pasted_volumes_offset()` (also shared with clipboard paste), and appends `" - copy"` only on name collision.
  - Same-object dragging preserves existing volume reorder semantics unchanged; dragging onto a plate node copies the modifier into that plate's `PlateModifierHost`.
- Key files: `src/libslic3r/ObjectVolumeTransfer.hpp`, `src/slic3r/GUI/GUI_ObjectList.cpp`, `src/slic3r/GUI/Selection.cpp`.
- Tests: `tests/libslic3r/test_object_volume_transfer.cpp` (`[ObjectVolumeTransfer]`).

---

## 27. Plate-Level Modifiers, Height Ranges & Full Process Overrides

Treats every build plate (`itPlate`) in the **Objects** list as an assembly-like host for modifiers, height ranges, and full process overrides that apply dynamically to **all objects on that plate** (underneath per-object overrides so object settings still win on conflict):
- **Settings & UI (`TabPrintPlate`, `GUI_Factories.cpp`, `GUI_ObjectList.cpp`, `GUI_ObjectSettings.cpp`):**
  - Selecting a plate exposes **Plate Settings** (`curr_bed_type`, `skirt_start_angle`, `print_sequence`, `spiral_mode`, layer sequences) **plus** the full `PrintObjectConfig` + `PrintRegionConfig` (and Godmode) pages (`Frequent`, `Quality`, `Strength`, `Speed`, `Support`, `Others`).
  - Right-clicking a plate in the Objects list (or right-clicking empty space on the 3D build plate with no object selected) adds **Add Modifier**, **Add Negative Part**, **Add Support Blocker**, **Add Support Enforcer** (`Load...` + built-in primitives), and **Height Range Modifier**; plate modifiers render translucently in 3D, highlight when selected, support full per-volume settings, and offer **Transform Plate Modifier…** (Position / Size / Rotation in plate coordinates).
- **Architecture & Layering (`PlateModifierHost.hpp`, `PartPlate.hpp/.cpp`, `BackgroundSlicingProcess.cpp`, `bbs_3mf.hpp/.cpp`):**
  - Precedence: `Print defaults -> Plate host overrides -> Plate hardware config -> ModelObject config -> ModelVolume config -> Layer range config` (object height ranges override plate height ranges on overlapping Z intervals). `PlateModifierHost::apply_to_config()` strips mirrored `kPlateSyncKeys` from host overrides before applying `plate_config` (so resetting a plate option to "Same as Global" never leaks stale values) and enforces `ensure_spiral_vase_compatible()` whenever plate-level `spiral_mode` is active.
  - Non-mutating slicing injection builds a temporary augmented `Model` only when a plate has volumes or height ranges (empty plate hosts follow the stock fast path with zero extra allocations or 3MF entries).
  - Plate volumes are stored in plate-local coordinates (moving automatically when plate origins shift), round-trip through Undo/Redo (Cereal) and `.3mf` archives (`Metadata/plate_<N>_host.xml` + binary STLs `Metadata/plate_<N>_vol_<j>.stl`).
- Key files: `src/libslic3r/PlateModifierHost.hpp`, `src/libslic3r/Format/bbs_3mf.hpp`, `src/libslic3r/Format/bbs_3mf.cpp`, `src/slic3r/GUI/PartPlate.hpp`, `src/slic3r/GUI/PartPlate.cpp`, `src/slic3r/GUI/BackgroundSlicingProcess.cpp`, `src/slic3r/GUI/GLCanvas3D.hpp`, `src/slic3r/GUI/GLCanvas3D.cpp`, `src/slic3r/GUI/ObjectDataViewModel.hpp`, `src/slic3r/GUI/ObjectDataViewModel.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/GUI_ObjectSettings.cpp`, `src/slic3r/GUI/GUI_ObjectLayers.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`, `src/slic3r/GUI/GUI_ObjectList.hpp`, `src/slic3r/GUI/GUI_ObjectList.cpp`, `docs/HLSD/plate-modifiers.md`.
- Tests: `tests/libslic3r/test_plate_modifier_host.cpp` (`[PlateModifierHost]`).

---

## 28. Preserve Per-Object Overrides on Assemble (`merge(true)`)

Fixes **Assemble** (`ObjectList::merge(true)`) silently discarding per-object overrides when combining multiple objects into a multipart assembly:
- **Semantics (`ObjectVolumeTransfer.hpp`, `GUI_ObjectList.cpp`):**
  - Always copies each source volume's config (including single-volume objects and modifiers/negatives/support volumes).
  - Bakes every source object's `PrintRegionConfig` overrides (walls, infill, speeds, etc.) + `extruder` onto each of its `MODEL_PART` volumes (volume-wins over object) so Object A's overrides and Object B's overrides each stay scoped to their own geometry instead of colliding on the assembly object config.
  - Merges `PrintObjectConfig` keys onto the assembly preferring non-default values (first selected object wins on disagreement) and merges `layer_config_ranges` (preserving unique ranges and non-conflicting keys on overlapping Z ranges), posting a warning notification via `NotificationManager` listing any dropped conflicts instead of failing silently.
  - Stock `merge(false)` behavior and Undo/Redo snapshots remain unchanged.
- Key files: `src/libslic3r/ObjectVolumeTransfer.hpp`, `src/slic3r/GUI/GUI_ObjectList.cpp`.
- Tests: `tests/libslic3r/test_object_volume_transfer.cpp` (`[ObjectVolumeTransfer]`).

---

## 29. Always Print Bridges Together (`bridge_print_together`)

Prevents the toolhead from leaving a connected bridge region mid-span to print sparse/solid infill or distant features before returning, and suppresses unnecessary inter-strand retractions while stepping across strands of the same bridge:
- **Setting:** `Quality → Bridging → Always print bridges together` (`bridge_print_together`, `bool`, default `false`, `comAdvanced`; available globally, per-object, per-plate, per-modifier, and in height ranges).
- **Pipeline (`Fill.cpp`, `GCode.hpp`, `GCode.cpp`):**
  - Inert fast-path when disabled (`false`), producing byte-identical executable G-code compared to stock OrcaSlicer.
  - When enabled, `Layer::make_fills()` clusters connected `erBridgeInfill` / `erInternalBridgeInfill` collections per `(region, extruder)` (expanding footprints by `max(flow.scaled_width(), 0.5 mm)`), locks single-collection bridge islands with `no_sort = true`, and merges multi-collection connected bridges (including span-partitioned `enable_length_tiered_bridges` sub-regions) into one atomic `no_sort` `ExtrusionEntityCollection` sorted monotonically across the bridge scan axis with alternating nearest-endpoint orientation while preserving each leaf's `bridge_tier`, flow, and role.
  - `GCode::extrude_perimeters()` (Option A per-span bridge-edge coupling) keeps solid pillar walls in Pass 1 for anchoring while detaching bridge-adjacent `erOverhangPerimeter` edge segments (≥ 45% overlap within each atomic bridge span's 2.0 mm safe zone), rotating split loop emission so contiguous pillar walls remain unbroken, and attaching each overhang edge segment to its matching bridge span.
  - `GCode::extrude_infill()` emits sparse infill before solid/bridge collections and passes each atomic bridge span's detached edge walls through `build_welded_bridge_ribbon()`:
    - **Full bridge settings & per-side inheritance:** Promotes every detached bridge-edge wall to the adjacent end bridge strand's exact `role`, `bridge_tier`, `bridge_span_mm`, `mm3_per_mm`, `width`, and `height`, so bridge speed, flow, fan speed, acceleration, and both discrete and continuous length-interpolated bridge curves apply seamlessly across the entire bridge width (`;TYPE:Bridge`).
    - **Non-squeezed max-line-count inward weld + pillar anchors:** Determines the true bridge span direction from the longest individual infill segment (handling packed serpentine `ExtrusionPath`s), tucks parallel outer edge walls strictly to the exact local `target_step = min(0.92 * local_pitch, 0.80 * local_width)` against the adjacent bridge strand (eliminating internal air gaps without squeezing/bulging), appends additional full welded strands at exact `target_step` whenever they fit inside the original outer perimeter boundary (`orig_s ± 0.5 * max(0, orig_w - strand_w)`) to maximize integer bridge line count while leaving any sub-pitch remainder cleanly on the outside, and extends edge endpoints onto the solid pillars inside `offset_ex(layer->lslices, -0.45 * strand_width)` (capped at `1.0 mm`).
    - **Single monotonic serpentine ribbon:** Merges `[left_edges, bridge_infill, right_edges]` monotonically across the cross-bridge axis, aligns multi-strand serpentine infill along the sweep direction and back-propagates entry-side edge parity for zero cross-span travel jumps, and emits the entire welded span inside `ScopedAtomicBridgeRegion` without printing outer edges last (plus a safety sweep guaranteeing no path can ever be dropped).
  - `GCode::needs_retraction()` suppresses avoidable inter-strand retractions/Z-hops for travels fully inside the active bridge region's expanded safe zone (`max(2 * width, 1.0 mm)`), while keeping standard entry retractions and retractions when leaving the bridge island.
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`, `docs/HLSD/bridge-ordering.md`.
- Tests: `tests/fff_print/test_bridge_print_together.cpp` (`[BridgePrintTogether]`), `tests/fff_print/test_length_tiered_bridges.cpp` (`[LengthTieredBridges]`).

---

## 30. Configurable Support & Tree-Support Parameters (`Advanced support tuning`)

Audits and exposes 14 previously hardcoded normal and tree support constants as `PrintObjectConfig` parameters (`Support → Advanced support tuning`, `comAdvanced`; also available per-object, per-plate, and in Object Table) while preserving byte-identical output at defaults:
- **Settings (all defaults = exact prior hardcoded constants):**
  - `support_base_thickness` (`0.0 mm`, `0–20`): solid/dense base-foot height at the build plate for both normal supports (dense bottom layers) and tree supports (trunk foot flare height + dense bottom fill).
  - `support_base_xy_spacing_y` (`0.0 mm`, `0–50`): optional secondary-axis line spacing for normal `Rectilinear Grid` supports (`0` = match `support_base_pattern_spacing`).
  - `tree_support_branch_split_ratio` (`100%`, `10–300%`): scales branch merge/split pacing across both Organic and Classic/Slim/Strong/Hybrid trees (`< 100%` splits lower with taller individual branches; `> 100%` stays trunked higher and splits closer to overhangs).
  - `support_xy_distance_overhang` (`0.0 mm` = auto `min(xy, 0.5 * outer_wall_width)`), `support_interface_skip_height` (`0.3 mm`), `support_min_roof_area` (`1.0 mm²`), `support_min_area` (`0.0 mm²`), `support_bottom_offset` (`0.0 mm`), `support_interface_smoothing` (`100%` = `1.5 * spacing`; `0%` preserves sharp corners).
  - `tree_support_collision_extra_gap` (`0.1 mm`), `tree_support_smoothing_factor` (`50%`), `tree_support_bp_diameter` (`7.5 mm`), `tree_support_min_height_to_model` (`1.0 mm`), `tree_support_max_diameter_increase_to_model` (`1.0 mm`).
- **Architecture:**
  - Single read point in `SupportParameters(const PrintObject&)` (`SupportParameters.hpp`) and `TreeSupportMeshGroupSettings`/`TreeSupportSettings` (`TreeSupportCommon.hpp`, included in `operator==`).
  - Exports cross-spec key classification tables in `SupportPreset.hpp/.cpp`: `support_affecting_keys()`, `support_island_overridable_keys()`, and `support_island_geometry_keys()`.
  - Style-aware greying in `ConfigManipulation.cpp` with clear translatable reason strings while ensuring `support_object_xy_distance` and `support_base_pattern_spacing` remain visible for normal supports.
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/Support/SupportParameters.hpp`, `src/libslic3r/Support/TreeSupportCommon.hpp`, `src/libslic3r/Support/SupportPreset.hpp`, `src/libslic3r/Support/SupportPreset.cpp`, `src/libslic3r/Support/SupportCommon.cpp`, `src/libslic3r/Support/TreeSupport.cpp`, `src/libslic3r/Support/TreeSupport3D.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`, `docs/HLSD/support-parameters.md`.
- Tests: `tests/fff_print/test_support_parameters.cpp` (`[SupportParameters][support]`).

---

## 31. Bridge-Specific Support Settings (`support_bridge_*`)

Allows overriding support base pattern, line spacing, zig-zag wave amplitude, interface spacing, and periodic transverse support ribs specifically beneath bridged regions without altering supports beneath ordinary overhangs or tree trunks:
- **Settings (`Support → Bridge support`, `comAdvanced`; also available per-object, per-plate, and in Object Table):**
  - `support_bridge_override` (`bool`, default `false`): master toggle; completely inert (byte-identical toolpath G-code) when disabled.
  - `support_bridge_pattern` (`enum SupportBridgePattern`, default `sbpInherit`): `Same as support` (`inherit`), `Rectilinear` (`rectilinear`), `Zig-zag / alternating` (`zigzag`), `Rectilinear grid` (`rectilinear-grid`), `Parallel lines` (`lines`).
  - `support_bridge_line_spacing` (`float`, mm, default `0.0` = inherit `support_base_pattern_spacing`), `support_bridge_zigzag_amplitude` (`float`, mm, default `0.0` = automatic wave amplitude for `zigzag`), `support_bridge_interface_spacing` (`float`, mm, default `-1.0` = inherit `support_interface_spacing`; `0.0` = solid).
  - `support_bridge_rib_spacing` (`float`, mm, default `0.0` = disabled), `support_bridge_rib_width` (`float`, mm, default `0.0` = `support_line_width`), `support_bridge_rib_min_span` (`float`, mm, default `15.0`).
- **Architecture:**
  - Unified bridge-region extraction `extract_layer_bridge_regions()` (`SupportCommon.hpp/.cpp`) shared by classic supports (`SupportMaterial.cpp`), tree supports (`PrintObject.cpp`), and top-down bridge projection (`collect_projected_bridge_regions_for_support_layers()`). Filters out single-sided cantilevers via two-sided anchor + open-midpoint verification and closes outer/inner bridging wall gaps flush to the overhang footprint.
  - `generate_bridge_support_ribs()` places evenly spaced interior ribs perpendicular to `bridge_angle_rad` for spans `>= support_bridge_rib_min_span`, keeping periodic ribs even when `bridge_no_support = true` and protecting rib clusters from `support_remove_small_overhang` pruning (`OverhangCluster::is_bridge_rib`).
  - Exact Boolean complement partitioning (`in_bridge = intersection(P, B)`, `out_bridge = diff(P, B)`) in `generate_support_toolpaths()` and `TreeSupport::generate_toolpaths()` guarantees zero gap and zero overlapping extrusions across the bridge/non-bridge seam while preserving interface layers above bridge contacts.
  - All 8 keys registered in `SupportParameters::BridgeSupportParams` and classified in `SupportPreset` (`support_island_overridable_keys` for fill keys, `support_island_geometry_keys` for rib keys, and `support_affecting_keys`).
- Key files: `src/libslic3r/PrintConfig.hpp`, `src/libslic3r/PrintConfig.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/Support/SupportParameters.hpp`, `src/libslic3r/Support/SupportPreset.cpp`, `src/libslic3r/Support/SupportCommon.hpp`, `src/libslic3r/Support/SupportCommon.cpp`, `src/libslic3r/Support/SupportMaterial.cpp`, `src/libslic3r/Support/TreeSupport.cpp`, `src/libslic3r/Support/TreeSupport3D.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`, `docs/HLSD/bridge-support.md`.
- Tests: `tests/fff_print/test_support_bridge_settings.cpp` (`[support][bridge]`).

---

## 32. Live Rough Preview in Prepare (Supports, Brim/Raft, Infill — No Reslice)

Provides instant semi-transparent 3D overlays directly in Prepare whenever support, brim, raft, or infill settings, object transforms, support paint, or vertical buttress lines change—without triggering a full slice or disturbing `Plater`'s real `Print` state:
- **Activation (stock off by default):** Controlled by GUI-only AppConfig key `live_preview_enabled` (`false` by default) via the Prepare toolbar dropdown (`toolbar_live_preview*.svg`) and **Preferences → Slicing → Live rough preview in Prepare** (with configurable debounce `live_preview_debounce_ms`, default `250 ms`). When disabled, zero worker threads run and zero overlays are created.
- **Three preview tiers (distinct colors, stale dimming to alpha `0.25` while regenerating, labeled `"Live preview (rough — not sliced)"`):**
  - **Tier 1 — Supports:** Runs `generate_support_preview()` on an isolated scratch `Print`, rendering distinct overlays for base support, interface layers, and S5 vertical buttresses, and extracts deterministic 3D `SupportIslandInfo` connected components registered with `SceneRaycaster::EType::LivePreviewSupport` (`hit_live_preview_support()`).
  - **Tier 2 — Brim & Raft:** Slices only the bottom `max(1, raft_layers + brim_layers + 1)` layers via `PrintObject::slice_bottom_layers_for_preview()` and runs the real `make_brim()` (including multi-layer `brim_height` & Square/Sloped `brim_bonding_*` collars) and raft footprint layers.
  - **Tier 3 — Infill cutaway (rough):** Slices printable volumes at a single user-adjustable Z height (default `50%` via floating HUD slider) and draws the real `Fill` pattern as glowing 3D lines inside a translucent cutaway plane.
- **Non-interference & perf guardrails:** Overlays carry `GLVolume::is_preview_overlay = true`, live outside `GLCanvas3D::m_volumes`, and are ignored by camera navigation (`is_printable_nav_volume`), bounding boxes, collision checks, and export. Plates with `> live_preview_max_objects` (`3`) objects automatically scope preview to selected object(s), and any tier exceeding `2× live_preview_max_ms` (`1500 ms`) twice in a row auto-pauses with a notification toast and toolbar Resume button. Also routes `GLGizmoFdmSupports` preview through the isolated scratch builder, eliminating its legacy `print->restart()` mutation of `Plater`'s real `Print`.
- Key files: `src/libslic3r/LivePreviewGeometry.{hpp,cpp}`, `src/libslic3r/PrintObjectSlice.cpp`, `src/libslic3r/AppConfig.cpp`, `src/slic3r/GUI/LivePreview.{hpp,cpp}`, `src/slic3r/GUI/3DScene.hpp`, `src/slic3r/GUI/SceneRaycaster.{hpp,cpp}`, `src/slic3r/GUI/GLCanvas3D.{hpp,cpp}`, `src/slic3r/GUI/Plater.{hpp,cpp}`, `src/slic3r/GUI/Preferences.{hpp,cpp}`, `src/slic3r/GUI/Gizmos/GLGizmoFdmSupports.{hpp,cpp}`, `resources/images/toolbar_live_preview*.svg`, `docs/HLSD/live-preview.md`.
- Tests: `tests/fff_print/test_live_preview_geometry.cpp` (`[live_preview]`).

---

## 33. Per-Support-Island Settings Entities (Fill/Extrusion & Preset Overrides)

Lets users right-click (or `Ctrl + click` to multi-select) individual 3D support islands directly in Prepare when Live Rough Preview (Supports) is active, creating persistent, renameable `SupportIslandOverride` child entities under the parent `ModelObject` in the Object List:
- **Interactive workflow (`GLCanvas3D.cpp`, `LivePreview.{hpp,cpp}`, `GUI_ObjectList.{hpp,cpp}`, `ObjectDataViewModel.{hpp,cpp}`):**
  - `Ctrl + left-click` toggles islands in a transient multi-island selection (cleared on empty-space click or `Esc`), highlighted in cyan; overridden islands display a subtle amber tint.
  - `Right-click` on a live support island opens a context menu: `"Support island settings..."`, `"Edit support island settings"`, `"Remove island from group"` / `"Delete support island settings"`, and `"Add to existing support island..."` submenu.
  - Child `itSupportIsland` nodes appear directly under parent `itObject` in the Object List (renameable & deletable with Undo/Redo). Overrides whose target overhang moves or disappears are never silently deleted—they are flagged `orphaned` (dimmed/italic + `obj_warning` icon + tooltip `"No support island found at this location"`).
- **Per-island settings & precedence (`TabPrintSupportIsland`, `SupportIslandOverride.{hpp,cpp}`):**
  - Editable keys: all `support_island_overridable_keys()` (base/interface patterns & spacings, bridge-support fill keys, speeds, line width, flow, accel, jerk, MVS, cooling bypass), all `support_island_geometry_keys()` (see Feature #34), plus non-destructive S8 Support Process Preset (`support_process_preset` + `support_process_preset_scope`). Only raft keys (`raft_*`) remain object/global-only.
  - Strict resolution precedence: `island.config > island Support Process Preset overlay > object/S8 > global`.
- **Slicing, G-code & persistence (`PrintApply.cpp`, `SupportCommon.cpp`, `GCode.cpp`, `bbs_3mf.cpp`):**
  - Zero overhead and byte-identical G-code when no island overrides exist.
  - Connected 3D islands are matched by seed point (`≤ 2.0 mm` + Z overlap) or XY bbox IoU (`> 0.5` + Z overlap), partitioned via exact boolean intersection/difference into child `ExtrusionEntityCollection`s tagged with `support_island_id`, and emitted in `GCode::extrude_support()` with scoped `m_active_support_config` swapping so unoverridden islands and model walls remain untouched.
  - Persisted in `.3mf` sidecar `Metadata/support_island_overrides.config` (version `1`, backward-compatible with older `.3mf` files), Undo/Redo cereal snapshots, and `ModelObject` copies.
- Key files: `src/libslic3r/Support/SupportIslandOverride.{hpp,cpp}`, `src/libslic3r/Support/SupportParameters.hpp`, `src/libslic3r/Support/SupportCommon.{hpp,cpp}`, `src/libslic3r/Support/SupportMaterial.cpp`, `src/libslic3r/Support/TreeSupport3D.cpp`, `src/libslic3r/Support/SupportPreset.cpp`, `src/libslic3r/ExtrusionEntityCollection.{hpp,cpp}`, `src/libslic3r/Model.{hpp,cpp}`, `src/libslic3r/Print.hpp`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/GCode.{hpp,cpp}`, `src/libslic3r/Format/bbs_3mf.{hpp,cpp}`, `src/slic3r/GUI/LivePreview.{hpp,cpp}`, `src/slic3r/GUI/GLCanvas3D.{hpp,cpp}`, `src/slic3r/GUI/ObjectDataViewModel.{hpp,cpp}`, `src/slic3r/GUI/GUI_ObjectList.{hpp,cpp}`, `src/slic3r/GUI/GUI_ObjectSettings.cpp`, `src/slic3r/GUI/Tab.{hpp,cpp}`, `src/slic3r/GUI/ParamsPanel.{hpp,cpp}`, `src/slic3r/GUI/GUI_App.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.cpp`, `src/slic3r/GUI/Selection.cpp`, `docs/HLSD/support-island-overrides.md`.
- Tests: `tests/fff_print/test_support_island_overrides.cpp` (`[support][island]`).

---

## 34. Per-Island Support Type & Geometry Overrides (Partitioned Multi-Zone Support Generation)

Unlocks full per-island support geometry, type, and style overrides on any `SupportIslandOverride` entity so a single `ModelObject` can mix Normal (Grid/Snug) and Tree (Organic/Slim/Strong/Hybrid) supports, independent top/bottom Z-gaps, interface layer counts, `support_on_build_plate_only`, threshold angles, tree-branch parameters, and bridge-support ribs:
- **Fast path & partitioned multi-zone orchestration (`PrintObject::_generate_support_material()`):**
  - If zero overrides alter any key in `support_island_geometry_keys()`, runs the exact stock single-pass generator (zero overhead, byte-identical output).
  - Otherwise, partitions the object's overhangs into Zone 0 (default, excluding overridden zones) and Zones `1..K` (each overridden island's `SupportZoneMask` built via `build_support_zone_mask_regions()`), clears transient per-layer overhang buffers (`loverhangs`, `sharp_tails`, `cantilevers`) and preview caches between zones, preserves object `layer_height` / `raft_*` / `belt_floor_*` invariants across zones, runs `TreeSupport` or `PrintObjectSupportMaterial` per zone, and wraps all mutable `PrintObject` state in an RAII `ScopeGuard` for full cancel/exception safety.
- **Generator zone masks (`SupportMaterial.{hpp,cpp}`, `TreeSupport.{hpp,cpp}`):**
  - `PrintObjectSupportMaterial::top_contact_layers()` filters `overhang_polygons`, `contact_polygons`, and `enforcer_polygons` via `m_zone_mask->filter_polygons()`.
  - `TreeSupport::detect_overhangs()` filters `layer->loverhangs` (preserving `Detected`/`Enforced`/`SharpTail` mapping) and `m_vertical_enforcer_points`, partitioning Organic (`TreeSupport3D`) and Classic/Slim/Strong/Hybrid tree supports uniformly.
- **Collision-free Z-aligned intra-object merge (`merge_support_layer_zones()` in `SupportMerge.{hpp,cpp}`):**
  - Resolves XY overlaps across vertically overlapping zone layers using `collect_extrusion_footprint_world()` and `clip_support_extrusion_collection()` with deterministic priority (overridden zones ascending by ID > Zone 0; support interfaces take priority over support bases), deduplicates raft layers above `raft_top_z`, tags overridden zone collections with `support_island_id`, merges coincident-Z layers (`≤ EPSILON`), and re-indexes strictly ascending `SupportLayer`s.
- **UI unlock (`TabPrintSupportIsland` in `Tab.{hpp,cpp}`):**
  - All `support_island_geometry_keys()` are editable per island with dynamic style-aware greying (`tree_support_*` unlocks when an island chooses `tree(auto)` even if the parent object is `normal(auto)`). Only the 5 raft keys (`raft_layers`, `raft_contact_distance`, `raft_expansion`, `raft_first_layer_density`, `raft_first_layer_expansion`) remain disabled per island.
- Key files: `src/libslic3r/Support/SupportIslandOverride.{hpp,cpp}`, `src/libslic3r/Support/SupportMaterial.{hpp,cpp}`, `src/libslic3r/Support/TreeSupport.{hpp,cpp}`, `src/libslic3r/Support/SupportMerge.{hpp,cpp}`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.{hpp,cpp}`, `docs/HLSD/support-island-geometry-zones.md`.
- Tests: `tests/fff_print/test_support_island_geometry_zones.cpp` (`[support][island][zones]`).

---

## 35. Manual Support Painting: Underside/Face & Corner/Edge Selection

Upgrades the `Support Painting` gizmo (`GLGizmoFdmSupports`) with two precision selection tools alongside the existing Circle, Sphere, Fill, and Gap Fill brushes—writing directly into standard `ModelVolume::supported_facets` (`TriangleSelector`) with 100% `.3mf` backward compatibility:
- **Pure Geometry Engine (`src/libslic3r/Geometry/SupportPaintSelector.{hpp,cpp}`):**
  - `SupportPaintMeshCache` lazily precomputes per-volume topology (`its_face_neighbors`, normals, centroids, unique undirected edges with dihedral angles, per-vertex incident edges/facets, and vertex angle sums for Gaussian curvature), while evaluating crease angle, overhang angle, object transforms, and build-plate tilt (`up_dir`) dynamically without rebuilding the cache.
  - **Underside / Face Patch Selector (`select_face_patch`, `select_all_underside_faces`, `select_all_flat_ceilings`):** Dihedral-angle BFS flood-fill (`0°–90°`, default `15°`) restricted by default to downward-facing overhangs (`undersides_only = true`), plus one-click `"Select all undersides"` and `"Select flat ceilings"` (`≤ 5°` from `-up_dir`) batch buttons.
  - **Corner / Edge / Loop Picker (`pick_edge_or_corner`):** Detects crease edges, overhang-boundary edges, sharp corners (`≥ 3` crease edges, downward local-Z tips, or high discrete Gaussian curvature), traces smooth edge chains (or full closed perimeter loops when `Alt` is held), and filters to supportable overhangs / lower rims by default (`overhang_edges_only = true`) so top rims are ignored.
  - **Clean `TriangleSelector` painting:** Face patches use `set_facet()` directly (crisp exact boundaries); edge chains sweep `DoublePointCursor` (`SPHERE`, configurable strip width `0.2–10.0 mm`, default `1.2 mm`); corners paint via `SinglePointCursor` (`SPHERE`, configurable radius `0.3–10.0 mm`, default `1.5 mm`).
- **UI & Live Hover Previews (`GLGizmoPainterBase.{hpp,cpp}`, `GLGizmoFdmSupports.{hpp,cpp}`, `TriangleSelector.{hpp,cpp}`):**
  - Adds `ToolType::FACE_SELECT` (live hover highlight via `TriangleSelector::seed_fill_select_facets()`) and `ToolType::EDGE_SELECT` (live glowing OpenGL edge polyline / `Alt` amber loop / corner radius sphere marker).
  - Consistent controls: `Left-click` enforces, `Right-click` blocks, `Shift + Left/Right-click` erases, `Alt + Click` selects closed edge loops, `Ctrl + Scroll` adjusts coplanar angle or strip width/corner radius. Every action records an Undo/Redo snapshot and refreshes Live Rough Preview Tier 1.
- Key files: `src/libslic3r/Geometry/SupportPaintSelector.{hpp,cpp}`, `src/libslic3r/TriangleSelector.{hpp,cpp}`, `src/libslic3r/CMakeLists.txt`, `src/slic3r/GUI/Gizmos/GLGizmoPainterBase.{hpp,cpp}`, `src/slic3r/GUI/Gizmos/GLGizmoFdmSupports.{hpp,cpp}`, `docs/HLSD/manual-support-selection.md`.
- Tests: `tests/libslic3r/test_support_paint_selector.cpp` (`[support][paint]`).

---

## 36. Geometry-Aware Overhang Profiles: Straight, Convex & Concave (`enable_geometry_overhangs`)

Classifies overhanging perimeter segments by physical tension geometry — **Straight** (flat/gentle ledges), **Convex** (outward curves such as male external threads and bosses where filament tension clamps the bead into the wall), and **Concave** (inward curves such as female internal threads, bores, and inside fillets where filament tension pulls into open air and causes bowstringing) — and gives each geometry independent speed, flow, acceleration, and fan settings completely decoupled from straight `bridge_flow` / `bridge_speed` (100% inert and byte-identical when disabled):
- **Settings (`Quality → Overhangs`, `comAdvanced`; available globally, per-object, per-plate, per-modifier, and in height ranges):**
  - `Enable geometry-aware overhangs` (`enable_geometry_overhangs`, bool, default `false`)
  - `Geometry overhang threshold` (`overhang_geometry_min_overhang`, `%`, default `25%`, range `5–100%`)
  - `Curved overhang max radius` (`overhang_geometry_max_radius`, mm, default `25.0`, range `1–500`)
  - `Force Inner/Outer on concave overhangs` (`overhang_concave_inner_first`, bool, default `true`)
  - Per-geometry profiles (`straight`, `convex`, `concave`):
    - `overhang_<g>_speed` (`mm/s` or `%`, `0` = inherit; defaults `25` / `35` / `12 mm/s` — on extreme `>= 85%` cantilevered overhangs (`overlap <= 0.15`), never overrides Orca's dynamic `overhang_4_4_speed` upward)
    - `overhang_<g>_flow` (flow multiplier, `0` = inherit; defaults `1.00` / `1.00` / `1.05` — automatically un-applies `bridge_flow` on `erOverhangPerimeter` only when `bridge_flow` was actually baked into `path.mm3_per_mm`, tracking Arachne `thick_bridges = false` paths via `ExtrusionPath::unscaled_bridge_flow` so Arachne overhangs are never inflated by `1 / bridge_flow`)
    - `overhang_<g>_acceleration` (`mm/s²`, `0` = inherit)
    - `overhang_<g>_fan_speed` (`%`, `-1` = inherit standard overhang/layer fan, `0–100` = exact fan %)
- **Architecture (`OverhangGeometry.{hpp,cpp}`, `ExtrusionProcessor.hpp`, `PerimeterGenerator.cpp`, `GCode.{hpp,cpp}`, `CoolingBuffer.cpp`):**
  - Uses exact Menger circumcircle curvature over a midpoint arc window combined with the orientation-invariant signed-distance gradient of `prev->lslices` (`d(M + ε·δ̂) - d(M - ε·δ̂)`), remaining 100% immune to `overhang_reverse` loop reversal and open Arachne paths.
  - `island_has_concave_overhang()` switches only concave-overhanging islands (e.g., female inner threads) to `Inner/Outer` while keeping convex islands (e.g., male screws on the same plate) on global `wall_sequence`.
  - Emits per-segment `dE * flow_multiplier`, dynamic acceleration transitions, and parameterized `;_OVERHANG_GEOM_FAN_START <pct>` / `;_OVERHANG_GEOM_FAN_END` markers consumed by `CoolingBuffer`.
  - `Wipe::update_path()` stops non-inward loop wipes and reverse multipath wipes before `erOverhangPerimeter` / bridge paths so wipe-on-retract never drags across freshly bridged or cantilevered mid-air strands (while preserving `wipe_inward` offsets onto supported inner walls).
- Key files: `src/libslic3r/GCode/OverhangGeometry.{hpp,cpp}`, `src/libslic3r/GCode/ExtrusionProcessor.hpp`, `src/libslic3r/GCode.{hpp,cpp}`, `src/libslic3r/GCode/CoolingBuffer.cpp`, `src/libslic3r/PerimeterGenerator.cpp`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`, `docs/HLSD/geometry-overhangs.md`.
- Tests: `tests/libslic3r/test_overhang_geometry.cpp`, `tests/fff_print/test_overhang_geometry.cpp` (`[OverhangGeometry]`).

---

## 37. Geometry-Aware Outer Wall Profiles: Straight, Convex & Concave (`enable_outer_wall_geometry`)

Generalizes Feature #36 to **all outer-wall perimeter segments (`erExternalPerimeter` / `erOverhangPerimeter`) regardless of overhang percentage** — including `0%`-overhang fully supported arcs on circular bores and helical internal threads — preventing abrupt `12 → 200 mm/s` mid-circle speed jumps, Pressure Advance lag, and inward radial bowstringing (\(F \propto T / R\)) (100% inert and byte-identical when disabled):
- **Settings (`Quality → Walls and surfaces`, `comAdvanced`; available globally, per-object, per-plate, per-modifier, and in height ranges):**
  - `Enable geometry-aware outer walls` (`enable_outer_wall_geometry`, bool, default `false`)
  - `Outer wall curve max radius` (`outer_wall_geometry_max_radius`, mm, default `25.0`, range `0.5–500`)
  - Per-geometry profiles (`straight`, `convex`, `concave`):
    - `outer_wall_<g>_speed` (`mm/s` or `%`, `0` = inherit; never speeds up an already-slowed overhang)
    - `outer_wall_<g>_flow` (flow multiplier, `0` = inherit)
    - `outer_wall_<g>_acceleration` (`mm/s²`, `0` = inherit)
    - `outer_wall_<g>_fan_speed` (`%`, `-1` = inherit, `0–100` = exact fan %)
- **Architecture & Precedence (`OverhangGeometry.{hpp,cpp}`, `ExtrusionProcessor.hpp`, `GCode.cpp`):**
  - `classify_polyline_wall_geometry()` reuses orientation-invariant Menger curvature and probes the current layer's lazily cached boundary tree (`ExtrusionQualityEstimator::current_layer_boundaries(m_layer)`, built once per layer from `m_layer->lslices` only when enabled).
  - Works independently of `enable_overhang_speed` and `enable_geometry_overhangs` (including on `0%`-overhang vertical bores and over rafts).
  - Precedence with Feature #36: when a segment is both a curved outer wall and a Feature #36 overhang, Feature #36's overhang profile governs flow/fan (falling back to outer-wall profile for inherited fields) and the stricter (lower) cap wins for speed and acceleration, while non-overhanging `0%` arcs stay capped at the outer-wall profile speed instead of snapping back to `outer_wall_speed`.
- Key files: `src/libslic3r/GCode/OverhangGeometry.{hpp,cpp}`, `src/libslic3r/GCode/ExtrusionProcessor.hpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/GUI_Factories.cpp`, `docs/HLSD/geometry-overhangs.md`.
- Tests: `tests/libslic3r/test_overhang_geometry.cpp`, `tests/fff_print/test_overhang_geometry.cpp` (`[OverhangGeometry][OuterWallGeometry]`).

---

## 38. Per-Plate & Persistent Per-Bed-Type Z-Offset, Bed Temperature Schedule & Custom Physical Plate Profiles

Binds **persistent Z-offset compensation** and **bed temperature schedule defaults** directly to each **(printer, physical Bed Type)** — including user-defined aftermarket build sheets (e.g., `CryoGrip Pro Glacier`, `CryoGrip Frostbite`, `G10 Garolite`) selectable right inside the main Prepare sidebar **`Bed type`** dropdown — while retaining optional per-plate overrides (`Objects → Plate N`) with strict 3-tier precedence (`Plate N override > Persistent BedType profile > Filament / Machine Start G-code default`, 100% inert and byte-identical when left at defaults):
- **Persistent Per-Bed-Type & Custom Plate Profiles (`BedTypeHardwareProfile` in `PlateModifierHost.hpp`, `BedTypeProfilesDialog.{hpp,cpp}`):**
  - Stored in `AppConfig` under `"bed_type_profiles"` keyed by canonical printer model (`printer_model` / `printer_settings_id`) + Bed Type (`::bt::<id>`) or custom plate (`::custom::<name>`), so calibrated offsets persist across restarts, new projects, and every plate (`Plate 1, 2, 3…`).
  - Supports **Z-Offset (`-2.0..+2.0 mm`)**, **Z-Offset Mode (`Additive to start G-code G29.1` vs `Override start G-code G29.1`)**, **Initial Layer Temp Override**, **Hold Initial Layers (`1–50`)**, **Other Layers Temp Override**, and **Relative Bed Temp Delta (`-50..+50 °C`, e.g., `-15 °C` for CryoGrip without cloning filament presets)**.
  - **Direct UI Access:** Compact edit button + live Z-offset badge (`Z -0.050`) directly inside the main Prepare sidebar **`Bed type`** card (`Plater.cpp`), full multi-plate table in **Printer Settings → Printable space → Bed plate Z-offset profiles** (`TabPrinter::create_bed_type_profiles_widget`), and live inherited Z-offset & resolved `G29.1 Z` banner inside **Objects → Plate N → Plate Settings** (`TabPrintPlate::refresh_plate_z_summary`).
  - Evaluates the active printer's `machine_start_gcode` via `PlaceholderParser` + `parse_last_g29_1_z_offset()` to display the exact start G-code baseline and final emitted `G29.1 Z` live in the UI (zero hidden stacking surprises).
- **Per-Plate Overrides (`Objects → Plate N → Plate Hardware & Thermal Overrides`, synced via `kPlateSyncKeys` and persisted in `.3mf` plate metadata when non-default):**
  - `plate_bed_temp_initial_layer` (`0–150 °C`), `plate_bed_temp_initial_layers` (`1–50` layers), `plate_bed_temp` (`0–150 °C`), and `plate_z_offset` (`-2.0..+2.0 mm`).
- **G-code Emission & BBL Compatibility (`GCode.{hpp,cpp}`, `PlateModifierHost.hpp`, `Print.{hpp,cpp}`, `BackgroundSlicingProcess.cpp`, `PartPlate.cpp`):**
  - `resolve_plate_hardware_config()` applies `Plate N > BedType profile > default` and populates `Print::set_plate_z_offset_context()` (invalidating only `psGCodeExport`).
  - On Bambu Lab printers (`is_BBL_printer()`), `resolve_bbl_g29_1_z()` composes Additive or Override `G29.1 Z` after `machine_start_gcode` with a transparent provenance comment (e.g., `G29.1 Z-0.070 ; Z compensation: base -0.020 + Smooth High Temp Plate -0.050 mm`). On non-BBL printers, applies effective Z-offset via `GCode::effective_z_offset()`.
- Key files: `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/PlateModifierHost.hpp`, `src/libslic3r/Print.{hpp,cpp}`, `src/libslic3r/GCode.{hpp,cpp}`, `src/libslic3r/Format/bbs_3mf.cpp`, `src/slic3r/GUI/BedTypeProfilesDialog.{hpp,cpp}`, `src/slic3r/GUI/Plater.{hpp,cpp}`, `src/slic3r/GUI/Tab.{hpp,cpp}`, `src/slic3r/GUI/BackgroundSlicingProcess.cpp`, `src/slic3r/GUI/PartPlate.cpp`, `src/slic3r/GUI/GUI_ObjectSettings.cpp`, `docs/HLSD/plate-hardware-profiles.md`.
- Tests: `tests/libslic3r/test_plate_modifier_host.cpp` (`[PlateModifierHost][PlateHardware]`), `tests/fff_print/test_gcode.cpp` (`[GCode][PlateHardware]`), `tests/fff_print/test_bed_type_z_offset.cpp` (`[BedTypeZOffset]`).

---

## 39. Live Object Skipping (`skip_objects`) on Bambu Lab A1 & LAN Mode

Enables mid-print **Parts Skip** (`skip_objects` over MQTT) on **Bambu Lab A1 / A1 Mini** printers in both **LAN Mode** and **Cloud Mode** without relying on X1C's port-`6000` `PrinterFileSystem` tunnel or WebRTC (`is_support_brtc`) flag:
- **Capability Detection & Button Enablement (`DeviceManager.cpp`, `StatusPanel.cpp`):**
  - Fixed `PrintingTaskPanel::enable_partskip_button()` gating the Parts Skip button on `obj->is_support_brtc` (WebRTC camera flag, false on A1 LAN) instead of `obj->is_support_partskip || obj->is_support_brtc`.
  - Enabled `is_support_partskip` automatically for Bambu Lab A1 / A1 Mini (`is_series_n()`) across `parse_home_flag()` and `parse_new_print_data()` (even when LAN status packets omit `fun` bit 49) and whenever `s_obj` telemetry is reported by any Bambu printer.
  - Fixed LAN-mode `m_plate_index` parsing from `m_gcode_file` (`plate_<N>.gcode`) when `profile_id == "0"`.
- **3-Stage Metadata Acquisition Pipeline (`src/libslic3r/Utils/PartSkipArchive.hpp`, `PartSkipDialog.{hpp,cpp}`, `PrintJob.cpp`, `SendJob.cpp`):**
  - **Stage 1 — Local-session `.3mf` cache:** `PrintJob` and `SendJob` record the last sent `.3mf` per `dev_id`; `PartSkipArchive::find_matching_local_3mf()` matches by normalized job stem (rejecting unrelated Plater projects) and extracts `Metadata/pick_<plate>.png`, `Metadata/slice_info.config`, and `Metadata/model_settings.config` via `miniz` with zero network latency.
  - **Stage 2 — Async FTPS port `990` SD-card fetch:** When the print was started outside the current session (e.g., A1 touchscreen, Bambu Handy, or after restarting OrcaSlicer), a cancellation-safe worker thread fetches the active `.3mf` directly from the A1's SD card over `ftps://<dev_ip>:990/` (`/cache/<subtask>.gcode.3mf`, `/<subtask>.gcode.3mf`, `/cache/<subtask>.3mf`, etc., using `bblp:<access_code>` + TLS) via `libcurl` and extracts the metadata locally.
  - **Stage 3 — Stock `PrinterFileSystem` fallback:** Preserves TCP port `6000` / TUTK fetching for X1C / Cloud printers.
- **Hardening & Bug Fixes (`PartSkipDialog.cpp`):**
  - Fixed null-pointer dereference (`m_file_sys->SendExistedFile()`) when extracted files already exist locally on first open, added an empty-vector guard in `on_dpi_changed()`, replaced short-`dev_id` / colliding LAN `job_id == "0"` temp paths with collision-free `sanitize_cache_key()`, and clarified the disabled-Apply tooltip when a print file lacks object labeling.
- Key files: `src/libslic3r/Utils/PartSkipArchive.hpp`, `src/slic3r/GUI/PartSkipDialog.{hpp,cpp}`, `src/slic3r/GUI/StatusPanel.cpp`, `src/slic3r/GUI/DeviceManager.cpp`, `src/slic3r/GUI/Jobs/PrintJob.cpp`, `src/slic3r/GUI/Jobs/SendJob.cpp`, `docs/HLSD/a1-part-skip.md`.
- Tests: `tests/libslic3r/test_bambu_networking.cpp` (`[PartSkip][BambuNetworking]`).

---

## 40. Native XY Skew, Annealed & Per-Filament Shrinkage / XY Wall Compensation & Smarter Shrinkage Calibration Studio

Adds **native printer-level XY skew compensation (`printer_xy_skew_deg`)**, per-filament **post-annealing X/Y/Z shrinkage overrides**, optional **per-filament standard and annealed XY contour & hole compensation overrides** (`filament_xy_{contour,hole}_compensation`, `filament_annealed_xy_{contour,hole}_compensation`), a slice-time **`Annealed shrinkage`** toggle under **Global / Per-Plate / Per-Object `Others → Special mode`** (allowing mixed annealed and un-annealed parts on the same build plate), and a smart **Dimensional Shrinkage Calibration Studio** (100% inert and byte-identical when disabled):
- **Native Printer XY Skew (`Printer → Basic information → Printable space`, `comAdvanced`, range `-10..+10°`, default `0.0°`):**
  - `XY skew compensation` (`printer_xy_skew_deg`, `coFloat`).
  - Applied natively inside `Transformation::get_matrix_with_applied_shrinkage_compensation()` (shearing X along Y around `bed_center_y` alongside `printer_shrinkage_compensation_{x,y}`), so 3D Preview and G-code are 100% square across single objects and multi-object plates with zero Python `post_process` scripts.
- **Filament Settings (`Filament → Basic information` & `Setting Overrides → Dimensional precision`, `comAdvanced`):**
  - `Annealed shrinkage (X / Y / Z)` (`filament_annealed_shrinkage_compensation_{x,y,z}`, `coPercents`, range `50–150%`, default `100%` — supports values `> 100%` for post-annealing Z expansion).
  - Optional nullable overrides `filament_xy_contour_compensation`, `filament_xy_hole_compensation`, `filament_annealed_xy_contour_compensation`, and `filament_annealed_xy_hole_compensation` (`coFloatsNullable`, `-5..+5 mm`, default `nil`). Follow exact **Object override > Plate override > Filament Annealed (when `use_annealed_shrinkage == true`) > Filament Standard > Global Process** precedence.
- **Process / Plate / Per-Object Toggle (`Others → Special mode`, `comAdvanced`, default `false`):**
  - `Annealed shrinkage` (`use_annealed_shrinkage`, `coBool` on `PrintObjectConfig`).
  - Available globally in Process settings, per-plate via Plate Overrides, and per-object in Object Settings so annealed and un-annealed objects coexist on the same plate with independent X/Y/Z shrinkage AND independent contour/hole offsets in one pass.
- **Smarter Dimensional Shrinkage Calibration Studio (`Calibration → Dimensional Shrinkage (X / Y / Z & Skew)`):**
  - Native `WebViewHostDialog` (`ShrinkageCalibrationDialog.{hpp,cpp}`, `resources/web/dialog/ShrinkageCalibration/index.html`) featuring the interactive 17-polyline CaliFlower DXF vector diagram (`#1–#10`) plus an interactive dual Z-Tower elevation diagram (`#11 Z Tower 100 mm`, `#12 Z Tower 50 mm`).
  - **Legacy `post_process` Auto-Detection (`ShrinkageAudit.{hpp,cpp}`):** Automatically detects legacy Python XY scaling/skew scripts in `Process → Post-processing Scripts` and offers 1-click **`Fold into Baseline & Remove Script`** or **`Remove Script Only`** to prevent silent double-compensation.
  - **Dual Side-by-Side Session Tables & Locked Printed Baseline:** Persists **As-Printed (`Standard`)** and **Post-Annealing (`Annealed`)** 12×3 measurement tables side-by-side in one `v2` session (with live **Pure Annealing Shift** delta readout and automatic Standard-Z carry-over when Annealed Z towers are unmeasured), and locks the **Printed Baseline** snapshot automatically when clicking **`Generate Calibration Plate`** so switching Standard ↔ Annealed or applying presets never overwrites the printed baseline.
  - **One-Click Native Apply:** Direct buttons for **Standard Shrinkage (X/Y/Z) → Filament**, **Annealed Shrinkage (X/Y/Z) → Filament**, **Contour & Hole → Filament (Standard / Annealed)**, **Native XY Skew → Printer**, **Mechanical (X/Y + Skew) → Printer**, and **Contour & Hole → Process**.
- Key files: `src/libslic3r/ShrinkageAudit.{hpp,cpp}`, `src/libslic3r/Geometry.{hpp,cpp}`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PlateModifierHost.hpp`, `src/libslic3r/Print.{hpp,cpp}`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/Plater.{hpp,cpp}`, `src/slic3r/GUI/ShrinkageCalibrationDialog.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.{hpp,cpp}`, `resources/calib/shrinkage/CaliFlower.stl`, `resources/web/dialog/ShrinkageCalibration/index.html`, `docs/HLSD/annealed-shrinkage-calibration.md`.
- Tests: `tests/fff_print/test_annealed_shrinkage.cpp` (`[AnnealedShrinkage][XYSkew][FilamentXYComp][ShrinkageAudit]`).

---

## 41. Built-In Multi-Patch Z-Offset Calibration Test (`Calibration → Z-Offset (Multi-Patch)`)

Adds a built-in single-plate **Multi-Patch Z-Offset Calibration Test** (`CalibMode::Calib_Z_Offset`) that generates 5–9+ stepped first-layer test patches printed sequentially (`By object`) from **highest Z (`+`) down to lowest Z (`-`)** with firmware-native Z-offset switching, hard bed-crash clamping, and 1-click Apply into **Persistent Active Bed Type Profile** or **Active Plate (`plate_z_offset`)** (100% inert on normal prints):
- **Calibration Geometry & Stepping (`src/libslic3r/calib.{hpp,cpp}`):**
  - `CalibMode::Calib_Z_Offset` plus `Calib_Params::z_offset_safety_floor` (`-0.20 mm` default) and `z_offset_allow_below_floor`.
  - `compute_z_offset_calib_steps(start, end, step)` always sorts descending (highest `+` Z first, closest `-` Z last) so overly low offsets appear last and can be aborted safely.
  - `make_z_offset_patch_mesh()` builds a 1-layer square (`initial_layer_print_height` thick, default `35 × 35 mm`) plus an optional 2-layer embossed 7-segment label tab (`-0.04`, `+0.02`, etc.) on the top edge so peeled patches remain identifiable.
  - `format_z_offset_patch_name()` / `parse_z_offset_patch_delta()` encode/decode per-patch deltas deterministically, and `clamp_z_offset_calib_total()` enforces the `-0.20 mm` hard safety floor relative to probed `Z=0` unless explicitly unlocked.
- **Cross-Firmware Per-Patch G-code Emission (`src/libslic3r/GCode.{hpp,cpp}`):**
  - Enforces descending delta print order across `sequence_groups` in `GCode::do_export()`.
  - Between patches (during travel), emits:
    - **Bambu Lab (`is_BBL_printer()`):** Composed `G29.1 Z<baseline + delta>` (additive onto resolved `machine_start_gcode` + bed-type/plate baseline, clamped to safety floor), restoring `G29.1 Z<baseline>` cleanly before `machine_end_gcode`.
    - **Klipper:** `SET_GCODE_OFFSET Z=<delta> MOVE=1` (restoring `SET_GCODE_OFFSET Z=0 MOVE=1` before `machine_end_gcode`).
    - **Marlin / RepRap / Generic:** Direct per-patch Z-coordinate shift via `m_calib_z_patch_shift` inside `GCode::effective_z_offset()` (clamped `>= 0.05 mm`).
- **Native Calibration Dialog & One-Click Apply (`CalibZOffsetDialog.{hpp,cpp}`, `MainFrame.{hpp,cpp}`, `Plater.{hpp,cpp}`):**
  - Accessible via **Calibration → Z-Offset (Multi-Patch)** (`CalibKind::ZOffset`).
  - Configures Start Z (`-0.06 mm`), End Z (`+0.06 mm`), Step (`0.02 mm`), Patch Size (`35 mm`), optional embossed label tab, safety-floor override, and shows a live patch order + safety floor warning preview plus an inline **Visual Reading Guide** (`Too High`, `Target`, `Too Low`).
  - **`Generate Calibration Plate`** creates a clean plate in `ByObject` mode with `elefant_foot_compensation = 0` so first-layer inset does not mask squish diagnosis.
  - **One-click Apply** writes the winning patch delta straight into the active **Persistent Bed Type Profile** (Feature #38) or **Active Plate (`plate_z_offset`)**.
- Key files: `src/libslic3r/calib.{hpp,cpp}`, `src/libslic3r/GCode.{hpp,cpp}`, `src/slic3r/GUI/CalibZOffsetDialog.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.{hpp,cpp}`, `src/slic3r/GUI/Plater.{hpp,cpp}`, `src/slic3r/CMakeLists.txt`, `docs/HLSD/z-offset-calibration.md`.
- Tests: `tests/fff_print/test_calib_z_offset.cpp` (`[CalibZOffset]`).

---

## 42. Bambu-Safe Travel-Gated & Deadband-Filtered Adaptive Pressure Advance (`adaptive_pa_travel_only`, `adaptive_pa_min_delta`)

Adds a **Bambu Lab / Marlin-safe Travel-Gated Adaptive Pressure Advance** mode plus a **Deadband Hysteresis Threshold**, eliminating mid-wall `M900` planner drains/blobs and fixing the upstream `m_current_feedrate` fast-wall carry-over bug on slow screw / female thread loops (100% byte-identical to stock OrcaSlicer when left at defaults `false` / `0.0`):
- **Filament Settings (`Filament → Flow ratio and Pressure Advance`, `comAdvanced`, gated on `enable_pressure_advance && adaptive_pressure_advance`):**
  - `Only change Adaptive PA during travel` (`adaptive_pa_travel_only`, `coBools`, default `false`) — defers/suppresses any `M900` update during continuous XY extrusion, emitting PA changes strictly at non-extruding boundaries (travel moves, retractions, wipes, toolchanges, or layer changes) and automatically disabling mid-feature `adaptive_pressure_advance_overhangs` splits.
  - `Adaptive PA minimum change threshold` (`adaptive_pa_min_delta`, `coFloats`, default `0.0`, range `0.0–2.0`) — deadband filter suppressing redundant `M900` commands whenever `|predicted_pa - last_pa| < adaptive_pa_min_delta` (always emitting on filament/extruder changes).
- **Slicer & Post-Processor Pipeline (`AdaptivePAProcessor.{hpp,cpp}`, `GCode.cpp`):**
  - Tracks exact extruding vs. non-extruding G-code state across relative and absolute E modes (`G0/G1/G2/G3`, `G10`, `G11`, `G92`, `T<n>`, `WIPE_START`, `;LAYER_CHANGE`).
  - Fixes upstream `AdaptivePAProcessor::process_layer()` `m_current_feedrate` carry-over when `M204` / `M106` / comments sit between `; PA_CHANGE` and `G1 F...` (so slow `15 mm/s` concave female thread bores or male screws receive true `15 mm/s` PA instead of inheriting a previous `200 mm/s` wall speed).
  - Propagates Features #36/#37 geometry-overridden `new_points.front().acceleration` (and flow multiplier under travel-only mode) into the `; PA_CHANGE` `ACCEL:` / `MM3MM:` tag so slow threaded bores receive both accurate speed and accurate acceleration PA.
- Key files: `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/GCode/AdaptivePAProcessor.{hpp,cpp}`, `src/slic3r/GUI/Tab.cpp`, `docs/HLSD/adaptive-pa-travel-gating.md`.
- Tests: `tests/fff_print/test_adaptive_pa_travel_gating.cpp` (`[AdaptivePATravelGating][AdaptivePressureAdvance]`).

---

## 43. Unified Typed Support Painting & Parametric Custom Supports (`SolidLineWall`, `TriangularFin`, `WallGusset`, Localized `Normal`/`Tree`)

Upgrades the `Support Painting` gizmo (`GLGizmoFdmSupports`) into a unified manual support workbench where a single object can combine **localized typed `Normal`/`Tree` support zones**, **parametric custom geometry supports** (`SolidLineWall`, `TriangularFin`, `WallGusset`), standard `Auto` enforcers/blockers, and one-click access to **`Vertical`** stability buttresses — auto-activating support slicing for painted objects without spilling unwanted auto supports onto unpainted areas, and staying 100% byte-identical to stock when `painted_supports` is empty:
- **Transform-Safe 3D Data Model & 3MF Persistence (`src/libslic3r/PaintedSupport.{hpp,cpp}`, `Model.{hpp,cpp}`, `Format/bbs_3mf.{hpp,cpp}`):**
  - Stores object-local `PaintedSupportEntity` entries (`Normal`, `Tree`, `SolidLineWall`, `TriangularFin`, `WallGusset`) with 3D surface-snapped polylines (`pos_obj`, `normal_obj`), region points/bbox, wall metadata (`wall_bottom_z_obj`, `auto_lip_reach_mm`), and typed parameter structs.
  - Propagates all object transforms (`translate`, `scale`, `rotate`, `mirror`, `bake_xy_rotation`, `cut`, `convert_units`) and Undo/Redo snapshots; persists to `.3mf` in `Metadata/painted_supports.config` (omitted when empty).
  - Face & wall extraction helpers: `extract_face_patch_polylines()` (`Perimeter` with `MergeSharedSeam` / `OuterPerimeterOnly`, `Centerline` via `Geometry::MedialAxis` lifted onto 3D faces, `PerimeterAndCenterline`), `extract_wall_gusset_span_from_face()`, and `check_triangular_fin_overlap_warning()` (`h * tan(θ) > 0.65 * W`).
- **Parametric Custom Slicer Engine (`src/libslic3r/Support/CustomPaintedSupport.{hpp,cpp}`, `PrintObject.cpp`, `PrintApply.cpp`):**
  - **`SolidLineWall`:** `line_count == 1` emits a direct continuous single-pass `ExtrusionPath` (never a doubled closed perimeter loop) with optional `alternate_layer_direction` reversal; `line_count >= 2` emits parallel offset paths; global per-layer 2D segment-overlap deduplication prevents double extrusion across shared seams; supports `exact_top_z` crest scheduling, conformal 3D top, `edge_xy_offset_mm`, `end_return_length_mm`, `base_foot_*`, `stiffener_rib_*`, top-tapered sinusoidal `wave_*` stabilization, and model XY clipping / lower-surface landing.
  - **`TriangularFin`:** `1–6` symmetric splayed legs (`0–60°`), `Finned` or `Continuous` longitudinal profiles (`fin_length_mm`, `fin_tip_length_mm`, `fin_spacing_mm`), `leg_line_count`, periodic `tie_bar_interval_mm`, and `base_foot_*`.
  - **`WallGusset`:** Periodic triangular brackets beneath overhanging lips on vertical walls, clamped to `wall_bottom_z_obj` (never dropping full-height towers to bed when `z_root > 0`), anchored along bottom `wall_anchor_height_mm` at `wall_anchor_gap_mm`, separated by breakaway `wall_xy_gap_mm` mid-wall with optional periodic tack tabs (`wall_tack_tab_*`).
  - **Multi-Zone Partitioning & Live Preview (`PrintObject.cpp`, `LivePreviewGeometry.{hpp,cpp}`, `LivePreview.{hpp,cpp}`):** Localized painted `Normal`/`Tree` zones run through `SupportZoneMask` (fixing `max_suport_layer_height` initialization when global `enable_support == false`), custom zones merge collision-free with XY priority via `merge_support_layer_zones()`, and Tier 1 Live Preview renders custom painted supports in distinct translucent Royal Blue.
- **Unified Painting Gizmo (`GLGizmoPainterBase.{hpp,cpp}`, `GLGizmoFdmSupports.{hpp,cpp}`):**
  - Top Support Type bar (`Auto`, `Normal`, `Tree`, `Solid Line`, `Triangular Fin`, `Wall Gusset`, `Vertical`), new freehand surface-snapped `Line Stroke` tool (`k_tool_line_stroke`), cached real-time translucent blue 3D previews (`build_painted_support_preview_mesh()`), inline sliders with snapped-Top-Z and overlap-warning readouts, clickable placed-entity list, and full Undo/Redo support.
- Key files: `src/libslic3r/PaintedSupport.{hpp,cpp}`, `src/libslic3r/Support/CustomPaintedSupport.{hpp,cpp}`, `src/libslic3r/Model.{hpp,cpp}`, `src/libslic3r/Print.hpp`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/Format/bbs_3mf.{hpp,cpp}`, `src/libslic3r/LivePreviewGeometry.{hpp,cpp}`, `src/slic3r/GUI/LivePreview.{hpp,cpp}`, `src/slic3r/GUI/Gizmos/GLGizmoPainterBase.{hpp,cpp}`, `src/slic3r/GUI/Gizmos/GLGizmoFdmSupports.{hpp,cpp}`, `docs/HLSD/typed-painted-supports.md`.
- Tests: `tests/libslic3r/test_painted_support.cpp` (`[PaintedSupport]`), `tests/fff_print/test_custom_painted_supports.cpp` (`[CustomPaintedSupports]`).

---

## 44. Process settings by feature (two-column navigation)

The Prepare process list can be browsed by the setting group instead of by Frequent / Quality / Strength / Speed.

- The split icon on the right of that tab row switches the layout. The left column lists the groups already on the pages (Layer height, Line width, Seam, Bridging, Overhangs, Walls, Infill, Support, and the rest). The right column is that group's fields. Frequent is omitted from the column because those rows already live on the other pages.
- The choice is stored in app config as `process_topic_nav` and applies to Global, Plate, Object, Part, and Layer process tabs.
- The docked sidebar's default width is `56 * em_unit()` (about 560px at the standard em size), matching a sidebar wide enough for the tab row and this column. A layout already saved under `window_layout` is left as the user dragged it. Reset layout picks up the new default.
- Key files: `src/slic3r/GUI/AuiMgr.cpp`, `src/slic3r/GUI/Tab.{hpp,cpp}`, `src/slic3r/GUI/ParamsPanel.{hpp,cpp}`.

---

## 45. Interlocking Strength Toolpaths (`stagger_perimeters`, `interlocking_solid`, `non_planar_sine_interlock`)

Adds three opt-in, software-only interlocking toolpath modes in `PrintRegionConfig` (print, plate, object, part, modifier, and height-range overrideable; 100% byte-identical when off, and automatically disabled in `spiral_mode`):
- **Mode A — Stagger perimeters (`Strength → Walls`):**
  - `stagger_perimeters` (`bool`, default `false`) & `stagger_perimeters_flow` (`string`, default `"auto"`, manual clamped to `1.00–1.08`).
  - Shifts eligible inner walls (`erPerimeter`, `inset_idx != 0`) on odd layers to `print_z + 0.5 * layer_height` while keeping `erExternalPerimeter` strictly on nominal `print_z` with unchanged flow, width, and XY centerline.
  - Multiplies inner-wall flow on body layers to fill the half-layer diamond void (`auto` computes from stadium bead fillet area clamped to `1.02–1.05`; manual clamped to `1.00–1.08`; outer wall never multiplied).
  - Supports both Classic and Arachne wall generators, emits unshifted outer walls before shifted inner walls on staggered layers, keeps first/raft layers, top solid layers, bridge layers, and supports strictly on nominal `print_z`, and verifies full bead width support against both `lower_layer->lslices` and `upper_layer->lslices` so sloped pyramids never lay a shifted full bead in air.
- **Mode B — Interlocking solid (`Strength → Infill`):**
  - `interlocking_solid` (`bool`, default `false`).
  - Automatically activates `alternate_extra_wall`, forces internal solid infill to `ipConcentric`, and maintains an exact 2:1 line-width ratio (`1.0×` nozzle inner wall / `2.0×` nozzle internal solid infill on non-first layers) automatically across nozzle diameter changes without moving Z.
- **Mode C — Non-planar sine interlock (`Strength → Infill`):**
  - `non_planar_sine_interlock` (`bool`, default `false`), `non_planar_sine_amplitude` (`percent`, default `25%`, `5–45%`), `non_planar_sine_wavelength` (`float`, default `8.0 mm`, `2–40 mm`).
  - Modulates eligible inner walls and internal infill with a world-coherent Z sine wave \(\Delta z(x, y) = A \sin(2\pi(x+y)/\lambda)\) clamped to physical nozzle bevel clearance and safe slope, subdivided along paths with `z_contoured = true` / `z_preserve_flow = true` (auto-disabling arc fitting), while keeping external walls, skins, bridges, and supports completely planar.
- Key files: `src/libslic3r/InterlockingToolpaths.{hpp,cpp}`, `src/libslic3r/ExtrusionEntity.{hpp,cpp}`, `src/libslic3r/GCode.cpp`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintRegion.cpp`, `src/libslic3r/PerimeterGenerator.cpp`, `src/libslic3r/Fill/Fill.cpp`, `src/libslic3r/Layer.hpp`, `src/libslic3r/PrintObject.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `docs/HLSD/interlocking-toolpaths.md`.
- Tests: `tests/fff_print/test_interlocking_toolpaths.cpp` (`[InterlockingToolpaths]`).

---

## 46. Radius-Dependent Small-Hole Compensation & Bolt/Bearing Clearance Studio (`enable_small_hole_compensation`, `BoltBearingStudioDialog`)

Eliminates the flat `xy_hole_compensation` compromise between tight `M2–M6` screw holes and large `Ø16–22+ mm` bearing bores by adding a smooth diameter-dependent radial compensation curve alongside a 1-plate procedural **Bolt & Bearing Clearance Studio** (100% inert and byte-identical when disabled):
- **Process / Plate / Per-Object Settings (`Quality → Precision`, `comAdvanced`):**
  - `Radius-dependent small-hole compensation` (`enable_small_hole_compensation`, `coBool`, default `false`).
  - `Small-hole radial boost` (`small_hole_compensation_boost`, `coFloat`, default `0.08 mm`, range `-2.0..+2.0 mm`) — maximum extra radial outward enlargement added on top of `xy_hole_compensation` at and below `small_hole_min_diameter`.
  - `Small-hole full-boost diameter` (`small_hole_min_diameter`, `coFloat`, default `2.0 mm`, range `0.5..30.0 mm`).
  - `Small-hole cutoff diameter` (`small_hole_max_diameter`, `coFloat`, default `12.0 mm`, range `1.0..100.0 mm`) — holes at and above this diameter receive strictly `0.0 mm` extra boost so large bearing bores remain governed solely by `xy_hole_compensation`.
- **Per-Filament Standard & Post-Annealing Overrides (`Filament → Setting Overrides → Dimensional precision`, `comAdvanced`):**
  - `filament_small_hole_boost` & `filament_annealed_small_hole_boost` (`coFloatsNullable`, default `nil`). Automatically activate with `use_annealed_shrinkage` and honor **Object > Plate > Filament Annealed > Filament Standard > Global Process** precedence.
- **Rotation-Invariant Polygon Diameter (`SmallHoleCompensation.{hpp,cpp}`, `PrintObjectSlice.cpp`):**
  - Evaluates hydraulic diameter \(4A/P\) on circular, hexagonal nut-trap, and square cutouts and blends smoothly to exact stadium-slot width \((P - \sqrt{P^2 - 4\pi A})/\pi\) on elongated slots at any orientation.
- **1-Plate Gauge Generator & Studio (`Calibration → Bolt & Bearing Clearance Studio (M2–M8 & Bearings)`):**
  - Procedural watertight `96 × 64 × 6 mm` gauge block (`make_bolt_bearing_clearance_plate_mesh`, 19 features: `M2–M8` tap & clearance holes, `M3/M4` hex nut traps, and `MR105 Ø10 / 625 Ø16 / 608 Ø22 mm` bearing bores) + `WebViewHostDialog` (`BoltBearingStudioDialog.{hpp,cpp}`, `resources/web/dialog/BoltBearingClearance/index.html`) with quick pass/fail fit buttons (`Tight / Snug / Good / Loose`), caliper ID inputs, live Canvas curve plot, closed-form weighted least-squares curve solver, Standard/Annealed session persistence, and 1-click Apply to Filament or Process presets.
- Key files: `src/libslic3r/SmallHoleCompensation.{hpp,cpp}`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PlateModifierHost.hpp`, `src/libslic3r/Print.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/PrintApply.cpp`, `src/libslic3r/PrintObjectSlice.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/Plater.{hpp,cpp}`, `src/slic3r/GUI/BoltBearingStudioDialog.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.{hpp,cpp}`, `src/slic3r/GUI/NativeCommands.cpp`, `resources/web/dialog/BoltBearingClearance/index.html`, `docs/HLSD/small-hole-compensation.md`.
- Tests: `tests/fff_print/test_small_hole_compensation.cpp` (`[SmallHoleCompensation]`).

---

## 47. Built-In Mid-Print Recovery Generator (`MidPrintRecovery`, `MidPrintRecoveryDialog`)

Generates safe, ready-to-print `resume_L<N>.gcode` / `resume_L<N>_step<K>.gcode` recovery files from either the **currently sliced Preview plate** or any `.gcode` file on disk — eliminating error-prone hand-editing and preventing bed-mesh/Z-home toolhead crashes:
- **Entry points:**
  - `File → Export → Generate Mid-Print Recovery G-code...`
  - `Calibration → Mid-Print Recovery Generator (Resume From Layer / Z)`
  - SpeedDial action `mid_print_recovery` (`Mid-Print Recovery Generator`)
- **Pure Recovery Engine (`src/libslic3r/GCode/MidPrintRecovery.{hpp,cpp}`):**
  - Indexes all printable layers, intra-layer extrusion steps, nominal Z heights, and cumulative printed XY footprints (`snap_caliper_z_to_layer()` snaps caliper-measured Z directly to the matching layer, with optional `z_micro_nudge_mm` fine adjustment).
  - **Collision-Free Bare-Bed Z-Homing (`find_safe_bare_bed_home_point`):** Automatically locates a bare-plate coordinate outside the printed footprint + `36 mm` toolhead margin (`Rear Center`, `Front Center`, or corners), and automatically switches to **Top-of-Part Nozzle Touch (`G92 Z<resume_z>`)** with clear gantry/footprint warnings when full-plate parts leave no bare bed space.
  - **Exact Modal State Replay:** Reconstructs active tool `T<n>`, printing nozzle & bed temperatures, part/aux/chamber fans (`M106`), Pressure Advance (`M900` / `SET_PRESSURE_ADVANCE`), Z-offset (`G29.1` / `SET_GCODE_OFFSET`), `M83`/`M82` + `G92 E`, `M204` acceleration, `G1 F` feedrate, and Bambu `M624` object labels right up to the chosen layer & intra-layer step, stripping `G29` crash moves and generating tailored safe preambles for **Bambu Lab A1 / A1 Mini** (`G29.2 S1` saved mesh + poop-chute purge/wipe), **Klipper** (`BED_MESH_PROFILE LOAD=default`), and **Marlin / RepRap** (`M420 S1`).
- **Interactive Studio (`MidPrintRecoveryDialog.{hpp,cpp}`, `resources/web/dialog/MidPrintRecovery/index.html`):**
  - Live 2D SVG build-plate map showing printed part keepout, green collision-free bare-PEI Z-home target, and cyan resume entry XY, plus live generated G-code preamble preview and 1-click `.gcode` export.
- Key files: `src/libslic3r/GCode/MidPrintRecovery.{hpp,cpp}`, `src/slic3r/GUI/MidPrintRecoveryDialog.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.cpp`, `src/slic3r/GUI/NativeCommands.cpp`, `resources/web/dialog/MidPrintRecovery/index.html`, `docs/HLSD/mid-print-recovery.md`.
- Tests: `tests/fff_print/test_mid_print_recovery.cpp` (`[MidPrintRecovery]`).

---

## 48. Bedslinger Z-Height Dynamics Taper (`enable_z_height_dynamics`, `ZDynamicsTaper`)

Eliminates tall-part Y-axis wobble, upper-layer ringing, and bed detachment on bedslingers (such as the Bambu Lab A1) without stacking manual Height Range Modifiers (100% inert and byte-identical when disabled):
- **Settings (`Speed → Bedslinger Z-height dynamics`, `PrintObjectConfig` — Global / Plate / Per-Object, `comAdvanced`):**
  - `Enable Z-height dynamics taper` (`enable_z_height_dynamics`, `coBool`, default `false`).
  - `Auto-scale by Y aspect ratio` (`z_dynamics_auto_aspect`, `coBool`, default `true`) — computes each object's height-to-first-layer-Y-span aspect ratio \(\text{AR}_y = H_z / W_y\) so wide squat parts (\(\text{AR}_y \le 1.2\)) print at 100% speed while tall slender columns (\(\text{AR}_y \ge 3.0\)) receive full stabilization (and earlier \(Z_{\text{start}}\) above \(\text{AR}_y > 3.5\)).
  - `Z taper start height` (`z_dynamics_start_height`, `coFloat`, default `40.0 mm`) & `Z taper full-effect height` (`z_dynamics_end_height`, `coFloat`, default `180.0 mm`).
  - `Minimum Y / print acceleration` (`z_dynamics_min_accel_pct`, `coPercent`, default `35%`), `Minimum outer wall speed` (`z_dynamics_min_outer_wall_speed_pct`, `coPercent`, default `55%`), and `Minimum travel acceleration` (`z_dynamics_min_travel_accel_pct`, `coPercent`, default `40%`).
- **G-Code Emission (`ZDynamicsTaper.{hpp,cpp}`, `GCode.{hpp,cpp}`):**
  - Applies a \(C^1\)-continuous smoothstep curve \(u^2(3-2u)\) across `[Z_start, Z_end]`, emitting deduplicated per-axis `M201 Y<accel>` bed-axis limits (restored automatically across multi-object layers when visiting squat objects) alongside smooth print acceleration, outer-wall speed, and travel acceleration scaling.
- Key files: `src/libslic3r/GCode/ZDynamicsTaper.{hpp,cpp}`, `src/libslic3r/GCode.{hpp,cpp}`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `docs/HLSD/z-dynamics-taper.md`.
- Tests: `tests/fff_print/test_z_dynamics_taper.cpp` (`[ZDynamicsTaper]`).

---

## 49. Effective Slice Audit & Stacked-Compensation Inspector (`SliceAuditDialog`, `compute_effective_slice_audit`)

Provides a 1-click unified inspector across Printer, Filament (Standard & Annealed), Process, `post_process` scripts, evaluated `machine_start_gcode` (`G29.1 Z`), persistent Bed-Type hardware profiles, Plate overrides, and Per-Object overrides:
- **Entry points:**
  - `Calibration → Effective Slice Audit & Compensation Inspector`
  - SpeedDial action `slice_audit_inspector` (`Effective Slice Audit & Compensation Inspector`)
- **Stacked Audit Engine (`src/libslic3r/ShrinkageAudit.{hpp,cpp}`):**
  - Computes combined effective Standard and Annealed X/Y/Z scale factors and total XY skew across `printer_shrinkage_compensation_{x,y}`, `printer_xy_skew_deg`, `filament_shrink`, `filament_shrinkage_compensation_{x,y,z}`, `filament_annealed_shrinkage_compensation_{x,y,z}`, and legacy `post_process` Python scripts.
  - Evaluates the complete Z-offset chain (`PrintConfig::z_offset` + template-evaluated `machine_start_gcode` `G29.1 Z` + `BedTypeHardwareProfile` Additive/Override + `plate_z_offset`) into `total_effective_z_offset_mm`.
  - Resolves per-object effective scale factors, contour/hole/small-hole offsets, process preset overrides, and explicit object overrides.
  - Emits severity-graded warnings (`DOUBLE_STACK_POST_PROCESS`, `LEGACY_POST_PROCESS_ACTIVE`, `ISOTROPIC_AND_AXIS_FILAMENT_SHRINK`, `ANNEALED_UNSET_100`, `STACKED_PRINTER_AND_BED_Z_OFFSET`, `DEEP_NEGATIVE_Z_OFFSET` `< -0.15 mm`) with 1-click legacy `post_process` removal.
- Key files: `src/libslic3r/ShrinkageAudit.{hpp,cpp}`, `src/slic3r/GUI/SliceAuditDialog.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.cpp`, `src/slic3r/GUI/NativeCommands.cpp`, `resources/web/dialog/SliceAudit/index.html`.
- Tests: `tests/fff_print/test_slice_audit.cpp` (`[SliceAudit]`).

---

## 50. Preview Wall-to-Wall Measurement Caliper & A/B Layer / Slice Diff Overlay (`GCodeViewer`, `PreviewCaliperMath`)

Eliminates manual raw `.gcode` coordinate inspection when verifying elephant-foot taper, contour/hole shifts, or per-object settings in 3D Preview:
- **Entry points:**
  - Top-left **`Caliper & A/B Layer Diff`** pill inside **3D Preview** (`GCodeViewer::render_caliper_and_diff_overlay`)
  - SpeedDial action `preview_caliper_diff` (`Preview Caliper & Layer/Slice Diff`)
- **Interactive Toolpath Probe & Parallel-Wall Caliper (`PreviewCaliperMath.{hpp,cpp}`, `GCodeViewer.{hpp,cpp}`, `GLCanvas3D.{hpp,cpp}`):**
  - Click any visible toolpath segment (`Point A` → `Point B`) using the spatial `ToolpathPickGrid` without interfering with camera orbit/pan/zoom.
  - Displays exact G-code `X / Y / Z` (`0.0001 mm`), Layer ID, Line Width, Layer Height, Volumetric Flow (`mm³/mm` & `mm³/s`), Actual/Target Speed (`mm/s`), Fan `%`, and Pressure Advance `PA`.
  - Computes **Center-to-Center**, **Outer Jaws (`+0.5*(wA+wB)`)**, **Inner Jaws (`-0.5*(wA+wB)`)**, and **Perpendicular Parallel-Wall Span** (projecting onto the wall normal when two parallel walls are clicked so jaw spans are exact regardless of click Y/X offset along the wall).
- **A/B Layer & Baseline Slice Diff Overlay:**
  - Projects a translucent **Cyan Ghost Outer-Wall Overlay** onto the active Preview layer comparing either **Active Layer `L` vs. Reference Layer `A`** (e.g. `L1` / `L-1` to verify elephant-foot steps) OR **Modified Slice vs. Saved Baseline Slice Snapshot** (`Snapshot Current Slice`) with live `dSpanX / dSpanY` and edge-by-edge micron deltas.
- Key files: `src/libslic3r/GCode/PreviewCaliperMath.{hpp,cpp}`, `src/slic3r/GUI/CameraNavigationMath.hpp`, `src/slic3r/GUI/GCodeViewer.{hpp,cpp}`, `src/slic3r/GUI/GLCanvas3D.{hpp,cpp}`, `src/slic3r/GUI/NativeCommands.cpp`.
- Tests: `tests/fff_print/test_preview_caliper.cpp` (`[PreviewCaliper]`).

---

## 51. Automatic Hull-Line (Cross-Section Shrink-Step) & Cold-Weld Mitigation (`enable_hull_line_mitigation`, `HullLineMitigation`)

Automatically detects abrupt solid-floor-to-thin-wall cross-section drops (enclosure decks, Benchy hull lines, stepped bosses) and smooths XY contour offset, outer-wall speed, and part-cooling fan across the transition band to eliminate horizontal shrink steps and Z cold-weld weak planes (100% inert when disabled):
- **Settings (`Quality → Precision`, `PrintObjectConfig` — Global / Plate / Per-Object, `comAdvanced`):**
  - `Enable hull-line & cold-weld mitigation` (`enable_hull_line_mitigation`, `coBool`, default `false`).
  - `Hull-line area drop threshold` (`hull_line_area_drop_pct`, `coPercent`, default `30%`).
  - `Hull-line transition layers` (`hull_line_transition_layers`, `coInt`, default `4` layers).
  - `Hull-line floor XY micro-offset` (`hull_line_xy_compensation_mm`, `coFloat`, default `0.0 mm`, range `-0.5..+0.5 mm`).
  - `Hull-line outer wall speed blend` (`hull_line_outer_wall_speed_cap_pct`, `coPercent`, default `70%`).
  - `Hull-line cold-weld fan cap` (`hull_line_fan_cap_pct`, `coPercent`, default `65%`).
- Key files: `src/libslic3r/HullLineMitigation.{hpp,cpp}`, `src/libslic3r/Layer.hpp`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp`, `src/libslic3r/PrintObjectSlice.cpp`, `src/libslic3r/GCode.cpp`, `src/libslic3r/GCode/CoolingBuffer.cpp`, `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `docs/HLSD/hull-line-mitigation.md`.
- Tests: `tests/fff_print/test_hull_line_mitigation.cpp` (`[HullLineMitigation]`).

---

## 52. Kinematic (Acceleration-Aware) `CoolingBuffer` & Off-Part Layer-Time Cooling Dwell (`kinematic_layer_cooling`, `cooling_dwell_off_part`)

Eliminates corner-heavy layer-time overshoot and upper-stem sheen/scarf-seam steps when `dont_slow_down_outer_wall` hits `slow_down_min_speed` (100% inert when disabled):
- **Settings (`Filament → Cooling → Layer cooling`, per-filament):**
  - `Kinematic (acceleration-aware) layer time` (`kinematic_layer_cooling`, `coBools`, default `false`) — accounts for `M204` print/travel acceleration ramps and junction cornering deceleration inside `CoolingBuffer`.
  - `Off-part cooling dwell below min speed` (`cooling_dwell_off_part`, `coBools`, default `false`) — retracts and parks `>= 12 mm` outside the layer's extruded XY bounds with exact `(X, Y, E, F)` state restoration when `slow_down_min_speed` cannot reach `slow_down_layer_time`.
  - `Max off-part cooling dwell` (`cooling_dwell_max_seconds`, `coFloats`, default `15 s`) — upper bound on off-part `G4` dwell per layer; updates effective layer time for fan speed interpolation.
- Key files: `src/libslic3r/GCode/KinematicCooling.{hpp,cpp}`, `src/libslic3r/GCode/CoolingBuffer.cpp`, `src/libslic3r/PrintConfig.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/libslic3r/Print.cpp`, `src/slic3r/GUI/Tab.cpp`, `docs/HLSD/kinematic-cooling.md`.
- Tests: `tests/fff_print/test_kinematic_cooling.cpp` (`[KinematicCooling]`).

---

## 53. Visual Preset Diff, Auto-Snapshots & Per-Key Rollback (`PresetHistory`, `PresetHistoryDialog`)

Automatically tracks timestamped revision history for every User Process, Filament, and Printer preset and provides 1-click cherry-pick per-key rollback:
- **Entry points:**
  - `Calibration → Preset Diff, Auto-Snapshots & Rollback`
  - SpeedDial action `preset_history_diff` (`Preset Diff, Auto-Snapshots & Per-Key Rollback`)
- **Zero-Config Auto-Snapshots (`Preset::save`, `PresetHistory.{hpp,cpp}`):**
  - Captures deduplicated timestamped `.preset.json` + `.meta.json` snapshots under `<data_dir>/preset_history/<type>/<preset>/` (up to `50` per preset) on every User preset save — including automated Calibration Studio writes — plus automatic `"Initial baseline before edit"` capture when first modifying an existing User preset.
  - Supports manual named checkpoints (`+ Save`) directly from the timeline sidebar.
- **4-Way Visual Diff & Undo-Safe Rollback (`PresetHistoryDialog.{hpp,cpp}`, `resources/web/dialog/PresetHistory/index.html`):**
  - Compares live edited Process / Filament / Printer presets against **Past Auto-Snapshots**, **Saved Disk State (Unsaved Diff)**, **Parent / System Preset**, or **Another Preset**, displaying category, setting label, config key, active value, reference value, and parent default.
  - Supports 1-click per-row **`Revert`**, multi-select **`Revert Selected`**, and **`Full Rollback to Reference`** (which automatically records a `"Pre-rollback safety backup"` snapshot first).
- Key files: `src/libslic3r/PresetHistory.{hpp,cpp}`, `src/libslic3r/Preset.cpp`, `src/slic3r/GUI/PresetHistoryDialog.{hpp,cpp}`, `src/slic3r/GUI/MainFrame.cpp`, `src/slic3r/GUI/NativeCommands.cpp`, `resources/web/dialog/PresetHistory/index.html`, `docs/HLSD/preset-history.md`.
- Tests: `tests/fff_print/test_preset_history.cpp` (`[PresetHistory]`).

---

## 54. Pre-Flight Printability & Bedslinger Failure Guard (`PreFlightGuard`, `GCodeViewer`)

Automatically audits every sliced plate in Preview for mechanical, dimensional, and extrusion print killers with 1-click fixes:
- **Entry points:**
  - Neutral monochrome **`Pre-Flight`** button in the unified top-left Preview bar right beside the `< >` sidebar collapse icon (`Pre-Flight` / `Pre-Flight (N)`)
  - SpeedDial action `preflight_failure_guard` (`Pre-Flight Printability & Bedslinger Failure Guard`)
- **5 Post-Slice Failure Detectors (`src/libslic3r/GCode/PreFlightGuard.{hpp,cpp}`):**
  - **Bedslinger Y-Axis Tip-Over & Tall Wobble (`BEDSLINGER_TIPOVER_RISK`):** Volume-weighted extruded `CoM_Z` vs. Layer-1 Y contact base (crediting brim/support footprint) -> 1-click **`Enable 6mm Brim + Z-Dynamics`** or **`Enable Z-Dynamics Taper`**.
  - **Tiny Unbrimmed First-Layer Contact (`TINY_UNBRIMMED_FIRST_LAYER`):** Flags `>= 15 mm` tall objects with `< 35 mm²` or `< 5 mm` unbrimmed Layer-1 contact -> 1-click **`Enable 6mm Outer Brim`**.
  - **Stacked / Conflicting Compensations:** Integrates `EffectiveSliceAuditReport` to catch double-stacked legacy `post_process` scripts + native shrinkage or deep negative Z-offsets -> 1-click **`Remove Legacy Script`** / **`Open Slice Audit`**.
  - **Outer-Wall Volumetric Flow Shock (`OUTER_WALL_FLOW_SHOCK`):** Flags `>= 2.2×` (`>= 4 mm³/s`) abrupt volumetric flow jumps entering `erExternalPerimeter` with **`Jump to Layer`**.
  - **Vanished Sub-Line-Width Features (`VANISHED_THIN_FEATURE`):** Detects non-empty sliced cross-sections (`>= 0.35 mm²`) that produced zero extrusions -> 1-click **`Use Arachne + Thin Walls`**.
- Key files: `src/libslic3r/GCode/PreFlightGuard.{hpp,cpp}`, `src/slic3r/GUI/GCodeViewer.{hpp,cpp}`, `src/slic3r/GUI/GLCanvas3D.hpp`, `src/slic3r/GUI/NativeCommands.cpp`, `docs/HLSD/preflight-guard.md`.
- Tests: `tests/fff_print/test_preflight_guard.cpp` (`[PreFlightGuard]`).

---

## 55. Preview Weak Z-Plane & Thermal Bonding Heatmap with 1-Click Reinforcement (`WeakZPlaneAnalyzer`, `GCodeViewer`)

Scores every sliced Z layer for mechanical stress risers and thermal inter-layer bonding weaknesses, renders a live 3D Z-halo heatmap in Preview, and reinforces weak Z-bands in 1 click:
- **Entry points:**
  - Neutral monochrome **`Weak Z-Planes`** button in the unified top-left Preview bar right beside the `< >` sidebar collapse icon (`Weak Z-Planes` / `Weak Z-Planes (N)`)
  - SpeedDial action `weak_z_plane_heatmap` (`Weak Z-Plane & Thermal Bonding Heatmap`)
- **4-Factor Structural & Thermal Scorer (`src/libslic3r/GCode/WeakZPlaneAnalyzer.{hpp,cpp}`):**
  - **Cross-Section Neck / Step (`CrossSectionNeck`):** Abrupt extrusion-area step changes and local `±4`-layer cross-section bottlenecks.
  - **Cold-Weld Thermal Plane (`ColdWeldBonding`):** Long prior-layer cooling (`> 18 s`) paired with high part-cooling fan (`>= 55%`).
  - **Short-Layer Overheating (`ThermalOverheat`):** Sub-`4.5 s` layer duration with inadequate fan cooling.
  - **Aligned Seam Stress Stack (`AlignedSeamStack`):** Vertically stacked (`<= 0.9 mm` XY) seams across `±2` layers on slender features.
- **3D Z-Plane Halo Overlay & 1-Click Reinforcement (`GCodeViewer.{hpp,cpp}`):**
  - Projects `Green -> Amber -> Crimson` 3D bounding halos around elevated-risk Z planes directly in Preview + a bottom-to-top Z-risk profile bar + **`Inspect Band`** layer-slider isolation.
  - **`1-Click Reinforce Z-Band`** creates an Undo-safe Plate Height-Range Modifier (`[z_low, z_high]`) applying tailored `+1..+2` `wall_loops`, `stagger_perimeters`, `interlocking_solid`, `seam_position = spRandom`, and/or `outer_wall_speed` throttling.
- Key files: `src/libslic3r/GCode/WeakZPlaneAnalyzer.{hpp,cpp}`, `src/slic3r/GUI/GCodeViewer.{hpp,cpp}`, `src/slic3r/GUI/NativeCommands.cpp`, `docs/HLSD/weak-z-plane-heatmap.md`.
- Tests: `tests/fff_print/test_weak_z_plane.cpp` (`[WeakZPlane]`).

---

## Verified Fixes

- **Preview Sliced-Model Cursor Orbit Pivot (`seq_top_layer_only`) & Unified Monochrome Top-Left Preview Bar (`GCodeViewer.cpp`, `GLCanvas3D.cpp`, `CameraNavigationMath.hpp`, `test_camera_navigation.cpp`):** Fixed cursor-pivot orbit and toolpath picking in 3D Preview missing all layers below the single topmost layer when `seq_top_layer_only` (`top_layer_only_view_range`, enabled by default) was active (`GCodeViewer::pick_visible_toolpath_point` read `get_view_visible_range()[0]` instead of `get_view_full_range()[0]`, causing `_raycast_nav_surface_at` to fall through into an invisible AABB face floating in empty air beside the model). Matched `ViewerImpl::update_enabled_entities()`'s `[full_range[0], visible_range[1]]` vertex range and `-0.5 * height` extrusion Z centerline, added screen-projected bead half-width (`seg_hw_px`) to `ToolpathPickGrid` so close-up clicks anywhere across wide plastic beads hit reliably, removed the mid-air invisible-AABB fallback, preserved `m_mouse.drag.start_position_2D` on fresh orbit start, and consolidated the `Caliper & A/B Diff`, `Pre-Flight`, and `Weak Z-Planes` buttons into a single neutral monochrome top-left bar flush beside the `< >` collapse icon so they never overlap the Plate `1` thumbnail selector.
- **Multi-Region Elephant's Foot & XY Contour/Hole Compensation Consistency (`PrintObjectSlice.cpp`, `Fill.cpp`, `PrintObject.cpp`, `test_printobject.cpp`):** Fixed three bugs in the multi-region (`m_regions.size() > 1`, e.g. assemblies and objects with modifiers) `make_slices` path when `elefant_foot_compensation` is combined with `xy_contour_compensation` and `xy_hole_compensation`: (1) corrected inverted solid-growth vs. solid-shrink hole sign (`xy_hole_compensation < 0` shrinks holes -> grows solid into holes, while `> 0` enlarges holes -> shrinks solid around holes) while preserving internal modifier region boundaries; (2) replaced the `apply_elfoot`-only `1.5 * slice_closing_radius` merge with `SCALED_EPSILON` across all layers so Layer 1 no longer fuses nearby separate islands into a single connected outline while Layers 2+ stay split; and (3) applied solid-shrinking XY compensation *before* saving `lslices_elfoot_uncompensated` so `layer 0`'s `lslices` matches `layer 1+` and never triggers false overhang / bottom-shell propagation across Layers 2–4. Also added `elefant_foot_compensation_height` support to `elefant_foot_layers_density` in `Fill.cpp` and `prints_dense()`.
- **Decoupled Hot-Reloadable JS Bayesian Engine & Box-Behnken Corner-Exile / Vanishing-EI Fixes (`resources/web/dialog/TopSurfaceOptimizer/bayesian_engine.js`, `app.js`, `index.html`, `bayesian_engine.test.js`):** Moved the 4 pure JSON-in/JSON-out Bayesian math operations (`bo_init_doe`, `bo_fit_and_suggest`, `bo_predict_grid`, `bo_derive_bridge_tiers`) out of compiled C++ into a standalone hot-reloadable UMD JS module (`bayesian_engine.js`) while keeping C++ responsible for plate specimen spawning, preset writes, and session persistence. Fixed four coupled BO bugs exposed on 13-point 3D Box-Behnken plates (where an oversized `0.25` RMS historical exclusion radius blacked out 98% of `[0,1]^3` and exiled Batch 2 proposals to dead corners): (1) decoupled tight historical dedup (`0.05` RMS) from moderate intra-batch separation (`0.16` RMS) paired with crisp-variance Kriging Believer fantasization; (2) replaced raw EI with 3-branch numerically stable Analytic `LogEI` (Ament et al., NeurIPS 2023); (3) added Hvarfner/BoTorch-calibrated MAP priors on dimension-scaled lengthscales, noise, and outputscale; and (4) seeded acquisition refinement around the GP peak and observed winners with calibrated `xi ∈ [0.0, 0.12]`, pure exploitation (`xi = 0.0`) on Slot 0, and `+25%` evidence-driven bound expansion.
- **Multi-Context Kriging Believer Out-of-Bounds Read (`BayesianOptimizer.cpp`, `test_bayesian_optimizer.cpp`):** Fixed `suggest_batch()` pushing per-context fantasy coordinates into `kb_u` mid-loop while evaluating `kb_predict_u()` for subsequent contexts (`c >= 1`), which made `k_star` larger than `kb_alpha` and `kb_llt` in Release builds (`NDEBUG`) and injected uninitialized heap memory into fantasy means (causing non-deterministic batch proposals and corrupted low-mean exploration on multi-span bridge batches). Now evaluates all context fantasy means before appending to `kb_u`/`kb_y_norm`, with a strict determinism regression check in `test_bayesian_optimizer.cpp`.
- **Contextual Bayesian Optimizer EI Baseline, Batch Deduplication, Historical-Envelope Curve Derivation & Out-of-Bounds Clamping (`BayesianOptimizer.cpp`, `TopSurfaceOptimizerDialog.cpp`, `test_bayesian_optimizer.cpp`):** Removed `[0, 1]` clamping in `normalize_single()` so out-of-bounds historical points keep their true normalized coordinates instead of collapsing onto `0`/`1` walls with conflicting scores; switched contextual EI to per-context incumbent baselines (`kb_best_y_norm_ctx[c]`) updated independently during Kriging Believer fantasy steps so harder contexts (e.g. long bridges) receive real EI instead of flat zero; added quantized tunable deduplication in `suggest_batch()` so high-noise runs no longer emit duplicate proposals; seeded `optimize_for_context()` with all observed training points and widened `handle_bo_derive_bridge_tiers()` bounds + integer step GCD across the full historical observation envelope so tightening bounds on a later span (e.g. 50 mm) never clips out proven earlier-span winners (e.g. 5/15/30 mm).
- **Bridge Fan Pre-Spin Unlocked for Standard External & Internal Bridges (`CoolingBuffer.cpp`, `ConfigManipulation.cpp`, `PrintConfig.cpp`, `Tab.cpp`, `test_length_tiered_bridges.cpp`):** Extended `bridge_fan_prespin_ms` lookahead in `CoolingBuffer` to fire on standard `TYPE_OVERHANG_FAN_START` and `TYPE_INTERNAL_BRIDGE_FAN_START` transitions as well as tiered bridges (remaining a 100% no-op when `0`), removed its `enable_length_tiered_bridges` UI lock, and placed it directly above `enable_length_tiered_bridges` under Bridging.
- **Printer Settings Crash (`OptionsGroup.cpp`, `Tab.cpp`):** Fixed `0xC0000005` crash when opening Printer settings by switching `Bed plate Z-offset profiles` in `TabPrinter::build_fff()` to `line.widget` (matching `custom_ctrl` layout instead of pushing an extra widget onto a null `sizer`), guarding `!custom_ctrl` in `OptionsGroup::activate_line()`, guarding unguarded option lookups in `TabPrinter::toggle_options()` / `update_fff()`, clamping `Tab::restore_last_select_item()`, and null-checking preset controls in `Tab::set_just_edit()`.
- **Plate-Level Modifiers & Plate Children Unselectable After Assemble + 3D Bed Picking (`GUI_ObjectList.{hpp,cpp}`, `GUI_ObjectSettings.cpp`, `GLCanvas3D.cpp`):** Added early-out in `ObjectList::update_selections_on_canvas()` when all selected items are `itPlate` or `IsPlateChild` so canvas selection clears cleanly without snapping focus back to an assembled object; extended `update_selections()` sticky guard to all `IsPlateChild` and `itPlate` rows; unwrapped `itSettings` under plate children in `get_item_config()` and `ObjectSettings::update_settings_list()`; synced `update_selections_on_canvas()` on plate height-range creation; and added 3D ray-mesh picking in `GLCanvas3D` (`LeftUp`) so clicking a plate modifier directly on the 3D bed selects it in Objects and opens its settings.
- **Windows 11 Dark-Mode Solid Black Process Scrollbar (`ParamsPanel.{hpp,cpp}`):** Replaced the native Win32 non-client scrollbar on `m_page_view` and `m_topic_panel` with a custom theme-aware `ThemedVScrollbar` (rounded pill thumb, drag, track click, mouse wheel) and `ShowScrollbars(wxSHOW_SB_NEVER, wxSHOW_SB_NEVER)`, eliminating the solid-black bar on Windows 11 dark mode.

- **Stale `plate_z_offset` & `plate_bed_temp_*` UI Values Across New Projects / Plates (`Tab.cpp`, `GUI_ObjectSettings.cpp`, `PartPlate.cpp`):** Explicitly reset `plate_bed_temp_initial_layer` (`0`), `plate_bed_temp_initial_layers` (`1`), `plate_bed_temp` (`0`), and `plate_z_offset` (`0.0`) inside `TabPrintModel::update_model_config()` when absent from `plate_config`, added all four `plate_*` keys to `kPlateSyncKeys` in `GUI_ObjectSettings.cpp` so `.3mf`-loaded plate overrides sync cleanly to the UI, and included non-default plate hardware overrides in `PartPlate::has_plate_settings`.

- **WebView2 `ERR_FILE_NOT_FOUND` in Universal Bayesian Parameter Studio & Start Sequence Studio (`TopSurfaceOptimizerDialog.cpp`, `StartSequenceStudioDialog.cpp`):** Fixed `create_webview()` relative resource paths from `"dialog/.../index.html"` to `"web/dialog/.../index.html"` to match `WebViewHostDialog::build_resource_url()` (`resources_dir() / resource_path`).
- **Box-Select Empty Space Crash With Active Transform Gizmo (`GLCanvas3D.cpp`, `Selection.hpp/.cpp`, `GLGizmoMove/Scale/Rotate.cpp`):** Fixed `ACCESS_VIOLATION` (`0xC0000005` @ `0x28`) by closing active gizmos via `deselect_all()` + `m_dirty = true` in `GLCanvas3D::_update_selection_from_hover()` on empty rectangle selection, guarding `Selection::get_first_volume()` and `Selection::get_bounding_box_in_*reference_system()` against empty/invalid selections, and adding empty-selection guards in Move/Scale/Rotate gizmo render paths.
- **Currency Symbols Rendering as `?` in Cost Estimation (`ImGuiWrapper.cpp`, `CostEstimation.hpp`, `GCodeViewer.cpp`):** Added Unicode Currency Symbols (`U+20A0–U+20CF`: `€`, `₱`, `₩`, `₹`, …) and Thai Baht (`U+0E3F` `฿`, merged from bundled `Sarabun` when non-Thai UI is active) to the always-on ImGui font atlas, with an ImGui glyph-presence fallback to `"CODE "` so currency amounts never display `?`.
- **Camera Navigation Raycasts Ignoring Modifiers & Non-Printable Volumes (`SceneRaycaster.hpp/.cpp`, `GLCanvas3D.cpp`):** Filtered out `is_modifier` (modifiers, negatives, support blockers/enforcers), wipe tower, and SLA pad/support volumes during orbit-pivot, zoom-anchor, and perspective-pan raycasts (and navigation fallback bounding boxes) while keeping `EHitMode::Picking` unchanged so modifiers remain clickable.
- **Plate Menu Startup Bitmap Crash & 3D Build-Plate Right-Click Fallback (`GUI_Factories.cpp`, `GUI_ObjectList.cpp`):** Corrected plate context menu SVG icon names (`menu_support_blocker`, `menu_support_enforcer`, `height_range_modifier`) to prevent `Slic3r::RuntimeError` on startup, switched params panel to Object on `Height Range Modifier`, and added an active-plate fallback in `load_subobject`, `load_generic_subobject`, and `layers_editing` when right-clicking empty space on the 3D build plate with no Objects tree selection.
- **Spiral Vase Silent Disable, Plate Precedence & `SpiralVase` Hardening (`GCode.cpp`, `SpiralVase.hpp/.cpp`, `PrintConfig.cpp`, `PrintApply.cpp`, `PerimeterGenerator.cpp`, `PlateModifierHost.hpp`, `PartPlate.cpp`, `ConfigManipulation.cpp`, `Tab.cpp`, `Fill.cpp`, `Print.cpp`):** Eliminated all silent `spiral_vase_enable = false` paths (stale `skirt_height` with `skirt_loops == 0`, plate/object/modifier overrides reintroducing incompatible walls/infill/top/supports, `bottom_shell_thickness` mismatches, `PerimeterGenerator` multi-loop/hole/thin-wall leaks, and `ConfigManipulation` `!is_plate_config` bypass), added explicit `SlicingSpiralVaseWarning` diagnostics, stripped stale `kPlateSyncKeys` in `PlateModifierHost::apply_to_config()`, and fixed additional bugs: a null-pointer dereference in `PartPlate::is_object_config_compatible_with_spiral_vase` (`opt_bool` on enum `ensure_vertical_shell_thickness`), a `SpiralVase::m_previous_layer` memory leak, Smooth Spiral XY corruption on axis-aligned moves (`line.x()/y()` vs `new_X/new_Y`), a division-by-zero `NaN` in `nearest_point_on_line`, `SpiralVase` Z-ramp shortfall when sub-resolution segments are filtered out, and per-object `SpiralVase` state/config isolation in `ByObject` prints.
- **Missing Support Interface Layers Across Grid, Snug, Classic Tree & Organic Tree (`SupportMaterial.cpp`, `TreeSupport.cpp`, `TreeSupport3D.cpp`, `SupportCommon.cpp`):** Fixed four proven root causes that silently dropped configured top or bottom `erSupportMaterialInterface` layers while adding `BOOST_LOG_TRIVIAL(debug)` diagnostics whenever interface layers/extrusions are discarded: (1) `new_contact_layer()` in `SupportMaterial.cpp` gated `thick_bridges` bridging-contact layer creation on `independent_support_layer_height`, letting `trim_support_layers_by_object()` wipe out top bridge contacts when `independent_support_layer_height = false`; (2) `draw_circles()` in `TreeSupport.cpp` counted bottom interface height using object `layer_height` instead of actual support layers and mis-indexed the gap-cleared layer below as `bottom_interface_idx = 0`, dropping bottom interface layers under `independent_support_layer_height = true` and turning multi-filament bottom interfaces into base support; (3) `generate_support_toolpaths()` in `SupportCommon.cpp` produced zero extrusions for narrow single-layer (`support_interface_top_layers = 1`) snug top-contact strips on sloped overhangs instead of widening the strip strictly within the same-layer base footprint; and (4) `TreeSupport3D.cpp` skipped pending branch-tip roof recovery on sloped overhangs with `support_top_z_distance > 0` when `min_radius` circle area fell below `minimum_roof_area` and used `>` instead of `>=` on 0-indexed `roof_recovery_dtt`. Regression suite added in `tests/fff_print/test_support_interface_layers.cpp` + `tests/fff_print/test_support_interface_helpers.hpp` (`[SupportInterface][support][interface]`).


