#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "slic3r/GUI/CameraNavigationMath.hpp"

#include <cmath>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::GUI;
using Catch::Approx;

namespace {

Transform3d make_perspective_proj(double width, double height, double zoom, double distance, double near_z, double far_z)
{
    const double inv_zoom = 1.0 / zoom;
    const double scale    = near_z / distance;
    const double w        = 0.5 * width * inv_zoom * scale;
    const double h        = 0.5 * height * inv_zoom * scale;
    const double inv_dx   = 1.0 / (2.0 * w);
    const double inv_dy   = 1.0 / (2.0 * h);
    const double inv_dz   = 1.0 / (far_z - near_z);

    Transform3d proj = Transform3d::Identity();
    proj.matrix() << 2.0 * near_z * inv_dx, 0.0, 0.0, 0.0,
                     0.0, 2.0 * near_z * inv_dy, 0.0, 0.0,
                     0.0, 0.0, -(near_z + far_z) * inv_dz, -2.0 * near_z * far_z * inv_dz,
                     0.0, 0.0, -1.0, 0.0;
    return proj;
}

void ray_from_screen(
    const Vec2d&              screen_pos,
    const Transform3d&        view_matrix,
    const Transform3d&        proj_matrix,
    const std::array<int, 4>& viewport,
    Vec3d&                    out_origin,
    Vec3d&                    out_dir)
{
    const double gl_x  = screen_pos.x();
    const double gl_y  = double(viewport[3]) - screen_pos.y();
    const double ndc_x = ((gl_x - double(viewport[0])) / double(viewport[2])) * 2.0 - 1.0;
    const double ndc_y = ((gl_y - double(viewport[1])) / double(viewport[3])) * 2.0 - 1.0;

    const Eigen::Matrix4d inv_vp = (proj_matrix.matrix() * view_matrix.matrix()).inverse();
    Eigen::Vector4d p_near = inv_vp * Eigen::Vector4d(ndc_x, ndc_y, -1.0, 1.0);
    Eigen::Vector4d p_far  = inv_vp * Eigen::Vector4d(ndc_x, ndc_y,  1.0, 1.0);
    p_near /= p_near.w();
    p_far  /= p_far.w();

    out_origin = p_near.head<3>();
    out_dir    = (p_far.head<3>() - p_near.head<3>()).normalized();
}

} // namespace

TEST_CASE("Camera pivot orbit keeps target on forward axis and prevents snap-back", "[camera]")
{
    PureCameraOrbitModel cam;
    cam.is_perspective = true;
    cam.zoom           = 4.0;
    cam.look_at(Vec3d(0.0, -350.0, 350.0), Vec3d(0.0, 0.0, 0.0), Vec3d::UnitZ());

    const double fov_product_before = cam.zoom * cam.distance;
    const Vec3d  off_center_pivot(85.0, -42.0, 18.0);

    // Orbit around an off-center cursor pivot (multiple steps like a user drag).
    for (int i = 0; i < 6; ++i)
        cam.rotate_on_sphere_with_target(0.12, -0.05, true, off_center_pivot);

    // Invariant 1: target must lie on get_position() + distance * get_dir_forward() within 1e-6.
    const Vec3d expected_target = cam.get_position() + cam.distance * cam.get_dir_forward();
    CHECK((cam.target - expected_target).norm() < 1e-6);

    // Invariant 2: perspective FOV product (zoom * distance) is preserved (no visual jump).
    CHECK(cam.zoom * cam.distance == Approx(fov_product_before).epsilon(1e-6));

    // Invariant 3: target moved near the inspected off-center area, NOT stuck at (0,0,0).
    CHECK((cam.target - Vec3d::Zero()).norm() > 25.0);

    // Invariant 4: a subsequent standard rotate_on_sphere keeps the viewed screen center fixed.
    const Vec3d target_before_std_orbit = cam.target;
    cam.rotate_on_sphere(0.35, 0.15, true);
    const Vec3d ray_point_after_std_orbit = cam.get_position() + cam.distance * cam.get_dir_forward();
    CHECK((ray_point_after_std_orbit - target_before_std_orbit).norm() < 1e-5);

    // Invariant 5: select_view("top") after pivot orbit stays centered on the inspected area
    // instead of snapping back to (0, 0, 0).
    cam.select_view_top();
    CHECK((cam.target - target_before_std_orbit).norm() < 1e-6);
    CHECK((cam.target - Vec3d::Zero()).norm() > 25.0);
    CHECK(cam.get_dir_forward().z() == Approx(-1.0).margin(1e-6));
}

TEST_CASE("Preview toolpath picker hits nearest visible extrusion, ignores hidden layers/travels and respects tolerance", "[camera]")
{
    PureCameraOrbitModel cam;
    cam.is_perspective = true;
    cam.zoom           = 4.0;
    cam.look_at(Vec3d(100.0, -150.0, 180.0), Vec3d(100.0, 100.0, 10.0), Vec3d::UnitZ());

    const std::array<int, 4> viewport{ 0, 0, 1280, 720 };
    const Transform3d        proj = make_perspective_proj(1280.0, 720.0, cam.zoom, cam.distance, 10.0, 2000.0);

    // Construct stacked layers at Z = 5, 10, 20 and a travel move closer to camera at Z = 15.
    std::vector<ToolpathSegment3D> segs;
    // Layer 1 (Z = 5): lower extrusion directly beneath target
    segs.push_back({ Vec3f(80.f, 100.f, 5.f), Vec3f(120.f, 100.f, 5.f), 0.2f, 1u, false });
    // Layer 2 (Z = 10): middle extrusion directly at target (closer to camera than layer 1)
    segs.push_back({ Vec3f(80.f, 100.f, 10.f), Vec3f(120.f, 100.f, 10.f), 0.2f, 2u, false });
    // Layer 3 (Z = 15): travel move even closer to camera
    segs.push_back({ Vec3f(80.f, 100.f, 15.f), Vec3f(120.f, 100.f, 15.f), 0.1f, 3u, true });
    // Layer 5 (Z = 20): top extrusion (hidden when max_layer == 4)
    segs.push_back({ Vec3f(80.f, 100.f, 20.f), Vec3f(120.f, 100.f, 20.f), 0.2f, 5u, false });

    // Project midpoint of layer 2 (100, 100, 10) to screen coordinates.
    Vec2d  sp_layer2;
    double ndc_z = 0.0;
    REQUIRE(project_world_to_screen(Vec3d(100.0, 100.0, 10.0), cam.view_matrix, proj, viewport, sp_layer2, ndc_z));

    Vec3d ray_o, ray_d;
    ray_from_screen(sp_layer2, cam.view_matrix, proj, viewport, ray_o, ray_d);

    SECTION("Hits layer 2 extrusion when max_layer=4 and travels are hidden")
    {
        auto hit = pick_closest_visible_toolpath_point(
            ray_o, ray_d, sp_layer2, segs, cam.view_matrix, proj, viewport, 12.0, 0u, 4u, false);
        REQUIRE(hit.has_value());
        CHECK(hit->x() == Approx(100.0).margin(0.5));
        CHECK(hit->y() == Approx(100.0).margin(0.5));
        CHECK(hit->z() == Approx(10.0).margin(0.2));
    }

    SECTION("Ignores hidden layers above max_layer and hits layer 1 when max_layer=1")
    {
        Vec2d sp_layer1;
        REQUIRE(project_world_to_screen(Vec3d(100.0, 100.0, 5.0), cam.view_matrix, proj, viewport, sp_layer1, ndc_z));
        Vec3d r1_o, r1_d;
        ray_from_screen(sp_layer1, cam.view_matrix, proj, viewport, r1_o, r1_d);

        auto hit = pick_closest_visible_toolpath_point(
            r1_o, r1_d, sp_layer1, segs, cam.view_matrix, proj, viewport, 12.0, 0u, 1u, false);
        REQUIRE(hit.has_value());
        CHECK(hit->z() == Approx(5.0).margin(0.2));
    }

    SECTION("Travel move is ignored when hidden, pickable when travels are shown")
    {
        Vec2d sp_travel;
        REQUIRE(project_world_to_screen(Vec3d(100.0, 100.0, 15.0), cam.view_matrix, proj, viewport, sp_travel, ndc_z));
        Vec3d rt_o, rt_d;
        ray_from_screen(sp_travel, cam.view_matrix, proj, viewport, rt_o, rt_d);

        auto hit_no_travel = pick_closest_visible_toolpath_point(
            rt_o, rt_d, sp_travel, segs, cam.view_matrix, proj, viewport, 4.0, 0u, 4u, false);
        CHECK_FALSE(hit_no_travel.has_value());

        auto hit_with_travel = pick_closest_visible_toolpath_point(
            rt_o, rt_d, sp_travel, segs, cam.view_matrix, proj, viewport, 12.0, 0u, 4u, true);
        REQUIRE(hit_with_travel.has_value());
        CHECK(hit_with_travel->z() == Approx(15.0).margin(0.2));
    }

    SECTION("Returns nullopt when cursor is outside pixel tolerance")
    {
        const Vec2d far_cursor(sp_layer2.x() + 180.0, sp_layer2.y() + 180.0);
        Vec3d rf_o, rf_d;
        ray_from_screen(far_cursor, cam.view_matrix, proj, viewport, rf_o, rf_d);

        auto hit = pick_closest_visible_toolpath_point(
            rf_o, rf_d, far_cursor, segs, cam.view_matrix, proj, viewport, 12.0, 0u, 10u, true);
        CHECK_FALSE(hit.has_value());
    }

    SECTION("ToolpathPickGrid matches linear picker and respects clipping plane")
    {
        std::vector<ToolpathSegment3D> visible_segs;
        for (const auto& s : segs)
            if (!s.is_travel && s.layer_id <= 4u)
                visible_segs.push_back(s);

        ToolpathPickGrid grid;
        grid.build(std::move(visible_segs));
        REQUIRE(grid.segment_count() == 2);

        auto grid_hit = grid.pick(ray_o, ray_d, sp_layer2, cam.view_matrix, proj, viewport, 12.0);
        REQUIRE(grid_hit.has_value());
        CHECK(grid_hit->z() == Approx(10.0).margin(0.2));

        // Clip away everything with z > 7 (plane: -z + 7 >= 0 keeps z <= 7).
        const std::array<float, 4> clip_z_le_7{ 0.f, 0.f, -1.f, 7.f };
        auto clipped_hit = grid.pick(ray_o, ray_d, sp_layer2, cam.view_matrix, proj, viewport, 12.0, &clip_z_le_7);
        if (clipped_hit.has_value())
            CHECK(clipped_hit->z() <= 7.01);

        // Zoomed-in wide extrusion bead test: camera close to z=10 segment so 0.2 mm half_width
        // spans > 15 pixels on screen -> clicking 14 px off centerline (inside bead edge, > 6 px tol) MUST hit!
        PureCameraOrbitModel close_cam;
        close_cam.look_at(Vec3d(100.0, 100.0, 22.0), Vec3d(100.0, 100.0, 10.0), Vec3d::UnitY());
        const Transform3d close_proj = make_perspective_proj(1280.0, 720.0, 40.0, close_cam.distance, 1.0, 500.0);
        Vec2d center_px, edge_world_px;
        double z_ndc = 0.0;
        REQUIRE(project_world_to_screen(Vec3d(100.0, 100.0, 10.0), close_cam.view_matrix, close_proj, viewport, center_px, z_ndc));
        REQUIRE(project_world_to_screen(Vec3d(100.0, 100.18, 10.0), close_cam.view_matrix, close_proj, viewport, edge_world_px, z_ndc));
        REQUIRE((edge_world_px - center_px).norm() > 6.0); // 7.2 px > 4.0 px centerline tolerance!

        Vec3d close_ray_o, close_ray_d;
        ray_from_screen(edge_world_px, close_cam.view_matrix, close_proj, viewport, close_ray_o, close_ray_d);
        auto wide_bead_hit = grid.pick(close_ray_o, close_ray_d, edge_world_px, close_cam.view_matrix, close_proj, viewport, 4.0);
        REQUIRE(wide_bead_hit.has_value());
        CHECK(wide_bead_hit->z() == Approx(10.0).margin(0.2));
    }
}

TEST_CASE("Auto-zoom recenter guard suppresses spurious recenter after manual navigation", "[camera]")
{
    AutoZoomSceneSignature initial_scene;
    initial_scene.bbox             = BoundingBoxf3(Vec3d(0.0, 0.0, 0.0), Vec3d(200.0, 200.0, 50.0));
    initial_scene.object_signature = 0x1122334455667788ULL;

    // Case 1: Fresh state (user has NOT navigated yet) -> automatic zoom is allowed.
    CHECK_FALSE(should_skip_auto_zoom(false, false, initial_scene, initial_scene));

    // Case 2: User zoomed in manually, then background reslice / preview reload completes
    // with virtually identical scene bbox (< 10% delta) -> auto-zoom MUST be skipped!
    AutoZoomSceneSignature reloaded_scene = initial_scene;
    reloaded_scene.bbox.max.z()           = 51.5; // < 1% change
    CHECK(should_skip_auto_zoom(true, false, initial_scene, reloaded_scene));

    // Case 3: Explicit user command (e.g. Fit button, View shortcut, plate double-click) ->
    // NEVER skipped even after manual zoom.
    CHECK_FALSE(should_skip_auto_zoom(true, true, initial_scene, reloaded_scene));

    // Case 4: New object added / different object signature -> auto-zoom IS allowed.
    AutoZoomSceneSignature new_objects_scene = initial_scene;
    new_objects_scene.object_signature       = 0xAABBCCDDEEFF0011ULL;
    CHECK_FALSE(should_skip_auto_zoom(true, false, initial_scene, new_objects_scene));

    // Case 5: Scene bounding box materially changed (>= 10% shift/resize, e.g. new printer bed) ->
    // auto-zoom IS allowed.
    AutoZoomSceneSignature bigger_bed_scene = initial_scene;
    bigger_bed_scene.bbox                   = BoundingBoxf3(Vec3d(0.0, 0.0, 0.0), Vec3d(350.0, 350.0, 50.0));
    CHECK_FALSE(should_skip_auto_zoom(true, false, initial_scene, bigger_bed_scene));
}
