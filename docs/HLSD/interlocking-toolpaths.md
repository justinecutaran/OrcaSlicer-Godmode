# Interlocking Strength Toolpaths (`InterlockingToolpaths`)

## Purpose

Layer-to-layer Z adhesion is the primary mechanical weak axis of FDM parts. This subsystem provides three strictly opt-in, software-only slicing toolpath modes—**Mode A (Stagger perimeters)**, **Mode B (Interlocking solid)**, and **Mode C (Non-planar sine interlock)**—that break flat planar shear lines across layers without hardware modifications, post-processing scripts, or changes to default slicing when disabled.

## Architecture & Pipeline Integration

### Configuration (`PrintRegionConfig`)

All six options live on `PrintRegionConfig` (inheriting print, plate, object, part, modifier, and height-range override granularity) and are exposed under **Strength → Walls** and **Strength → Infill**:

- **Mode A:** `stagger_perimeters` (`bool`, default `false`), `stagger_perimeters_flow` (`string`, default `"auto"`, manual clamped to `[1.00, 1.08]`)
- **Mode B:** `interlocking_solid` (`bool`, default `false`)
- **Mode C:** `non_planar_sine_interlock` (`bool`, default `false`), `non_planar_sine_amplitude` (`percent`, default `25%`, `[5, 45]`), `non_planar_sine_wavelength` (`float`, default `8.0` mm, `[2.0, 40.0]`)

All three modes are disabled automatically when `spiral_mode` is active (both in `normalize_spiral_vase_region_config` and directly in each slicing pass).

### Mode B — Interlocking Solid (Planar, Zero Z Motion)

Mode B executes natively during standard perimeter and infill generation:

1. `PrintRegion::flow()` (`src/libslic3r/PrintRegion.cpp`): on non-first layers, locks `frPerimeter` width to `1.0 × nozzle_diameter` and `frSolidInfill` width to `2.0 × nozzle_diameter` (sourced from the inner-wall extruder's nozzle), maintaining the exact 2:1 concentric ring stagger ratio automatically across nozzle diameter changes.
2. `PerimeterGenerator.cpp`: enables the `alternate_extra_wall` odd-layer wall increment in both Classic and Arachne paths.
3. `Fill.cpp` & `PrintObject::combine_infill()`: forces internal solid infill (`stInternalSolid`) to `ipConcentric`.

### Mode A & Mode C — Post-Infill Toolpath Pass (`src/libslic3r/InterlockingToolpaths.{hpp,cpp}`)

`apply_interlocking_toolpaths()` runs in parallel across object layers at the end of `PrintObject::infill()` (after `posPerimeters` and `posPrepareInfill` have produced typed `fill_surfaces` and walls, and completely independent of `m_support_layers`). A `LayerRegion::interlocking_perimeters_applied` flag (reset in `PrintObject::make_perimeters()`) makes perimeter mutations idempotent when `posInfill` re-runs without invalidating `posPerimeters`.

#### Mode A — Stagger Perimeters
- **Dimension rule:** `erExternalPerimeter` (`inset_idx == 0`) is never modified—it stays on nominal `print_z` with unchanged flow, width, and XY centerline.
- **Inner-wall void-fill flow:** On eligible body layers (even and odd), inner-wall (`erPerimeter`, `inset_idx != 0`, non-overhang) `mm3_per_mm` is multiplied by:
  - `auto`: stadium cross-section half-void estimate \(1 + \frac{0.5(1 - \pi/4)h^2}{wh - (1 - \pi/4)h^2}\), clamped to `[1.02, 1.05]`.
  - manual: parsed float clamped to `[1.00, 1.08]`.
- **Odd-layer Z stagger:** On odd layers (`layer->id() % 2 == 1`), eligible inner-wall loops/paths are shifted to `Point3::z() = scale_(+0.5 * layer->height)` with `z_contoured = true` and `z_preserve_flow = true`.
- **Safety exclusions:** First/raft layers, topmost layer, top solid layers (detected via `top_shell_layers` lookahead on `fill_surfaces` `stTop`), bridge layers, overhang paths, and support layers remain on nominal `print_z`. Slope/overhang checks verify every sampled vertex lies inside both `offset_ex(lower_layer->lslices, -0.5 * width)` and `offset_ex(upper_layer->lslices, -0.5 * width)` so shifted beads are never extruded in air or outside tapering pyramid walls.
- **Emission ordering:** Within each perimeter collection on staggered odd layers, `std::stable_partition` emits unshifted walls (including the outer wall at `print_z`) before shifted inner walls (`print_z + 0.5h`) while keeping `no_sort = false` so `GCode::ObjectByExtruder::Island::Region::append` flattens them in order.

#### Mode C — Non-Planar Sine Interlock
- Modulates eligible inner walls (`erPerimeter`, `inset_idx != 0`) and internal infill (`erInternalInfill`, `erSolidInfill`) with a world-coherent sine wave \(\Delta z(x, y) = A \sin\!\left(\frac{2\pi(x + y)}{\lambda}\right)\), subdivided along each segment to `clamp(lambda / 12, 0.4, 1.5)` mm.
- Amplitude \(A\) is clamped to `min(requested, 0.45 * layer_height, 0.35 mm, 0.15 * lambda / (2 * pi))` and ramped smoothly above the first layer so the nozzle stays within physical bevel clearance.
- External walls, top/bottom solid skins, bridges, ironing, and supports remain strictly planar. Arc fitting is disabled on modulated paths via `z_contoured = true` and cleared `fitting_result`.

### G-Code Writer Contract (`ExtrusionEntity.{hpp,cpp}`, `GCode.cpp`)

`ExtrusionPath::z_preserve_flow` distinguishes fixed-flow Z-shifted/sine paths from ZAA (`ContourZ`) variable-height paths: when `z_preserve_flow == true`, `GCode::_extrude_piece()` uses `path.mm3_per_mm` directly instead of applying ZAA's `(height + z_diff) / height` multiplier. Existing `z_contoured` handling in `GCode.cpp` moves Z to each path's starting Z on travel and restores `m_nominal_z` on the next planar path, while skipping `ExtrusionLoopSloped` on `z_contoured` inner loops (leaving external scarf seams untouched).
