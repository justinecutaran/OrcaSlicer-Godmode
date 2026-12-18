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

### 2. Atomic Emission, Welded Bridge-Edge Ribbon & Inter-Strand Travel in `GCode` (`src/libslic3r/GCode.hpp`, `src/libslic3r/GCode.cpp`)

- **`GCode::extrude_perimeters` (Option A bridge-edge detachment):** When `bridge_print_together` is enabled on non-first layers (and not `is_infill_first`), solid pillar walls remain in Pass 1 for anchoring while bridge-adjacent `erOverhangPerimeter` edge segments (≥ 45% length overlap within a bridge span's `2.0 mm` expanded zone) are detached into `m_deferred_bridge_edge_groups`. Split `ExtrusionLoop`s rotate iteration to start right after a detached segment so contiguous supported pillar runs remain unbroken.
- **`GCode::extrude_infill` & `build_welded_bridge_ribbon`:** Detects atomic bridge collections via `is_atomic_bridge_collection()` (a `no_sort` collection whose leaves are exclusively `erBridgeInfill` / `erInternalBridgeInfill`).
  - Sparse infill (`erInternalInfill`) is emitted before solid/bridge collections so anchor collars and bridge anchors weld onto printed infill.
  - When an atomic bridge span has detached bridge-edge walls, `build_welded_bridge_ribbon()`:
    1. Finds the true bridge span direction `t_dir` from the longest individual infill segment (accounting for serpentine `ExtrusionPath`s whose start-to-end chord is perpendicular to the strands).
    2. Promotes every detached edge path to the adjacent end strand's (`left_ref` / `right_ref`) bridge `role`, `bridge_tier`, `bridge_span_mm`, `mm3_per_mm`, `width`, and `height` so bridge speed, flow, fan, discrete length-tier overrides, and continuous length-interpolated curves apply seamlessly across the full bridge width.
    3. Tucks parallel left/right outer edges strictly to the exact local bridge pitch (`left_target_step = min(0.92 * left_pitch, 0.80 * left_strand_w)`, `right_target_step = min(0.92 * right_pitch, 0.80 * right_strand_w)`, grouping collinear segments by wall rank) for ~20–23% lateral fusion onto the bridge mat with zero internal air gap and zero squeezing. Whenever additional full strand(s) at exact side `target_step` still fit inside the original outer perimeter boundary (`orig_s ± 0.5 * max(0, orig_w - side_w)`), appends them so every bridge maximizes its integer line count while leaving any sub-pitch remainder cleanly on the outside, and extends endpoints up to `1.0 mm` onto solid pillars inside `offset_ex(layer->lslices, -0.45 * strand_width)`.
    4. Merges `[left_edges, bridge_infill, right_edges]` sorted monotonically across `n_dir`, aligns multi-strand serpentine infill with the sweep direction, and back-propagates entry-side edge parity so the entire bridge prints as one continuous serpentine ribbon with zero cross-span travel jumps and no trailing outer edges.
  - Strand `0` is emitted with standard retraction rules (approaching from outside the bridge). Subsequent ribbon strands emit inside `ScopedAtomicBridgeRegion`, activating `GCode::m_active_atomic_bridge_region` over the bridge's expanded safe zone. A final safety sweep ensures no detached path can ever be dropped.
- **`GCode::needs_retraction`:** When `m_active_atomic_bridge_region` is active and the current extrusion role is `erBridgeInfill`, `erInternalBridgeInfill`, or `erOverhangPerimeter`, travels contained entirely inside the active bridge safe zone suppress unnecessary inter-strand retractions and Z-hops (compensating for bridge fills setting `link_max_length = 0`). Any travel leaving the safe zone falls through to stock retraction logic.

## Constraints & Interactions

- **Backward compatibility:** Default `false`; produces byte-identical executable G-code compared to stock OrcaSlicer when disabled.
- **Per-object / modifier / height-range / plate overrides:** Registered in `PrintRegionConfig`, `Preset.cpp`, `PrintObject.cpp` (invalidating `posPrepareInfill`), and `GUI_Factories.cpp` (`PART_CATEGORY_SETTINGS`), so it can be toggled globally, per object, per plate, or inside a height-range/modifier volume.
- **Length-tiered bridges (`enable_length_tiered_bridges`):** Tier fan markers, speeds, flows, and line widths live on each leaf `ExtrusionPath` and remain intact after multi-collection merging.
- **Multi-extruder:** Grouping is partitioned by `(region, extruder)` so bridges assigned to different extruders are never merged across tool changes.
