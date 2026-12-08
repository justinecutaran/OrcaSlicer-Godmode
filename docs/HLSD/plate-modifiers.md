# Plate-Level Modifiers, Height Ranges & Full Process Overrides — High Level Design

## Purpose and scope

Each build plate (`PartPlate`) owns a `PlateModifierHost` (`src/libslic3r/PlateModifierHost.hpp`)
that lets a plate hold full `PrintObjectConfig` / `PrintRegionConfig` process overrides,
height-range modifiers (`t_layer_config_ranges`), and spatial modifier volumes
(`PARAMETER_MODIFIER`, `NEGATIVE_VOLUME`, `SUPPORT_BLOCKER`, `SUPPORT_ENFORCER`) that apply
dynamically to every printable object on that plate without mutating individual objects or
affecting other plates.

When a plate's host is empty (`PlateModifierHost::is_empty()`), stock slicing, Undo/Redo, and
`.3mf` paths execute with zero extra allocations or archive entries.

## Coordinate frame and config precedence

- **Plate-local volume coordinates:** Plate modifier volumes are stored in plate-local
  coordinates relative to `PartPlate::get_origin()`. When plates are rearranged or shifted on
  the virtual bed, plate modifiers move automatically with their plate.
- **Layering precedence during slicing (`PartPlate::apply_plate_config` & `Print::apply`):**
  1. Print preset defaults
  2. Plate host `PrintObjectConfig` / `PrintRegionConfig` overrides (`PlateModifierHost::config()`)
  3. Plate hardware/sequence overrides (`PartPlate::m_config`)
  4. `ModelObject::config`
  5. `ModelVolume::config`
  6. Layer-range config (`merge_plate_and_object_layer_ranges()` — on overlapping Z intervals,
     object layer-range keys override plate layer-range keys while non-conflicting keys from
     both intervals merge and coalesce when adjacent intervals match)

## Non-mutating slicing injection (`BackgroundSlicingProcess.cpp`)

`build_plate_augmented_model()` returns `nullptr` when `host.has_geometry_or_layers()` is
false, allowing `BackgroundSlicingProcess::apply()` to pass the original `Model` straight into
`Print::apply()`.

When plate volumes or height ranges are present:

- Clones `src_model` into a temporary `Model` (preserving `ObjectID`s so `Print::apply()`
  retains incremental step cache hits for unchanged objects).
- Leaves objects not on the active plate untouched.
- Merges plate and object height ranges via `merge_plate_and_object_layer_ranges()`.
- Injects overlapping plate volumes into each object via
  `collect_plate_modifier_volumes_for_object()`, transforming each volume from plate-local space
  into the instance's object-local frame (`inst.get_matrix().inverse() * plate_translate *
  vol.get_matrix()`). Overlap culling checks XY bounds with a 1 mm margin for support volumes
  and full 3D bounds for parameter/negative modifiers.
- When a `ModelObject` has multiple printable instances on the same plate and plate spatial
  modifiers exist, splits that object into temporary single-instance `ModelObject`s so each
  instance receives its exact world-space modifier transform.

## UI, 3D rendering & persistence

- **Objects tree (`ObjectDataViewModel`, `GUI_ObjectList`):** Plate child items
  (`IsPlateChild`) live directly under each `itPlate` row for modifier volumes and height-range
  modifiers. Right-clicking either a plate row in Objects or empty space on the 3D build plate
  (falling back to the active plate when `scene_selection().is_empty()`) adds plate modifiers
  or height ranges. Cross-object modifier drag-copy onto a plate row copies the modifier into
  the target plate's `PlateModifierHost`.
- **Settings panel (`TabPrintPlate`, `GUI_ObjectSettings`, `GUI_ObjectLayers`):** Selecting a
  plate exposes Plate Settings alongside the full `PrintObjectConfig` + `PrintRegionConfig`
  (and Godmode) pages; selecting a plate volume or height range binds `GUI_ObjectSettings` and
  `GUI_ObjectLayers` directly to the plate host's volume/range config.
- **3D preview & transforms (`PartPlate`, `GLCanvas3D`):** Plate modifiers render as
  translucent `GLVolume` overlays keyed by `PlateModifierHost::volumes_fingerprint()` (with
  selection highlighting) and are positioned/scaled/rotated in plate coordinates via
  **Transform Plate Modifier…**.
- **Undo/Redo & `.3mf` persistence (`PartPlate`, `bbs_3mf.cpp`):** `PlateModifierHost`
  serializes through Cereal snapshots for Undo/Redo and persists in `.3mf` archives as
  `Metadata/plate_<N>_host.xml` plus binary STL meshes `Metadata/plate_<N>_vol_<j>.stl` (omitted
  when empty for full backward compatibility with vanilla OrcaSlicer).
