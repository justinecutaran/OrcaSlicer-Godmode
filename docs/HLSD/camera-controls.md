# Customizable 3D Viewport Navigation & CAD Presets — High Level Design

## Purpose and scope

OrcaSlicer's 3D canvases (**Prepare**, **Preview**, and **Assemble**) share a
centralized, modifier- and chord-aware camera control subsystem
(`CameraControlConfig`) that replaces bare single-button drag mapping with
configurable bindings, CAD presets (`OrcaDefault`, `SketchUp`, `Fusion360`,
`Blender`, `SolidWorks`, `Tinkercad`, `Custom`), cursor-raycast orbit pivots,
focal zoom targets, independent speed multipliers, and axis inversions.

`OrcaDefault` matches stock OrcaSlicer navigation identically (`LMB → Orbit`,
`MMB/RMB → Pan`, `Shift+LMB → BoxSelect`, `ConstrainedTurntable`,
`SelectionOrPlate`, `ScreenCenter` zoom, all speeds `1.0`, all inversions off).

## Centralized config & specificity resolver (`CameraControlConfig.hpp/.cpp`)

`CameraControlSettings` is pure data with zero wxWidgets/OpenGL dependencies so
preset rules, input resolution, and `AppConfig` migration are unit-tested
directly (`tests/slic3rutils/test_camera_controls.cpp`).

`resolve_camera_action(cfg, left, middle, right, mods, is_moving, is_dragging)`
resolves mouse state deterministically:

1. **Touchpad mode:** Preserves stock touchpad controls (`Alt + Move → Orbit`,
   `Shift + Move → Pan`) when `touchpad_mode` is enabled.
2. **Chord priority:** When dragging with `left && middle`, tests
   `CameraMouseButton::LeftPlusMiddle` with exact `mods` first (enabling
   SketchUp `LMB+MMB` pan while `MMB` alone orbits).
3. **Exact modifier match:** Tests `(active_button, exact_mods)` against
   `cfg.bindings`. A modified chord such as `Shift+MMB` never silently falls
   back to bare `MMB`, so binding `Shift+MMB` to `Pan` or `None` completely
   suppresses bare `MMB`'s action while `Shift` is held.

## Persistence & legacy `AppConfig` bridge

New keys (`camera_control_preset`, `camera_control_bindings`,
`camera_orbit_mode`, `camera_orbit_pivot_mode`, `camera_allow_orbit_below_bed`,
`camera_show_pivot_indicator`, `camera_zoom_target_mode`,
`camera_middle_dclick_action`, `camera_invert_*`, `camera_pan_mult`,
`camera_zoom_mult`) live in `AppConfig`.

- **Migration on load:** `camera_control_preset` defaults to empty in
  `AppConfig::set_defaults()`. When absent or empty on load,
  `load_from_app_config()` hydrates `CameraControlSettings` from legacy keys
  (`left/middle/right_mouse_drag_action`, `use_free_camera`,
  `reverse_mouse_wheel_zoom`, `zoom_to_mouse`, `camera_orbit_mult`,
  `camera_navigation_style`) so existing user profiles keep their exact setup.
- **Mirror-back on save:** `save_to_app_config()` writes both the new keys and
  the corresponding legacy keys so callers that read legacy keys directly
  (`KBShortcutsDialog`, `DesignSketchTool`, `Plater`) stay in sync.

## `GLCanvas3D` execution invariants

- **Latched orbit pivot (`m_active_orbit_pivot`):** On the first frame of an
  orbit drag, `resolve_orbit_pivot()` computes the 3D pivot once (raycasting
  printable volumes/bed in Prepare, or printable volumes → G-code bounding box
  → bed in Preview, falling back through `SelectionCenter →
  ActivePlatePrintableVolumesCenter → ActivePlateCenter → Camera::m_target`)
  and latches it in `std::optional<Vec3d> m_active_orbit_pivot` until drag end
  or action switch. Re-raycasting per mouse-move tick is avoided because moving
  the surface under the cursor causes camera whip. Navigation raycasts (orbit
  pivot, focal zoom anchor, and perspective pan depth) pass a volume filter to
  `SceneRaycaster::hit()` that ignores modifiers, negatives, support
  enforcers/blockers (`GLVolume::is_modifier`), wipe tower, and SLA
  pads/supports so translucent modifier shells never steal navigation depth,
  while `EHitMode::Picking` remains unfiltered so modifiers stay selectable.
- **Turntable vs. Trackball:** `ConstrainedTurntable` recovers from free camera
  and calls `Camera::rotate_on_sphere_with_target()` with zenith clamping
  governed by `!cfg.allow_orbit_below_bed && technology != ptSLA`.
  `FreeTrackball` calls `Camera::rotate_local_with_target()` so free-camera
  orbits preserve off-origin pivots accurately.
- **3D pivot indicator:** When `show_pivot_indicator` is enabled during active
  orbit, `_render_orbit_pivot_indicator()` draws a screen-size-invariant
  (~12 px) 3-axis crosshair and central octahedron dot with a depth-tested pass
  and a translucent X-ray pass, clearing immediately on mouse release.
- **Pixel-locked 3D focal zoom:** Wheel zoom and `ZoomDolly` drag resolve a 3D
  anchor (`m_scene_raycaster.hit()` falling back to the `Z = 0` bed plane over
  empty sky so background depth `1.0` never causes sudden backward jumps) and
  shift the camera after `_update_camera_zoom()` so the anchor stays pinned to
  the same screen pixel.
- **Box select, context menu & mid-drag handoff:** Empty-space `LMB` box select
  (when `LMB` is bound to `BoxSelect`) arms on `LeftDown` and activates only
  after crossing a 3 px drag threshold, preserving single-click deselect,
  object dragging, gizmos, and right-click context menus. Switching actions
  mid-drag (e.g., pressing `Shift` or `LMB` while orbiting with `MMB`) resets
  the opposing drag anchor cleanly without releasing mouse capture until all
  mouse buttons are up.

## Preferences UI (`Preferences.cpp`)

**Preferences → Control → Camera** binds all controls to a working
`CameraControlSettings` copy: choosing any named preset populates every widget
immediately, editing any individual binding or option flips the preset
dropdown to `Custom`, **Cancel** discards changes, and **OK** saves to
`AppConfig` and calls `reload_camera_control_config()` on the active Prepare,
Preview, and Assemble canvases immediately without restarting.
