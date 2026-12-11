# Per-Island Support Type & Geometry Overrides (Partitioned Support Generator Zones)

## Purpose

Extends `SupportIslandOverride` entities (see `docs/HLSD/support-island-overrides.md`) so any support island on a single `ModelObject` can independently override **support type**, **support style**, **Z-gaps**, **interface top/bottom layer counts**, **`support_on_build_plate_only`**, **threshold angles**, **tree-support geometry parameters**, and **bridge-support rib parameters**—including mixing Normal (Grid/Snug) and Tree (Organic/Slim/Strong/Hybrid) supports on the same object without double extrusions or Z-ordering violations.

## Fast Path vs. Partitioned Multi-Zone Path

In `PrintObject::_generate_support_material()` (`src/libslic3r/PrintObject.cpp`):

- **Fast Path (zero overhead)**: Each override's resolved `PrintObjectConfig` in `m_island_support_configs` is compared against `this->support_config()` across `support_island_geometry_keys()`. If no override differs on any geometry key (e.g., no overrides or fill/speed-only overrides), the stock single-pass generator executes untouched, producing byte-identical output.
- **Partitioned Multi-Zone Path**: When one or more overrides (`Zone 1..K`) alter any geometry key:
  1. All mutable `PrintObject` state (`m_config`, `m_effective_support_config`, `m_has_effective_support_overlay`, `m_slicing_params`, `m_island_support_configs`) is saved behind an RAII `ScopeGuard` that also frees any unconsumed `ZoneSupportLayers` on cancellation (`CanceledException`) or exception unwind.
  2. Each geometry zone `k` receives a `SupportZoneMask` built by `build_support_zone_mask_regions()` (`src/libslic3r/Support/SupportIslandOverride.{hpp,cpp}`):
     - Uses each seed's `overhang_footprint_xy` (falling back to `bbox_xy - center_offset_mm` or `seed_point_obj`), expanded in XY by `1.5 × support_line_width` and padded in Z (`[z_min - 0.5 × lh, z_max + max(0.6, max_top_z_gap + 2 × lh)]`) so the overhang underside sitting above `seed.z_max` is reliably captured without bleeding into unrelated overhangs at other heights.
     - Zone 0 (default) receives `exclude_regions` equal to the union of all Zone `1..K` regions and retains only fill-only island configs so fill-only islands continue to work alongside geometry zones.
  3. Before each zone run, `m_print->throw_if_canceled()` is checked, `m_support_layers` and `clear_tree_support_preview_cache()` are cleared, and per-layer transient overhang buffers (`loverhangs`, `loverhangs_bbox`, `sharp_tails`, `cantilevers`, `sharp_tails_height`) are cleared so zero state leaks between zones.
  4. Each zone sets `m_config` and `m_effective_support_config` to `zone_cfg` (preserving `layer_height` and all `raft_*` keys from the object's original config), updates only the support-gap fields of `m_slicing_params` (keeping `object_print_z_min`, `raft_*`, and `belt_floor_*` strictly invariant), runs `TreeSupport` or `PrintObjectSupportMaterial` with `set_zone_mask(&mask)`, and captures `m_support_layers` into `ZoneSupportLayers`.
     - Overridden zones (`1..K`) run with `skip_buttresses = true` so S5 vertical buttresses are generated once in Zone 0.
     - Non-empty zones register their `override_id` into `m_matched_island_override_ids` so matched geometry overrides are never flagged orphaned.

## Generator Zone-Mask Partitioning

- **Classic / Normal (`SupportMaterial.hpp/.cpp`)**: `PrintObjectSupportMaterial::top_contact_layers()` filters `overhang_polygons`, `contact_polygons`, and `enforcer_polygons` via `m_zone_mask->filter_polygons(..., layer.print_z)` when `m_zone_mask != nullptr`. Because all downstream bottom contacts, intermediate layers, interfaces, and fills derive from `top_contact_layers`, this partitions the entire normal support pipeline in one hook.
- **Tree — Organic, Slim, Strong, Hybrid (`TreeSupport.hpp/.cpp`)**: `TreeSupport::detect_overhangs()` filters `layer->loverhangs` (preserving the exact `Detected` / `Enforced` / `SharpTail` partitioning for `overhang_types`) via `m_zone_mask->filter_expolygons(..., layer->print_z)` and filters `m_vertical_enforcer_points` via `m_zone_mask->contains_point(...)`. Both classic/slim/strong/hybrid `TreeSupport` and organic `TreeSupport3D` consume `detect_overhangs()`, partitioning every tree style uniformly.

## Intra-Object Collision-Free Z-Aligned Merge

`merge_support_layer_zones(PrintObject&, std::vector<ZoneSupportLayers>&, double raft_top_z)` (`src/libslic3r/Support/SupportMerge.{hpp,cpp}`):

1. **Deterministic Priority**: Overridden zones (`override_id > 0`) sorted ascending by `override_id`, followed by default Zone 0 (`override_id == 0`).
2. **Raft Deduplication & Tagging**: Layers with `print_z <= raft_top_z + EPSILON` are dropped from overridden zones (Zone 0 owns the single shared raft). Each overridden zone's `support_fills` is wrapped in a child `ExtrusionEntityCollection` tagged with `support_island_id = zone.override_id` so `GCode::extrude_support()` applies per-island speeds/dynamics after merging.
3. **Pairwise Collision-Free Clipping**: For every vertically overlapping layer pair `(hi, lo)` across zones, reuses `collect_extrusion_footprint_world()` and `clip_support_extrusion_collection()` with `seam_margin = 0.35 × max(w_hi, w_lo)`:
   - Support interfaces take priority over support bases (`lo`'s interface notches `hi`'s base).
   - `lo`'s base is clipped against `hi`'s full footprint; `lo`'s interface is clipped against `hi`'s interface; `lo->support_islands` is trimmed accordingly.
4. **Z-Aligned Reassembly**: Surviving layers are sorted strictly ascending by `print_z`, coincident layers (`|print_z_a - print_z_b| <= EPSILON`) are combined into one `SupportLayer` (merging child collections and unioning `support_islands`), emptied/discarded layers are freed via `PrintObject::clear_support_layers()`, and sequential `id` / `lower_layer` / `upper_layer` links are assigned.

## GUI Unlock & Raft Guardrail

- `TabPrintSupportIsland` (`src/slic3r/GUI/Tab.{hpp,cpp}`) unlocks all `support_island_geometry_keys()` for editing and dynamic style-dependent greying (selecting `tree(auto)` on an island unlocks `tree_support_*` controls even when the parent object is `normal(auto)`).
- Only the 5 raft keys (`raft_layers`, `raft_contact_distance`, `raft_expansion`, `raft_first_layer_density`, `raft_first_layer_expansion`) remain disabled per island with tooltip `"Raft lifts the entire object and must be configured at the object or global level."`.
