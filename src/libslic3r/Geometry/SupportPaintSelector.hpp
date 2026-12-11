#pragma once

#include "../Point.hpp"
#include "../TriangleMesh.hpp"
#include "../TriangleSelector.hpp"

#include <cstdint>
#include <vector>

namespace Slic3r {

enum class EdgeCornerMode : uint8_t {
    Auto        = 0, // Corner priority within 0.35 * search_radius, else Edge / EdgeChain
    EdgesOnly   = 1, // Single edge or edge chain only
    CornersOnly = 2, // Corner vertices only
};

struct SupportPaintEdge {
    int   v0 { -1 };
    int   v1 { -1 };
    int   f0 { -1 };
    int   f1 { -1 }; // -1 if mesh boundary edge
    float dihedral_rad { 0.0f };
    bool  is_boundary  { false };
};

// Lazily built per-volume mesh topology cache for S11 underside/face and corner/edge selection.
// Pure geometry (no GUI dependencies). Dynamic parameters (crease angle, overhang angle,
// object rotation, build-plate tilt) are evaluated on top of the immutable mesh topology
// without rebuilding the cache.
struct SupportPaintMeshCache {
    const indexed_triangle_set   *its { nullptr };
    std::vector<Vec3i32>          face_neighbors;
    std::vector<Vec3f>            face_normals;      // unit normals in mesh local space
    std::vector<Vec3f>            face_centroids;    // in mesh local space
    std::vector<SupportPaintEdge> all_edges;         // unique undirected mesh edges
    std::vector<std::vector<int>> vertex_edges;      // per-vertex indices into `all_edges`
    std::vector<std::vector<int>> vertex_facets;     // per-vertex indices into `its->indices`
    std::vector<float>            vertex_angle_sum;  // sum of incident interior triangle angles (for Gaussian curvature)
    std::vector<Vec3i32>          facet_edges;       // per-facet indices into `all_edges`

    bool empty() const { return its == nullptr || its->indices.empty(); }
    void build(const indexed_triangle_set &mesh_its);
};

struct EdgeCornerPickParams {
    EdgeCornerMode mode                   { EdgeCornerMode::Auto };
    float          search_radius_mm       { 5.0f };
    float          crease_angle_deg       { 35.0f };
    float          corner_break_angle_deg { 35.0f };
    bool           chain_smooth_edges     { true };
    bool           loop_select            { false };
    bool           overhang_edges_only    { true };
    float          overhang_angle_deg     { 45.0f };
};

struct EdgeCornerPickResult {
    enum class Kind : uint8_t {
        None,
        Corner,
        EdgeSingle,
        EdgeChain,
    };

    Kind               kind { Kind::None };
    std::vector<Vec3f> preview_polyline; // mesh-local coordinates
    Vec3f              corner_pos { Vec3f::Zero() }; // mesh-local coordinates
    int                corner_vertex { -1 };
    std::vector<int>   edge_indices;
    std::vector<int>   incident_facets;

    bool valid() const { return kind != Kind::None; }
};

// Computes normal-transformation 3x3 matrix (inverse-transpose of linear part) for mesh->world normals.
Matrix3f support_paint_normal_matrix(const Transform3d &trafo_no_translate);

// Underside / Face patch flood-fill selector.
// Flood-fills adjacent facets where dihedral angle <= coplanar_angle_deg.
// When `undersides_only == true`, both start_facet and neighbors must satisfy
// world_normal.dot(-up_dir) >= cos(overhang_angle_deg).
std::vector<int> select_face_patch(
    const SupportPaintMeshCache &cache,
    int                          start_facet,
    const Transform3d           &trafo_no_translate,
    const Vec3f                 &up_dir,
    float                        coplanar_angle_deg = 15.0f,
    bool                         undersides_only    = true,
    float                        overhang_angle_deg = 45.0f);

// Batch helper: all downward-facing facets matching `overhang_angle_deg`.
std::vector<int> select_all_underside_faces(
    const SupportPaintMeshCache &cache,
    const Transform3d           &trafo_no_translate,
    const Vec3f                 &up_dir,
    float                        overhang_angle_deg = 45.0f);

// Batch helper: horizontal undersides within `max_tilt_deg` (default 5 deg) of `-up_dir`.
std::vector<int> select_all_flat_ceilings(
    const SupportPaintMeshCache &cache,
    const Transform3d           &trafo_no_translate,
    const Vec3f                 &up_dir,
    float                        max_tilt_deg = 5.0f);

// Corner / Edge / Edge-Chain picker around `ray_hit_mesh_space`.
EdgeCornerPickResult pick_edge_or_corner(
    const SupportPaintMeshCache &cache,
    const Vec3f                 &ray_hit_mesh_space,
    int                          hit_facet,
    const Transform3d           &trafo_matrix,
    const Vec3f                 &up_dir,
    const EdgeCornerPickParams  &params);

// Painting helpers that write directly into `TriangleSelector` (exact `supported_facets` format).
void paint_face_patch_into_selector(
    TriangleSelector       &selector,
    const std::vector<int> &facets,
    EnforcerBlockerType     state);

void paint_edge_chain_into_selector(
    TriangleSelector                     &selector,
    const SupportPaintMeshCache          &cache,
    const EdgeCornerPickResult           &pick,
    EnforcerBlockerType                   state,
    const Transform3d                    &trafo_matrix,
    const Transform3d                    &trafo_no_translate,
    const TriangleSelector::ClippingPlane &clp,
    float                                 edge_paint_width_mm,
    bool                                  paint_on_overhangs_only = false,
    float                                 highlight_angle_deg     = 0.0f,
    const Vec3f                          &up_dir                  = Vec3f::UnitZ());

void paint_corner_into_selector(
    TriangleSelector                     &selector,
    const SupportPaintMeshCache          &cache,
    const EdgeCornerPickResult           &pick,
    EnforcerBlockerType                   state,
    const Transform3d                    &trafo_matrix,
    const Transform3d                    &trafo_no_translate,
    const TriangleSelector::ClippingPlane &clp,
    float                                 corner_paint_radius_mm,
    bool                                  paint_on_overhangs_only = false,
    float                                 highlight_angle_deg     = 0.0f,
    const Vec3f                          &up_dir                  = Vec3f::UnitZ());

} // namespace Slic3r
