# Manual Support Painting: Underside/Face & Corner/Edge Selection

## Purpose

Upgrades `GLGizmoFdmSupports` beyond freehand brushwork so users can hover and click once to paint **undersides / planar faces** (`ToolType::FACE_SELECT`) and **corners / sharp crease edges / edge chains / closed perimeter loops** (`ToolType::EDGE_SELECT`) as support enforcers, blockers, or erasures—writing directly into the standard `ModelVolume::supported_facets` (`TriangleSelector`) representation with zero `.3mf` format changes.

## Pure Geometry Engine (`src/libslic3r/Geometry/SupportPaintSelector.{hpp,cpp}`)

- **`SupportPaintMeshCache`**: Built lazily per `ModelVolume` when entering `FACE_SELECT` or `EDGE_SELECT` and invalidated on mesh reload or gizmo shutdown. Precomputes immutable mesh topology once (`its_face_neighbors`, face unit normals and centroids, unique undirected edges with dihedral angles and boundary flags, per-vertex incident edges/facets, and interior vertex angle sums for discrete Gaussian curvature).
- **Dynamic Classification**: Crease angle (`5°–120°`), overhang angle (`0°–89°`), object transforms (via inverse-transpose normal matrix `support_paint_normal_matrix()`), and build-plate tilt (`up_dir`) are evaluated dynamically on top of the cached topology—so adjusting sliders or rotating the model requires zero cache rebuilds.
  - **Sharp / Crease edges**: boundary edges, edges with `dihedral_rad >= crease_angle_rad`, or overhang-boundary edges (one adjacent triangle is an overhang and the other is not).
  - **Corner vertices**: vertices where `>= 3` crease edges meet, downward-pointing local Z-minimum tips (e.g., inverted pyramid/cone apexes), or interior vertices with high discrete Gaussian curvature (`|2π - angle_sum| >= 0.35 rad`).
  - **Overhang-edges-only filter**: keeps edges/corners touching at least one overhang facet or sitting on a lower rim (local Z minimum along `up_dir`), automatically ignoring top rims while snapping cleanly to supportable bottom edges and corners.
- **Underside / Face Patch Selector**:
  - `select_face_patch()` performs a dihedral-angle BFS flood-fill (`<= coplanar_angle_deg`, default `15°`). When `undersides_only == true`, both seed and neighbors must satisfy `world_normal · (-up_dir) >= cos(overhang_angle_deg)`.
  - One-click batch helpers: `select_all_underside_faces()` and `select_all_flat_ceilings()` (within `5°` of `-up_dir`).
- **Corner / Edge / Loop Picker (`pick_edge_or_corner()`)**:
  - Supports `Auto` (corner priority within `0.35 × search_radius_mm`, else edge/chain), `EdgesOnly`, and `CornersOnly`.
  - Traces connected crease edges forward and backward, breaking at sharp corners (`> corner_break_angle_deg`) by default, or continuing around corners along the same overhang plane when `loop_select` (`Alt` held) is active to close full perimeter loops.
- **`TriangleSelector` Painting**:
  - **Face patches**: `paint_face_patch_into_selector()` calls `TriangleSelector::set_facet()` directly (crisp exact face boundaries, no unnecessary subdivision).
  - **Edge chains**: `paint_edge_chain_into_selector()` sweeps `TriangleSelector::DoublePointCursor` (`SPHERE`, radius `0.5 × edge_paint_width_mm`) across every edge segment for uniform-width strips even on coarse triangles.
  - **Corners**: `paint_corner_into_selector()` applies `TriangleSelector::SinglePointCursor` (`SPHERE`, radius `corner_paint_radius_mm`) at `corner_pos`.

## Gizmo & Viewport Integration

- `GLGizmoPainterBase.{hpp,cpp}` adds `ToolType::FACE_SELECT` and `ToolType::EDGE_SELECT` plus lightweight virtual hooks (`on_custom_tool_hover`, `on_custom_tool_click`, `on_custom_tool_wheel`, `clear_custom_tool_hover`) and forwards `Shift`/`Alt` modifiers on right-click so `Left-click` enforces, `Right-click` blocks, `Shift+Left/Right` erases, and `Alt+Click` selects closed loops.
- `GLGizmoFdmSupports.{hpp,cpp}` adds both tools to the Support Painting toolbar:
  - **Underside / Face Select** highlights the entire hovered face patch via `TriangleSelector::seed_fill_select_facets()` and exposes coplanar angle, undersides-only toggle, overhang angle (synced with highlight angle), and quick `"Select all undersides"` / `"Select flat ceilings"` actions.
  - **Corner / Edge Select** renders a live OpenGL hover overlay (`render_edge_corner_hover_preview()`)—a glowing polyline along hovered edges/chains (cyan normally, amber for `Alt` full loops) or a translucent radius sphere at hovered corners—and exposes Auto / Edges only / Corners only sub-modes, smooth chaining, overhang-only filter, crease angle, edge strip width, and corner radius.
- Every click records a `Plater::TakeSnapshot` for Undo/Redo, persists to `ModelVolume::supported_facets`, and triggers Live Rough Preview Tier-1 refresh.
