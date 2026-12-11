# Per-Support-Island Settings Entities (Fill/Extrusion & Process Preset Overrides)

## Purpose

Allows users to select individual (or grouped) 3D support islands directly in the Prepare 3D viewport via Live Rough Preview and attach persistent, renameable `SupportIslandOverride` entities as children of the parent `ModelObject` in the Object List. Each entity overrides fill/extrusion settings (`support_base_pattern`, spacing, interface pattern/spacing, bridge-support fill keys, speeds, accelerations, jerk, flow, line width) and/or assigns a non-destructive Support Process Preset (`support_process_preset` + `support_process_preset_scope`) strictly to the matched support islands without altering other support islands or model toolpaths.

## Data Model & Persistence

- **`SupportIslandSeed` & `SupportIslandOverride`** (`src/libslic3r/Support/SupportIslandOverride.{hpp,cpp}`):
  - Stored on `ModelObject::support_island_overrides` (`std::vector<SupportIslandOverride>`).
  - Each override holds a unique `id`, human-readable `name` (default `"Support Island N"`), one or more `SupportIslandSeed`s (object-local `seed_point_obj`, `seed_normal_obj`, `z_min`, `z_max`, `bbox_xy`, and `overhang_footprint_xy`), non-destructive `support_preset_name` + `support_preset_scope`, explicit `DynamicPrintConfig config`, and transient `orphaned` state.
  - Preserved across `ModelObject::assign_copy()`, object copy/paste (`Selection::copy_selection_to_clipboard`), and Undo/Redo cereal archives (`ModelObject::save`/`load`).
- **`.3mf` Sidecar Persistence (`src/libslic3r/Format/bbs_3mf.{hpp,cpp}`)**:
  - Written to `Metadata/support_island_overrides.config` (version `1`, JSON payload) only when at least one `ModelObject` has non-empty `support_island_overrides`.
  - Older `.3mf` files without the sidecar load cleanly with empty overrides.

## Island Matching & Orphan Detection

- **Connected-component grouping (`group_support_island_components`)**: Uses the exact same XY overlap adjacency DSU and deterministic `(min_z_layer, bbox_xy.min.x, bbox_xy.min.y)` ordering as Live Rough Preview (`LivePreviewGeometry.cpp`).
- **Matching (`match_support_island_to_override`)**: Matches a component to an override when either:
  1. Any layer polygon contains (or lies within `2.0 mm` of) a seed's `seed_point_obj.xy` with overlapping Z ranges (`±0.5 mm`), or
  2. XY bounding-box IoU with a seed exceeds `0.5` with overlapping Z ranges.
  - Ties break deterministically by lowest `override.id`.
- **Orphan handling**: When Live Rough Preview (Tier 1 Supports) runs and an override matches no current island, `ov.orphaned` is flagged `true` without deleting the override; the Object List displays the item dimmed/italic with `obj_warning` icon and tooltip `"No support island found at this location"`.

## Slicing & G-Code Integration

- **Config Precedence (`resolve_effective_island_support_config`)**:
  `island.config > resolve_support_process_overlay(..., island.support_preset_name, island.support_preset_scope) > object effective support config (including S8) > global print config`.
- **`PrintApply.cpp`**: Detects changes via `model_support_island_overrides_data_changed()`, invalidates `posSupportMaterial`, `posSimplifySupportPath`, and `psGCodeExport`, resolves per-island `PrintObjectConfig`s onto `PrintObject::m_island_support_configs`, and skips all extra work when empty.
- **Toolpath Partitioning (`SupportCommon.cpp`, `SupportParameters.hpp`)**:
  - When `print_object->island_support_configs()` is empty, the stock support toolpath code runs untouched (byte-identical G-code).
  - Otherwise, `generate_support_toolpaths()` groups support layers into connected 3D islands, builds per-layer `(override_id, mask)` polygons, constructs per-island `SupportParameters(const PrintObject&, const PrintObjectConfig&)`, and partitions interface and base polygons via exact boolean intersection/difference into child `ExtrusionEntityCollection`s tagged with `support_island_id = override_id`.
- **G-Code Emission (`GCode.cpp`)**:
  - `GCode::extrude_support()` checks `support_fills.support_island_id`; when non-zero, it temporarily swaps `m_active_support_config` via `ScopeGuard` to `m_active_print_object->island_support_config(id)` so per-island support speeds, interface speeds, accelerations, jerk, MVS, and cooling bypass emit cleanly without leaking to unoverridden islands or model walls.

## GUI Workflow

- **Prepare Picking (`GLCanvas3D.cpp`, `LivePreview.{hpp,cpp}`)**:
  - `Ctrl + left-click` on `SceneRaycaster::EType::LivePreviewSupport` toggles islands in a transient multi-selection (same object); clicking empty space or pressing `Esc` clears it.
  - `Right-click` on a live support island opens a context menu with `"Support island settings..."`, `"Edit support island settings"`, `"Remove island from group"` / `"Delete support island settings"`, and `"Add to existing support island..."`.
  - Overridden islands render with an amber tint overlay; Ctrl-selected or Object-List-selected override islands render with a cyan highlight overlay.
- **Object List & Settings Tab (`ObjectDataViewModel.{hpp,cpp}`, `GUI_ObjectList.{hpp,cpp}`, `Tab.{hpp,cpp}`, `ParamsPanel.{hpp,cpp}`, `GUI_ObjectSettings.cpp`)**:
  - `ItemType::itSupportIsland` child nodes appear under parent `itObject` (renameable and deletable with Undo/Redo).
  - Selecting an `itSupportIsland` opens `TabPrintSupportIsland`, binding all `support_island_overridable_keys()`, all `support_island_geometry_keys()` (handled via partitioned multi-zone support generation — see `docs/HLSD/support-island-geometry-zones.md`), and the S8 Support Process Preset selector/effective summary. Only raft keys (`raft_layers`, `raft_contact_distance`, `raft_expansion`, `raft_first_layer_density`, `raft_first_layer_expansion`) remain greyed out at the island level because rafts lift the entire object Z frame.
