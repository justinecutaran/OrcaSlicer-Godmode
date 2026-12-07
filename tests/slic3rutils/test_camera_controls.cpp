#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Geometry.hpp"
#include "slic3r/GUI/Camera.hpp"
#include "slic3r/GUI/CameraControlConfig.hpp"

#include <cmath>

using namespace Slic3r;
using namespace Slic3r::GUI;
using Catch::Approx;

TEST_CASE("CameraControls: Built-in presets are complete, conflict-free, and clamped", "[CameraControls]")
{
    const CameraControlPreset presets[] = {
        CameraControlPreset::OrcaDefault,
        CameraControlPreset::SketchUp,
        CameraControlPreset::Fusion360,
        CameraControlPreset::Blender,
        CameraControlPreset::SolidWorks,
        CameraControlPreset::Tinkercad,
    };

    for (CameraControlPreset p : presets) {
        const CameraControlSettings cfg = CameraControlSettings::from_preset(p);
        REQUIRE(cfg.preset == p);
        REQUIRE(!cfg.bindings.empty());
        REQUIRE_FALSE(has_binding_conflict(cfg.bindings));
        REQUIRE(cfg.orbit_speed >= CameraControlSettings::kMinSpeed);
        REQUIRE(cfg.orbit_speed <= CameraControlSettings::kMaxSpeed);
        REQUIRE(cfg.pan_speed   >= CameraControlSettings::kMinSpeed);
        REQUIRE(cfg.pan_speed   <= CameraControlSettings::kMaxSpeed);
        REQUIRE(cfg.zoom_speed  >= CameraControlSettings::kMinSpeed);
        REQUIRE(cfg.zoom_speed  <= CameraControlSettings::kMaxSpeed);
        REQUIRE(cfg.detect_preset() == p);
    }

    // OrcaDefault must match stock OrcaSlicer defaults identically.
    const CameraControlSettings stock = CameraControlSettings::from_preset(CameraControlPreset::OrcaDefault);
    REQUIRE(stock.orbit_mode == CameraOrbitMode::ConstrainedTurntable);
    REQUIRE(stock.orbit_pivot == CameraOrbitPivotMode::SelectionOrPlate);
    REQUIRE(stock.zoom_target == CameraZoomTargetMode::ScreenCenter);
    REQUIRE(stock.middle_dclick_action == CameraMiddleDClickAction::None);
    REQUIRE_FALSE(stock.show_pivot_indicator);
    REQUIRE_FALSE(stock.allow_orbit_below_bed);
    REQUIRE_FALSE(stock.invert_orbit_x);
    REQUIRE_FALSE(stock.invert_orbit_y);
    REQUIRE_FALSE(stock.invert_pan_x);
    REQUIRE_FALSE(stock.invert_pan_y);
    REQUIRE_FALSE(stock.invert_zoom_wheel);
    REQUIRE_FALSE(stock.invert_drag_zoom);
}

TEST_CASE("CameraControls: Specificity-based action resolver", "[CameraControls]")
{
    SECTION("SketchUp: MMB Orbit, Shift+MMB Pan, LMB+MMB Pan, LMB BoxSelect") {
        const CameraControlSettings cfg = CameraControlSettings::from_preset(CameraControlPreset::SketchUp);
        // Bare MMB -> Orbit
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModNone, false, true) == CameraNavAction::Orbit);
        // Shift+MMB -> Pan (must NOT fall back to Orbit!)
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModShift, false, true) == CameraNavAction::Pan);
        // Chord LMB+MMB -> Pan (beats single-button MMB Orbit and LMB BoxSelect!)
        REQUIRE(resolve_camera_action(cfg, true, true, false, CameraModNone, false, true) == CameraNavAction::Pan);
        // Bare LMB -> BoxSelect
        REQUIRE(resolve_button_down_action(cfg, CameraMouseButton::Left, CameraModNone) == CameraNavAction::BoxSelect);
        // Bare RMB -> None (context menu only)
        REQUIRE(resolve_camera_action(cfg, false, false, true, CameraModNone, false, true) == CameraNavAction::None);
        // Unbound modifier Ctrl+MMB -> None (must NOT silently trigger bare MMB Orbit!)
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModCtrl, false, true) == CameraNavAction::None);
    }

    SECTION("Fusion 360: MMB Pan, Shift+MMB Orbit, Ctrl+MMB ZoomDolly, inverted wheel") {
        const CameraControlSettings cfg = CameraControlSettings::from_preset(CameraControlPreset::Fusion360);
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModNone,  false, true) == CameraNavAction::Pan);
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModShift, false, true) == CameraNavAction::Orbit);
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModCtrl,  false, true) == CameraNavAction::ZoomDolly);
        REQUIRE(cfg.invert_zoom_wheel);
        REQUIRE(cfg.orbit_pivot == CameraOrbitPivotMode::CursorHit);
        REQUIRE(cfg.zoom_target == CameraZoomTargetMode::CursorHit3D);
    }

    SECTION("SolidWorks: MMB Orbit, Ctrl+MMB Pan, Shift+MMB ZoomDolly, FreeTrackball") {
        const CameraControlSettings cfg = CameraControlSettings::from_preset(CameraControlPreset::SolidWorks);
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModNone,  false, true) == CameraNavAction::Orbit);
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModCtrl,  false, true) == CameraNavAction::Pan);
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModShift, false, true) == CameraNavAction::ZoomDolly);
        REQUIRE(cfg.orbit_mode == CameraOrbitMode::FreeTrackball);
    }

    SECTION("Blender and Tinkercad") {
        const CameraControlSettings blender = CameraControlSettings::from_preset(CameraControlPreset::Blender);
        REQUIRE(resolve_camera_action(blender, false, true, false, CameraModNone,  false, true) == CameraNavAction::Orbit);
        REQUIRE(resolve_camera_action(blender, false, true, false, CameraModShift, false, true) == CameraNavAction::Pan);
        REQUIRE(resolve_camera_action(blender, false, true, false, CameraModCtrl,  false, true) == CameraNavAction::ZoomDolly);

        const CameraControlSettings tinkercad = CameraControlSettings::from_preset(CameraControlPreset::Tinkercad);
        REQUIRE(resolve_camera_action(tinkercad, false, false, true, CameraModNone,  false, true) == CameraNavAction::Orbit);
        REQUIRE(resolve_camera_action(tinkercad, false, true,  false, CameraModNone, false, true) == CameraNavAction::Pan);
        REQUIRE(resolve_camera_action(tinkercad, false, false, true, CameraModShift, false, true) == CameraNavAction::Pan);
    }

    SECTION("Touchpad mode preserves stock Alt+Move Orbit and Shift+Move Pan") {
        CameraControlSettings cfg = CameraControlSettings::from_preset(CameraControlPreset::SketchUp);
        cfg.touchpad_mode = true;
        REQUIRE(resolve_camera_action(cfg, false, false, false, CameraModAlt,   true, false) == CameraNavAction::Orbit);
        REQUIRE(resolve_camera_action(cfg, false, false, false, CameraModShift, true, false) == CameraNavAction::Pan);
        // Both Shift+Alt -> None
        REQUIRE(resolve_camera_action(cfg, false, false, false, CameraModShift | CameraModAlt, true, false) == CameraNavAction::None);
        // Dragging does not trigger touchpad actions
        REQUIRE(resolve_camera_action(cfg, false, true, false, CameraModNone, false, true) == CameraNavAction::None);
    }
}

TEST_CASE("CameraControls: AppConfig round-trip, legacy migration, and Custom detection", "[CameraControls]")
{
    SECTION("Legacy AppConfig without camera_control_preset migrates cleanly") {
        AppConfig ac;
        ac.set("camera_control_preset", "");
        ac.set("left_mouse_drag_action", "2");   // Rotation
        ac.set("middle_mouse_drag_action", "1"); // Pan
        ac.set("right_mouse_drag_action", "0");  // None
        ac.set_bool("reverse_mouse_wheel_zoom", true);
        ac.set_bool("use_free_camera", true);
        ac.set("zoom_to_mouse", "true");
        ac.set("camera_orbit_mult", "1.75");

        const CameraControlSettings loaded = CameraControlSettings::load_from_app_config(ac);
        REQUIRE(loaded.get_binding(CameraMouseButton::Left,   CameraModNone) == CameraNavAction::Orbit);
        REQUIRE(loaded.get_binding(CameraMouseButton::Middle, CameraModNone) == CameraNavAction::Pan);
        REQUIRE(loaded.get_binding(CameraMouseButton::Right,  CameraModNone) == CameraNavAction::None);
        REQUIRE(loaded.invert_zoom_wheel);
        REQUIRE(loaded.orbit_mode == CameraOrbitMode::FreeTrackball);
        REQUIRE(loaded.zoom_target == CameraZoomTargetMode::CursorHit3D);
        REQUIRE(loaded.orbit_speed == Approx(1.75));
    }

    SECTION("Save Fusion360 preset -> reload identically AND sync legacy keys") {
        AppConfig ac;
        CameraControlSettings fusion = CameraControlSettings::from_preset(CameraControlPreset::Fusion360);
        fusion.save_to_app_config(ac);

        // Verify legacy keys are mirrored accurately.
        REQUIRE(ac.get("middle_mouse_drag_action") == "1"); // Pan
        REQUIRE(ac.get("left_mouse_drag_action")   == "0"); // BoxSelect -> legacy None
        REQUIRE(ac.get_bool("reverse_mouse_wheel_zoom"));
        REQUIRE(ac.get_bool("zoom_to_mouse"));
        REQUIRE_FALSE(ac.get_bool("use_free_camera"));

        const CameraControlSettings reloaded = CameraControlSettings::load_from_app_config(ac);
        REQUIRE(reloaded.preset == CameraControlPreset::Fusion360);
        REQUIRE(reloaded.matches_preset(CameraControlPreset::Fusion360));
        REQUIRE(reloaded.get_binding(CameraMouseButton::Middle, CameraModShift) == CameraNavAction::Orbit);
        REQUIRE(reloaded.get_binding(CameraMouseButton::Middle, CameraModCtrl)  == CameraNavAction::ZoomDolly);
        REQUIRE(reloaded.invert_zoom_wheel);
        REQUIRE(reloaded.show_pivot_indicator);
        REQUIRE(reloaded.allow_orbit_below_bed);
    }

    SECTION("Modifying one field flips preset detection to Custom") {
        CameraControlSettings cfg = CameraControlSettings::from_preset(CameraControlPreset::SketchUp);
        REQUIRE(cfg.detect_preset() == CameraControlPreset::SketchUp);
        cfg.invert_orbit_x = true;
        REQUIRE(cfg.detect_preset() == CameraControlPreset::Custom);
    }
}

TEST_CASE("CameraControls: Orbit math keeps off-origin 3D pivot stationary in view space", "[CameraControls]")
{
    Camera cam;
    cam.set_type(Camera::EType::Perspective);
    cam.set_viewport(0, 0, 1280, 720);
    cam.set_target(Vec3d(100.0, 100.0, 0.0));
    cam.select_view("iso");

    const Vec3d pivot(120.0, 80.0, 145.0);

    SECTION("ConstrainedTurntable rotate_on_sphere_with_target preserves pivot") {
        const Vec3d view_before = cam.get_view_matrix() * pivot;
        cam.rotate_on_sphere_with_target(0.35, 0.22, true, pivot);
        const Vec3d view_after  = cam.get_view_matrix() * pivot;
        REQUIRE((view_after - view_before).norm() < 1e-6);
    }

    SECTION("FreeTrackball rotate_local_with_target preserves pivot") {
        const Vec3d view_before = cam.get_view_matrix() * pivot;
        cam.rotate_local_with_target(Vec3d(0.28, -0.41, 0.0), pivot);
        const Vec3d view_after  = cam.get_view_matrix() * pivot;
        REQUIRE((view_after - view_before).norm() < 1e-6);
    }

    SECTION("allow_orbit_below_bed removes ±90° zenith clamp while false clamps cleanly") {
        Camera cam_clamped = cam;
        cam_clamped.rotate_on_sphere_with_target(0.0, Geometry::deg2rad(120.0), /*apply_limits=*/true, pivot);
        REQUIRE(cam_clamped.get_zenit() <= 90.0f + 1e-3f);
        REQUIRE(cam_clamped.get_zenit() >= -90.0f - 1e-3f);

        Camera cam_free = cam;
        cam_free.rotate_on_sphere_with_target(0.0, Geometry::deg2rad(120.0), /*apply_limits=*/false, pivot);
        REQUIRE(cam_free.get_zenit() > 90.0f);
    }
}
