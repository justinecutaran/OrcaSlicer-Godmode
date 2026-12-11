# Camera Navigation, Preview Toolpath Picking, and Recenter Guard

## Purpose

OrcaSlicer shares a single `Camera` instance across Prepare (`CanvasView3D`), Preview (`CanvasPreview`), and Assemble (`CanvasAssembleView`). Navigation must let users orbit, pan, and zoom cleanly around arbitrary off-center details in both Prepare and Preview without losing the inspected focus point or snapping back to the plate center.

## Design

### 1. Target-Pivot Invariant (`CameraNavigationMath.hpp`, `Camera.{hpp,cpp}`)

`Camera::rotate_on_sphere_with_target` and `Camera::rotate_local_with_target` rotate `m_view_matrix` around an arbitrary world-space pivot. Immediately after updating `m_view_matrix`, both call `Camera::sync_target_to_pivot(pivot)` (backed by pure helper `compute_synced_target_for_pivot`):

- Projects `(pivot - get_position())` onto `get_dir_forward()`.
- When `proj > EPSILON`:
  - In **Perspective** mode, `Camera::apply_projection` scales the near plane by `near_z / (m_zoom * m_distance)`. Updating `m_distance` to `proj` while keeping `m_zoom * m_distance` invariant (clamped safely to `[min_zoom(), max_zoom()]`) produces zero FOV pop during orbiting and matches the orthographic scale at the pivot depth when switching to Ortho views.
  - In **Orthographic** mode, updates `m_distance = proj` while leaving `m_zoom` unchanged.
- Calls `update_target()` (`m_target = get_position() + m_distance * get_dir_forward()`) and `update_zenit()`.

Additional invariants preserved across `Camera`:
- `Camera::translate_world(displacement)` delegates directly to `translate(displacement)` instead of reading `m_target` before `update_target()`.
- `Camera::recover_from_free_camera()` calls `update_target()` before `look_at(...)` so removing residual camera roll never snaps toward a stale target.
- `Camera::load_camera_view(cam)` copies `m_distance` and auto-zoom guard state alongside `m_target`, `m_zoom`, and `m_view_matrix`.

### 2. Preview Toolpath Cursor Picking (`GCodeViewer.{hpp,cpp}`, `GLCanvas3D.cpp`)

In FFF Preview (`CanvasPreview`), toolpaths are rendered by `libvgcode` rather than `GLCanvas3D::m_volumes`. `GLCanvas3D::_raycast_nav_surface_at` centralizes navigation surface resolution for orbit pivot (`resolve_orbit_pivot`), focal zoom anchor (`resolve_zoom_anchor_3d`), and perspective pan depth (`get_camera_pan_anchor`):

1. **Visible Toolpath Pick (`GCodeViewer::pick_visible_toolpath_point`)**: Queries a lazy cached `ToolpathPickGrid` (uniform 3D grid where each segment is assigned once by midpoint while every non-empty cell stores a tight `BoundingBoxf3` covering both endpoints, preventing missed long segments). Built on demand only when G-code generation, `[min_vertex, max_vertex]` slider range, visible extrusion roles, or travel visibility changes. Ignores hidden layers, hidden extrusion roles, hidden travel moves, and points clipped by the section view plane. Tests hit cells front-to-back with a `12 px` screen-space tolerance.
2. **Printable Object Shell Fallback**: `SceneRaycaster::EHitMode::VolumesOnly` with `is_printable_nav_volume` (which excludes `is_preview_overlay`, `is_modifier`, `is_wipe_tower`, `is_sla_pad()`, and `is_sla_support()`).
3. **Clamped G-code AABB Fallback**: Ray intersection against `GCodeViewer::get_visible_paths_bounding_box()`, whose Z span is clamped to the active layer slider range.
4. **Visible Bed Fallback**: `SceneRaycaster::EHitMode::SceneOnly` when the bed is visible, followed by the standard fallback chain.

The existing screen-size-invariant 3D crosshair pivot indicator (`GLCanvas3D::_render_orbit_pivot_indicator`) renders in both Prepare and Preview via the same post-scene pass.

### 3. Auto-Zoom Recenter Guard (`Camera.{hpp,cpp}`, `GLCanvas3D.cpp`, `Plater.cpp`)

To prevent background reslices, preview reloads, or non-material config refreshes (such as `bed_shape_changed()`) from snapping a zoomed-in camera back to the plate center:

- `Camera` tracks `m_user_navigated_since_auto_zoom` and `m_last_auto_zoom_scene` (scene bounding box + FNV-1a signature over active `ModelObject` IDs and instance counts).
- Any user orbit, pan, gesture, wheel zoom, drag-dolly, or keyboard zoom sets `mark_user_navigated()`.
- Explicit user view actions (`select_view`, `select_plate`, Fit button, middle double-click, Focus mode toggle, switching to a different plate, opening/creating a project, adding a plate) clear the flag or tag requests `is_explicit = true`.
- Automatic `requires_zoom_to_bed`, `requires_zoom_to_plate`, and `requires_zoom_to_volumes` flags are evaluated through `should_skip_auto_zoom(...)` in `GLCanvas3D::_render_frame`: if the user has navigated manually and neither the object set nor the scene bounding box changed by `>= 10%`, the automatic recenter is skipped and logged at `debug` level.

## Constraints & Verification

- Pure math helpers (`compute_synced_target_for_pivot`, `PureCameraOrbitModel`, `pick_closest_visible_toolpath_point`, `ToolpathPickGrid`, `should_skip_auto_zoom`) live in header-only `src/slic3r/GUI/CameraNavigationMath.hpp` with zero wxWidgets or `libslic3r` slicing dependencies.
- Covered by Catch2 suite `tests/libslic3r/test_camera_navigation.cpp` (`[camera]`).
