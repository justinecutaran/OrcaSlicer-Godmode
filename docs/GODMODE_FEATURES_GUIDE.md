# OrcaSlicer Godmode — Complete Custom Features Guide

**Edition:** OrcaSlicer Godmode (based on vanilla OrcaSlicer `2.5.2`, base commit `f92a7c06`)  
**Maintainer:** Justine Cutaran ([@justinecutaran](https://github.com/justinecutaran))  
**PDF Edition:** [`docs/OrcaSlicer_Godmode_Features_Guide.pdf`](OrcaSlicer_Godmode_Features_Guide.pdf)  
**Technical Change Index:** [`CUSTOM_FEATURES.md`](../CUSTOM_FEATURES.md)  
**Filament Calibration Guide:** [`docs/FILAMENT_CALIBRATION_GUIDE.md`](FILAMENT_CALIBRATION_GUIDE.md)  
**Bayesian Calibration Beginner Guide:** [`docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md`](BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md)

---

## Upstream Attribution & License

**OrcaSlicer Godmode** is a community fork built on top of **[vanilla OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer)** (`v2.5.2`).

- **All credit for the core slicer, slicing engine, calibration suite, user interface, printer/filament ecosystem, and ongoing open-source leadership belongs to the upstream [OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer) project (SoftFever / OrcaSlicer Pte Ltd and the OrcaSlicer community).**
- Vanilla OrcaSlicer itself builds on the open-source lineage of **[Bambu Studio](https://github.com/bambulab/BambuStudio)**, **[PrusaSlicer](https://github.com/prusa3d/PrusaSlicer)**, **[SuperSlicer](https://github.com/supermerill/SuperSlicer)**, and **[Slic3r](https://github.com/Slic3r/Slic3r)** (Alessandro Ranellucci & the RepRap community).
- In accordance with upstream licensing, OrcaSlicer Godmode is licensed under the **GNU Affero General Public License, version 3 (AGPL-3.0)**.
- Official vanilla OrcaSlicer website: [https://www.orcaslicer.com/](https://www.orcaslicer.com/)

### Backward Compatibility Guarantee

Every feature in OrcaSlicer Godmode is strictly opt-in or defaults to stock behavior:
- Stock `.3mf` project files, G-code files, and printer/filament/process profiles load and export without regressions.
- Your existing `%APPDATA%\OrcaSlicer` (Windows) / `~/.config/OrcaSlicer` (Linux) / `~/Library/Application Support/OrcaSlicer` (macOS) configuration and presets are reused seamlessly.
- When all Godmode options are left at their defaults, slicing output matches stock OrcaSlicer `2.5.2`.

---

## Table of Contents

- **Part I — Visibility, Per-Object Overrides & Sequential Plate Control**
  1. [Godmode Visibility Tier, Per-Object Process Presets & Mixed Print Sequence](#1-godmode-visibility-tier-per-object-process-presets--mixed-print-sequence)
  2. [Custom Print-Order Drag-and-Drop & Order-Aware Toolhead Clearance](#2-custom-print-order-drag-and-drop--order-aware-toolhead-clearance)
- **Part II — Bed Adhesion, Wall Quality & Dimensional Accuracy**
  3. [Multi-Layer Brim & Bonding Collar (`brim_height` / `brim_bonding_*`)](#3-multi-layer-brim--bonding-collar-brim_height--brim_bonding_)
  4. [True Modifier Seam & Outer Wall Merging (`merge_outer_walls`)](#4-true-modifier-seam--outer-wall-merging-merge_outer_walls)
  5. [Separate X and Y Shrinkage Compensation](#5-separate-x-and-y-shrinkage-compensation)
  6. [Profiled Multi-Layer Elephant's Foot Compensation](#6-profiled-multi-layer-elephants-foot-compensation)
  7. [Ironing Elephant's Foot Compensation](#7-ironing-elephants-foot-compensation)
  8. [Ironing "Ignore Individual Thin Tops" Filter (`ironing_ignore_thin_tops`)](#8-ironing-ignore-individual-thin-tops-filter-ironing_ignore_thin_tops)
- **Part III — Surface Fill Patterns, Overhangs, Bridges, Infill & Spiral Vase**
  9. [Five Anti-Bulge / Low-Heat Surface & Ironing Fill Patterns](#9-five-anti-bulge--low-heat-surface--ironing-fill-patterns)
  10. [Wave Overhangs (Support-Free 90° Huygens Wavefronts) & 150% Bridge Density](#10-wave-overhangs-support-free-90-huygens-wavefronts--150-bridge-density)
  11. [Granular Overhang Wall Controls (Per-Island Override)](#11-granular-overhang-wall-controls-per-island-override)
  12. [Hardened Unsupported Overhang Deferral & Narrow Bridge-to-Solid Collar Filter](#12-hardened-unsupported-overhang-deferral--narrow-bridge-to-solid-collar-filter)
  13. [Scanline-Partitioned Length-Tiered Bridge Profiles (`enable_length_tiered_bridges`)](#13-scanline-partitioned-length-tiered-bridge-profiles-enable_length_tiered_bridges)
  14. [Embedded Internal Truss-Wall Infill & Vertical-Stability Buttresses](#14-embedded-internal-truss-wall-infill--vertical-stability-buttresses)
  15. [Multi-Wall & Solid Continuous Fermat-Helix Spiral Vase Mode](#15-multi-wall--solid-continuous-fermat-helix-spiral-vase-mode)
- **Part IV — Rafts, Supports & Travel Physics**
  16. [Engineered Anti-Warp Rafts](#16-engineered-anti-warp-rafts)
  17. [Combine Overlapping Supports Between Objects](#17-combine-overlapping-supports-between-objects)
  18. [Dedicated Support Process Preset & Decoupled Support Dynamics](#18-dedicated-support-process-preset--decoupled-support-dynamics)
  19. [Physics-Aware Travel Optimization Suite](#19-physics-aware-travel-optimization-suite)
- **Part V — Calibration Studios, Bambu Lab A1 Tools, Costing & Viewport UX**
  20. [Bambu Lab A1 Start Sequence Studio & Full 3D Bedslinger Simulator](#20-bambu-lab-a1-start-sequence-studio--full-3d-bedslinger-simulator)
  21. [Universal Bayesian Parameter Studio (ARD GP + Contextual BO)](#21-universal-bayesian-parameter-studio-ard-gp--contextual-bo)
  22. [Bambu Lab A1 / A1 Mini Offline HMS Error Code Catalog](#22-bambu-lab-a1--a1-mini-offline-hms-error-code-catalog)
  23. [Currency-Aware Cost Estimation, Printer Power Cost & Customer's Order View](#23-currency-aware-cost-estimation-printer-power-cost--customers-order-view)
  24. [Customizable 3D Viewport Navigation, Pivot Policies & CAD Presets](#24-customizable-3d-viewport-navigation-pivot-policies--cad-presets)
  25. [Add/Remove Filament Dialog Fast Load & Responsive Cancellation](#25-addremove-filament-dialog-fast-load--responsive-cancellation)
  26. [Cross-Object Modifier Drag-Copy in Objects List](#26-cross-object-modifier-drag-copy-in-objects-list)
  27. [Plate-Level Modifiers, Height Ranges & Full Process Overrides](#27-plate-level-modifiers-height-ranges--full-process-overrides)
  28. [Preserve Per-Object Overrides on Assemble](#28-preserve-per-object-overrides-on-assemble)
  29. [Always Print Bridges Together (`bridge_print_together`)](#29-always-print-bridges-together-bridge_print_together)
  30. [Configurable Support & Tree-Support Parameters (`Advanced support tuning`)](#30-configurable-support--tree-support-parameters-advanced-support-tuning)
  31. [Bridge-Specific Support Settings (`support_bridge_*`)](#31-bridge-specific-support-settings-support_bridge_)
  32. [Live Rough Preview in Prepare (Supports, Brim/Raft, Infill)](#32-live-rough-preview-in-prepare-supports-brimraft-infill)
  33. [Per-Support-Island Settings Entities (Fill/Extrusion & Preset Overrides)](#33-per-support-island-settings-entities-fillextrusion--preset-overrides)
  34. [Per-Island Support Type & Geometry Overrides (Mixed Normal + Tree Zones)](#34-per-island-support-type--geometry-overrides-mixed-normal--tree-zones)
  35. [Manual Support Painting: Underside/Face & Corner/Edge Selection](#35-manual-support-painting-undersideface--corneredge-selection)
  36. [Geometry-Aware Overhang Profiles: Straight, Convex & Concave (`enable_geometry_overhangs`)](#36-geometry-aware-overhang-profiles-straight-convex--concave-enable_geometry_overhangs)
  37. [Geometry-Aware Outer Wall Profiles: Straight, Convex & Concave (`enable_outer_wall_geometry`)](#37-geometry-aware-outer-wall-profiles-straight-convex--concave-enable_outer_wall_geometry)
  38. [Per-Plate Bed Temperature Schedule, Z-Compensation & Physical Plate Presets](#38-per-plate-bed-temperature-schedule-z-compensation--physical-plate-presets)
  39. [Live Object Skipping (`skip_objects`) on Bambu Lab A1 & LAN Mode](#39-live-object-skipping-skip_objects-on-bambu-lab-a1--lan-mode)
  40. [Annealed Shrinkage Compensation & Dimensional Shrinkage Calibration Studio](#40-annealed-shrinkage-compensation--dimensional-shrinkage-calibration-studio)
  41. [Built-In Multi-Patch Z-Offset Calibration Test (`Calibration → Z-Offset`)](#41-built-in-multi-patch-z-offset-calibration-test-calibration--z-offset)
  42. [Bambu-Safe Travel-Gated & Deadband-Filtered Adaptive Pressure Advance](#42-bambu-safe-travel-gated--deadband-filtered-adaptive-pressure-advance)
  43. [Unified Typed Support Painting & Parametric Custom Supports](#43-unified-typed-support-painting--parametric-custom-supports)
  44. [Process settings by feature (two-column navigation)](#44-process-settings-by-feature-two-column-navigation)
  45. [Interlocking Strength Toolpaths (Stagger Perimeters, Interlocking Solid & Non-Planar Sine)](#45-interlocking-strength-toolpaths-stagger-perimeters-interlocking-solid--non-planar-sine)
  46. [Radius-Dependent Small-Hole Compensation & Bolt/Bearing Clearance Studio](#46-radius-dependent-small-hole-compensation--boltbearing-clearance-studio)
  47. [Built-In Mid-Print Recovery Generator (Resume From Layer / Z)](#47-built-in-mid-print-recovery-generator-resume-from-layer--z)
  48. [Bedslinger Z-Height Dynamics Taper (Automatic Height-Based Accel & Speed Ramp)](#48-bedslinger-z-height-dynamics-taper-automatic-height-based-accel--speed-ramp)
  49. [Effective Slice Audit & Stacked-Compensation Inspector](#49-effective-slice-audit--stacked-compensation-inspector)
  50. [Preview Wall-to-Wall Measurement Caliper & A/B Layer / Slice Diff](#50-preview-wall-to-wall-measurement-caliper--ab-layer--slice-diff)
  51. [Automatic Hull-Line (Cross-Section Shrink-Step) & Cold-Weld Mitigation](#51-automatic-hull-line-cross-section-shrink-step--cold-weld-mitigation)
  52. [Kinematic (Acceleration-Aware) CoolingBuffer & Off-Part Layer-Time Cooling Dwell](#52-kinematic-acceleration-aware-coolingbuffer--off-part-layer-time-cooling-dwell)
  53. [Visual Preset Diff, Auto-Snapshots & Per-Key Rollback](#53-visual-preset-diff-auto-snapshots--per-key-rollback)
  54. [Pre-Flight Printability & Bedslinger Failure Guard](#54-pre-flight-printability--bedslinger-failure-guard)
  55. [Preview Weak Z-Plane & Thermal Bonding Heatmap with 1-Click Reinforcement](#55-preview-weak-z-plane--thermal-bonding-heatmap-with-1-click-reinforcement)

---

## Part I — Visibility, Per-Object Overrides & Sequential Plate Control

### 1. Godmode Visibility Tier, Per-Object Process Presets & Mixed Print Sequence

**Problem solved:** Power users often need to mix completely different process profiles (e.g., strong 4-wall structural brackets beside fast draft organizers) or combine `By layer` grouped assemblies with `By object` sequential tall parts on a single plate—without manually duplicating dozens of per-object overrides.

#### How to enable
- Toggle **Godmode** from the process visibility switch (alongside Simple / Advanced / Expert / Develop), **Preferences**, or **SpeedDial**.

#### Settings & capabilities
| Feature | UI Path | Config Key | Type / Default | Description |
|---|---|---|---|---|
| **Godmode tier** | Process panel visibility switch / SpeedDial | `comGodmode` (UI mode) | Tier above Expert | Reveals Godmode-only overrides cleanly without cluttering Simple/Advanced views. |
| **Per-object Process preset** | Objects → `Others → Process preset override` | `object_process_preset` | String (`""`) | Assigns an entire saved Process preset to a single object or assembly on the plate. |
| **Mixed print sequence** | Global + Per-object `Others → Print sequence` | `print_sequence` | `by layer` / `by object` | Lets grouped `By layer` objects and sequential `By object` items share the same plate with synchronized slicing, tool ordering, and clean Z transitions. |

**Workflow tip:** Put low-profile multi-part assemblies in `By layer` so they print together efficiently, and assign a tall hero part to `By object` after them (using Feature 2's print-order drag-and-drop) to maximize bed utilization.

---

### 2. Custom Print-Order Drag-and-Drop & Order-Aware Toolhead Clearance

**Problem solved:** Stock sequential printing computes one coarse global convex hull per assembly and applies full toolhead-body clearance symmetrically regardless of print order or part height—falsely blocking tightly packed plates where short parts print first and tall parts print later.

#### Capabilities
- **Drag-and-drop print ordering:** Drag objects directly inside the **Objects** list panel to define exact sequential execution order, or click the **`Short -> tall`** sort button for instant optimal ordering.
- **Per-volume assembly footprints:** Uses per-volume 2D hulls (`ModelVolume::get_convex_hull_2d`) instead of one global bounding hull across an assembly, so concave or L-shaped multi-part assemblies do not falsely block empty pockets.
- **Order-aware & `nozzle_height`-tiered clearance:** Evaluates pairs strictly in print order (`earlier_group < later_group`):
  - Earlier parts strictly shorter than `nozzle_height` (with no tall per-object skirt) pass beneath the toolhead body and require only bare nozzle-cone clearance (`MAX_OUTER_NOZZLE_DIAMETER`) against later groups.
  - Earlier parts at or above `nozzle_height` enforce full `extruder_clearance_radius` toolhead clearance plus per-part gantry rod/lid clearance against strictly later groups.
- **Live feedback:** Clearance rings and collision overlays refresh automatically when you drag objects on the bed, reorder the Objects list, edit `nozzle_height`, or switch per-object `print_sequence` / process presets.

---

## Part II — Bed Adhesion, Wall Quality & Dimensional Accuracy

### 3. Multi-Layer Brim & Bonding Collar (`brim_height` / `brim_bonding_*`)

**Problem solved:** A single-layer brim frequently peels or snaps off tall, narrow, or high-warp parts; a full-width multi-layer stack wastes filament and can fuse into a hard-to-remove flange.

| UI Label | UI Path | Config Key | Type | Default | Range |
|---|---|---|---|---|---|
| **Brim height** | `Others / Support → Brim` | `brim_height` | Integer (layers) | `1` | `1 – 10000` |
| **Brim bonding height** | `Others / Support → Brim` | `brim_bonding_height` | Integer (layers) | `0` (stock) | `0 – 10000` |
| **Brim bonding width** | `Others / Support → Brim` | `brim_bonding_width` | Float (mm) | `3.0` | `0 – 100` |
| **Brim bonding contour** | `Others / Support → Brim` | `brim_bonding_contour` | Enum | `Square` | `Square`, `Sloped` |

**How it works:** Layer 1 always prints the full apron (`brim_width`). With `brim_bonding_height = 0`, upper layers reprint that full apron up to `brim_height` (stock). With bonding enabled, total layers are `N = max(brim_height, brim_bonding_height)`; layers `2..N` print an object-touching collar of width `Wb` (Square) or a linear blend from apron width down to `Wb` (Sloped). Collars are clipped to the first-layer brim footprint so ears / combine_brims stay correct. In Spiral Vase mode, `brim_bonding_height = 0` matches stock `brim_height` gating while `brim_bonding_height > 0` intentionally keeps layers `1..N` flat until the bonding collar completes.  
**Recommended use:** `brim_width = 7`, `brim_bonding_height = 3`, `brim_bonding_width = 3`, contour `Sloped` for a tapered ABS/ASA bonding collar.

---

### 4. True Modifier Seam & Outer Wall Merging (`merge_outer_walls`)

**Problem solved:** In stock slicers, placing a modifier mesh to increase wall loops around a screw boss or mounting hole cuts a visible vertical split/seam right through the outer perimeter wherever the modifier boundary meets the model surface.

| UI Label | UI Path | Config Key | Type | Default |
|---|---|---|---|---|
| **Merge outer walls** | `Strength → Walls` | `merge_outer_walls` | Boolean | `false` |

**How it works:** Unions the outer model silhouette across modifier boundaries so outer walls print continuously with zero split seam, while extra modifier walls are added cleanly **inside** the modifier volume.

---

### 5. Separate X and Y Shrinkage Compensation

**Problem solved:** CoreXY and bedslinger printers frequently exhibit different dimensional scale errors along X vs. Y (belt tension, pulley tooth pitch, thermal shrinkage anisotropy). Previously this required external Python post-processing scripts (like `scale_xy.py`).

| Level | UI Label | Config Key | Default | Range |
|---|---|---|---|---|
| **Filament** | `Shrinkage (X)` | `filament_shrinkage_compensation_x` | `100%` | `50 – 150%` |
| **Filament** | `Shrinkage (Y)` | `filament_shrinkage_compensation_y` | `100%` | `50 – 150%` |
| **Printer** | `X-axis shrinkage compensation` | `printer_shrinkage_compensation_x` | `100%` | `50 – 150%` |
| **Printer** | `Y-axis shrinkage compensation` | `printer_shrinkage_compensation_y` | `100%` | `50 – 150%` |

**Formula:** Enter **`measured / nominal × 100%`** (consistent with stock `Shrinkage (XY)`). For example, if a `100.00 mm` calibration bar measures `99.81 mm` on X, set `Shrinkage (X)` to **`99.81%`** (internally OrcaSlicer applies `100.0 / 99.81 = 1.0019×`, scaling X up by `+0.19%`). Multiplies cleanly with existing `filament_shrink` and `filament_shrinkage_compensation_z` across walls, infill, and supports.

---

### 6. Profiled Multi-Layer Elephant's Foot Compensation

**Problem solved:** Stock elephant's foot compensation applies uniformly to layer 1 (or flat steps) and couples outer walls and holes together, often over-widening bolt holes or causing upper layers to misdetect the recessed step as an overhang.

| UI Label | UI Path | Config Key | Type | Default | Range / Options |
|---|---|---|---|---|---|
| **Elephant foot compensation** | `Quality → Precision` | `elefant_foot_compensation` | Float (mm) | `0.15` | Up to `5.0 mm` (raised from `1.0 mm`) |
| **Elephant foot compensation height** | `Quality → Precision` | `elefant_foot_compensation_height` | Float (mm) | `0.0` | `0.0 – 20.0 mm` (exact Z cutoff) |
| **Separate outer contour and hole compensation** | `Quality → Precision` | `elefant_foot_separate_contour_hole` | Boolean | `false` | `true` / `false` |
| **Elephant foot hole compensation** | `Quality → Precision` | `elefant_foot_hole_compensation` | Float (mm) | `0.0` | `-5.0 – +5.0 mm` |
| **Elephant foot taper profile** | `Quality → Precision` | `elefant_foot_compensation_profile` | Enum | `linear` | `linear`, `quadratic`, `convex`, `uniform` |

**Key safeguards:**
- Compensation becomes strictly `0` at and above `elefant_foot_compensation_height` (including `elefant_foot_layers_density` solid-infill density tapering when `< 100%`).
- Uncompensated `lslices` (with full `xy_contour_compensation` and `xy_hole_compensation` already applied across both single-region and multi-region/modifier objects, without closing gaps between nearby islands on Layer 1) are preserved internally so upper layers (`Layers 2–4`) never falsely trigger overhang detection or spurious bottom-bridge shells.

---

### 7. Ironing Elephant's Foot Compensation

**Problem solved:** Ironing pushes molten plastic laterally under nozzle pressure, causing top edges to "mushroom" outward and top-surface holes to shrink—ruining tight press-fits and mating enclosures.

| UI Label | UI Path | Config Key | Default | Range / Options |
|---|---|---|---|---|
| **Ironing elephant foot compensation** | `Quality → Ironing` | `ironing_elefant_foot_compensation` | `0.0 mm` | `0.0 – 5.0 mm` |
| **Ironing elephant foot layers** | `Quality → Ironing` | `ironing_elefant_foot_layers` | `1` | `1 – 50` layers |
| **Ironing elephant foot height** | `Quality → Ironing` | `ironing_elefant_foot_height` | `0.0 mm` | `0.0 – 20.0 mm` (overrides layer count) |
| **Separate ironing contour and hole compensation** | `Quality → Ironing` | `ironing_elefant_foot_separate_contour_hole` | `false` | Boolean |
| **Ironing elephant foot hole compensation** | `Quality → Ironing` | `ironing_elefant_foot_hole_compensation` | `0.0 mm` | `-5.0 – +5.0 mm` |
| **Ironing elephant foot taper profile** | `Quality → Ironing` | `ironing_elefant_foot_profile` | `linear` | `linear`, `quadratic`, `convex`, `uniform` |
| **Ironing hole extra inset** | `Quality → Ironing` | `ironing_hole_inset` | `0.0 mm` | `0.0 – 10.0 mm` |

**Precision scoping:** Compensates **only** regions directly beneath ironed top surfaces (`TopmostOnly`, `TopSurfaces`, `AllSolid`). Continuing vertical towers/walls passing through the same Z height remain completely untouched.

---

### 8. Ironing "Ignore Individual Thin Tops" Filter (`ironing_ignore_thin_tops`)

**Problem solved:** Ironing small standalone thin top rims, narrow vertical ribs, or tiny embossed text often overheats and smears crisp edges—yet simply shrinking ironing area globally would also clip narrow tabs attached to a large flat top panel.

| UI Label | UI Path | Config Key | Type | Default | Range |
|---|---|---|---|---|---|
| **Ignore individual thin tops** | `Quality → Ironing` | `ironing_ignore_thin_tops` | Boolean | `false` | `true` / `false` |
| **Minimum individual top width** | `Quality → Ironing` | `ironing_min_top_width` | Float (mm) | `2.0` | `0.1 – 100.0 mm` |

**How it works:** Unions touching top surfaces on the layer into connected islands first (pre-inset), then tests each island's maximum inscribed width via round morphological erosion (`-0.5 × ironing_min_top_width`). Standalone islands narrower than the threshold everywhere are skipped, while thin projections connected to a wider top surface on the same layer are ironed in full.

---

## Part III — Surface Fill Patterns, Overhangs, Bridges, Infill & Spiral Vase

### 9. Five Anti-Bulge / Low-Heat Surface & Ironing Fill Patterns

**Problem solved:** Traditional concentric fills trap excess plastic and heat at the center ring (creating a raised pillow/pimple), while standard rectilinear ironing can accumulate heat along narrow runs or leave awkward diagonal crossings on complex brackets.

Selectable in **`Strength → Top surface pattern`**, **`Strength → Bottom surface pattern`**, and **`Quality → Ironing Pattern`**. All five enforce `no_sort() == true` so the G-code path planner preserves their exact thermal/monotonic execution sequence.

| Pattern | Config Key | Best For | How It Works |
|---|---|---|---|
| **Concentric Outward** | `concentric_outward` | Round parts, lids, coasters | Reverses concentric rings strictly inside-out (`innermost → outermost`) so excess filament pushes harmlessly outward instead of trapping a bulge in the center. |
| **Concentric Interleaved** | `concentric_interleaved` | Large circular surfaces sensitive to curling | Two-pass skip-loop concentric: Pass 1 prints even depths inward (`0, 2, 4, …`); Pass 2 prints odd depths outward (`…, 5, 3, 1`), giving adjacent rings cooldown time. |
| **Corner Wavefront** | `corner_wavefront` | Rectangular panels & aesthetic ironing | Open quarter-circle arcs expanding monotonically from one corner (rotatable via `ironing_angle` / fill angle) with CCW/CW serpentine alternation and zero closed center loops. |
| **Bilateral Rectilinear** | `bilateral_rectilinear` | Flat plates prone to heat-creep bowing | Rotated scanlines ordered inside-out alternating opposite sides (`mid, mid-1, mid+1, mid-2, mid+2, …`) with expanding thermal cooldown gaps. |
| **Conformal Monotonic** *(Flagship)* | `conformal_monotonic` | Mechanical brackets, frames, L/H/U shapes, parts with holes | Uses Medial Axis branch decomposition + one-sided wall-to-wall conformal wavefronts + ladder junction traversal. Aligns every stroke along each feature's local long axis (including fillets) with zero center seam and no double-printing at junctions. |

---

### 10. Wave Overhangs (Support-Free 90° Huygens Wavefronts) & 150% Bridge Density

**Problem solved:** Standard linear bridging fails on curved, cantilevered, or 90° overhangs that lack an opposing anchor wall.

| UI Label | UI Path | Config Key | Default | Range |
|---|---|---|---|---|
| **Wave overhangs (support-free 90°)** | `Quality → Overhangs` | `enable_wave_overhangs` | `false` | Boolean |
| **Wave overhang line spacing** | `Quality → Overhangs` | `wave_overhang_spacing_ratio` | `80%` | `%` of line width |
| **Wave overhang max distance** | `Quality → Overhangs` | `wave_overhang_max_distance` | `25.0 mm` | mm |
| **Wave overhang flow ratio** | `Quality → Overhangs` | `wave_overhang_flow_ratio` | `1.0` | Multiplier |
| **Wave overhang speed** | `Quality → Overhangs` | `wave_overhang_speed` | `10.0 mm/s` | mm/s |
| **Bridge density / Internal bridge density** | `Quality → Bridging` | `bridge_density` / `internal_bridge_density` | `100%` | Cap raised from `125%` → **`150%`** |

**How it works:** Seeds wavefront arcs from supported lower-layer geometry bordering external horizontal overhangs (`stBottomBridge`) and expands constrained Huygens wavefronts (`jtRound`) strictly outward—diffracting smoothly around corners and holes so each extruded arc clings to the previous solidified bead.

---

### 11. Granular Overhang Wall Controls (Per-Island Override)

**Problem solved:** Global `Inner/Outer/Inner` delivers superior vertical wall sheen and dimensional accuracy, but causes outer overhang walls to droop when printed before inner support walls.

| UI Label | UI Path | Config Key | Default | Values / Range |
|---|---|---|---|---|
| **Overhang wall order** | `Quality → Overhangs` | `overhang_wall_order` | `default` | `default`, `inner_outer`, `outer_inner` |
| **Overhang wall min width** | `Quality → Overhangs` | `overhang_wall_min_width` | `0%` | mm or `%` |
| **Overhang wall min angle** | `Quality → Overhangs` | `overhang_wall_min_angle` | `30°` | Degrees from vertical |
| **Overhang wall flow ratio** | `Quality → Overhangs` | `overhang_wall_flow_ratio` | `0` (standard) | Flow multiplier |

**How it works:** Evaluates every island independently (in both Classic and Arachne): islands exceeding `max(min_width, layer_height * tan(min_angle))` switch automatically to `inner_outer` (and optional overhang flow), while vertical islands on the exact same layer keep your global `Inner/Outer/Inner` quality. Even when `overhang_wall_order` is left at `default`, enabling `Print unsupported walls last` or `Enable geometry-aware overhangs` automatically switches steep overhanging `Inner/Outer/Inner` islands (`>= 0.5 × nozzle_diameter`) to `Inner/Outer` so thin 2-wall arches and pillars never print outer overhangs in mid-air first; scarf joint seams automatically terminate on supported wall segments before stepping onto mid-air overhangs, wipe-on-retract stops before dragging across unsupported overhang/bridge spans (unless offset inward onto supported walls by `wipe_inward`), and extreme `>= 85%` cantilevered lips always respect `overhang_4_4_speed` under geometry-aware overhangs.

---

### 12. Hardened Unsupported Overhang Deferral & Narrow Bridge-to-Solid Collar Filter

**Problem solved:** Floating cutout walls sometimes fail to defer until after bridging because a single grazing corner touches a lower wall, and thin bridge collars around cutouts often generate jagged sawtooth zigzags.

| UI Label | UI Path | Config Key | Default | Range |
|---|---|---|---|---|
| **Unsupported wall overhang threshold** | `Quality → Overhangs` | `unsupported_wall_threshold` | `85%` | `50 – 100%` (active with `unsupported_wall_last`) |
| **Narrow external bridge to solid threshold** | `Quality → Bridging` | `min_external_bridge_sliver_width` | `0` (off) | mm or `%` of line width |
| **Narrow internal bridge to solid threshold** | `Quality → Bridging` | `min_internal_bridge_sliver_width` | `0` (off) | mm or `%` of line width |

**Notes:** Thresholds are independent (`stBottomBridge` vs `stInternalBridge`). Legacy `min_bridge_sliver_width` migrates into **both** keys.  
**Execution order guarantee when enabled:**  
`Anchored walls` → `Sparse infill` → `Solid / bridge anchor collars (concentric)` → `Deferred floating overhang walls (innermost → outermost)` — works for both Classic loops and open Arachne paths.

---

### 13. Scanline-Partitioned Length-Tiered Bridge Profiles (`enable_length_tiered_bridges`)

**Problem solved:** A single bridge profile forces an awkward compromise: settings tuned for long `30–50 mm` spans (low flow, slow speed, sudden 100% fan blasts) starve or snap short `<= 5 mm` gaps (which finish faster than the cooling fan can even spin up), while settings tuned for short spans sag badly across long gaps.

#### Global Controls (`Quality → Bridging`)
| UI Label | Config Key | Default | Range | Purpose |
|---|---|---|---|---|
| **Enable length-tiered bridges** | `enable_length_tiered_bridges` | `false` | Boolean | Activates span-length-aware bridge control (discrete Short/Medium/Long tiers or continuous per-strand interpolation). |
| **Apply length tiers to internal bridges** | `bridge_tier_apply_to_internal` | `false` | Boolean | Extends span partitioning / continuous interpolation to internal bridges over sparse infill. |
| **Continuous length interpolation** | `bridge_tier_interpolate` | `false` | Boolean | Smoothly interpolates speed, flow, density (variable scanline pitch), acceleration, and fan speed per individual bridge strand from its exact unsupported span `L_mm` instead of 3 discrete bands. |
| **Bridge length curve (JSON)** | `bridge_length_curve` | `""` | JSON knot array | Optional multi-knot curve `[{"span":5,"speed":...,"flow":...,"density":...,"accel":...,"fan":...}, ...]` auto-populated by Bayesian Parameter Studio's **Apply Smooth Bridge Curve** (empty = auto-synthesizes a 3-knot curve from Short/Medium/Long). |
| **Short bridge max span** | `bridge_tier_short_max_len` | `5.0 mm` | `0.5 – 100.0 mm` | Spans `<=` this length use the **Short** tier. |
| **Medium bridge max span** | `bridge_tier_medium_max_len` | `20.0 mm` | `1.0 – 300.0 mm` | Spans between Short max and this length use **Medium**; longer spans use **Long**. |
| **Bridge tier fan pre-spin** | `bridge_fan_prespin_ms` | `0 ms` | `0 – 1500 ms` | Lookahead time to spin up the cooling fan *before* entering a bridge requesting higher fan speed. |

#### Per-Tier Settings (`short`, `medium`, `long` — `0` inherits base bridge setting)
| Parameter | Config Key Pattern | Short Default | Medium Default | Long Default |
|---|---|---|---|---|
| **Speed** | `bridge_<tier>_speed` | `80 mm/s` | `50 mm/s` | `30 mm/s` |
| **Flow ratio** | `bridge_<tier>_flow` | `1.00` | `0.95` | `0.85` |
| **Density** | `bridge_<tier>_density` | `100%` | `100%` | `95%` (up to `150%`) |
| **Line width** | `bridge_<tier>_line_width` | `0` (inherit) | `0` (inherit) | `0` (inherit) |
| **Acceleration** | `bridge_<tier>_acceleration` | `0` (inherit) | `0` (inherit) | `0` (inherit) |
| **Fan speed** | `bridge_<tier>_fan_speed` | `-1` (keep base fan) | `80%` | `100%` |
| **Thick bridges** | `bridge_<tier>_thick_bridges` | `false` | `true` | `true` |

**How it works:** Rotates each unsupported bridge along its detected `bridge_angle`, measures local chord spans along scanlines with hysteresis + minimum-band smoothing (leaving uniform single-tier bridges geometrically untouched), and emits independent fill spacing, speed, acceleration, and parameterized cooling markers (`;_BRIDGE_TIER_FAN_START`) with optional lookahead pre-spin. Straight free-spanning perimeter bridges (`erOverhangPerimeter` chords anchored on two pillars across open air, such as thin-walled window or port lintels that have zero bridge infill) also automatically receive your length-tiered / curve-interpolated bridge speed, flow, acceleration, and cooling while sloped or curved overhang walls stay on overhang profiles.  
*(Full design doc: [`docs/HLSD/length-tiered-bridges.md`](HLSD/length-tiered-bridges.md) · Pairs directly with **Feature 21's Multi-Length Bridges** Bayesian template for 1-click auto-tuning!)*

---

### 14. Embedded Internal Truss-Wall Infill & Vertical-Stability Buttresses

#### Internal Truss-Wall Infill (`truss_wall`)
Selectable under **`Strength → Sparse infill pattern → Truss Wall`**. Generates a boolean-unioned 2D truss rib network with **true continuous multi-loop perimeter walls** around every rib and void pocket—eliminating crossing-extrusion nozzle collisions while delivering CAD-cutout structural stiffness.

| UI Label | Config Key | Default | Range |
|---|---|---|---|
| **Truss wall loops** | `truss_infill_wall_loops` | `2` | `1 – 6` |
| **Truss rib angle** | `truss_infill_angle` | `45°` | `15 – 75°` |
| **Truss cell size** | `truss_infill_cell_size` | `0` (auto) | `0 – 100 mm` |
| **Truss horizontal chord ties** | `truss_infill_chord_ties` | `true` | Boolean |
| **Truss internal boundary wall** | `truss_infill_boundary_wall` | `true` | Boolean |
| **Truss 3D Z-climbing shift** | `truss_infill_z_shift` | `true` | Boolean |

#### Vertical-Stability Buttress Supports (Placed Vertical Support Tool)
Braces tall, thin, or high-aspect-ratio walls and columns even when the model has **zero overhangs** and **Enable support** is off. Instead of an automatic heuristic, you place exact vertical buttress columns directly on model walls using the dedicated **Vertical support** toolbar tool (right next to Support Painting, shortcut **`J`**):

- **Place:** Hover any vertical or sloped wall (including rotated, flipped, mirrored, or scaled parts) to preview the live vertical guide and multi-slice tapered buttress ghost. **Single left-click** places a buttress grounded to the build plate (or lowest surface below) up to the clicked Z (or the configured **Auto height ratio**). **Left-click & drag vertically** sets an exact `[z_bottom, z_top]` span while automatically keeping the bottom grounded and maintaining a continuous outer column across stepped overhangs.
- **Edit:** Click any placed line to select it, drag its top/bottom handles to adjust Z bounds, drag its stem to slide along the wall perimeter, or **right-click** (or press `Delete`/`Backspace`) to remove it. Enable **Mirror opposing side** in the gizmo panel to automatically place a balanced pair on the opposite wall.
- **Settings (`Support → Vertical support`):** Always visible in both Global and Per-Object views; automatically greyed out until at least one vertical buttress line is placed. All settings and placed lines round-trip in `.3mf` project files (legacy `.3mf` files with `support_vertical_stability = true` show a one-time migration notice and emit zero automatic buttresses).

| UI Label | Config Key | Default | Range / Purpose |
|---|---|---|---|
| **Buttress base width** | `support_stability_buttress_width` | `8.0 mm` | `0.4 – 200 mm` — Outward column reach at the bottom (`z_bottom`). |
| **Buttress top width** | `support_stability_top_width` | `0.0 mm` | `0 – 100 mm` — Outward column reach at `z_top` (`0` tapers to `min_reach`). |
| **Buttress taper** | `support_stability_taper` | `Linear` | `Linear` or `EaseOut` (quadratic) taper profile along Z. |
| **Auto height ratio** | `support_stability_height_ratio` | `60%` | `5 – 100%` — Default column height fraction when **Auto height ratio** is enabled in the gizmo. |
| **Buttress top extension** | `support_stability_extend` | `0.0 mm` | `0 – 50 mm` — Extra vertical extension above `z_top`. |
| **Buttress thickness** | `support_stability_thickness` | `1.6 mm` | `0.4 – 30 mm` — Lateral fin thickness perpendicular to the wall normal. |
| **Buttress standoff** | `support_stability_standoff` | `0.0 mm` | `0 – 20 mm` — Main column XY clearance from the wall (`0` = inherit `support_object_xy_distance`). |
| **Buttress wall inset** | `support_stability_inset` | `0.5 mm` | `0 – 10 mm` — Inward fin overlap before standoff trimming. |
| **Buttress minimum reach** | `support_stability_min_reach` | `1.2 mm` | `0.4 – 20 mm` — Minimum outward reach floor near the top of the fin. |
| **Base adhesion flare** | `support_stability_base_boost` | `35%` | `0 – 200%` — Extra bed-adhesion width flare at the bottom of the column. |
| **Base flare height** | `support_stability_base_boost_height` | `15%` | `0 – 50%` — Bottom fraction of column height over which the flare ramps down. |
| **Connector lines** | `support_stability_connector_lines` | `1` | `0 – 3` — Number of parallel breakaway connector lines bridging column to wall (`0` = none). |
| **Connector spacing** | `support_stability_connector_spacing` | `1.5 mm` | `0.2 – 20 mm` — Center-to-center lateral spacing between parallel connectors. |
| **Connector width** | `support_stability_connector_width` | `0.0 mm` | `0 – 10 mm` — Extrusion width of each connector (`0` = `support_line_width`). |
| **Connector wall gap** | `support_stability_connector_gap` | `0.0 mm` | `0 – 2 mm` — XY clearance to model wall (`0.0` = literal zero-gap contact, applied after normal XY-gap trimming). |
| **Connector layer interval** | `support_stability_connector_interval` | `1` | `1 – 50` layers — Emits connectors every `N` layers. |

---

### 15. Multi-Wall & Solid Continuous Fermat-Helix Spiral Vase Mode

**Problem solved:** Standard Spiral Vase mode is limited to a single fragile wall. OrcaSlicer Godmode introduces continuous Fermat-helical multi-wall and full solid-to-center spiralization with **zero vertical seams, zero retractions, zero wall-crossing collisions, exact `1.0 × layer_height` Z climb on every wall, and brick-layer vertical staggering**.

| UI Label | UI Path | Config Key | Default | Range |
|---|---|---|---|---|
| **Spiral vase wall count** | `Others → Special mode` | `spiral_mode_walls` | `1` (stock) | `1 – 100` |
| **Solid spiral to center** | `Others → Special mode` | `spiral_mode_solid` | `false` | Boolean (spirals to center, ignoring wall cap) |
| **Spiral wall transition length** | `Others → Special mode` | `spiral_mode_blend_length` | `4.0 mm` | `0.5 – 20.0 mm` (tangent cosine S-curve blend) |

**How it works:** Traverses concentric walls in Fermat order (`0, 2, 4, …, 5, 3, 1 → next layer 0`) using a deterministic ray anchor from the object's XY center so `W_0` phase never jumps between layers. Automatically falls back to standard single-wall vase mode on layers where fewer than 2 continuous single-loop rings fit. Whenever `spiral_mode` is active (global, plate, or per-object), incompatible wall/infill/top/support overrides are normalized automatically (`spiral_mode` wins), stale `skirt_height` values with `skirt_loops = 0` do not block spiralization, and if any layer still cannot be spiraled (for example due to draft shield, multi-island geometry, or tall brim bonding height), OrcaSlicer emits an explicit slicing warning naming the exact cause instead of silently outputting flat layers.  
*(Full design doc: [`docs/HLSD/spiral-fermat-vase.md`](HLSD/spiral-fermat-vase.md))*

---

## Part IV — Rafts, Supports & Travel Physics

### 16. Engineered Anti-Warp Rafts

Replaces brittle rectangular raster rafts with stress-relieved, easy-release CAD-grade raft structures under **`Support → Raft`**:

| Group | UI Label | Config Key | Default | Options / Range |
|---|---|---|---|---|
| **Footprint** | `Raft corner rounding radius` | `raft_corner_radius` | `0 mm` | `0 – 50 mm` (`jtRound`) |
| **Footprint** | `Circular raft footprint` | `raft_circular` | `false` | Minimum enclosing circle (Welzl MEC) |
| **Layer-1 Relief** | `Raft first-layer stress relief` | `raft_first_layer_relief` | `none` | `none`, `center_hollow`, `cross_x`, `center_and_cross` |
| **Layer-1 Relief** | `Raft relief rim margin` | `raft_first_layer_relief_margin` | `4.0 mm` | Rim border width on layer 1 |
| **Layer-1 Relief** | `Raft relief slot width` | `raft_first_layer_relief_slot_width` | `1.2 mm` | Thermal expansion slot width |
| **Contact Layer** | `Raft contact style` | `raft_contact_style` | `standard` | `standard`, `breakaway_struts`, `velcro_rows` |
| **Contact Layer** | `Raft strut / strip width` | `raft_strut_width` | `1.0 mm` | Width of breakaway ties / strips |
| **Contact Layer** | `Raft strut / strip spacing` | `raft_strut_spacing` | `4.0 mm` | Center-to-center spacing |

**Recipe for ABS / ASA warping parts:** Enable `Circular raft footprint` (or `Raft corner rounding radius = 8 mm`), set `Raft first-layer stress relief = center_and_cross`, and use `Raft contact style = breakaway_struts` for effortless peeling.

---

### 17. Combine Overlapping Supports Between Objects

| UI Label | UI Path | Config Key | Default |
|---|---|---|---|
| **Combine overlapping supports** | `Support → Support` | `combine_overlapping_supports` | `true` |

**What it does:** When closely packed `By layer` objects generate overlapping support trees or normal supports on the same Z band, Godmode merges and deduplicates the shared support footprint instead of double-extruding and throwing G-code conflict errors—while giving support interfaces priority over support bases and keeping real model collision checks intact.

---

### 18. Dedicated Support Process Preset & Decoupled Support Dynamics

**Problem solved:** Slow, high-quality model profiles (low acceleration, conservative filament max volumetric speed, minimum layer time cooling slowdowns) needlessly slow down disposable support towers.

| UI Label | UI Path | Config Key | Default | Scope |
|---|---|---|---|---|
| **Support acceleration** | `Speed → Acceleration` | `support_acceleration` | `0` (inherit) | Support base & transition |
| **Support interface acceleration** | `Speed → Acceleration` | `support_interface_acceleration` | `0` (inherit) | Support interface |
| **Support jerk** | `Speed → Jerk` | `support_jerk` | `0` (inherit) | Base, transition & interface |
| **Support max volumetric speed** | `Support → Support` | `support_max_volumetric_speed` | `0` (filament) | Overrides conservative filament MVS on support base/transition |
| **Don't slow down supports for layer cooling** | `Support → Support` | `dont_slow_down_support` | `false` | Exempts support base/transition from min-layer-time throttling |
| **Support process preset** + **Scope** | `Support → Support process preset` | `support_process_preset` / `support_process_preset_scope` | `""` / `Speeds & Dynamics only` | Non-destructive slice-time overlay from any Process preset (global or per-object), with collapsible **Effective support values** (`Global \| Preset \| Effective \| Source`) proof table and G-code header audit comments |

**Precedence & resilience:** Explicit per-object overrides beat the Support process preset overlay, which beats global print settings (`Object > Support Preset > Global`), while your active Process preset values are never overwritten. Presets from another printer profile still load and apply cleanly at slice time (labeled `(incompatible printer)` in the picker); missing presets log a warning and fall back to global support settings without clearing the saved reference.

*(Full design doc: [`docs/HLSD/support-process-override.md`](HLSD/support-process-override.md))*

---

### 19. Physics-Aware Travel Optimization Suite

Upgrades path chaining, cross-layer island ordering, and wall-avoidance detours using real trapezoidal acceleration kinematics and retraction cost modeling:

| UI Label | UI Path | Config Key | Default | Options / Range |
|---|---|---|---|---|
| **Travel path optimization** | `Speed → Travel speed` | `travel_opt_mode` | `Distance` | `Distance` (stock), `Time and Retraction` |
| **Retraction travel penalty** | `Speed → Travel speed` | `travel_opt_retract_penalty` | `40.0 mm` | `0 – 500 mm eq.` |
| **Cross-layer island order** | `Speed → Travel speed` | `travel_opt_layer_continuity` | `Fixed` | `Fixed` (stock), `Nearest start`, `Alternating` |
| **Simplify wall-avoidance detours** | `Quality → Walls and surfaces` | `travel_opt_shortcut_detours` | `false` | Visibility string-pulling on `Avoid crossing wall` detours |

**Recommended fast-plate preset:** `Travel path optimization = Time and Retraction`, `Cross-layer island order = Nearest start`, `Simplify wall-avoidance detours = true`.  
*(Full design doc: [`docs/HLSD/travel-optimization.md`](HLSD/travel-optimization.md))*

---

## Part V — Calibration Studios, Bambu Lab A1 Tools, Costing & Viewport UX

### 20. Bambu Lab A1 Start Sequence Studio & Full 3D Bedslinger Simulator

**Entry points:**
- Top menu: **Calibration → Start Sequence Studio & 3D Simulator**
- **Printer** sidebar titlebar: 1-click icon button
- **Printer Settings → Machine G-code → Machine start G-code → Sequence Studio & 3D Sim…**
- **SpeedDial:** `open_start_sequence_studio`

**What's included (100% offline, zero external CDNs):**
- **5 Authentic Stock-Derived Bambu Lab A1 Presets:** `Stock Bambu A1`, `Fast Start`, `Fast + Fresh Mesh`, `Silent / Night`, and `Minimal Re-Print` — all preserving official `M211` soft endstops, full AMS Lite `M620`/`M621`/`T[...]` handshakes, firmware protocols (`G392`, `M9833.2`, `M982.2`, `M975`, `G29.4`), exact A1 hardware coordinates (wiper, rear steel scrub tab, silicone brush, off-bed front prime line), Textured PEI offset, and all 3 slicer flags.
- **Full 3D WebGL2 Bedslinger Simulator:** Real bedslinger kinematics (plate moves in Y, carriage/gantry frame-anchored in X/Z), growing/dropping purge poop blob, cutter lever actuation glow, nozzle thermal glow, G29 probe taps, M970/M974 vibration shake, 5 camera views (including Follow Nozzle), and dual-curve Thermal & Z-Height timeline graph.
- **Bidirectional Visual Stage Editor:** Lossless enable/disable (`; [STUDIO_DISABLED]`), drag-and-drop stage reorder, live OrcaSlicer `[placeholder]` / `{if ...}` resolution via `PlaceholderParser::process()`, and Raw/Resolved G-code preview.
- **Hardware-Aware Safety Linter:** Flags out-of-bounds moves, missing `M211` soft endstop unlocks, unhomed low-Z moves, cold extrusion, wiper overspeed (`> F6000`), hot bed probing, and placeholder syntax errors before writing back to `machine_start_gcode`.

---

### 21. Bayesian Parameter Studio (ARD GP + Contextual BO)

**Entry points:** Top menu **Calibration → Open Bayesian Parameter Studio** or SpeedDial `calib_top_surface_optimizer`. Runs modelessly beside the 3D plate using the hot-reloadable pure-JS `BayesianEngine` (`ARD Matérn-5/2 + Analytic LogEI`) for instant local optimization and cached heatmap rendering, paired with native C++ specimen spawning and preset writes.

#### 6 Built-In Calibration Templates
| Template | Tuned Parameters | Specimen Type | Special Capability |
|---|---|---|---|
| **Top Surface** | `top_surface_line_width`, `top_solid_infill_flow_ratio`, `top_surface_speed` | Flat Tile (`13`-tile Box-Behnken Round 1) | Backward compatible with existing saved sessions. |
| **Multi-Length Bridges** | `bridge_speed`, `bridge_flow`, `bridge_density`, `bridge_fan_speed` + context `bridge_span_mm` (`5, 15, 30, 50 mm`) | Multi-Span Bridge Comb **or Clone Selected Model** | **Contextual BO:** score each span per coupon, finalize/exclude solved spans via per-span checkboxes (`5 / 15 / 30 / 50 mm`) or an **Auto-finalize ≥** score threshold (default `9.0`) so later batches print shorter coupons and focus BO strictly on remaining tough spans while keeping full history for 1-click **Derive & Apply Short / Medium / Long Bridge Tiers** directly into Feature 13! Bridge batches auto-force per-object `wall_loops = 1`, both bridge-sliver thresholds `= 0`, supports off, and mirror `bridge_*` into Short/Medium/Long tier fields so every specimen gets independent teal Bridge fan/speed/flow/density. |
| **Seams & Scarf Joint** | `seam_gap`, `seam_slope_min_length`, `seam_slope_steps`, `outer_wall_speed` | Clone Selected Model or Flat Tile | Dial in clean seams and save directly onto the active filament preset for future refinement. |
| **Ironing** | `ironing_flow`, `ironing_speed`, `ironing_spacing` | Flat Tile | Rapid multi-factor ironing surface finish tuning. |
| **Overhangs** | `overhang_3_4_speed`, `overhang_4_4_speed`, `overhang_fan_speed` | Flat Tile or Clone Selected Model | Tune overhang speeds & cooling directly on your actual part. |
| **Custom (Any Parameter)** | Pick any **1–8** `PrintConfig` process, object, or filament keys (Continuous, Integer, or Categorical) | Flat Tile, Bridge Comb, or **Clone Selected Model** | Universal Bayesian tuning for literally any parameter combination in OrcaSlicer. |

**How the ARD Matérn-5/2 LogEI engine works:**
1. **Dimension-Adaptive DoE:** Generates a stratified grid (`D=1`), Central Composite Design (`D=2`), Box-Behnken (`D=3`), or deterministic Joe-Kuo Sobol sequence (`D >= 4`) for Round 1 and spawns labeled specimens with per-object overrides on the active plate.
2. **ARD Matérn-5/2 Gaussian Process:** Fits per-parameter relevance length scales, outputscale, and observation noise via MAP log marginal likelihood with Hvarfner/BoTorch-calibrated priors (keeping small human-scored plates crisp instead of flattening peaks into noise), Cholesky jitter stabilization, and instant cached-model 3D Cube / 2D contour slices.
3. **Analytic `LogEI`, Kriging Believer Batching & Auto-Expanding Bounds:** Uses numerically stable 3-branch Analytic `LogEI` (never vanishing in negative-`z` tails), winner- and GP-peak-seeded multi-start coordinate + diagonal refinement, noisy-BO plug-in posterior mean incumbents (`mu*` / per-context `mu*_c`), pure exploitation (`xi = 0.0`) on Slot 0 with gentle exploration ramping (`xi ∈ [0.0, 0.12]`), tight historical dedup (`0.05` RMS) decoupled from intra-batch spacing (`0.16` RMS, down-weighting 2-level toggles) so parallel batches walk smoothly along winning ridges instead of getting exiled to hypercube corners; treats your initial min/max bounds as a baseline that expands by `+25%` strictly on measured edge evidence.
4. **Per-Filament × Process / Layer-Height Calibration Value Sets:** Automatically tracks OrcaSlicer's active filament, active process, `layer_height`, and `nozzle_diameter`. Save, load, or delete named calibration sets directly baked into your User filament preset (`filament_bayesian_sets`) with all prior measurements intact as a refinement baseline; sets calibrated on a different process or layer height are flagged (`Diff process` or `Invalid · LH mismatch`) with one-click **Refine for `<LH>`mm**.
5. **Batch / Specimen Set Deletion & Full Undo / Redo:** Remove an entire printed batch set in one click via the **Batch sets** bar (`B1`, `B2`, … `×`) or remove individual specimen rows (`×`) without resetting prior batches. Every edit — scoring, batch/specimen/saved-set deletion, bound/parameter changes, BO suggestions, and resets — is reversible via **Undo / Redo** buttons or `Ctrl+Z` / `Ctrl+Y` (`Ctrl+Shift+Z`).  
*(Beginner walkthrough & troubleshooting guide: [`docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md`](BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md) · Full design doc: [`docs/HLSD/bayesian-optimizer.md`](HLSD/bayesian-optimizer.md))*

---

### 22. Bambu Lab A1 / A1 Mini Offline HMS Error Code Catalog

- Bundles **5,233 verified HMS codes** and **1,089 `device_error` codes** locally in `resources/hms/` (`hms_en_039.json`, `hms_en_030.json`, `hms_action_039.json`, `hms_action_030.json`) for serial prefixes `"039"` (A1) and `"030"` (A1 Mini).
- Resolves error messages instantaneously in **LAN-only / offline** environments without cloud sync, normalizes hex codes, cross-falls back to `"039"`, and decodes unknown Bambu HMS / `print_error` hex payloads into human-readable module/subsystem/severity descriptions instead of `"Unknown error."`.

---

### 23. Currency-Aware Cost Estimation, Printer Power Cost & Customer's Order View

Turn your G-code Preview into a complete quoting & job-costing dashboard without ever invalidating sliced G-code:
- **Filament Settings → Notes → Filament Cost:** `filament_cost` + `filament_cost_currency` (`USD`, `EUR`, `PHP`, `GBP`, `JPY`, `CAD`, `AUD`, `CNY`, `CHF`, `KRW`, `INR`, `SGD`, `MYR`, `THB`, `BRL`, `MXN`, or any custom currency code).
- **Printer Settings → Notes → Electricity & Consumption Cost:** `printer_power_consumption` (Watts), `printer_electricity_cost` (per kWh), `printer_cost_currency`.
- **Preferences → Cost Estimation:** Configure default currency, markup `%`, fixed fee, hourly machine/wear rate, failure buffer `%`, and exact per-row visibility for both standard preview summaries (`Summary`, `Line Type`, `All Plates`) and the dedicated **`Customer's Order`** view.
- **Preview Color Scheme → `Customer's Order`:** Displays a clean, client-ready price breakdown with **1-click Copy Quote** (to clipboard) and **Customize…** shortcut. Unicode currency symbols (`₱`, `€`, `₩`, `₹`, `฿`) are bundled directly in the always-on ImGui font atlas so every currency renders cleanly under all UI languages.

---

### 24. Customizable 3D Viewport Navigation, Pivot Policies & CAD Presets

Configure under **`Preferences → Control → Camera`** (applies across Prepare, Preview, and Assemble canvases):
- **Built-in CAD Presets:** `OrcaSlicer Default`, `SketchUp`, `Fusion 360`, `Blender`, `SolidWorks`, `Tinkercad`, and `Custom` (with inline **Reset Preset**).
- **Modifier & Chord Binding Resolver:** Bind `Left`, `Middle`, `Right`, and chorded `Left+Middle` with `Shift` / `Ctrl(Cmd)` / `Alt` to `None`, `Pan`, `Orbit`, `ZoomDolly`, or `BoxSelect`—supporting seamless mid-drag transitions (e.g., SketchUp `MMB` orbit → `Shift+MMB` pan) and configurable `Middle Double-Click` actions.
- **Orbit Modes & Pivot Policies:** Choose `Constrained (Turntable Z-up)` or `Free (Trackball)`, optional below-bed orbiting, 5 orbit pivot policies (`Selection / Plate`, `Cursor Surface Hit`, `Viewport Center Hit`, `Active Plate Center`, `Camera Target`) with an optional screen-size-invariant 3D crosshair pivot indicator in both Prepare and Preview, 3 zoom target modes, independent speed multipliers (`0.1–5.0`), and 6 axis/wheel inversion flags. Navigation raycasts (orbit pivot, zoom anchor, perspective pan depth) automatically ignore modifiers, negative parts, support blockers/enforcers, live-preview overlays, wipe towers, and SLA supports so pivots stick to printable model geometry and the bed while keeping modifiers clickable.
- **Preview Sliced-Toolpath Cursor Pivot & No Snap-Back:** In **Preview**, cursor-pivot orbiting, cursor-anchored wheel zoom, and perspective pan depth pick directly against currently visible `libvgcode` extrusion segments (respecting the active layer/move sliders, legend role/travel visibility, and section-view clipping plane) via a lazy spatial index, falling back to printable shells and the layer-clamped G-code bounds. After any cursor-pivot orbit, the camera synchronizes its internal target and depth onto the forward view ray (preserving perspective FOV) and suppresses spurious automatic recenter requests on background reslices or reloads when you are zoomed in, preventing unexpected snap-back to the plate center.  
*(Full design docs: [`docs/HLSD/camera-controls.md`](HLSD/camera-controls.md), [`docs/HLSD/camera-navigation.md`](HLSD/camera-navigation.md))*

---

### 25. Add/Remove Filament Dialog Fast Load & Responsive Cancellation

Eliminates unnecessary full-disk vendor rescans when opening **Add/Remove Filaments** once `OrcaFilamentLibrary` is already loaded in memory, and checks cancellation tokens immediately across every loading loop so cancelling or closing the dialog never stalls the UI thread.

---

### 26. Cross-Object Modifier Drag-Copy in Objects List

In the **Objects** sidebar tree, drag any **Parameter Modifier**, **Negative Part**, **Support Blocker**, or **Support Enforcer** from one object onto a **different object** (or any child node under it, or onto a **Plate** node) to **copy** that modifier without removing it from the source object:
- Preserves mesh geometry, volume type, all setting overrides, and emboss/SVG metadata; automatically remaps the offset into the destination object's coordinate space and disambiguates duplicate names with `" - copy"`.
- Dragging within the same object retains standard volume reordering; full Undo/Redo (`Ctrl+Z`) supported.

---

### 27. Plate-Level Modifiers, Height Ranges & Full Process Overrides

Treat any build plate in the **Objects** list as an assembly-like host for plate-wide settings and modifiers that apply dynamically to **all objects on that plate** (objects on other plates are unaffected, and per-object overrides still win on conflict):
- **Full Process Overrides on the Plate:** Selecting a plate opens **Plate Settings** plus `Frequent`, `Quality`, `Strength`, `Speed`, `Support`, and `Others` tabs (`PrintObjectConfig` + `PrintRegionConfig` + Godmode options).
- **Plate Modifiers & Height Ranges:** Right-click a plate in the Objects list (or right-click empty space on the 3D build plate) → **Add Modifier**, **Add Negative Part**, **Add Support Blocker**, **Add Support Enforcer** (`Load...` or primitive shapes), or **Height Range Modifier** (or drag-copy an existing modifier from an object onto the plate).
- **3D Preview, Transform & Persistence:** Plate modifiers render translucently in the 3D viewport (highlighted when selected), move automatically with the plate origin, can be positioned/resized/rotated via **Right-click → Transform Plate Modifier…**, and round-trip cleanly through Undo/Redo and `.3mf` project files (`Metadata/plate_<N>_host.xml` + STL meshes; empty plate hosts write nothing extra).  
*(Full design doc: [`docs/HLSD/plate-modifiers.md`](HLSD/plate-modifiers.md))*

---

### 28. Preserve Per-Object Overrides on Assemble

When combining multiple objects with **Assemble** (`Merge to assembly`), each source object's per-object **`PrintRegionConfig`** overrides (walls, infill, speeds, line widths, extruder, etc.) are automatically baked onto its respective `MODEL_PART` volumes inside the assembly—so Object A's `3 walls` and Object B's `6 walls` remain intact instead of being silently overwritten by first-object-wins merging:
- Existing modifiers, negative parts, and support volumes from every source object retain their full configs.
- Object-only (`PrintObjectConfig`) keys prefer non-default values (first selected object wins on disagreement), overlapping height ranges merge non-conflicting keys, and any dropped conflicts are reported via a clear warning notification.
- Full Undo/Redo (`Ctrl+Z`) restores the original separate objects and configs.

---

### 29. Always Print Bridges Together (`bridge_print_together`)

**Problem solved:** On layers containing multiple infill patches, stepped length-tiered bridges, or split bridge surfaces, the default infill path planner can leave a bridge half-finished to print nearby sparse or solid infill before returning—causing uneven cooling, droop seams, and extra mid-bridge retractions.

| UI Label | UI Path | Config Key | Default | Scope |
|---|---|---|---|---|
| **Always print bridges together** | `Quality → Bridging` | `bridge_print_together` | `false` | Global, Plate, Object, Modifier, Height Range |

**How it works:**
- Solid pillar perimeter walls print first for reliable anchoring, while bridge-adjacent overhang perimeter edge walls are detached per span and absorbed into their matching bridge span via `build_welded_bridge_ribbon()`.
- Detached outer bridge edges are promoted to the adjacent end strand's full bridge settings (`;TYPE:Bridge` — speed, flow, fan speed, acceleration, width, height, and discrete or continuous length-interpolated bridge overrides), tucked strictly to the exact local bridge pitch (`min(0.92 * local_pitch, 0.80 * local_width)`) against the adjacent bridge strand with zero air gap and zero squeezing, supplemented with additional full welded strands at exact pitch whenever they still fit inside the original outer perimeter boundary (maximizing integer bridge line count while leaving any sub-pitch remainder cleanly on the outside), and extended onto the solid pillars within the layer's interior contour.
- Connected bridge strands (`Bridge` and `Internal Bridge`) together with both tucked outer edges print as one uninterrupted, monotonic cross-bridge serpentine ribbon (outer edge → bridge mat → far outer edge, parity-aligned with zero cross-span jumps and no outer walls printed last), even when a single bridge spans multiple tiers under `enable_length_tiered_bridges`.
- Unnecessary retractions and Z-hops between adjacent strands of the same welded bridge ribbon are suppressed while standard retractions are preserved when entering or leaving a bridge island.
- Preserves sparse-before-bridge ordering and produces byte-identical G-code when disabled.  
*(Full design doc: [`docs/HLSD/bridge-ordering.md`](HLSD/bridge-ordering.md))*

---

### 30. Configurable Support & Tree-Support Parameters (`Advanced support tuning`)

**Problem solved:** Normal and tree support generators previously hardcoded key parameters such as dense base-foot thickness, secondary-axis grid spacing, tree branch split timing, interface smoothing, overhang XY clearances, minimum areas, and relaxation smoothing—forcing compromises on tricky overhangs or tall slender trees.

#### Settings (`Support → Advanced support tuning`, `comAdvanced`; also available per-object & per-plate)
| UI Label | Config Key | Stock Default | Range | Purpose |
|---|---|---|---|---|
| **Support base foot thickness** | `support_base_thickness` | `0.0 mm` | `0 – 20 mm` | Solid/dense base-foot height at the build plate for normal supports (dense bottom layers) and tree supports (trunk foot flare + dense base). |
| **Base pattern spacing (Y axis)** | `support_base_xy_spacing_y` | `0.0 mm` | `0 – 50 mm` | Optional secondary-axis spacing for normal `Rectilinear Grid` supports (`0` = match primary spacing). |
| **Tree branch split ratio** | `tree_support_branch_split_ratio` | `100%` | `10 – 300%` | Controls branch split height across Organic and Classic/Slim/Strong/Hybrid trees (`<100%` splits lower with taller individual branches; `>100%` stays trunked higher). |
| **Support XY distance at overhangs** | `support_xy_distance_overhang` | `0.0 mm` (auto) | `0 – 20 mm` | Minimum XY clearance from overhangs (`0` = stock `min(xy, 0.5 * outer_wall_width)`). |
| **Interface clipping step height** | `support_interface_skip_height` | `0.3 mm` | `0 – 5 mm` | Vertical sampling step when clipping interface layers against the model. |
| **Minimum support roof area** | `support_min_roof_area` | `1.0 mm²` | `0 – 1000 mm²` | Minimum polygon area for top support roof islands. |
| **Minimum support area** | `support_min_area` | `0.0 mm²` | `0 – 1000 mm²` | Filters out support islands smaller than this area (`0` = disabled). |
| **Bottom interface horizontal offset** | `support_bottom_offset` | `0.0 mm` | `-10 – 20 mm` | Horizontal expansion/contraction applied to bottom support interface floors. |
| **Support interface smoothing** | `support_interface_smoothing` | `100%` | `0 – 300%` | Scales interface closing/outward smoothing relative to `1.5 × spacing` (`0%` disables smoothing to preserve sharp corners). |
| **Tree collision avoidance extra gap** | `tree_support_collision_extra_gap` | `0.1 mm` | `0 – 5 mm` | Extra clearance added when nudging organic tree branches away from model collisions. |
| **Tree branch smoothing factor** | `tree_support_smoothing_factor` | `50%` | `0 – 100%` | Laplacian smoothing blend weight per relaxation iteration for organic tree branches. |
| **Tree trunk build-plate diameter** | `tree_support_bp_diameter` | `7.5 mm` | `0 – 50 mm` | Target build-plate flare diameter for organic tree trunks. |
| **Tree min branch height on model** | `tree_support_min_height_to_model` | `1.0 mm` | `0 – 20 mm` | Minimum height for an organic tree branch resting on the model. |
| **Tree max diameter increase on model** | `tree_support_max_diameter_increase_to_model` | `1.0 mm` | `0 – 20 mm` | Maximum diameter growth allowed when merging build-plate branches into model-resting branches. |

**Backward compatibility:** Every setting defaults to its exact prior hardcoded constant, producing byte-identical support polygons and G-code when unchanged.  
*(Full audit & design doc: [`docs/HLSD/support-parameters.md`](HLSD/support-parameters.md))*

---

### 31. Bridge-Specific Support Settings (`support_bridge_*`)

**Problem solved:** Standard support settings force an all-or-nothing choice for bridges—either `Don't support bridges` leaves long spans completely unsupported, or enabling supports fills bridges with the exact same heavy pattern and interface density used for ordinary overhangs.

#### Settings (`Support → Bridge support`, `comAdvanced`; also available per-object & per-plate)
| UI Label | Config Key | Default | Range / Values | Purpose |
|---|---|---|---|---|
| **Bridge-specific support settings** | `support_bridge_override` | `false` | `bool` | Master toggle; completely inert (byte-identical G-code) when disabled. |
| **Bridge support pattern** | `support_bridge_pattern` | `Same as support` (`inherit`) | `Same as support`, `Rectilinear`, `Zig-zag / alternating`, `Rectilinear grid`, `Parallel lines` | Support base pattern used strictly beneath true two-sided bridges. |
| **Bridge support line spacing** | `support_bridge_line_spacing` | `0.0 mm` | `0 – 50 mm` | Gap between base support lines beneath bridges (`0` = inherit `support_base_pattern_spacing`). |
| **Bridge support zig-zag amplitude** | `support_bridge_zigzag_amplitude` | `0.0 mm` | `0 – 20 mm` | Lateral wave amplitude for the `Zig-zag / alternating` pattern (`0` = automatic default). |
| **Bridge support interface spacing** | `support_bridge_interface_spacing` | `-1.0 mm` | `-1 – 20 mm` | Gap between support interface lines beneath bridges (`-1` = inherit; `0` = solid interface). |
| **Bridge support rib spacing** | `support_bridge_rib_spacing` | `0.0 mm` | `0 – 100 mm` | Center-to-center spacing for periodic transverse support ribs across long bridges (`0` = disabled). |
| **Bridge support rib width** | `support_bridge_rib_width` | `0.0 mm` | `0 – 20 mm` | Width of each periodic bridge support rib (`0` = match `support_line_width`). |
| **Bridge rib minimum span** | `support_bridge_rib_min_span` | `15.0 mm` | `1 – 200 mm` | Minimum clear bridge span required before periodic ribs are added. |

**How it works:**
- **Periodic ribs with `Don't support bridges`:** Enable both `Don't support bridges` (`bridge_no_support`) and `Bridge-specific support settings` with `Bridge support rib spacing > 0`. Short bridges (`< Bridge rib minimum span`) remain completely unsupported, while long bridges receive evenly spaced vertical support ribs perpendicular to the bridge span direction (complete with top interface layers).
- **Non-bridge isolation & seam integrity:** Only true two-sided bridges (anchored at both ends with open mid-span) receive bridge overrides; single-sided cantilevers and non-bridge overhangs keep standard support patterns and spacing unchanged, with zero gap and zero overlapping extrusions across the zone boundary.
- **Full persistence:** All 8 keys round-trip cleanly in `.3mf` project files at both project and per-object scope.  
*(Full design doc: [`docs/HLSD/bridge-support.md`](HLSD/bridge-support.md))*

---

### 32. Live Rough Preview in Prepare (Supports, Brim/Raft, Infill)

**Problem solved:** Iterating on support angles, bridge ribs, vertical buttresses, brims, rafts, or infill patterns normally requires waiting for a full slice every time you tweak a value. Live Rough Preview overlays instant semi-transparent rough previews directly on the **Prepare** build plate without running a full slice or disturbing your existing sliced `Print` state.

#### How to enable (off by default)
- Click the **Live rough preview** button (eye-over-layers icon) in the Prepare top toolbar to open the dropdown menu, or enable **Preferences → Slicing → Live rough preview in Prepare**.
- Toggle individual tiers independently (**Supports**, **Brim & Raft**, **Infill slice**) and drag the compact **Z cutaway slider** in the dropdown or bottom-left `"Live preview (rough — not sliced)"` HUD to inspect internal infill at any height.

#### AppConfig Settings (GUI-only — no `.3mf` changes)
| Setting | AppConfig Key | Default | Purpose |
|---|---|---|---|
| **Live rough preview in Prepare** | `live_preview_enabled` | `false` | Master switch; when off, zero background threads or overlays run. |
| **Supports tier** | `live_preview_supports` | `true` | Shows color-coded overlays for base support (green), interface layers (gold), and S5 vertical buttresses (cyan), with pickable 3D support islands. |
| **Brim & Raft tier** | `live_preview_brim_raft` | `true` | Fast bottom-layers-only brim (including multi-layer height & Square/Sloped bonding collars) and raft footprint preview. |
| **Infill slice tier (rough)** | `live_preview_infill` | `true` | Single-Z translucent cutaway plane with glowing 3D lines generated by the real infill pattern. |
| **Debounce delay** | `live_preview_debounce_ms` | `250 ms` | Groups rapid slider/field edits before regenerating; cancels any in-flight scratch preview immediately. |
| **Large-plate object limit** | `live_preview_max_objects` | `3` | Plates with more than 3 objects automatically preview only the selected object(s). |
| **Soft time budget** | `live_preview_max_ms` | `1500 ms` | If a tier exceeds `2×` budget twice in a row, it auto-pauses with a toast and can be resumed from the toolbar dropdown. |

*(Full design doc: [`docs/HLSD/live-preview.md`](HLSD/live-preview.md))*

---

### 33. Per-Support-Island Settings Entities (Fill/Extrusion & Preset Overrides)

**Problem solved:** Complex parts often have fragile thin overhangs and heavy structural overhangs on the exact same model. Previously, changing support density, pattern, interface spacing, or speed affected every support on the entire object.

#### How to use
1. Enable **Live rough preview** (Supports tier) in the **Prepare** toolbar.
2. **Right-click** any translucent support island on the 3D build plate (or **`Ctrl + left-click`** multiple islands on the same object first, then right-click) and choose **`Support island settings...`**.
3. A renameable child item (e.g., `Support Island 1`) appears under the parent object in the **Objects** list, and its dedicated settings tab opens automatically.
4. Override any fill/extrusion parameter (base/interface pattern & spacing, bridge-support fill settings, support/interface speeds, acceleration, jerk, line width, flow, MVS, cooling bypass) or assign a non-destructive **Support Process Preset**—strictly scoped to the selected island(s) with precedence **`Island > Island Preset > Object > Global`**.
5. Right-click additional islands anytime to **`Add to existing support island...`**, **`Edit support island settings`**, or **`Remove island from group`**.

#### Highlights & Safety
- **Visual feedback:** Overridden islands render with a subtle amber tint; Ctrl-selected or active Object-List override islands highlight in cyan.
- **Orphan protection:** If you rotate or edit the model so a previously configured support island moves or disappears, your override is **never deleted silently**—it stays in the Objects list dimmed with a warning icon and tooltip `"No support island found at this location"`.
- **Full persistence & backward compatibility:** Saved cleanly in `.3mf` (`Metadata/support_island_overrides.config`), Undo/Redo, and object copies. When no island overrides are configured, slicing produces byte-identical G-code.

*(Full design doc: [`docs/HLSD/support-island-overrides.md`](HLSD/support-island-overrides.md))*

---

### 34. Per-Island Support Type & Geometry Overrides (Mixed Normal + Tree Zones)

**Problem solved:** Sometimes one overhang on a model needs snug rectilinear support with a tight `0.1 mm` Z-gap and 3 interface layers, while a tall delicate spire on the *same* model needs Organic Tree supports or `On build plate only`. Previously, support type, style, Z-gaps, and interface counts could only be set once per entire object.

#### How to use
1. Select any **Support Island** child entity in the **Objects** list (created via Live Rough Preview right-click or `Ctrl + click`, see #33).
2. In its settings tab, change any **support type or geometry setting**—including:
   - **`Support type`** (`normal(auto)`, `tree(auto)`, `normal(manual)`, `tree(manual)`) & **`Support style`** (`Grid`, `Snug`, `Organic`, `Tree Slim`, `Tree Strong`, `Tree Hybrid`)
   - **`Top Z distance`**, **`Bottom Z distance`**, **`Top interface layers`**, **`Bottom interface layers`**, **`On build plate only`**, **`Threshold angle`**, **`Object XY distance`**
   - **All `tree_support_*` branch/trunk/collision parameters** (automatically unlocked whenever the island selects a Tree type, even if the parent object is Normal)
   - **Bridge-support rib spacing/width/minimum span** (`support_bridge_rib_*`)
3. Slice normally (or watch Live Rough Preview update immediately in Prepare!). Only the 5 **Raft** keys (`raft_*`) remain disabled per island because a raft lifts the entire object Z frame.

#### Collision-Free Multi-Zone Engine
- **Zero overhead fast path:** If no island changes a geometry key (fill/speed overrides only or no overrides), the slicer runs a single pass with byte-identical output.
- **Partitioned zones & collision-free merge:** Each geometry-overridden island runs its own isolated support generator pass (`TreeSupport` / `TreeSupport3D` or `PrintObjectSupportMaterial`) on its partitioned overhang zone, then merges all zones into strictly Z-ascending layers with automatic XY overlap clipping (overridden islands take priority over default Zone 0; support interfaces always take priority over support bases) and shared-raft deduplication.

*(Full design doc: [`docs/HLSD/support-island-geometry-zones.md`](HLSD/support-island-geometry-zones.md))*

---

### 35. Manual Support Painting: Underside/Face & Corner/Edge Selection

**Problem solved:** Freehand brushing precise support strips along sharp bottom edges, corners, or recessed flat ceilings takes tedious camera orbiting and steady dragging. Two new precision tools in the **Support Painting** gizmo let you hover and click once to enforce, block, or erase entire underside faces, edge chains, closed perimeter loops, or sharp corners—with live 3D hover previews and 100% `.3mf` backward compatibility.

#### New Tools in Support Painting (`GLGizmoFdmSupports`)
1. **Underside / Face Select**
   - Hover over any underside or planar face to see the exact patch highlighted live on the model, then **Left-click** to enforce, **Right-click** to block, or **`Shift + Click`** to erase.
   - **Controls:** `Coplanar angle` (`0°–90°`, default `15°`), `Undersides only` (default `on`), `Overhang angle` (`0°–89°`, synced with highlight angle), plus one-click **`Select all undersides`** and **`Select flat ceilings`** (`≤ 5°` horizontal undersides — Left-click enforces, Right-click blocks).
2. **Corner / Edge Select**
   - Hover near any sharp bottom rim, overhang crease, edge chain, or downward corner/tip to see a glowing **cyan** edge line (or **amber** closed loop while holding **`Alt`**) or a translucent **corner radius sphere** before clicking.
   - **Controls:** Mode selector (`Auto`, `Edges only`, `Corners only`), `Chain along smooth edges` (default `on`; hold **`Alt`** for full closed perimeter loop), `Overhang edges/corners only` (default `on` — automatically ignores top rims), `Crease angle` (`5°–120°`, default `35°`), `Edge strip width` (`0.2–10.0 mm`, default `1.2 mm`), and `Corner radius` (`0.3–10.0 mm`, default `1.5 mm`).
   - **Shortcuts:** `Left-click` enforce · `Right-click` block · `Shift + Left/Right-click` erase · `Alt + Click` closed loop · `Ctrl + Mouse wheel` adjust angle / width / radius.

*(Full design doc: [`docs/HLSD/manual-support-selection.md`](HLSD/manual-support-selection.md))*

---

### 36. Geometry-Aware Overhang Profiles: Straight, Convex & Concave (`enable_geometry_overhangs`)

**Problem solved:** Straight bridges, convex overhangs (like male external threads and outer bosses), and concave overhangs (like female internal threads, holes, and inside fillets) have opposite tension physics. On a convex screw, circumferential filament tension pulls the bead *into* the wall and clamps it down. On a concave inner thread, that same tension pulls the bead *into empty air* across the bore, causing bowstringing / straight chord shortcuts—made worse because stock OrcaSlicer feeds straight-bridge `bridge_flow` and `bridge_speed` directly into overhanging perimeters (`erOverhangPerimeter`) and ignores curvature sign.

#### How to use
1. Open **Quality → Overhangs** (global Process, per-object, per-plate, per-modifier, or height range) and check **`Enable geometry-aware overhangs`** (`enable_geometry_overhangs`).
2. Configure classification thresholds:
   - **`Geometry overhang threshold`** (`overhang_geometry_min_overhang`, default `25%`) — minimum unsupported percentage of line width to activate geometry profiles (`erOverhangPerimeter` always qualifies).
   - **`Curved overhang max radius`** (`overhang_geometry_max_radius`, default `25 mm`) — arcs with radius ≤ this value classify as **Convex** or **Concave**; straight edges and gentler arcs classify as **Straight**.
   - **`Force Inner/Outer on concave overhangs`** (`overhang_concave_inner_first`, default `on`) — automatically prints inner walls before outer walls on islands with concave overhangs (such as female threads) for a lateral weld anchor, while keeping convex male screws on your global wall order.
3. Tune independent profiles for each geometry:

| Geometry | Speed (`mm/s` or `%`, `0` = inherit) | Flow Ratio (`0` = inherit, decoupled from `bridge_flow`) | Acceleration (`mm/s²`, `0` = inherit) | Fan Speed (`-1` = inherit, `0–100%`) |
|---|---|---|---|---|
| **Straight** (`overhang_straight_*`) | Default `25 mm/s` | Default `1.00` | Default `0` | Default `-1` |
| **Convex** (`overhang_convex_*`) | Default `35 mm/s` | Default `1.00` | Default `0` | Default `-1` |
| **Concave** (`overhang_concave_*`) | Default `12 mm/s` | Default `1.05` (extra weld squish) | Default `0` | Default `-1` (try `50–75%` on PLA internal threads) |

#### Practical Tips for Internal Threads
- Because `overhang_<g>_flow` automatically un-applies `bridge_flow` on overhanging perimeters, you can keep aggressive low-flow straight-bridge settings from Bayesian calibration without starving curved overhangs.
- Changing any of the 12 per-geometry speed/flow/acceleration/fan parameters only invalidates G-code export (`psGCodeExport`), so reslicing to inspect speeds and fan commands in Preview is instantaneous.

*(Full design doc: [`docs/HLSD/geometry-overhangs.md`](HLSD/geometry-overhangs.md))*

---

### 37. Geometry-Aware Outer Wall Profiles: Straight, Convex & Concave (`enable_outer_wall_geometry`)

**Problem solved:** On helical internal threads and tight circular bores, every horizontal layer contains both an overhanging arc (slowed to e.g. `12 mm/s` by Feature #36) and a fully supported `0%`-overhang vertical arc. In standard slicing, the nozzle abruptly snaps from `12 → 200 mm/s` mid-circle the instant filament appears underneath, causing Pressure Advance / extruder lag and inward radial bowstringing even on `0%`-overhang walls.

#### How to use
1. Open **Quality → Walls and surfaces** (global Process, per-object, per-plate, per-modifier, or height range) and check **`Enable geometry-aware outer walls`** (`enable_outer_wall_geometry`).
2. Set **`Outer wall curve max radius`** (`outer_wall_geometry_max_radius`, default `25 mm`) to control which arc radii classify as **Convex** / **Concave** vs **Straight**.
3. Configure independent speed, flow, acceleration, and fan profiles for **Straight**, **Convex**, and **Concave** outer walls (`outer_wall_<g>_speed`, `outer_wall_<g>_flow`, `outer_wall_<g>_acceleration`, `outer_wall_<g>_fan_speed`; `0` / `-1` = inherit).
4. **Combined with Feature #36:** Overhanging concave arcs use the overhang profile (and the stricter speed/acceleration cap when both specify overrides), while the `0%`-overhang supported half of the same bore stays smoothly capped at your Concave outer-wall speed instead of jumping to full outer-wall speed.

*(Full design doc: [`docs/HLSD/geometry-overhangs.md`](HLSD/geometry-overhangs.md))*

---

### 38. Per-Plate & Persistent Per-Bed-Type Z-Offset, Bed Temperature Schedule & Custom Physical Plate Profiles

**Problem solved:** Swapping physical build sheets (Smooth High Temp PEI, Textured PEI, Cool Plate, SuperTack, or aftermarket BIQU CryoGrip Pro Glacier / Frostbite) shouldn't require re-entering `plate_z_offset` on every new project or every extra plate (`Plate 1 / 2 / 3`), cloning filament presets for lower bed temperatures, or hacking `{if curr_bed_type==...} G29.1 Z...` in `machine_start_gcode`.

#### Part A — Persistent Per-Bed-Type & Custom Physical Plate Profiles
1. Click the **edit (`✎`) button** right beside the main Prepare sidebar **`Bed type`** dropdown (or open **Printer Settings → Printable space → Bed plate Z-offset profiles → Configure…**).
2. Select any built-in Bed Type (or click **`+ Add Custom Plate...`** to add aftermarket sheets like **`CryoGrip Pro Glacier`** or **`CryoGrip Frostbite`**, which immediately appear in the main **`Bed type`** dropdown).
3. Configure:
   - **Z-Offset (`mm`)** (`-2.000` to `+2.000 mm`) and **Z-Offset Mode**:
     - **`Additive to start G-code G29.1`** — adds onto any `G29.1 Z` emitted by `machine_start_gcode`.
     - **`Override start G-code G29.1`** — replaces the start G-code `G29.1 Z` with your exact Z-offset (no hidden `-0.02` / `-0.04` stacking surprises).
   - **Live `G29.1 Z` Preview Banner** — evaluates your printer's actual `machine_start_gcode` and displays the exact baseline and final emitted `G29.1 Z`.
   - **Thermal Overrides** — explicit initial/running bed temps, multi-layer initial hold (`1–50` layers), or a **Relative Bed Temp Delta (`°C`)** (e.g., `-15 °C` on CryoGrip without duplicating filament presets).
4. Click **`Save & Apply`**. Switching the main **`Bed type`** dropdown immediately applies that sheet's saved Z-offset and thermal defaults across **every new project and every plate** (`Z -0.050` badge appears right on the sidebar bed card).

#### Part B — Optional Per-Plate Exceptions (`Objects → Plate N → Plate Settings`)
- **Precedence:** `Objects → Plate N override` **`>`** `Persistent Physical Bed Type Profile` **`>`** `Filament / Start G-code default`.
- The top of **Plate Settings** displays a live inheritance readout (e.g., `Inherited from Smooth High Temp Plate: -0.050 mm (Start G-code -0.020 -> Final G29.1 Z-0.070)`).
- Any explicit override under **`Plate Hardware & Thermal Overrides`** (`plate_bed_temp_initial_layer`, `plate_bed_temp_initial_layers`, `plate_bed_temp`, `plate_z_offset`) takes precedence for that plate only, saves in `.3mf` plate metadata when non-default, and invalidates only G-code export (`psGCodeExport`).

*(Full design doc: [`docs/HLSD/plate-hardware-profiles.md`](HLSD/plate-hardware-profiles.md))*

---

### 39. Live Object Skipping (`skip_objects`) on Bambu Lab A1 & LAN Mode

**Problem solved:** On Bambu Lab A1 / A1 Mini printers — especially in **LAN-only mode** — stock OrcaSlicer disabled or hid the **Parts Skip** button (because it gated enablement on X1C's WebRTC `is_support_brtc` flag and required `fun` bit 49) and failed to load the pick map because `PartSkipDialog` tried to connect to X1C's port `6000` `PrinterFileSystem` channel instead of the A1's **FTPS port `990`** SD card server.

#### How to use
1. Slice your multi-object plate with any Bambu Lab printer profile (OrcaSlicer automatically embeds Bambu `M624` object labels, `label_object_enabled = true`, and `Metadata/pick_<plate>.png`).
2. Start printing over **LAN Mode** or **Cloud**.
3. If an individual part detaches or fails mid-print, open the **Device** tab and click the **Parts Skip** button next to the print controls.
4. Click the failed part(s) directly on the interactive 2D plate map (or check them in the right-hand object list) and confirm to send MQTT `skip_objects` immediately — saving the rest of the plate.

#### How it works under the hood
- **Instant Local-Session Cache (Stage 1):** When you send a print from OrcaSlicer, the exact `.3mf` path is cached for that printer ID and verified against the printer's active `subtask_name` — opening **Parts Skip** loads the pick map in milliseconds with zero network delay (while safely rejecting unrelated open projects).
- **Direct FTPS Port `990` SD-Card Fetch (Stage 2):** If you restarted OrcaSlicer or started the print directly from the A1 touchscreen / SD card, OrcaSlicer downloads the active `.gcode.3mf` / `.3mf` directly from the A1 over `ftps://<printer_ip>:990` (using your LAN access code) in a background thread and extracts `pick_<plate>.png` and `slice_info.config` locally.
- **Stock Fallback (Stage 3):** X1C and Cloud printers continue to fall back cleanly to `PrinterFileSystem` (TCP `6000` / TUTK).

*(Full design doc: [`docs/HLSD/a1-part-skip.md`](HLSD/a1-part-skip.md))*

---

### 40. Annealed Shrinkage Compensation & Dimensional Shrinkage Calibration Studio

**Problem solved:** Engineering filaments such as PA6-CF, PET-CF, PPA-CF, PPS-CF, and annealed PLA/PETG shrink differently after oven annealing than right off the build plate — often shrinking in X/Y (`< 100%`) while expanding slightly in Z (`> 100%`). Keeping duplicate filament presets just to swap shrinkage percentages causes settings drift, and measuring XY, Skew, Wall Offsets, and Z shrinkage separately required external spreadsheets and manual post-processing scripts.

#### Part A — Native Printer XY Skew, Annealed Shrinkage & Per-Filament XY Wall Overrides
1. Open **Filament Settings → Basic information** (and **Setting Overrides → Dimensional precision**) or **Printer Settings → Printable space**:

| Setting | Config Key | Default | Notes |
|---|---|---|---|
| **XY skew compensation** *(Printer)* | `printer_xy_skew_deg` | `0.0°` | Native slicer-level XY frame skew compensation (`measured_angle - 90°`), preview-accurate with no Python script required. |
| **Annealed shrinkage (X / Y / Z)** | `filament_annealed_shrinkage_compensation_{x,y,z}` | `100%` | Overrides standard filament X/Y/Z shrinkage when annealed mode is active (`> 100%` compensates Z expansion). |
| **X-Y contour / hole compensation** *(Filament)* | `filament_xy_{contour,hole}_compensation` | `nil` | Optional per-filament standard contour/hole wall overrides (`Setting Overrides → Dimensional precision`). |
| **Annealed X-Y contour / hole comp.** *(Filament)* | `filament_annealed_xy_{contour,hole}_compensation` | `nil` | Optional post-annealing contour/hole wall overrides activated automatically when `use_annealed_shrinkage` is enabled. |
| **Annealed shrinkage** *(Others → Special mode)* | `use_annealed_shrinkage` | `false` | Slice-time toggle available **Globally**, **Per-Plate**, or **Per-Object** so annealed and un-annealed parts share the same build plate. |

2. To anneal an entire job, check **Global → Others → Special mode → Annealed shrinkage** before slicing.
3. To mix **un-annealed and annealed parts on the same build plate**, switch to **Objects** in the Prepare sidebar, select each part that will be oven-annealed, and enable **Others → Special mode → Annealed shrinkage** on that object only — each object slices with its own X/Y/Z shrinkage AND its own standard vs. annealed contour/hole wall compensation in a single pass.

#### Part B — Smarter Dimensional Shrinkage Calibration Studio (`Calibration → Dimensional Shrinkage (X / Y / Z & Skew)`)
1. Open **Calibration → Dimensional Shrinkage (X / Y / Z & Skew)** from the top menu.
   - If your Process preset still carries a legacy Python XY scaling script in `post_process`, an automatic warning banner offers 1-click **`Fold into Baseline & Remove Script`** so you never silently double-compensate.
2. Click **`Generate Calibration Plate`** to place the bundled **CaliFlower** (`110 × 110 × 5 mm`) alongside **`Z_Tower_100mm`** and **`Z_Tower_50mm`** — this automatically snapshots and **locks your Printed Baseline** (`Shrinkage X/Y/Z`, `XY Skew`, and `Contour/Hole`) so switching between `As-Printed (Standard)` and `Post-Annealing Override` or applying presets never overwrites the baseline your print was sliced with.
3. Enter your **As-Printed** and **Annealed** caliper readings (`#1–#12`) side-by-side in the same session (switching tabs swaps between persistent tables and displays your **Pure Annealing Shift** delta).
4. **Two-Point Z Slope** computes `(Z100 − Z50) / (100 − 50)` so constant first-layer squish never corrupts Z shrinkage (and carries Standard Z over automatically if Annealed Z towers are left blank).
5. Click any one-click Apply button to write directly into your active presets:
   - **`Apply Standard Shrinkage (X/Y/Z) → Filament`** & **`Apply Annealed Shrinkage (X/Y/Z) → Filament`**
   - **`Apply Contour & Hole → Filament (Standard)`** & **`Apply Contour & Hole → Filament (Annealed)`**
   - **`Apply Native XY Skew → Printer`** & **`Apply Mechanical (X/Y + Skew) → Printer`**
   - **`Apply Contour & Hole → Process (Global)`**

*(Full design doc: [`docs/HLSD/annealed-shrinkage-calibration.md`](HLSD/annealed-shrinkage-calibration.md))*

---

### 41. Built-In Multi-Patch Z-Offset Calibration Test (`Calibration → Z-Offset`)

**Problem solved:** Dialing in first-layer squish on Smooth PEI, Textured PEI, or aftermarket CryoGrip plates previously required printing a single-layer square, manually editing `G29.1 Z` or `plate_z_offset`, reslicing, and repeating 4–6 times.

#### How to use
1. Open **Calibration → Z-Offset (Multi-Patch)** from the top menu.
2. Adjust the test range (defaults: **Start `-0.06 mm`**, **End `+0.06 mm`**, **Step `0.02 mm`** → 7 patches, **Patch size `35 × 35 mm`**) and optionally keep the 2-layer embossed delta label tab enabled so peeled squares stay labeled.
3. Review the live **Patch Sequence & Safety Preview** — patches always print **highest Z (`+`) first down to lowest Z (`-`) last** in **`By object`** order so any overly close offset appears last and can be aborted safely, and total Z is hard-clamped at **`-0.20 mm`** relative to probed `Z=0` unless explicitly unlocked.
4. Click **`Generate Calibration Plate`** (automatically sets `By object` sequence and `elefant_foot_compensation = 0`), slice, and print (~2–3 minutes).
5. Compare your patches against the dialog's inline **Visual Reading Guide**:
   - **Too High (`+`):** separated filament noodles, visible gaps between lines, weak bed adhesion.
   - **Target (`0`):** smooth, uniform, fully fused sheet with crisp edges and no ridges.
   - **Too Low (`-`):** rough ripples, elephant-foot ridges between lines, translucent streaks, or nozzle scraping.
6. Enter the winning delta directly in the dialog and click **`Apply to Active Bed Type Profile`** (persists globally for that physical build sheet via Feature #38) or **`Apply to Active Plate (plate_z_offset)`**.

#### Firmware Support
- **Bambu Lab:** Emits additive `G29.1 Z<baseline + delta>` between patches and cleanly restores `G29.1 Z<baseline>` before `machine_end_gcode`.
- **Klipper:** Emits `SET_GCODE_OFFSET Z=<delta> MOVE=1` between patches and restores `SET_GCODE_OFFSET Z=0 MOVE=1` before `machine_end_gcode`.
- **Marlin / RepRap / Generic:** Applies per-patch direct Z-coordinate shifts (`>= 0.05 mm` floor) so it works on all firmware without live babystepping commands.

*(Full design doc: [`docs/HLSD/z-offset-calibration.md`](HLSD/z-offset-calibration.md))*

---

### 42. Bambu-Safe Travel-Gated & Deadband-Filtered Adaptive Pressure Advance

**Problem solved:** Stock Adaptive Pressure Advance was designed for Klipper v0.13+ (which updates PA inside its look-ahead queue without stopping). On **Bambu Lab** (A1 / A1 Mini / P1 / X1) and **Marlin** printers, `M900` flushes the motion planner — causing visible zits, blobs, and pauses if emitted mid-wall — and an upstream `m_current_feedrate` carry-over bug caused slow `15 mm/s` screw / thread bores to inherit the previous `200 mm/s` wall speed whenever `M204` or `M106` sat between `; PA_CHANGE` and `G1 F900`.

#### Settings (`Filament Settings → Flow ratio and Pressure Advance`)

| Setting | Config Key | Default | Recommended (Bambu Lab / Marlin) |
|---|---|---|---|
| **Only change Adaptive PA during travel** | `adaptive_pa_travel_only` | `false` | **`true`** — guarantees `M900` is emitted strictly at travel/retract/toolchange boundaries (`v_e == 0`), disables mid-wall overhang PA splits, and reads each island's true feedrate. |
| **Adaptive PA minimum change threshold** | `adaptive_pa_min_delta` | `0.0` | **`0.002–0.004`** — suppresses redundant `M900` commands caused by minor cooling-buffer or width drift. |

#### Screw & Thread Workflow (Paired with Features #36 & #37)
1. Enable **Geometry-Aware Outer Wall / Overhang Profiles** (`enable_outer_wall_geometry` / `enable_geometry_overhangs`) to hold concave female threaded holes and convex male screw profiles at a dedicated slow speed & acceleration (e.g., `15 mm/s`, `1500 mm/s²`).
2. Enable **`Adaptive pressure advance`**, **`Only change Adaptive PA during travel`**, and set **`Adaptive PA minimum change threshold`** to `0.002`–`0.004` in your Filament preset.
3. Slice: `M900` switches cleanly during travel right before every thread bore, fast outer wall, bridge, or infill island — applying true `15 mm/s @ 1500 mm/s²` PA to every thread and true `200 mm/s` PA to straight walls with **zero mid-wall pauses or blobs**.

*(Full design doc: [`docs/HLSD/adaptive-pa-travel-gating.md`](HLSD/adaptive-pa-travel-gating.md))*

---

### 43. Unified Typed Support Painting & Parametric Custom Supports

**Problem solved:** Complex prints often need **different support types on different features of the same object** — for example, a single clean breakaway wall under a long narrow rib, splayed triangular fins under a narrow boss, periodic gussets tucked under an overhang lip on a vertical wall (without wasting filament dropping towers all the way to the build plate), or localized Tree + Normal supports — without turning on global auto supports everywhere.

#### Support Type Selector (`Support Painting` Gizmo)

| Mode | Purpose | Best Tool(s) |
|---|---|---|
| **Auto** | Standard stock enforcer / blocker painting using the object's global support settings. | Circle, Sphere, Fill, Face Select, Edge Select |
| **Normal** | Localized Normal support zone (`Default` / `Grid` / `Snug`) with independent Top Z distance & style. | Face Select, Edge Select |
| **Tree** | Localized Tree support zone (`Organic` / `Slim` / `Strong` / `Hybrid`) with independent branch angle & Top Z. | Face Select, Edge Select |
| **Solid Line** | Single-pass (`line_count = 1`, direct continuous centerline with alternating direction — never a doubled perimeter loop) or multi-line (`1–10`) solid support wall with conformal 3D top, `Exact Top Z`, `End return`, `Base foot`, `Stiffener ribs`, top-tapered `Wave stabilization`, and shared-seam deduplication across neighboring faces. | **Line Stroke** (freehand drag), Edge Select, Face Select (`Perimeter` / `Centerline` / `Both`, `Merge shared seam` / `Outer perimeter only`) |
| **Triangular Fin** | `1–6` symmetric splayed legs (`0–60°`) in **Finned** (discrete tapered fins along the stroke) or **Continuous** mode, with tie-bars, base foot, and live inter-layer overlap warning (`h · tan θ > 0.65 · W`). | **Line Stroke**, Edge Select, Face Select |
| **Wall Gusset** | Periodic triangular gussets along a vertical wall under a top overhang lip: clamps to the wall bottom (never dropping full-height towers to the bed when above Z=0), anchors tightly along the bottom `wall_anchor_height_mm`, and keeps a clean breakaway `wall_xy_gap_mm` mid-wall with optional periodic tack tabs. | **Face Select** (click vertical wall face), Edge Select, Line Stroke |
| **Vertical** | One-click shortcut straight into the **Vertical Support Buttress** gizmo (Feature #14). | Dedicated vertical gizmo |

#### Workflow & Persistence
1. Select your object and open **Support Painting** (`L`).
2. Choose a **Support type** at the top of the gizmo (`Solid Line`, `Triangular Fin`, `Wall Gusset`, `Normal`, `Tree`, etc.) — you do **not** need to enable global `Enable support` unless you also want auto supports on unpainted overhangs.
3. Draw directly along any overhang with **Line Stroke**, snap to crease edges/loops with **Edge Select**, or click underside / vertical wall faces with **Face Select**. A translucent Royal Blue 3D preview updates live as you drag or tweak parameters.
4. Click any entry in **Placed custom supports** to edit its sliders live, click **`X`** (or Right-click / Shift+Click near a stroke) to remove it, or use **Undo / Redo** (`Ctrl+Z` / `Ctrl+Y`).
5. Save as `.3mf` — all custom supports and typed zones transform automatically when you rotate, mirror, or scale the object and persist cleanly in `Metadata/painted_supports.config`.

*(Full design doc: [`docs/HLSD/typed-painted-supports.md`](HLSD/typed-painted-supports.md))*

---

## 44. Process settings by feature (two-column navigation)

Prepare → Process can list settings by what they do, instead of only by the Frequent / Quality / Strength / Speed tabs.

The icon on the right of that tab row switches the layout. The left column is the groups already on those pages: Layer height, Line width, Seam, Bridging, Overhangs, Walls, Infill, Support, and the rest. The right column is the fields for the group you click. Frequent is not repeated in the column. The choice is remembered. Global, Plate, Object, Part, and Layer all use it.

The sidebar opens at `56 * em` (about 560px at the normal UI scale) so that row and the feature column fit. Reset window layout uses this width. A width you already dragged is kept. Both the feature column and the process settings list use a custom theme-aware scrollbar so dark mode on Windows 11 renders cleanly.

---

### 45. Interlocking Strength Toolpaths (Stagger Perimeters, Interlocking Solid & Non-Planar Sine)

**Problem solved:** Standard FDM prints stack every wall and infill layer on flat horizontal planes, making Z-axis layer adhesion the weakest direction of every part. OrcaSlicer Godmode adds three strictly opt-in, software-only interlocking toolpath modes—requiring zero hardware changes and zero post-processing scripts—while leaving default slices 100% byte-identical when off.

#### Mode A — Stagger Perimeters (`Strength → Walls`)

Prints inner walls on odd layers half a layer higher (`print_z + 0.5 * layer_height`) to create a running-bond vertical interlock across layers while keeping the **outer wall strictly on nominal `print_z` with its preset flow, line width, and XY centerline** so external dimensions and surface quality stay calibrated.

| Setting | Key | Default | Role |
|---|---|---|---|
| **Stagger perimeters** | `stagger_perimeters` | `false` | Master switch for Mode A (works with both Classic and Arachne wall generators; disabled in `spiral_mode`). |
| **Stagger inner wall flow** | `stagger_perimeters_flow` | `auto` | Inner-wall-only void-fill flow multiplier. `auto` computes from bead fillet geometry and clamps to `1.02–1.05`; manual values are accepted and clamped to `1.00–1.08`. Outer wall stays on `outer_wall_flow_ratio`. |

- **Why inner-wall overextrusion is built in:** Shifting alternate walls by half a layer opens diamond-shaped voids between round beads; uncompensated `1.00×` stagger is actually weaker than unstaggered parts, while a controlled `1.02–1.05×` inner-wall-only boost fills those voids without fattening external XY dimensions.
- **Safety rules:** First/raft layers, top solid layers, bridge layers, support structures, and support interfaces always stay on nominal `print_z`. On sloped pyramids and overhangs, any inner wall whose full bead width does not sit inside both the lower and upper layers stays on nominal `print_z` so a shifted bead is never extruded in air.

#### Mode B — Interlocking Solid (`Strength → Infill`)

A planar (no Z motion) interlocking recipe for 100% solid parts (`interlocking_solid`, default `false`, `Strength → Infill`):
- Automatically enables **Alternate extra wall** (`alternate_extra_wall`),
- Forces **Internal solid infill pattern** to **Concentric**,
- Automatically locks inner-wall line width to **`1.0×` nozzle diameter** and internal solid infill line width to **`2.0×` nozzle diameter** on non-first layers—preserving the exact 2:1 half-bead concentric groove stagger automatically whenever you change nozzle size.

#### Mode C — Non-Planar Sine Interlock (`Strength → Infill`)

Modulates inner walls and internal infill with a small world-coherent Z sine wave (`dz(x, y) = A * sin(2π * (x + y) / λ)`) so consecutive beads nest vertically into the trough of the layer beneath them, while keeping external walls, top/bottom skins, bridges, and supports completely planar and disabling G2/G3 arc fitting on modulated paths.

| Setting | Key | Default | Role |
|---|---|---|---|
| **Non-planar sine interlock** | `non_planar_sine_interlock` | `false` | Master switch for Mode C (disabled in `spiral_mode`). |
| **Sine interlock amplitude** | `non_planar_sine_amplitude` | `25%` | Peak Z amplitude as % of layer height (`5–45%`), further clamped to nozzle bevel clearance and safe slope. |
| **Sine interlock wavelength** | `non_planar_sine_wavelength` | `8.0 mm` | Spatial wavelength (`2–40 mm`) of the world-coherent Z wave. |

*(Full design doc: [`docs/HLSD/interlocking-toolpaths.md`](HLSD/interlocking-toolpaths.md))*

---

### 46. Radius-Dependent Small-Hole Compensation & Bolt/Bearing Clearance Studio

**Problem solved:** A single flat `X-Y hole compensation` is always a compromise: small screw holes (`M2–M6`, `Ø1.6–6.8 mm`) shrink more per millimeter than large bearing bores (`608 Ø22 mm`, `625 Ø16 mm`) due to chordal discretization and inward nozzle hoop tension.

#### Settings (`Quality → Precision` & `Filament → Setting Overrides → Dimensional precision`)

| Setting | Config Key | Default | Notes |
|---|---|---|---|
| **Radius-dependent small-hole compensation** | `enable_small_hole_compensation` | `false` | Master switch for the diameter-dependent small-hole boost curve (Global / Plate / Per-Object). |
| **Small-hole radial boost** | `small_hole_compensation_boost` | `0.08 mm` | Extra radial outward enlargement added on top of `xy_hole_compensation` at `<= small_hole_min_diameter`. |
| **Small-hole full-boost diameter** | `small_hole_min_diameter` | `2.0 mm` | Hole diameter receiving 100% of `small_hole_compensation_boost`. |
| **Small-hole cutoff diameter** | `small_hole_max_diameter` | `12.0 mm` | Diameter at and above which extra boost is strictly `0.0 mm` (leaves `Ø16–22+ mm` bearing bores untouched). |
| **Small-hole / Annealed boost** *(Filament)* | `filament_small_hole_boost`, `filament_annealed_small_hole_boost` | `nil` | Optional per-filament standard & post-annealing curve overrides following `use_annealed_shrinkage`. |

#### 1-Plate Calibration Workflow (`Calibration → Bolt & Bearing Clearance Studio (M2–M8 & Bearings)`)
1. Open **Calibration → Bolt & Bearing Clearance Studio (M2–M8 & Bearings)** and click **`Generate Gauge Plate`** to place the procedural **`96 × 64 × 6 mm`** gauge block (`M2–M8` tap & clearance holes, `M3/M4` hex nut traps, and `MR105 Ø10 / 625 Ø16 / 608 Ø22 mm` bearing bores).
2. Test your printed (or annealed) block with real bolts/bearings (`Tight / Snug / Good / Loose`) or caliper ID readings — the Studio solves both **`X-Y hole compensation`** (large-bore asymptote) and **`Small-hole radial boost`** in closed form via weighted least squares.
3. Click **`Apply Curve → Filament (Standard / Annealed)`** or **`Apply Curve → Process (Global)`** to save the curve in one click.

*(Full design doc: [`docs/HLSD/small-hole-compensation.md`](HLSD/small-hole-compensation.md))*

---

### 47. Built-In Mid-Print Recovery Generator (Resume From Layer / Z)

**Problem solved:** Recovering a long print after a clog, filament runout, power blip, or pause previously required hand-editing raw `.gcode` — risking nozzle crashes into the part during `G28`/`G29` probing or failed restarts from missing feedrate, fan, PA, or E-axis state.

#### Workflow (`File → Export → Generate Mid-Print Recovery G-code...` or `Calibration → Mid-Print Recovery Generator`)
1. Click **`Load Current Sliced Plate`** (if your plate is already sliced in Preview) or **`Browse .gcode File…`**.
2. Measure the printed height on the bed with calipers and click **`Snap`** (or scrub the **Layer** and **Intra-Layer Step** controls directly).
3. Inspect the live **2D Build Plate & Safe Homing Map** — the generator automatically picks a collision-free bare-PEI Z-home coordinate (`>= 36 mm` clear of the printed part) or switches to **Top-of-Part Nozzle Touch (`G92 Z`)** if the part covers the whole bed.
4. Select your firmware profile (**`Bambu Lab A1 / A1 Mini`**, **`Klipper`**, or **`Marlin / RepRap`**), review the reconstructed nozzle/bed temps, fan speed, PA, Z-offset, and overhead `Safe Travel Z`, and click **`Export Safe resume_L<N>.gcode…`**.

*(Full design doc: [`docs/HLSD/mid-print-recovery.md`](HLSD/mid-print-recovery.md))*

---

### 48. Bedslinger Z-Height Dynamics Taper (Automatic Height-Based Accel & Speed Ramp)

**Problem solved:** On bedslingers like the Bambu Lab A1, tall slender parts wobble along the Y axis as Z rises, causing ringing, seam chatter, or bed detachment — previously requiring 4–5 manual Height Range Modifiers on every tall model.

| Setting (`Speed → Bedslinger Z-height dynamics`) | Config Key | Default | Notes |
|---|---|---|---|
| **Enable Z-height dynamics taper** | `enable_z_height_dynamics` | `false` | Master switch (Global, Per-Plate, or Per-Object). |
| **Auto-scale by Y aspect ratio** | `z_dynamics_auto_aspect` | `true` | Scales taper by `Height / Base_Y_Span` (`0%` on squat parts `AR_y <= 1.2`, `100%` on slender parts `AR_y >= 3.0`). |
| **Z taper start / full-effect height** | `z_dynamics_start_height`, `z_dynamics_end_height` | `40 mm` / `180 mm` | Smoothstep `C¹` ramp window with zero discrete speed steps on outer walls. |
| **Min Y/print accel · outer wall speed · travel accel** | `z_dynamics_min_accel_pct`, `z_dynamics_min_outer_wall_speed_pct`, `z_dynamics_min_travel_accel_pct` | `35%` / `55%` / `40%` | Throttles `M201 Y` bed acceleration, `M204` print/travel accel, and external wall speed at high Z. |

*(Full design doc: [`docs/HLSD/z-dynamics-taper.md`](HLSD/z-dynamics-taper.md))*

---

### 49. Effective Slice Audit & Stacked-Compensation Inspector

**Problem solved:** Dimensional scaling and Z-offsets are distributed across Printer settings, Filament Standard/Annealed settings, Process Contour/Hole/Small-Hole curves, `post_process` scripts, Start G-code (`G29.1 Z`), Persistent Bed-Type profiles, Plate overrides, and Per-Object overrides — making hidden double-compensation or dangerous Z-offset stacking hard to spot.

#### How to use
- Open **Calibration → Effective Slice Audit & Compensation Inspector** (or run **`Effective Slice Audit & Compensation Inspector`** from **SpeedDial**).
- Inspect the live **Dimensional & Skew Stack**, **Total Z-Offset Stack**, **Per-Object Effective Slice Table**, and automatic conflict warnings (including 1-click removal of conflicting legacy `post_process` scripts).

---

### 50. Preview Wall-to-Wall Measurement Caliper & A/B Layer / Slice Diff

**Problem solved:** Verifying subtle slicing deltas (such as Layer 1 vs. Layer 2 elephant-foot inset, contour/hole shifts, or before/after setting tweaks) previously required opening raw `.gcode` files in a text editor.

#### Capabilities in 3D Preview
1. Click the **`Caliper & A/B Layer Diff`** pill in the top-left corner of **Preview** (or launch via **SpeedDial**).
2. Enable **`Click Toolpaths to Measure (Point A -> B)`** and click any two toolpath walls:
   - Reads exact `X / Y / Z`, line width, height, flow (`mm³/mm` & `mm³/s`), actual/target speed, fan `%`, and `PA`.
   - Reports **Center-to-Center**, **Outer Jaws**, **Inner Jaws**, and **Parallel-Wall Perpendicular Span** (`0.0001 mm` resolution).
3. Enable **`A/B Outer-Wall Diff Overlay`** to superimpose a translucent Cyan ghost of **Reference Layer `A`** (e.g. `L1` or `L-1`) — or click **`Snapshot Current Slice`**, tweak any setting, and re-slice to inspect exact `dSpanX / dSpanY` micron changes right on the model.

---

### 51. Automatic Hull-Line (Cross-Section Shrink-Step) & Cold-Weld Mitigation

**Problem solved:** Abrupt solid-floor-to-thin-wall transitions create visible horizontal shrink/bulge steps ("Benchy hull line") and brittle cold-weld Z-adhesion planes on PET-CF and PLA.

| Setting (`Quality → Precision`) | Config Key | Default | Notes |
|---|---|---|---|
| **Enable hull-line & cold-weld mitigation** | `enable_hull_line_mitigation` | `false` | Master switch (Global / Plate / Per-Object). |
| **Hull-line area drop threshold** | `hull_line_area_drop_pct` | `30%` | Minimum single-layer solid area drop that triggers mitigation. |
| **Hull-line transition layers** | `hull_line_transition_layers` | `4` | Raised-cosine smoothing band spanning below and above the step. |
| **Hull-line floor XY micro-offset** | `hull_line_xy_compensation_mm` | `0.00 mm` | Optional micro-tapered outer-contour offset on floor layers (`-` insets bulge, `+` expands shrink). |
| **Outer wall speed blend & Cold-weld fan cap** | `hull_line_outer_wall_speed_cap_pct`, `hull_line_fan_cap_pct` | `70%` / `65%` | Smooths wall sheen and caps cooling fan so thin walls bond strongly onto the cooled floor. |

*(Full design doc: [`docs/HLSD/hull-line-mitigation.md`](HLSD/hull-line-mitigation.md))*

---

### 52. Kinematic (Acceleration-Aware) CoolingBuffer & Off-Part Layer-Time Cooling Dwell

**Problem solved:** Stock layer-cooling slowdown estimates segment duration strictly as `length / feedrate`, over-slowing corner-heavy parts by `2+ s` per layer — while still dropping below `slow_down_layer_time` on thin upper stems when `Don't slow down outer walls` is active and inner moves hit `Min print speed`, causing glossy heat bands and scarf-seam ridges.

| Setting (`Filament → Cooling`) | Config Key | Default | Notes |
|---|---|---|---|
| **Kinematic (acceleration-aware) layer time** | `kinematic_layer_cooling` | `false` | Models `M204` acceleration ramps and cornering jerk deceleration inside `CoolingBuffer`. |
| **Off-part cooling dwell below min speed** | `cooling_dwell_off_part` | `false` | Retracts and parks `>= 12 mm` outside the layer's XY bounds when `slow_down_min_speed` cannot reach target layer time, restoring exact `(X, Y, E, F)` afterward. |
| **Max off-part cooling dwell** | `cooling_dwell_max_seconds` | `15 s` | Caps maximum off-part `G4` dwell duration per layer. |

*(Full design doc: [`docs/HLSD/kinematic-cooling.md`](HLSD/kinematic-cooling.md))*

---

### 53. Visual Preset Diff, Auto-Snapshots & Per-Key Rollback

**Problem solved:** After multiple rounds of calibration and manual tweaks across Process, Filament, and Printer presets, there was previously no built-in way to see what changed since a known-good print or roll back individual keys without losing newer calibrations.

#### How to use (`Calibration → Preset Diff, Auto-Snapshots & Rollback` or SpeedDial)
1. Switch between **Process**, **Filament**, and **Printer** tabs at the top — deduplicated timestamped snapshots are recorded automatically every time any User preset is saved (or click **`+ Save`** in the Snapshot Timeline to create a named checkpoint).
2. Choose **Compare Against**: **Past Auto-Snapshot**, **Saved Disk State (Unsaved Diff)**, **Parent / System Preset**, or **Another Preset**.
3. Click **`Revert`** beside any individual key, select multiple rows for **`Revert Selected`**, or click **`Full Rollback to Reference`** (which automatically saves a `"Pre-rollback safety backup"` snapshot first), then click **`Save Active Preset`**.

*(Full design doc: [`docs/HLSD/preset-history.md`](HLSD/preset-history.md))*

---

### 54. Pre-Flight Printability & Bedslinger Failure Guard

**Problem solved:** Slicing previously gave zero warning when a plate carried mechanical or extrusion failure traps — such as tall narrow Y-base towers prone to bed-detachment on bedslingers, tiny unbrimmed first-layer islands, stacked legacy + native shrinkage scripts, `> 2.2×` volumetric flow shocks entering outer walls, or vanished thin walls.

#### Capabilities in 3D Preview
- Every slice automatically updates the **`Pre-Flight`** button in the unified top-left Preview bar right beside the `< >` collapse icon (`Pre-Flight` or `Pre-Flight (N)`).
- Click the button (or run **`Pre-Flight Printability & Bedslinger Failure Guard`** from **SpeedDial**) to inspect `CoM Z`, `Min Y Contact`, `Tip-Over Ratio`, and `Outer-Wall Flow Step`, jump straight to any flagged layer, or apply **1-click fixes** (`Enable 6mm Brim + Z-Dynamics`, `Enable 6mm Outer Brim`, `Use Arachne + Thin Walls`, `Remove Legacy Script`, `Open Slice Audit`).

*(Full design doc: [`docs/HLSD/preflight-guard.md`](HLSD/preflight-guard.md))*

---

### 55. Preview Weak Z-Plane & Thermal Bonding Heatmap with 1-Click Reinforcement

**Problem solved:** Parts rarely snap in random places — they fail along predictable Z-planes where cross-sectional area drops abruptly, long-layer cooling + high fan creates a cold weld, or seams stack vertically up a thin boss.

#### Capabilities in 3D Preview
1. Click the **`Weak Z-Planes`** button in the unified top-left Preview bar right beside the `< >` collapse icon (or run **`Weak Z-Plane & Thermal Bonding Heatmap`** from **SpeedDial**).
2. Enable **`Show 3D Thermal & Structural Z-Plane Halo Overlay`** to highlight elevated-risk Z planes (`Green → Amber → Crimson`) directly on the 3D sliced model alongside the bottom-to-top Z-risk profile bar.
3. Click **`Inspect Band`** to isolate any flagged Z band on the layer slider, or click **`1-Click Reinforce Z-Band`** to automatically create an Undo-safe Plate Height-Range Modifier (`[z_low, z_high]`) with extra `wall_loops`, `Stagger Perimeters`, `Interlocking Solid`, `Random` seams, or outer-wall speed throttling tailored to that failure mode.

*(Full design doc: [`docs/HLSD/weak-z-plane-heatmap.md`](HLSD/weak-z-plane-heatmap.md))*

## Credits & License Summary

- **OrcaSlicer Godmode** — Maintained by Justine Cutaran ([@justinecutaran](https://github.com/justinecutaran))
- **Vanilla OrcaSlicer (Upstream)** — [https://github.com/OrcaSlicer/OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer) · [https://www.orcaslicer.com/](https://www.orcaslicer.com/) — SoftFever, OrcaSlicer Pte Ltd & the OrcaSlicer community
- **Upstream Lineage** — [Bambu Studio](https://github.com/bambulab/BambuStudio) · [PrusaSlicer](https://github.com/prusa3d/PrusaSlicer) · [SuperSlicer](https://github.com/supermerill/SuperSlicer) · [Slic3r](https://github.com/Slic3r/Slic3r)
- **License** — GNU Affero General Public License v3.0 ([`LICENSE.txt`](../LICENSE.txt))
