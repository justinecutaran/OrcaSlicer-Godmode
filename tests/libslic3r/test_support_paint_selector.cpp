#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Geometry/SupportPaintSelector.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// Build a clean manifold block [0,20]x[0,20]x[0,20] with a 45-degree bottom-front chamfer
// along y in [0,4], z in [0,4]:
//   - Flat horizontal underside: x in [0,20], y in [4,20], z = 0  (2 triangles, normal = (0,0,-1))
//   - 45-deg chamfer underside:  x in [0,20], (y=0,z=4) to (y=4,z=0) (2 triangles, normal = (0,-0.707,-0.707))
//   - Top face:                  x in [0,20], y in [0,20], z = 20 (2 triangles, normal = (0,0,+1))
//   - Front vertical wall:       x in [0,20], y = 0, z in [4,20] (2 triangles, normal = (0,-1,0))
//   - Back vertical wall:        x in [0,20], y = 20, z in [0,20] (2 triangles, normal = (0,+1,0))
//   - Left vertical wall (pentagon -> 3 triangles, normal = (-1,0,0))
//   - Right vertical wall (pentagon -> 3 triangles, normal = (+1,0,0))
// Total: 10 vertices, 16 triangles, strictly watertight manifold.
struct ChamferBlockFixture {
    indexed_triangle_set its;
    TriangleMesh         mesh;
    int flat_underside_f0 { 0 };
    int flat_underside_f1 { 1 };
    int chamfer_f0        { 2 };
    int chamfer_f1        { 3 };
    int top_f0            { 4 };
    int top_f1            { 5 };
    int front_wall_f0     { 6 };
    int front_wall_f1     { 7 };
    int back_wall_f0      { 8 };
    int back_wall_f1      { 9 };

    ChamferBlockFixture()
    {
        // Vertices (0..4 at x=0, 5..9 at x=20):
        //   0: (0,  4,  0)  bottom-front-chamfer-end
        //   1: (0, 20,  0)  bottom-back
        //   2: (0, 20, 20)  top-back
        //   3: (0,  0, 20)  top-front
        //   4: (0,  0,  4)  front-chamfer-top
        //   5..9: same at x = 20
        its.vertices = {
            Vec3f( 0.f,  4.f,  0.f), // 0
            Vec3f( 0.f, 20.f,  0.f), // 1
            Vec3f( 0.f, 20.f, 20.f), // 2
            Vec3f( 0.f,  0.f, 20.f), // 3
            Vec3f( 0.f,  0.f,  4.f), // 4
            Vec3f(20.f,  4.f,  0.f), // 5
            Vec3f(20.f, 20.f,  0.f), // 6
            Vec3f(20.f, 20.f, 20.f), // 7
            Vec3f(20.f,  0.f, 20.f), // 8
            Vec3f(20.f,  0.f,  4.f), // 9
        };

        its.indices = {
            // Flat underside z = 0, outward normal (0, 0, -1): 0, 1, 6, 5
            { 0, 1, 6 }, { 0, 6, 5 },
            // 45-deg chamfer, outward normal (0, -0.707, -0.707): 4, 0, 5, 9
            { 4, 0, 5 }, { 4, 5, 9 },
            // Top face z = 20, outward normal (0, 0, +1): 3, 8, 7, 2
            { 3, 8, 7 }, { 3, 7, 2 },
            // Front vertical wall y = 0, outward normal (0, -1, 0): 3, 4, 9, 8
            { 3, 4, 9 }, { 3, 9, 8 },
            // Back vertical wall y = 20, outward normal (0, +1, 0): 1, 2, 7, 6
            { 1, 2, 7 }, { 1, 7, 6 },
            // Left vertical wall x = 0, outward normal (-1, 0, 0): pentagon 0, 4, 3, 2, 1
            { 0, 4, 3 }, { 0, 3, 2 }, { 0, 2, 1 },
            // Right vertical wall x = 20, outward normal (+1, 0, 0): pentagon 5, 6, 7, 8, 9
            { 5, 6, 7 }, { 5, 7, 8 }, { 5, 8, 9 },
        };

        mesh = TriangleMesh(its);
    }
};

// Build a clean manifold axis-aligned cube [0,20]^3 (8 corners, 12 triangles).
TriangleMesh make_clean_box(float sx = 20.f, float sy = 20.f, float sz = 20.f)
{
    return make_cube(sx, sy, sz);
}

// Build an inverted square pyramid with sharp downward apex at (0, 0, 0) and flat top at z = 10.
TriangleMesh make_inverted_pyramid()
{
    indexed_triangle_set its;
    its.vertices = {
        Vec3f( 0.f,  0.f,  0.f), // 0: downward sharp apex
        Vec3f(-6.f, -6.f, 10.f), // 1
        Vec3f( 6.f, -6.f, 10.f), // 2
        Vec3f( 6.f,  6.f, 10.f), // 3
        Vec3f(-6.f,  6.f, 10.f), // 4
    };
    its.indices = {
        // 4 downward-sloping faces around apex 0 (outward normals pointing downward)
        { 0, 2, 1 },
        { 0, 3, 2 },
        { 0, 4, 3 },
        { 0, 1, 4 },
        // Top cap at z = 10, normal = (0, 0, +1)
        { 1, 2, 3 },
        { 1, 3, 4 },
    };
    return TriangleMesh(its);
}

} // namespace

TEST_CASE("S11: Underside and face patch selection on stepped/chamfered block", "[support][paint]")
{
    ChamferBlockFixture fix;
    SupportPaintMeshCache cache;
    cache.build(fix.its);
    REQUIRE_FALSE(cache.empty());

    const Transform3d id = Transform3d::Identity();
    const Vec3f up = Vec3f::UnitZ();

    SECTION("select_face_patch on flat underside with undersides_only=true selects exact flat underside only")
    {
        const auto facets = select_face_patch(cache, fix.flat_underside_f0, id, up, 15.0f, /*undersides_only=*/true, 45.0f);
        REQUIRE(facets.size() == 2);
        CHECK(facets[0] == fix.flat_underside_f0);
        CHECK(facets[1] == fix.flat_underside_f1);
    }

    SECTION("select_face_patch on vertical side wall: empty when undersides_only=true, full wall when false")
    {
        const auto restricted = select_face_patch(cache, fix.front_wall_f0, id, up, 15.0f, /*undersides_only=*/true, 45.0f);
        CHECK(restricted.empty());

        const auto full_wall = select_face_patch(cache, fix.front_wall_f0, id, up, 15.0f, /*undersides_only=*/false, 45.0f);
        REQUIRE(full_wall.size() == 2);
        CHECK(full_wall[0] == fix.front_wall_f0);
        CHECK(full_wall[1] == fix.front_wall_f1);

        // Pentagon left side wall (3 coplanar triangles)
        const auto left_wall = select_face_patch(cache, 10, id, up, 15.0f, /*undersides_only=*/false, 45.0f);
        REQUIRE(left_wall.size() == 3);
        CHECK(left_wall == std::vector<int>({ 10, 11, 12 }));
    }

    SECTION("select_all_flat_ceilings selects only horizontal undersides, excluding 45-deg chamfer")
    {
        const auto ceilings = select_all_flat_ceilings(cache, id, up, 5.0f);
        REQUIRE(ceilings.size() == 2);
        CHECK(ceilings[0] == fix.flat_underside_f0);
        CHECK(ceilings[1] == fix.flat_underside_f1);
    }

    SECTION("select_all_underside_faces at 50 deg includes flat underside + 45-deg chamfer, excludes walls & top")
    {
        const auto undersides = select_all_underside_faces(cache, id, up, 50.0f);
        REQUIRE(undersides.size() == 4);
        CHECK(undersides == std::vector<int>({ fix.flat_underside_f0, fix.flat_underside_f1, fix.chamfer_f0, fix.chamfer_f1 }));
    }
}

TEST_CASE("S11: Edge, loop, and corner picking with overhang_edges_only filter", "[support][paint]")
{
    const TriangleMesh box = make_clean_box(20.f, 20.f, 20.f);
    SupportPaintMeshCache cache;
    cache.build(box.its);
    REQUIRE_FALSE(cache.empty());

    const Transform3d id = Transform3d::Identity();
    const Vec3f up = Vec3f::UnitZ();

    SECTION("Bottom rim edge picked cleanly; top rim ignored when overhang_edges_only=true")
    {
        EdgeCornerPickParams params;
        params.mode                = EdgeCornerMode::Auto;
        params.search_radius_mm    = 4.0f;
        params.crease_angle_deg    = 35.0f;
        params.chain_smooth_edges  = true;
        params.loop_select         = false;
        params.overhang_edges_only = true;
        params.overhang_angle_deg  = 45.0f;

        // Hover midpoint of bottom front edge (10, 0, 0)
        const auto bottom_pick = pick_edge_or_corner(cache, Vec3f(10.f, 0.2f, 0.1f), 0, id, up, params);
        REQUIRE(bottom_pick.valid());
        CHECK(bottom_pick.kind == EdgeCornerPickResult::Kind::EdgeSingle);
        REQUIRE(bottom_pick.preview_polyline.size() == 2);
        CHECK_THAT(bottom_pick.preview_polyline.front().z(), WithinAbs(0.0, 1e-3));
        CHECK_THAT(bottom_pick.preview_polyline.back().z(),  WithinAbs(0.0, 1e-3));

        // Hover midpoint of top front edge (10, 0, 20) -> must be ignored when overhang_edges_only=true
        const auto top_ignored = pick_edge_or_corner(cache, Vec3f(10.f, 0.2f, 19.9f), 0, id, up, params);
        CHECK_FALSE(top_ignored.valid());

        // With overhang_edges_only=false, top rim edge IS picked
        params.overhang_edges_only = false;
        const auto top_allowed = pick_edge_or_corner(cache, Vec3f(10.f, 0.2f, 19.9f), 0, id, up, params);
        REQUIRE(top_allowed.valid());
        CHECK_THAT(top_allowed.preview_polyline.front().z(), WithinAbs(20.0, 1e-3));
    }

    SECTION("loop_select=true closes around all 4 bottom rim edges")
    {
        EdgeCornerPickParams params;
        params.mode                = EdgeCornerMode::EdgesOnly;
        params.search_radius_mm    = 4.0f;
        params.crease_angle_deg    = 35.0f;
        params.chain_smooth_edges  = true;
        params.loop_select         = true;
        params.overhang_edges_only = true;
        params.overhang_angle_deg  = 45.0f;

        const auto loop_pick = pick_edge_or_corner(cache, Vec3f(10.f, 0.1f, 0.1f), 0, id, up, params);
        REQUIRE(loop_pick.valid());
        CHECK(loop_pick.kind == EdgeCornerPickResult::Kind::EdgeChain);
        CHECK(loop_pick.edge_indices.size() == 4);
        REQUIRE(loop_pick.preview_polyline.size() == 5);
        // Closed loop: first and last vertex coincide, and all lie on z = 0
        CHECK((loop_pick.preview_polyline.front() - loop_pick.preview_polyline.back()).norm() < 1e-4f);
        for (const Vec3f &pt : loop_pick.preview_polyline)
            CHECK_THAT(pt.z(), WithinAbs(0.0, 1e-3));
    }

    SECTION("Auto mode prioritizes corner vertex within 0.35 * search_radius; ignores top corner")
    {
        EdgeCornerPickParams params;
        params.mode                = EdgeCornerMode::Auto;
        params.search_radius_mm    = 5.0f;
        params.crease_angle_deg    = 35.0f;
        params.overhang_edges_only = true;
        params.overhang_angle_deg  = 45.0f;

        // Near bottom corner (0, 0, 0) within 0.35 * 5 = 1.75 mm
        const auto corner_pick = pick_edge_or_corner(cache, Vec3f(0.4f, 0.3f, 0.2f), 0, id, up, params);
        REQUIRE(corner_pick.valid());
        CHECK(corner_pick.kind == EdgeCornerPickResult::Kind::Corner);
        CHECK((corner_pick.corner_pos - Vec3f(0.f, 0.f, 0.f)).norm() < 1e-3f);

        // Near top corner (0, 0, 20) -> ignored with overhang_edges_only=true
        const auto top_corner = pick_edge_or_corner(cache, Vec3f(0.4f, 0.3f, 19.8f), 0, id, up, params);
        CHECK_FALSE(top_corner.valid());
    }

    SECTION("Inverted pyramid downward apex detected as Corner")
    {
        const TriangleMesh pyr = make_inverted_pyramid();
        SupportPaintMeshCache pyr_cache;
        pyr_cache.build(pyr.its);

        EdgeCornerPickParams params;
        params.mode                = EdgeCornerMode::Auto;
        params.search_radius_mm    = 5.0f;
        params.crease_angle_deg    = 35.0f;
        params.overhang_edges_only = true;
        params.overhang_angle_deg  = 60.0f;

        const auto apex_pick = pick_edge_or_corner(pyr_cache, Vec3f(0.2f, -0.1f, 0.3f), 0, id, up, params);
        REQUIRE(apex_pick.valid());
        CHECK(apex_pick.kind == EdgeCornerPickResult::Kind::Corner);
        CHECK((apex_pick.corner_pos - Vec3f(0.f, 0.f, 0.f)).norm() < 1e-4f);
    }
}

TEST_CASE("S11: Painting faces, edge chains, and corners into TriangleSelector and serialization round-trip", "[support][paint]")
{
    ChamferBlockFixture fix;
    SupportPaintMeshCache cache;
    cache.build(fix.its);

    const Transform3d id = Transform3d::Identity();
    const Vec3f up = Vec3f::UnitZ();
    const TriangleSelector::ClippingPlane no_clp;

    SECTION("Face patch paint marks exact underside facets and seed_fill_select_facets populates hover preview")
    {
        TriangleSelector selector(fix.mesh);
        const auto underside = select_face_patch(cache, fix.flat_underside_f0, id, up, 15.0f, true, 45.0f);
        REQUIRE(underside.size() == 2);

        selector.seed_fill_select_facets(underside);
        paint_face_patch_into_selector(selector, underside, EnforcerBlockerType::ENFORCER);

        CHECK(selector.num_facets(EnforcerBlockerType::ENFORCER) == 2);
        CHECK(selector.num_facets(EnforcerBlockerType::BLOCKER) == 0);

        const indexed_triangle_set painted = selector.get_facets(EnforcerBlockerType::ENFORCER);
        REQUIRE(painted.indices.size() == 2);
        for (const stl_triangle_vertex_indices &tri : painted.indices) {
            for (int k = 0; k < 3; ++k)
                CHECK_THAT(painted.vertices[tri[k]].z(), WithinAbs(0.0, 1e-3));
        }

        // Round-trip through standard TriangleSplittingData serialization (FacetsAnnotation backing format)
        const auto data = selector.serialize();
        TriangleSelector restored(fix.mesh);
        restored.deserialize(data);
        CHECK(restored.num_facets(EnforcerBlockerType::ENFORCER) == 2);
    }

    SECTION("Edge chain strip painting stays localized to edge_paint_width and serializes cleanly")
    {
        const TriangleMesh box = make_clean_box(20.f, 20.f, 20.f);
        SupportPaintMeshCache box_cache;
        box_cache.build(box.its);

        EdgeCornerPickParams params;
        params.mode                = EdgeCornerMode::EdgesOnly;
        params.search_radius_mm    = 4.0f;
        params.crease_angle_deg    = 35.0f;
        params.loop_select         = false;
        params.overhang_edges_only = true;
        params.overhang_angle_deg  = 45.0f;

        // Pick single bottom front edge (y = 0, z = 0, x in [0, 20])
        const auto edge_pick = pick_edge_or_corner(box_cache, Vec3f(10.f, 0.1f, 0.1f), 0, id, up, params);
        REQUIRE(edge_pick.valid());
        REQUIRE(edge_pick.edge_indices.size() == 1);

        TriangleSelector selector(box);
        const float strip_width = 2.4f; // radius = 1.2 mm
        paint_edge_chain_into_selector(selector, box_cache, edge_pick, EnforcerBlockerType::ENFORCER,
                                       id, id, no_clp, strip_width, false, 0.0f, up);

        const indexed_triangle_set painted = selector.get_facets(EnforcerBlockerType::ENFORCER);
        REQUIRE(!painted.indices.empty());

        // Every painted sub-triangle centroid must lie within a tight band of the (y=0, z=0) edge
        // (far smaller than the 20 mm box face!).
        for (const stl_triangle_vertex_indices &tri : painted.indices) {
            const Vec3f c = (painted.vertices[tri[0]] + painted.vertices[tri[1]] + painted.vertices[tri[2]]) / 3.0f;
            const float dist_to_edge = std::hypot(c.y(), c.z());
            CHECK(dist_to_edge < 3.0f);
        }

        // Round-trip through TriangleSplittingData
        const auto data = selector.serialize();
        TriangleSelector restored(box);
        restored.deserialize(data);
        CHECK(restored.get_facets(EnforcerBlockerType::ENFORCER).indices.size() == painted.indices.size());
    }

    SECTION("Corner painting stays localized to corner_paint_radius and serializes cleanly")
    {
        const TriangleMesh box = make_clean_box(20.f, 20.f, 20.f);
        SupportPaintMeshCache box_cache;
        box_cache.build(box.its);

        EdgeCornerPickParams params;
        params.mode                = EdgeCornerMode::CornersOnly;
        params.search_radius_mm    = 5.0f;
        params.overhang_edges_only = true;

        const auto corner_pick = pick_edge_or_corner(box_cache, Vec3f(0.3f, 0.3f, 0.3f), 0, id, up, params);
        REQUIRE(corner_pick.valid());
        REQUIRE(corner_pick.kind == EdgeCornerPickResult::Kind::Corner);

        TriangleSelector selector(box);
        const float corner_radius = 2.0f;
        paint_corner_into_selector(selector, box_cache, corner_pick, EnforcerBlockerType::BLOCKER,
                                   id, id, no_clp, corner_radius, false, 0.0f, up);

        const indexed_triangle_set painted = selector.get_facets(EnforcerBlockerType::BLOCKER);
        REQUIRE(!painted.indices.empty());
        for (const stl_triangle_vertex_indices &tri : painted.indices) {
            const Vec3f c = (painted.vertices[tri[0]] + painted.vertices[tri[1]] + painted.vertices[tri[2]]) / 3.0f;
            CHECK((c - corner_pick.corner_pos).norm() < 3.5f);
        }

        const auto data = selector.serialize();
        TriangleSelector restored(box);
        restored.deserialize(data);
        CHECK(restored.get_facets(EnforcerBlockerType::BLOCKER).indices.size() == painted.indices.size());
    }
}

TEST_CASE("S11: Tilted build plate rotates underside and overhang-edge detection accurately", "[support][paint]")
{
    const TriangleMesh box = make_clean_box(20.f, 20.f, 20.f);
    SupportPaintMeshCache cache;
    cache.build(box.its);

    const Transform3d id = Transform3d::Identity();
    // Tilt build plate 90 deg so gravity is -X (up_dir = +X).
    // Now the x = 0 face (normal = -X) is the flat horizontal underside, and x = 20 is the top!
    const Vec3f tilted_up = Vec3f::UnitX();

    const auto ceilings = select_all_flat_ceilings(cache, id, tilted_up, 5.0f);
    REQUIRE(ceilings.size() == 2);
    for (int f : ceilings) {
        CHECK_THAT(cache.face_normals[f].x(), WithinAbs(-1.0, 1e-4));
        CHECK_THAT(cache.face_centroids[f].x(), WithinAbs(0.0, 1e-3));
    }

    EdgeCornerPickParams params;
    params.mode                = EdgeCornerMode::EdgesOnly;
    params.search_radius_mm    = 4.0f;
    params.loop_select         = true;
    params.overhang_edges_only = true;
    params.overhang_angle_deg  = 45.0f;

    // Hover edge on x = 0 rim (now the downward overhang rim under tilted_up = +X)
    const auto rim_pick = pick_edge_or_corner(cache, Vec3f(0.1f, 10.f, 0.1f), 0, id, tilted_up, params);
    REQUIRE(rim_pick.valid());
    CHECK(rim_pick.edge_indices.size() == 4);
    for (const Vec3f &pt : rim_pick.preview_polyline)
        CHECK_THAT(pt.x(), WithinAbs(0.0, 1e-3));

    // Edge on x = 20 rim (now the top rim) must be ignored
    const auto top_pick = pick_edge_or_corner(cache, Vec3f(19.9f, 10.f, 10.f), 0, id, tilted_up, params);
    CHECK_FALSE(top_pick.valid());
}
