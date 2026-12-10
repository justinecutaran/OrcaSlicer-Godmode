# Atomic Bridge Ordering (`bridge_print_together`)

## Purpose

By default, OrcaSlicer may split a connected bridge into multiple `ExtrusionEntityCollection`s (for example when length-tiered bridges partition a bridge by span length, when angles differ across sub-surfaces, or when adjacent `ExPolygon`s share anchors), re-sort individual non-monotonic bridge strands during infill path planning, or leave a bridge mid-span to print nearby sparse or solid infill before returning. Splitting a bridge mid-span lets the already-laid strands cool unevenly, adds avoidable retractions and travels between neighboring strands, and degrades surface uniformity.

`bridge_print_together` (`Always print bridges together`, `PrintRegionConfig`, default `false`) guarantees that every connected bridge region on a layer is planned and emitted as one uninterrupted atomic block before the toolhead moves to any other feature on that layer.

## Pipeline Architecture

### 1. Region Grouping in `Layer::make_fills` (`src/libslic3r/Fill/Fill.cpp`)

- **Inert fast-path:** When `bridge_print_together` is `false` for a region, `Layer::make_fills` executes the stock path with zero extra allocations or reordering.
- **Connected-component clustering:** When `bridge_print_together` is `true`, all `erBridgeInfill` and `erInternalBridgeInfill` collections produced for the same region and extruder are tracked with their `ExPolygon` footprints. Components are connected whenever footprints overlap after expanding by `max(flow.scaled_width(), scaled(0.5 mm))`, so adjacent bridge sub-regions (including length-tiered span bands) are grouped into a single bridge island.
- **Atomic single-collection islands:** A connected island that already lives in a single `ExtrusionEntityCollection` keeps its native scan order and sets `no_sort = true` so `GCode::extrude_infill` cannot re-sort its strands.
- **Atomic multi-collection islands:** When an island spans multiple collections (e.g. Short/Medium/Long bridge tiers within one stepped bridge), its leaf paths are merged into one `ExtrusionEntityCollection` with `no_sort = true`, sorted monotonically along the axis perpendicular to the dominant bridge strand direction, with alternating nearest-endpoint orientation. Every leaf preserves its original `bridge_tier`, flow, width, height, and extrusion role.

### 2. Atomic Emission & Inter-Strand Travel in `GCode` (`src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`)

- **`GCode::extrude_infill`:** Detects atomic bridge collections via `is_atomic_bridge_collection()` (a `no_sort` collection whose leaves are exclusively `erBridgeInfill` / `erInternalBridgeInfill`).
  - Existing ordering invariants are preserved: when `unsupported_wall_last` or narrow bridge-sliver thresholds split infill into `sparse_group` and `solid_bridge_group`, `sparse_group` still prints completely before `solid_bridge_group`, and deferred unsupported walls still print after bridges.
  - When an atomic bridge collection is selected by the outer greedy chain, its inner entities are emitted strictly in order without re-chaining or interleaving any non-bridge collection.
  - Strand `0` is emitted with standard retraction rules (approaching from outside the bridge). For strands `1..N-1`, a `ScopedAtomicBridgeRegion` activates `GCode::m_active_atomic_bridge_region`, pointing to the union of the bridge's strand paths expanded by `max(2 * width, 1.0 mm)` to cover the anchor perimeter band.
- **`GCode::needs_retraction`:** When `m_active_atomic_bridge_region` is active and the current extrusion role is `erBridgeInfill` or `erInternalBridgeInfill`, travels contained entirely inside the active bridge safe zone suppress unnecessary inter-strand retractions and Z-hops (compensating for bridge fills setting `link_max_length = 0`). Any travel leaving the safe zone (for example to a distant bridge island or a non-bridge region) falls through to stock retraction logic.

## Constraints & Interactions

- **Backward compatibility:** Default `false`; produces byte-identical executable G-code compared to stock OrcaSlicer when disabled.
- **Per-object / modifier / height-range / plate overrides:** Registered in `PrintRegionConfig`, `Preset.cpp`, `PrintObject.cpp` (invalidating `posPrepareInfill`), and `GUI_Factories.cpp` (`PART_CATEGORY_SETTINGS`), so it can be toggled globally, per object, per plate, or inside a height-range/modifier volume.
- **Length-tiered bridges (`enable_length_tiered_bridges`):** Tier fan markers, speeds, flows, and line widths live on each leaf `ExtrusionPath` and remain intact after multi-collection merging.
- **Multi-extruder:** Grouping is partitioned by `(region, extruder)` so bridges assigned to different extruders are never merged across tool changes.
