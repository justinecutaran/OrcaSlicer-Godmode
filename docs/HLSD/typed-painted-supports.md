# Unified Typed Support Painting & Parametric Custom Supports

## Purpose

Extends the `Support Painting` gizmo (`GLGizmoFdmSupports`) into a unified entry point for all manual support workflows on a single `ModelObject`, combining:

1. **Localized Typed Support Zones (`Normal`, `Tree`):** Paint localized Normal (Grid/Snug) and Tree (Organic/Slim/Strong/Hybrid) regions on the same part with independent style, Top Z distance, interface layers, branch angle, and build-plate-only settings.
2. **Parametric Custom Geometry Supports (`SolidLineWall`, `TriangularFin`, `WallGusset`):** Paint directly along overhangs, edges, faces, or vertical walls to generate clean single-pass or multi-line solid walls, splayed triangular support fins (`1–6` legs, Finned or Continuous), and periodic wall-mounted gusset brackets.
3. **Direct Vertical Buttress Access (`Vertical`):** One-click jump to `GLGizmoVerticalSupport` without leaving the support workflow.

All custom supports are stored in object-local 3D coordinates, transform identically to the mesh under rotations/mirrors/scales/cuts, persist in `.3mf` (`Metadata/painted_supports.config`), and auto-activate support generation for painted objects without forcing global `enable_support` across unpainted regions. When `ModelObject::painted_supports` is empty, the slicing pipeline takes the stock single-pass path unchanged.

## Architecture

### 1. Transform-Safe Data Model (`src/libslic3r/PaintedSupport.{hpp,cpp}`)

- **`PaintedSupportEntity`** holds an `id`, `PaintedSupportKind` (`Normal`, `Tree`, `SolidLineWall`, `TriangularFin`, `WallGusset`), object-local 3D polylines (`PaintedSupportPolyline` with surface position & normal per sample), region points/bbox for typed zones, wall metadata (`wall_bottom_z_obj`, `auto_lip_reach_mm`), and typed parameter structs (`SolidLineWallParams`, `TriangularFinParams`, `WallGussetParams`, `TypedZoneSupportParams`).
- **`ModelObject::painted_supports`** forwards all object transforms (`translate`, `scale`, `rotate`, `mirror`, `bake_xy_rotation`, `cut`, `convert_units`) and Undo/Redo cereal serialization.
- **Face & Wall Extraction Helpers:**
  - `extract_face_patch_polylines()` supports `Perimeter` (`MergeSharedSeam` deduplicates shared edges between adjacent selected face groups to 1 single wall; `OuterPerimeterOnly` dissolves internal shared seams), `Centerline` (2D medial axis via `Geometry::MedialAxis` lifted onto the 3D face patch), and `PerimeterAndCenterline`.
  - `extract_wall_gusset_span_from_face()` detects the top overhang crease span, outward horizontal wall normals, available `wall_bottom_z_obj`, and `auto_lip_reach_mm` from a selected vertical wall patch.
  - `check_triangular_fin_overlap_warning()` evaluates inter-layer overlap safety (`h * tan(theta) > 0.65 * leg_line_count * line_width`).
- **3MF Persistence (`src/libslic3r/Format/bbs_3mf.{hpp,cpp}`):** Stored in `Metadata/painted_supports.config` (`painted_supports_format_version = 1`) via JSON helpers and omitted completely when no object has painted supports.

### 2. Custom Slicer Geometry Generator (`src/libslic3r/Support/CustomPaintedSupport.{hpp,cpp}`)

- **`generate_custom_painted_support_zones(PrintObject&, const PrintObjectConfig&)`** transforms object-local polylines into world Z-up coordinates (`trafo_centered()`), schedules standard layers plus exact crest Z layers (`exact_top_z`), and emits `ZoneSupportLayers` tagged with `kCustomPaintedZoneId = 0x40000000u`:
  - **`SolidLineWall`:** `line_count == 1` emits a single direct continuous centerline `ExtrusionPath` (never a doubled closed loop) with optional `alternate_layer_direction` reversal; `line_count >= 2` emits parallel offset paths; global per-layer 2D segment-overlap deduplication prevents double extrusion across touching strokes; supports `edge_xy_offset_mm`, conformal 3D top, `end_return_length_mm`, `base_foot_*`, `stiffener_rib_*`, top-tapered sinusoidal `wave_*` stabilization, model XY clipping, and `!build_plate_only` lower-surface landing.
  - **`TriangularFin`:** Symmetric splayed legs (`1–6` legs, `0–60°`), `Continuous` or `Finned` longitudinal profiles (`fin_length_mm`, `fin_tip_length_mm`, `fin_spacing_mm`), `leg_line_count`, periodic `tie_bar_interval_mm`, and `base_foot_*`.
  - **`WallGusset`:** Periodic triangular brackets along vertical walls beneath top overhang lips, clamped to `wall_bottom_z_obj` (never dropping full-height towers to the bed when above Z=0), anchored cleanly along the bottom `wall_anchor_height_mm` at `wall_anchor_gap_mm`, separated by breakaway `wall_xy_gap_mm` mid-wall with optional periodic tack tabs (`wall_tack_tab_*`).
- **`build_painted_support_preview_mesh()`** builds lightweight world-space triangle meshes for instant translucent blue 3D preview inside `GLGizmoFdmSupports` without slicing.

### 3. Multi-Zone Slicing Integration (`PrintObject.cpp`, `PrintApply.cpp`, `LivePreviewGeometry.cpp`)

- **`PrintApply.cpp` & `Print.hpp`:** Auto-enables `posSupportMaterial` when `mo->has_painted_supports()` and invalidates support/G-code steps whenever `model_painted_supports_data_changed()` fires.
- **`PrintObject::_generate_support_material()`:**
  - Converts painted `Normal` / `Tree` entities into `GeomZoneSpec` + `SupportZoneMask` regions (initializing `sp.max_suport_layer_height` cleanly when global `enable_support` is false).
  - Skips default Zone 0 when global `enable_support == false` and no raft/enforced/buttress supports exist, preventing unwanted auto-support spillover onto unpainted regions.
  - Runs `generate_custom_painted_support_zones()` and merges all zones collision-free via `merge_support_layer_zones()`, where custom painted supports take XY priority over Zone 0 auto supports.
- **`LivePreviewGeometry.cpp` & `LivePreview.cpp`:** Classifies `kCustomPaintedZoneId` toolpaths into `custom_painted_polygons` rendered in distinct translucent Royal Blue in Prepare Live Rough Preview.

### 4. Unified Painting UI (`GLGizmoPainterBase.{hpp,cpp}`, `GLGizmoFdmSupports.{hpp,cpp}`)

- Adds `ToolType::LINE_STROKE` (`k_tool_line_stroke`) with `on_custom_tool_drag` / `on_custom_tool_release` hooks for click-drag surface-snapped line drawing alongside `Face Select` and `Edge Select`.
- Top **Support Type** selector switches between `Auto`, `Normal`, `Tree`, `Solid Line`, `Triangular Fin`, `Wall Gusset`, and `Vertical`.
- Renders cached translucent Royal Blue 3D previews (`GLModel`) for placed entities (Cyan-Blue highlight when selected) plus real-time live drag preview, inline parameter sliders with effective snapped Top Z and overlap-warning readouts, and full `Plater::TakeSnapshot` Undo/Redo support.
