# Configurable Support & Tree-Support Parameters

## Purpose

OrcaSlicer's normal and tree support generators historically embedded numerous geometric, spacing, smoothing, and collision constants directly inside `SupportCommon.cpp`, `SupportMaterial.cpp`, `TreeSupport.cpp`, `TreeSupportCommon.hpp`, and `TreeSupport3D.cpp`. Exposing all user-meaningful constants as `PrintObjectConfig` parameters lets power users tune support base feet, anisotropic rectilinear-grid spacing, tree branch split timing, interface smoothing, overhang XY gaps, minimum support/roof areas, and organic tree relaxation without modifying code—while guaranteeing **byte-identical** support polygons and G-code when every option stays at its stock default.

## Architecture & Single Read Point

- **Config registration:** All 14 tuning keys are registered in `PrintObjectConfig` (`PrintConfig.hpp` / `PrintConfig.cpp`, `comAdvanced`), `Preset.cpp`, `PrintObject.cpp` (invalidating `posSupportMaterial` and `posSimplifySupportPath`), `Tab.cpp` (`Support -> Advanced support tuning`, inherited automatically by `TabPrintModel` and `TabPrintPlate`), `GUI_Factories.cpp`, and `ConfigManipulation.cpp`.
- **Single read point:**
  - `SupportParameters(const PrintObject&)` in `src/libslic3r/Support/SupportParameters.hpp` (`// --- S3: Advanced support tuning ---`) reads every shared/normal/classic-tree tuning key once per object.
  - `TreeSupportMeshGroupSettings(const PrintObject&)` and `TreeSupportSettings` in `src/libslic3r/Support/TreeSupportCommon.hpp` read every organic-tree tuning key once per object and include them in `TreeSupportSettings::operator==` so objects with different tuning values are never merged into the same tree-support run.
  - Downstream algorithms (`SupportCommon.cpp`, `TreeSupport.cpp`, `TreeSupport3D.cpp`) never read `PrintObjectConfig` directly for these keys.
- **Cross-spec key classification (`src/libslic3r/Support/SupportPreset.hpp/.cpp`):**
  - `support_affecting_keys()`: union of all keys whose mutation invalidates support geometry or live support preview.
  - `support_island_overridable_keys()`: fill/extrusion-level keys overridable per support island without regenerating island geometry.
  - `support_island_geometry_keys()`: geometry/type-level keys requiring partitioned support generator runs.

## Formulas for Behavioral Parameters

- **`support_base_thickness` (mm, default `0.0`):**
  - Normal supports (`SupportCommon.cpp::generate_support_toolpaths`): when `> 0`, non-belt base layers with `bottom_z >= EPSILON` and `print_z <= support_base_thickness + EPSILON` are extruded as dense rectilinear base-foot layers (`raft_first_layer_density`, sheath enabled, alternating `base_angle`/`interface_angle`).
  - Classic/Slim/Strong/Hybrid tree supports (`TreeSupport.cpp::generate_toolpaths`): non-belt base layers with `print_z <= support_base_thickness + EPSILON` use rectilinear dense fill at `raft_first_layer_density` with sheath.
  - Organic tree supports (`TreeSupportCommon.hpp` + `SupportCommon.cpp`): raises `layer_start_bp_radius` to at least `ceil(support_base_thickness / layer_height)` (and scales `bp_radius >= branch_radius + layer_start_bp_radius * bp_radius_increase_per_layer`) and prints dense base fill on layers within `support_base_thickness`.
- **`support_base_xy_spacing_y` (mm, default `0.0`):**
  - When `> 0` and `support_base_pattern == smpRectilinearGrid` (which alternates `angles = { base_angle, interface_angle }` on even/odd layers), odd layers use `support_spacing_y = support_base_xy_spacing_y + flow.spacing()` and `support_density_y = min(1.0, flow.spacing() / support_spacing_y)`. If `support_density_y > 0.95` while the primary axis uses `ipSupportBase`, odd layers switch to a dedicated `ipRectilinear` filler to satisfy `FillSupportBase`'s `!full_infill()` invariant.
- **`tree_support_branch_split_ratio` (%, default `100%`, `r = value / 100`):**
  - **Organic tree (`TreeSupportCommon.hpp`, `TreeSupport3D.cpp`):**
    1. Scales preferred convergence rate `maximum_move_distance_slow = clamp(round(raw_slow * r), max(1, raw_slow / 10), maximum_move_distance)`.
    2. When `r < 1.0`, `merge_influence_areas_two_elements` enforces a minimum tip-to-merge depth `min_merge_dtt = round((1.0 - r) * max(2 * tip_layers, 20))` so branches remain separate further downward (splitting lower bottom-up, yielding taller individual branches).
    3. When `r > 1.0`, `propagate_influence_areas` sets `max_merge_every_x_layers = 1` so branches merge eagerly on every layer (staying trunked higher and splitting closer to overhangs).
  - **Classic/Slim/Strong/Hybrid tree (`TreeSupport.cpp::drop_nodes`):**
    - Scales `DO_NOT_MOVER_UNDER_MM = 5.0 / r` (non-slim), scales neighbor merge distance squared threshold by `clamp(r^2, 0.04, 9.0)`, and scales `max_converge_distance` by `r`.
- **`support_interface_smoothing` (%, default `100%`):**
  - `smoothing_distance = closing_distance = interface_flow.scaled_spacing() * 1.5 * (value / 100.0)`.
  - At `0%`, `smooth_outward(closing(...))` is bypassed in `generate_interface_layers()`, falling back directly to `union_safety_offset(...)` to preserve crisp corners.

## Full Audit of `src/libslic3r/Support/**` Constants

*(Note: `StabilityButtress.cpp` constants are intentionally excluded; they are owned by the Vertical Stability Buttress subsystem.)*

| Constant | File:Line | Meaning | Exposed? | Key Name or Reason Internal | Override Tier |
|---|---|---|---|---|---|
| `smoothing_distance = spacing * 1.5` | `SupportCommon.cpp:231` | Outward smoothing & closing radius for support interface polygons | Yes | `support_interface_smoothing` (`100%`) | Geometry |
| `closing_distance = smoothing_distance` | `SupportCommon.cpp:235` | Closing distance paired with interface smoothing | Yes | `support_interface_smoothing` (`100%`) | Geometry |
| `support_xy_distance_overhang = min(xy, 0.5 * ext_w)` | `TreeSupportCommon.hpp:91` | Minimum XY clearance between support and overhangs | Yes | `support_xy_distance_overhang` (`0.0` = auto) | Geometry |
| `support_interface_skip_height = 0.3` | `TreeSupportCommon.hpp:164` | Vertical sampling step for interface clipping | Yes | `support_interface_skip_height` (`0.3 mm`) | Geometry |
| `minimum_roof_area = 1.0 mm²` | `TreeSupportCommon.hpp:180`, `TreeSupport.hpp:455` | Minimum area for top support roof islands | Yes | `support_min_roof_area` (`1.0 mm²`) | Geometry |
| `support_bottom_offset = 0.0` | `TreeSupportCommon.hpp:197` | Horizontal offset applied to bottom interface floors | Yes | `support_bottom_offset` (`0.0 mm`) | Geometry |
| `minimum_support_area = 0.0 mm²` | `TreeSupportCommon.hpp:208` | Minimum area threshold for support polygons | Yes | `support_min_area` (`0.0 mm²`) | Geometry |
| `support_tree_max_diameter_increase... = 1.0` | `TreeSupportCommon.hpp:264` | Max diameter growth when merging build-plate branch into model branch | Yes | `tree_support_max_diameter_increase_to_model` (`1.0 mm`) | Geometry |
| `support_tree_min_height_to_model = 1.0` | `TreeSupportCommon.hpp:268` | Minimum branch height when resting on model | Yes | `tree_support_min_height_to_model` (`1.0 mm`) | Geometry |
| `support_tree_bp_diameter = 7.5` | `TreeSupportCommon.hpp:272` | Build-plate trunk foot flare diameter for organic trees | Yes | `tree_support_bp_diameter` (`7.5 mm`) | Geometry |
| `collision_extra_gap = 0.1` | `TreeSupport3D.cpp:3210` | Extra clearance during organic branch collision relaxation | Yes | `tree_support_collision_extra_gap` (`0.1 mm`) | Geometry |
| `smoothing_factor = 0.5` | `TreeSupport3D.cpp:3320,3432` | Laplacian smoothing blend weight per relaxation iteration | Yes | `tree_support_smoothing_factor` (`50%`) | Geometry |
| Base foot dense height (`layer 0` only) | `SupportCommon.cpp:2042`, `TreeSupport.cpp:1799`, `TreeSupportCommon.hpp:338` | Solid/dense base foot thickness at build plate | Yes | `support_base_thickness` (`0.0 mm`) | Geometry |
| Secondary-axis grid spacing (`= primary`) | `SupportCommon.cpp:1627,2024` | Y-axis spacing for normal `smpRectilinearGrid` supports | Yes | `support_base_xy_spacing_y` (`0.0 mm`) | Fill |
| Branch merge / split pacing (`100%`) | `TreeSupport3D.cpp:2154,2519`, `TreeSupport.cpp:2881,3091,3141,3273` | Controls whether tree branches split lower or stay trunked higher | Yes | `tree_support_branch_split_ratio` (`100%`) | Geometry |
| `SUPPORT_TREE_CIRCLE_RESOLUTION = 25` | `TreeSupportCommon.hpp:40` | Polygon vertex count per discretized tree circle | No | Internal geometry tessellation quality constant | Internal |
| `tiny_area_threshold = (0.001 mm)²` | `TreeSupportCommon.hpp:609` | Degenerate Clipper polygon filter epsilon | No | Numerical epsilon | Internal |
| `bp_radius_increase_per_layer = min(tan(0.7)*lh, 0.5*w)` | `TreeSupportCommon.hpp:319` | Max printable overhang angle (~40°) for trunk foot flare | No | Physical printability safety clamp | Internal |
| `xy_min_distance >= 0.1` (zero top Z gap) | `TreeSupportCommon.hpp:344` | Minimum step guard for `safeOffsetInc` under zero Z gap | No | Solver stability invariant (prevents wall tunneling) | Internal |
| `max_nudge_collision_avoidance = 0.5` | `TreeSupport3D.cpp:3211` | Max per-iteration collision nudge step in mm | No | Iterative solver stability step limit | Internal |
| `max_nudge_smoothing = 0.2` | `TreeSupport3D.cpp:3212` | Max per-iteration Laplacian smoothing step in mm | No | Iterative solver stability step limit | Internal |
| `num_iter = 100` | `TreeSupport3D.cpp:3213,3378` | Relaxation solver iteration cap | No | Convergence iteration cap | Internal |
| `eps = 0.015f` | `TreeSupport3D.cpp:2986` | Mesh-to-polygon discretization tolerance | No | Numerical tolerance | Internal |
| `hi = 65536 * 16384` | `TreeSupport3D.cpp:105` | Spatial hash upper coordinate bound | No | Internal data structure constant | Internal |
| `minimum_bottom_area = 1.0` | `TreeSupportCommon.hpp:225` | Unused Cura legacy field (not referenced in algorithm) | No | Unused legacy field | Internal |
| `SUPPORT_TREE_EXPONENTIAL_FACTOR = 1.5` | `TreeModelVolumes.hpp:40` | Radius-cache quantization step multiplier | No | Collision cache memory/speed tradeoff | Internal |
| `SUPPORT_TREE_COLLISION_RESOLUTION = 0.5 mm` | `TreeModelVolumes.hpp:42` | Collision cache radius quantization bin size | No | Collision cache discretization | Internal |
| `SUPPORT_MATERIAL_MARGIN = 1.2 / 1.5` | `SupportMaterial.cpp:90`, `SupportCommon.cpp:188`, `PrintObject.cpp:5338` | Overhang contact margin around unsupported bridge edges / loop clip | No | Coupled with `NUM_MARGIN_STEPS = 3` progressive expansion | Internal |
| `NUM_MARGIN_STEPS = 3` | `SupportMaterial.cpp:93` | Progressive expansion step count around overhangs | No | Internal discretization steps | Internal |
| `PILLAR_SIZE = 2.5`, `PILLAR_SPACING = 10` | `SupportMaterial.cpp:96-97` | Legacy unused pillar constants | No | Unused legacy macros | Internal |
| `length_thresh_well_supported = 6 mm` (`area = 36 mm²`) | `SupportMaterial.cpp:1486-1487` | Sharp-tail heuristic threshold on layer 0 | No | Heuristic classifier threshold | Internal |
| `sharp_tail_xy_gap = 0.2`, `no_overlap_xy_gap = 0.2`, `sharp_tail_max_support_height = 16` | `SupportMaterial.cpp:1488-1490`, `TreeSupport.cpp:765,2064-2065` | Sharp-tail special-case clearance & height cap | No | Heuristic stability guards | Internal |
| `clip_length = 0.15 * spacing`, `anchor_length = 6 * spacing` | `SupportCommon.cpp:772-773` | Organic tree loop seam gap and inner anchor tail | No | Toolpath seam-hiding micro-geometry | Internal |
| `SUPPORT_SURFACES_OFFSET_PARAMETERS = jtSquare, 0.` | `SupportCommon.cpp:192`, `SupportMaterial.cpp:101`, `TreeSupport.cpp:738` | Clipper join style for support surface offsets | No | Clipper robustness invariant | Internal |
| `rotate_angle = 22°` | `TreeSupport.cpp:3676` | Grid sampling rotation angle for overhang tip placement | No | Sampling lattice angle | Internal |
| `max_recursion_depth = 100` | `TreeSupport.cpp:4047` | Tree traversal stack overflow guard | No | Safety recursion limit | Internal |
| `thresh_big_overhang = 10² mm²` | `SupportParameters.hpp:331` | Hybrid tree threshold separating normal column vs tree branch | No | Hybrid mode internal classifier | Internal |
| `support_layer_height_min = 0.01 mm` | `SupportParameters.hpp:82` | Lower clamp for support layer height | No | Physical extrusion minimum (10 µm) | Internal |
| `0.95` density switch (`ipRectilinear` vs `ipSupportBase`) | `SupportParameters.hpp:144-162` | Switches from `FillSupportBase` to `FillRectilinear` near solid fill | No | Required by `FillSupportBase::fill_surface` `!full_infill()` invariant | Internal |
| `tree_branch_diameter_double_wall_area = pi*(5/2)²` | `SupportParameters.hpp:204` | Auto double-wall area threshold when `tree_support_wall_count == 0` | No | Overridable via `tree_support_wall_count` (0=auto, 1, 2) | Geometry |
| `Dim = 2` | `SupportSpotsGenerator.cpp:69` | Spatial KD-tree dimensionality | No | Mathematical constant | Internal |
