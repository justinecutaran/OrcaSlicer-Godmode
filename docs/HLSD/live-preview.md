# Live Rough Preview in Prepare

## Purpose

Tuning support placement, bridge supports, vertical buttresses, brims, rafts, and infill patterns normally requires waiting for a full slice cycle in Preview and switching back and forth to Prepare. Live Rough Preview renders immediate, semi-transparent 3D overlays directly on the Prepare build plate whenever relevant settings, transforms, support paintings, or buttress lines change—without running a full slice and without touching `Plater`'s real `Print` state or `BackgroundSlicingProcess`.

When disabled (`live_preview_enabled = false`, the default), zero worker threads are spawned, zero overlays are rendered, and stock OrcaSlicer behavior and performance are completely unchanged.

## Architecture

### 1. Pure Backend Geometry (`src/libslic3r/LivePreviewGeometry.{hpp,cpp}`)

All geometry generation runs in `libslic3r` on a **private scratch `Print`** populated from a lightweight copy of the affected `ModelObject`(s) and current `DynamicPrintConfig`. External `Print` instances and `BackgroundSlicingProcess` are never accessed or invalidated.

- **Key classification**:
  - Supports: `support_affecting_keys()` (`SupportPreset.hpp`)
  - Brim & Raft: `brim_affecting_keys()`, `raft_affecting_keys()`
  - Infill: `infill_affecting_keys()`
  - `classify_live_preview_tiers()` maps any config diff to a `LivePreviewTier` bitmask.
- **Tier 1 — Supports (`build_live_preview_supports`)**:
  - Runs `PrintObject::generate_support_preview()` (`slice()` + `generate_support_material()`) on the scratch `PrintObject`.
  - Partitions each support layer's `support_islands` cleanly into three disjoint classes: **base**, **interface** (by `erSupportMaterialInterface` extrusion role), and **vertical buttress** (via `FFFSupport::generate_buttress_layer_geometry()`), guaranteeing per-layer total area parity with a full slice.
  - Groups connected 3D support islands (`extract_support_islands`) using Union-Find across consecutive support layers with XY polygon overlap. Sorts islands deterministically by `(min_z_layer, bbox_xy.min.x, bbox_xy.min.y)` to produce stable 1-based `SupportIslandInfo::deterministic_id`, `seed_point_obj`, `overhang_footprint_xy`, and `polygons_by_layer` (consumed by per-island override workflows).
- **Tier 2 — Brim & Raft (`build_live_preview_brim_raft`)**:
  - Slices only the bottom `max(1, raft_layers + brim_layers + 1)` layers via `PrintObject::slice_bottom_layers_for_preview()`.
  - Runs `make_brim()` (including multi-layer `brim_height` and Square/Sloped `brim_bonding_*` collars) and raft-only support generation to produce flat footprint layers matching full-slice area.
- **Tier 3 — Infill Cutaway (`build_live_preview_infill_slice`)**:
  - Slices printable `MODEL_PART` volumes at a single user-selected Z plane (`slice_mesh_ex`), insets by `wall_loops * wall_line_width`, and runs the real `Fill::new_from_type()` generator (gracefully mapping whole-object octree patterns such as `ipAdaptiveCubic`/`ipSupportCubic`/`ipLightning` to single-layer equivalents).
- **Debounce & Soft-Budget State Machine (`LivePreviewDebouncer`)**:
  - Injectable-clock state machine coalescing edits over `live_preview_debounce_ms` (default `250 ms`), flagging immediate cancellation of in-flight scratch jobs on newer edits, and auto-pausing any tier that exceeds `2 × live_preview_max_ms` (default `1500 ms`) twice in a row.

### 2. GUI Service, Rendering & Non-Interference (`src/slic3r/GUI/LivePreview.{hpp,cpp}`)

`Plater` owns a single `LivePreviewService` instance:

- **Lazy worker & cancellation**: The background thread is created only when `live_preview_enabled` is toggled on and joined cleanly on disable or `Plater` shutdown. Newer edits call `scratch_print->cancel()` immediately while dimming existing overlays to alpha `0.25`.
- **Large-plate guard**: When the active plate holds more than `live_preview_max_objects` (default `3`) objects, live preview restricts generation to the currently selected object(s).
- **Isolated overlay rendering**: All GPU overlay meshes set `GLVolume::is_preview_overlay = true` and live exclusively inside `LivePreviewService`—never inside `GLCanvas3D::m_volumes`, `volumes_bounding_box()`, collision checks, or export. `is_printable_nav_volume()` also excludes `is_preview_overlay` so camera orbit/zoom never latches onto overlays.
- **Pickable support islands**: Tier 1 uploads per-island `MeshRaycaster`s into `SceneRaycaster::EType::LivePreviewSupport` (`EIdBase::LivePreviewSupport = 3000000`), queried via dedicated `SceneRaycaster::hit_live_preview_support()` without blocking normal left-click object picking or camera navigation.
- **UI**: Exposed as a Prepare toolbar dropdown (`toolbar_live_preview*.svg`) with master + per-tier toggles, auto-pause Resume buttons, an infill cutaway Z slider, a compact `"Live preview (rough — not sliced)"` HUD badge, and Preferences (`Slicing → Live rough preview in Prepare`).
- **FDM Support Gizmo isolation**: `GLGizmoFdmSupports::run_thread()` routes its green support preview through `LivePreviewService::build_support_preview_mesh_for_object()` on a private scratch `Print`, eliminating the legacy `print->restart()` mutation of `Plater`'s real `Print`.

## AppConfig Keys (GUI-only, no `.3mf` format changes)

| Key | Default | Purpose |
|---|---|---|
| `live_preview_enabled` | `false` | Master toggle (stock behavior when off). |
| `live_preview_supports` | `true` | Enable Tier 1 support base / interface / buttress overlay. |
| `live_preview_brim_raft` | `true` | Enable Tier 2 brim & raft footprint overlay. |
| `live_preview_infill` | `true` | Enable Tier 3 single-Z rough infill cutaway plane + lines. |
| `live_preview_debounce_ms` | `250` | Debounce window in milliseconds before regenerating. |
| `live_preview_max_objects` | `3` | Plate object threshold above which preview scopes to selection. |
| `live_preview_max_ms` | `1500` | Soft time budget per tier (auto-pauses after 2 consecutive `> 2×` runs). |
