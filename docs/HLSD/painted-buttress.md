# Placed Vertical-Stability Buttress Supports

## Purpose

Tall, slender parts with no overhangs frequently wobble or detach under nozzle shear, yet automatic principal-axis buttress heuristics either miss irregular walls or place unwanted fins on faces where surface finish matters. Placed vertical-stability buttresses replace automatic buttress triggering with an explicit **vertical line / column placement tool** (`GLGizmoVerticalSupport`) and a fully configurable geometry + zero-gap connector pipeline.

Objects with no placed vertical buttress lines emit zero buttress geometry—even if a legacy project sets `support_vertical_stability = true`.

## Data Model & Persistence

`src/libslic3r/VerticalButtressLine.hpp` defines `VerticalButtressLine` (modeled directly on `BrimEarsPoint.hpp`):

- `Vec3f anchor_pos`: object-local wall contact anchor in mm.
- `Vec2f outward_normal`: unit XY outward direction of the buttress fin.
- `float z_bottom`, `float z_top`: object-local Z span in mm.
- `float base_width_override`: optional per-line base width override (`<= 0` inherits `support_stability_buttress_width`).

`ModelObject::buttress_lines` stores `std::vector<VerticalButtressLine>` alongside `brim_points`:

- **Transforms & object operations**: `translate`, `scale`, `rotate`, `mirror`, `bake_xy_rotation_into_meshes`, clone/copy, clipboard paste (`Selection.cpp`), and assemble/merge (`GUI_ObjectList.cpp`) all preserve and transform `buttress_lines` (including proper normal transformation under rotation/mirror/anisotropic scale).
- **Undo/Redo**: Appended at the end of `ModelObject::save`/`load` cereal archives.
- **3MF format**: Serialized in `Metadata/vertical_buttress_lines.txt` with `buttress_lines_format_version = 1` (appended in `bbs_3mf.cpp`), maintaining full backward compatibility with older `.3mf` files that omit this entry.
- **Incremental invalidation**: `PrintApply.cpp` compares `model_buttress_lines_data_changed()` and invalidates only `posSupportMaterial` and `posSimplifySupportPath` (never `posSlice`). `PrintObject::has_support()` returns `true` whenever `model_object->has_buttress_lines()` is true so buttress-only prints still run support generation without needing `enable_support = true`.

## Interactive Placement Gizmo (`GLGizmoVerticalSupport`)

Registered as `GLGizmosManager::EType::VerticalSupport` immediately after `EType::FdmSupports` (shortcut `J`, icons `toolbar_vertical_support.svg` / `toolbar_vertical_support_dark.svg`):

- **Strictly a vertical line/column tool**: no circular/spherical brush, no triangle subdivision, no bucket fill. Operates only on printable `MODEL_PART` volumes (ignoring modifiers and non-printing volumes).
- **Wall raycast & live ghost**: Hovering over a wall raycasts via `unproject_on_mesh`, rejects near-horizontal faces (`|normal.z| > 0.92`), projects the hit normal onto XY, and renders a crisp vertical guide line plus a semi-transparent tapered buttress column ghost reflecting live width, taper, and Z span.
- **Placement**:
  - Single left-click places a line from `z_bottom = 0` (build plate, or lowest model surface directly below when `!support_on_build_plate_only`) up to the clicked Z (or `model_height * support_stability_height_ratio` when **Auto height ratio** is enabled).
  - Left-click and vertical drag places a line with the exact dragged `[z_bottom, z_top]` span.
- **Editing**: Clicking a line selects it; dragging top/bottom endpoint handles adjusts `z_top`/`z_bottom`; dragging the vertical stem slides the column along the wall perimeter; right-click or `Delete`/`Backspace` removes the line.
- **Panel controls**: **Mirror opposing side** (raycasts `-outward_normal` onto the opposite wall to place a balanced opposing pair), **Auto height ratio**, **Clear all**, and Undo/Redo snapshots on every edit.
- **Camera compatibility**: `GLCanvas3D` does not force scene-center orbit (`use_scene_target`) while `VerticalSupport` is active, preserving cursor-pivot camera navigation.

## Configuration Surface

All active options live on `PrintObjectConfig`, are always visible in the **Support → Vertical support** optgroup (global and per-object), and are greyed out via `ConfigManipulation` whenever no object on the active plate (or the selected object) has placed buttress lines:

| Key | Type | Default | Role |
|---|---|---|---|
| `support_stability_buttress_width` | `float` (mm) | `8.0` (`0.4–200`) | Base outward reach at `z_bottom`. |
| `support_stability_top_width` | `float` (mm) | `0.0` (`0–100`) | Top outward reach at `z_top` (`0` tapers to `min_reach`). |
| `support_stability_taper` | `enum SupportStabilityTaper` | `sstLinear` | Taper profile (`Linear` or `EaseOut` quadratic). |
| `support_stability_height_ratio` | `percent` | `60%` (`5–100%`) | Default height fraction used by **Auto height ratio** click placement. |
| `support_stability_extend` | `float` (mm) | `0.0` (`0–50`) | Extra Z extension above `z_top`. |
| `support_stability_thickness` | `float` (mm) | `1.6` (`0.4–30`) | Lateral fin thickness perpendicular to `outward_normal`. |
| `support_stability_standoff` | `float` (mm) | `0.0` (`0–20`) | Column-to-wall XY clearance (`0` inherits `support_object_xy_distance`). |
| `support_stability_inset` | `float` (mm) | `0.5` (`0–10`) | Raw fin inward overlap past the wall contact point prior to standoff trim. |
| `support_stability_min_reach` | `float` (mm) | `1.2` (`0.4–20`) | Minimum outward reach floor near the top of the taper. |
| `support_stability_base_boost` | `percent` | `35%` (`0–200%`) | Bed-adhesion width flare at the bottom of the column. |
| `support_stability_base_boost_height` | `percent` | `15%` (`0–50%`) | Fraction of column height over which `base_boost` ramps down to zero. |
| `support_stability_connector_lines` | `int` | `1` (`0–3`) | Number of parallel connector lines bridging column to wall (`0` disables). |
| `support_stability_connector_spacing` | `float` (mm) | `1.5` (`0.2–20`) | Center-to-center lateral spacing when `connector_lines > 1`. |
| `support_stability_connector_width` | `float` (mm) | `0.0` (`0–10`) | Connector extrusion width (`0` inherits `support_line_width`). |
| `support_stability_connector_gap` | `float` (mm) | `0.0` (`0–2`) | XY clearance between connector tip and model wall (`0.0` = literal zero-gap contact). |
| `support_stability_connector_interval` | `int` (layers) | `1` (`1–50`) | Emit connectors on every `N`-th layer. |

Legacy keys `support_vertical_stability` and `support_stability_min_aspect_ratio` remain registered in `PrintConfig` for backward-compatible `.3mf` / profile loading, are hidden from the UI, and are ignored during slicing. Loading a `.3mf` where `support_vertical_stability == true` and no object has `buttress_lines` triggers a one-time notification pointing users to the **Vertical support** tool.

## Slicing & Zero-Gap Connector Pipeline

1. **Spec construction (`build_buttress_specs_from_lines`)**: Resolves `SupportParameters::ButtressParams` and transforms each `VerticalButtressLine` from object-local space into scaled print-slice coordinates (`anchor`, `outward_dir`, `[z_bottom_mm, z_top_mm + extend_mm]`, `base_width_mm`).
2. **Per-layer wall contact & tapered fin (`generate_buttress_layer_geometry`)**:
   - Intersects the inward ray `(anchor + outward * standoff, -outward)` against `object_layer_polys` (with fallback to `anchor`), so tapered, sloped, or curved walls stay accurately tracked across Z.
   - Evaluates the `Linear` or `EaseOut` reach profile between `base_width_mm` and `top_width_mm` (floored by `min_reach_mm`), applies the bottom `base_boost` flare, and trims the main column against `expand(object_layer_polys, standoff)`.
3. **Zero-gap connectors**:
   - When `connector_lines > 0` and `(layer_idx % connector_interval) == 0`, emits `N` parallel connector strips centered laterally on the fin (spaced by `connector_spacing`), trimmed **only** against `expand(object_layer_polys, connector_gap)`—so `connector_gap == 0.0` preserves literal zero-gap contact with the model perimeter.
   - In `SupportMaterial.cpp`, main column polygons are unioned after `generate_base_layers()`, while zero-gap connector polygons (`support_islands`) and direct single-line `ExtrusionPath`s (`support_fills`) are appended **after** `generate_support_toolpaths()` so standard support XY-gap trimming never erases the zero-gap bridge to the wall.

## Cross-Subsystem Constraints

- **Live Preview (S6)**: All active `support_stability_*` keys are listed in `support_affecting_keys()`, so editing placed lines or tweaking parameters refreshes live support previews.
- **Support Process Presets (S8)**: `support_stability_*` and `support_vertical_stability` are explicitly excluded from support preset geometry/override key sets so applying a support process preset never overwrites user-tuned buttress dimensions.
- **Per-Island Support Overrides (S9/S10)**: Standalone placed buttress columns are excluded from per-island support overrides unless their footprint merges into a regular support island.
