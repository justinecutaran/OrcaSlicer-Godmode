#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {

class AppConfig;

namespace GUI {

enum class CameraControlPreset : int {
    OrcaDefault = 0,
    SketchUp,
    Fusion360,
    Blender,
    SolidWorks,
    Tinkercad,
    Custom
};

enum class CameraNavAction : int {
    None = 0,
    Pan,
    Orbit,
    ZoomDolly,
    BoxSelect
};

enum class CameraOrbitMode : int {
    ConstrainedTurntable = 0, // Z-up turntable (Camera::rotate_on_sphere_with_target)
    FreeTrackball             // 3DOF arcball (Camera::rotate_local_with_target)
};

enum class CameraOrbitPivotMode : int {
    SelectionOrPlate = 0, // Stock Orca behavior
    CursorHit,            // Raycast 3D surface under cursor on orbit MouseDown (Fusion / SketchUp)
    ScreenCenterHit,      // Raycast 3D surface under viewport center on orbit MouseDown
    ActivePlateCenter,    // Always current build plate center
    CameraTarget          // Always Camera::m_target
};

enum class CameraZoomTargetMode : int {
    ScreenCenter = 0,
    CursorHit3D,          // Raycast 3D point under cursor (fallback to bed plane Z=0)
    SelectionCenter
};

enum class CameraMiddleDClickAction : int {
    None = 0,
    ZoomToFitPlate,
    ZoomToSelectionOrFit,
    ResetView
};

enum class CameraMouseButton : int {
    Left = 0,
    Middle,
    Right,
    LeftPlusMiddle
};

inline constexpr uint8_t CameraModNone  = 0;
inline constexpr uint8_t CameraModShift = 1 << 0;
inline constexpr uint8_t CameraModCtrl  = 1 << 1; // Cmd on macOS
inline constexpr uint8_t CameraModAlt   = 1 << 2;

struct CameraBinding {
    CameraMouseButton button { CameraMouseButton::Middle };
    uint8_t           mods   { CameraModNone };
    CameraNavAction   action { CameraNavAction::None };

    bool operator==(const CameraBinding &rhs) const {
        return button == rhs.button && mods == rhs.mods && action == rhs.action;
    }
    bool operator!=(const CameraBinding &rhs) const { return !(*this == rhs); }
};

struct CameraControlSettings {
    CameraControlPreset        preset                { CameraControlPreset::OrcaDefault };
    bool                       touchpad_mode         { false };
    std::vector<CameraBinding> bindings;

    // Orbit & pivot behavior
    CameraOrbitMode            orbit_mode            { CameraOrbitMode::ConstrainedTurntable };
    CameraOrbitPivotMode       orbit_pivot           { CameraOrbitPivotMode::SelectionOrPlate };
    bool                       allow_orbit_below_bed { false };
    bool                       show_pivot_indicator  { false };

    // Zoom & pan behavior
    CameraZoomTargetMode       zoom_target           { CameraZoomTargetMode::ScreenCenter };
    CameraMiddleDClickAction   middle_dclick_action  { CameraMiddleDClickAction::None };
    bool                       smooth_damping        { false };

    // Independent inversions
    bool                       invert_orbit_x        { false };
    bool                       invert_orbit_y        { false };
    bool                       invert_pan_x          { false };
    bool                       invert_pan_y          { false };
    bool                       invert_zoom_wheel     { false };
    bool                       invert_drag_zoom      { false };

    // Independent sensitivities (clamped to [0.1, 5.0])
    double                     orbit_speed           { 1.0 };
    double                     pan_speed             { 1.0 };
    double                     zoom_speed            { 1.0 };

    static constexpr double kMinSpeed = 0.1;
    static constexpr double kMaxSpeed = 5.0;

    static CameraControlSettings from_preset(CameraControlPreset preset);
    static CameraControlSettings load_from_app_config(const AppConfig &app_config);
    void save_to_app_config(AppConfig &app_config) const;

    void clamp_speeds();
    CameraNavAction get_binding(CameraMouseButton button, uint8_t mods) const;
    void            set_binding(CameraMouseButton button, uint8_t mods, CameraNavAction action);
    bool            matches_preset(CameraControlPreset target) const;
    CameraControlPreset detect_preset() const;
};

// Pure specificity-based camera action resolver:
// 1. Touchpad mode: Alt+Move -> Orbit, Shift+Move -> Pan (stock behavior).
// 2. Dragging mode: chord (LeftPlusMiddle) with exact mods > single button with exact mods.
//    Never falls back from a modified button to a bare button.
CameraNavAction resolve_camera_action(
    const CameraControlSettings &cfg,
    bool left_down,
    bool middle_down,
    bool right_down,
    uint8_t mods,
    bool is_moving,
    bool is_dragging);

// Resolve action for a single mouse-down button + modifier combination (e.g. empty-space LMB BoxSelect).
CameraNavAction resolve_button_down_action(
    const CameraControlSettings &cfg,
    CameraMouseButton button,
    uint8_t mods);

// Returns true if two entries in `bindings` share the exact same (button, mods) pair.
bool has_binding_conflict(const std::vector<CameraBinding> &bindings);

// Keeps the last entry for each duplicate (button, mods) pair and drops duplicates.
void deduplicate_bindings(std::vector<CameraBinding> &bindings);

// Serialization helpers for AppConfig string values.
std::string camera_preset_to_string(CameraControlPreset preset);
CameraControlPreset camera_preset_from_string(const std::string &str);

std::string camera_orbit_mode_to_string(CameraOrbitMode mode);
CameraOrbitMode camera_orbit_mode_from_string(const std::string &str);

std::string camera_orbit_pivot_to_string(CameraOrbitPivotMode mode);
CameraOrbitPivotMode camera_orbit_pivot_from_string(const std::string &str);

std::string camera_zoom_target_to_string(CameraZoomTargetMode mode);
CameraZoomTargetMode camera_zoom_target_from_string(const std::string &str);

std::string camera_middle_dclick_to_string(CameraMiddleDClickAction action);
CameraMiddleDClickAction camera_middle_dclick_from_string(const std::string &str);

std::string serialize_camera_bindings(const std::vector<CameraBinding> &bindings);
bool deserialize_camera_bindings(const std::string &json_str, std::vector<CameraBinding> &out);

} // namespace GUI
} // namespace Slic3r
