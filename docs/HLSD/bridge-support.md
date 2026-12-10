# Bridge-Specific Support Settings

## Purpose

Stock FFF slicers treat all support columns identically across overhangs and bridges: either bridges receive no support (`bridge_no_support = true`), or they inherit the global support pattern, spacing, and interface density. Long bridges often need periodic transverse support ribs under `bridge_no_support = true`, or a lighter/distinct fill pattern (such as zig-zag or parallel lines) and independent interface spacing beneath bridged regions without altering supports beneath ordinary overhangs or tree trunks.

Bridge-specific support overrides (`support_bridge_override`) add targeted bridge-zone fill, interface density, and periodic rib support while remaining completely inert when disabled.

## Configuration Surface

All eight options live on `PrintObjectConfig` (persisted in `.3mf` at both project and per-object scope, and listed in `SupportPreset` key classification tables):

| Key | Type | Default | Classification | Role |
|---|---|---|---|---|
| `support_bridge_override` | `bool` | `false` | Island overridable (fill) | Master gate; when `false`, all bridge-override paths are skipped. |
| `support_bridge_pattern` | `enum SupportBridgePattern` | `sbpInherit` | Island overridable (fill) | Bridge base pattern: `inherit`, `rectilinear`, `zigzag`, `rectilinear-grid`, `lines`. |
| `support_bridge_line_spacing` | `float` (mm) | `0.0` | Island overridable (fill) | Base line gap beneath bridges (`0.0` = inherit `support_base_pattern_spacing`). |
| `support_bridge_zigzag_amplitude` | `float` (mm) | `0.0` | Island overridable (fill) | Lateral wave amplitude for `sbpZigZag` (`0.0` = automatic default). |
| `support_bridge_interface_spacing` | `float` (mm) | `-1.0` | Island overridable (fill) | Interface gap beneath bridges (`-1.0` = inherit `support_interface_spacing`; `0.0` = solid). |
| `support_bridge_rib_spacing` | `float` (mm) | `0.0` | Island geometry | Center-to-center spacing for periodic bridge ribs (`0.0` = disabled). |
| `support_bridge_rib_width` | `float` (mm) | `0.0` | Island geometry | Width of each rib strip (`0.0` = `support_line_width`). |
| `support_bridge_rib_min_span` | `float` (mm) | `15.0` | Island geometry | Minimum bridge span length before periodic ribs are added. |

All keys invalidate `posSupportMaterial` and `posSimplifySupportPath` on change and are resolved once into `SupportParameters::BridgeSupportParams` inside `SupportParameters(const PrintObject&)`.

## Architecture

### 1. Shared Bridge-Region Extraction (`SupportCommon.hpp/.cpp`)

`extract_layer_bridge_regions()` unifies bridge footprint detection across classic support (`SupportMaterial.cpp`), tree support (`PrintObject::remove_bridges_from_contacts`), and toolpath projection:

- Collects straight bridging perimeters (supported at both endpoints on `lower_layer.lslices`) inflated by their bridging flow width, plus `stBottomBridge` fill surfaces with `bridge_angle >= 0`.
- Unions connected bridge components into `BridgeRegionInfo` islands (`ExPolygon area`, `double bridge_angle_rad`, `double span_length_mm`), deriving `bridge_angle_rad` from the largest overlapping `stBottomBridge` surface (or longest bridging perimeter fallback) and measuring `span_length_mm` after rotating by `-bridge_angle_rad`.
- Optionally outputs the raw unmerged bridge polygons (`out_raw_bridges`) so stock `remove_bridges_from_contacts` remains byte-identical when `support_bridge_override == false`.

### 2. Periodic Bridge Support Ribs

`generate_bridge_support_ribs()` operates on each `BridgeRegionInfo` whose `span_length_mm >= support_bridge_rib_min_span`:

- Rotates the bridge contour into bridge-aligned coordinates (`-bridge_angle_rad`) and places evenly spaced interior ribs perpendicular to `bridge_angle_rad` at intervals governed by `support_bridge_rib_spacing`.
- Clips each rib strip strictly to the bridge `ExPolygon` after rotating back by `+bridge_angle_rad`.
- When `bridge_no_support == true`, ribs are subtracted from the removed-bridge mask before `diff(contact_polygons, bridges)`, keeping only the periodic ribs (and unsupported bridge edges) as supported contacts.
- Classic overhang clustering (`OverhangCluster::is_bridge_rib`) exempts rib clusters from `support_remove_small_overhang` pruning so narrow ribs (including `support_bridge_rib_width = 0`) are preserved.

### 3. Top-Down Bridge Zone Projection & Seam-Free Toolpath Partitioning

When `support_bridge_override == true`, `collect_projected_bridge_regions_for_support_layers()` extracts bridge regions per object layer and sweeps top-down:

- At each object layer `k`, `active_bridges` is first trimmed by `layer.lslices` (solid model geometry terminates support projection from higher bridges), then unioned with layer `k`'s own bridges before being assigned to all support layers in `(L[k-1].bottom_z, L[k].bottom_z]`.

During toolpath generation (`generate_support_toolpaths` in `SupportCommon.cpp` and `TreeSupport::generate_toolpaths` in `TreeSupport.cpp`):

- Each non-raft, non-bed-flange support region `P` is partitioned into exact complements:
  - `in_bridge = intersection(P, bridge_zone)`
  - `out_bridge = diff(P, bridge_zone)`
- `out_bridge` runs through the unmodified stock fill path; `in_bridge` runs through `fill_bridge_base_paths()` (or `resolved_interface_density` for interfaces).
- Because `in_bridge` and `out_bridge` are exact Boolean complements, they cover `P` with zero gap and zero overlapping extrusions.
- `sbpZigZag` generates global-grid-aligned sawtooth polylines with pitch `resolved_base_spacing` and lateral excursion `±amp` clipped strictly inside `in_bridge`; `sbpLines` emits unlinked parallel lines (`link_max_length = 0`).
- Organic and classic tree trunks are left unaltered; bridge overrides apply only to tree roofs/floors and base infill regions.

## Constraints & Invariants

- **Inert when disabled**: `support_bridge_override == false` bypasses rib retention, bridge-zone projection, and polygon partitioning, guaranteeing byte-identical support geometry and G-code.
- **Interface preservation**: Bridge support ribs and bridge-zone overrides flow through the standard top-contact / interface stack so requested `support_interface_top_layers` remain present over bridge contacts.
- **TBB thread safety**: Bridge projection is precomputed once before `tbb::parallel_for`; per-layer `fill_bridge_base_paths` allocates thread-local fillers with no shared mutable state.
