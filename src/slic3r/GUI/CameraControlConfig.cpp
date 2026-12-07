#include "CameraControlConfig.hpp"

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace Slic3r::GUI {

namespace {

constexpr uint8_t kValidModMask = CameraModShift | CameraModCtrl | CameraModAlt;

std::string format_speed(double v)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << v;
    return oss.str();
}

double parse_speed(const std::string &s, double fallback)
{
    if (s.empty())
        return fallback;
    try {
        double v = string_to_double_decimal_point(s);
        if (!std::isfinite(v))
            return fallback;
        return std::clamp(v, CameraControlSettings::kMinSpeed, CameraControlSettings::kMaxSpeed);
    } catch (...) {
        return fallback;
    }
}

CameraNavAction legacy_mouse_action_to_nav(int legacy_val)
{
    // Legacy AppConfig values: 0 = None, 1 = Pan, 2 = Rotation
    switch (legacy_val) {
    case 1:  return CameraNavAction::Pan;
    case 2:  return CameraNavAction::Orbit;
    default: return CameraNavAction::None;
    }
}

int nav_action_to_legacy_mouse_action(CameraNavAction action)
{
    switch (action) {
    case CameraNavAction::Pan:   return 1;
    case CameraNavAction::Orbit: return 2;
    default:                     return 0;
    }
}

} // namespace

CameraControlSettings CameraControlSettings::from_preset(CameraControlPreset preset)
{
    CameraControlSettings s;
    s.preset = preset;

    switch (preset) {
    case CameraControlPreset::OrcaDefault:
    case CameraControlPreset::Custom:
        s.bindings = {
            { CameraMouseButton::Left,   CameraModNone,  CameraNavAction::Orbit },
            { CameraMouseButton::Middle, CameraModNone,  CameraNavAction::Pan },
            { CameraMouseButton::Right,  CameraModNone,  CameraNavAction::Pan },
            { CameraMouseButton::Left,   CameraModShift, CameraNavAction::BoxSelect },
        };
        s.orbit_mode            = CameraOrbitMode::ConstrainedTurntable;
        s.orbit_pivot           = CameraOrbitPivotMode::SelectionOrPlate;
        s.zoom_target           = CameraZoomTargetMode::ScreenCenter;
        s.middle_dclick_action  = CameraMiddleDClickAction::None;
        s.show_pivot_indicator  = false;
        s.allow_orbit_below_bed = false;
        break;

    case CameraControlPreset::SketchUp:
        s.bindings = {
            { CameraMouseButton::Middle,         CameraModNone,  CameraNavAction::Orbit },
            { CameraMouseButton::Middle,         CameraModShift, CameraNavAction::Pan },
            { CameraMouseButton::LeftPlusMiddle, CameraModNone,  CameraNavAction::Pan },
            { CameraMouseButton::Left,           CameraModNone,  CameraNavAction::BoxSelect },
            { CameraMouseButton::Right,          CameraModNone,  CameraNavAction::None },
        };
        s.orbit_mode            = CameraOrbitMode::ConstrainedTurntable;
        s.orbit_pivot           = CameraOrbitPivotMode::CursorHit;
        s.zoom_target           = CameraZoomTargetMode::CursorHit3D;
        s.middle_dclick_action  = CameraMiddleDClickAction::ZoomToSelectionOrFit;
        s.show_pivot_indicator  = true;
        s.allow_orbit_below_bed = true;
        break;

    case CameraControlPreset::Fusion360:
        s.bindings = {
            { CameraMouseButton::Middle, CameraModNone,  CameraNavAction::Pan },
            { CameraMouseButton::Middle, CameraModShift, CameraNavAction::Orbit },
            { CameraMouseButton::Middle, CameraModCtrl,  CameraNavAction::ZoomDolly },
            { CameraMouseButton::Left,   CameraModNone,  CameraNavAction::BoxSelect },
            { CameraMouseButton::Right,  CameraModNone,  CameraNavAction::None },
        };
        s.orbit_mode            = CameraOrbitMode::ConstrainedTurntable;
        s.orbit_pivot           = CameraOrbitPivotMode::CursorHit;
        s.zoom_target           = CameraZoomTargetMode::CursorHit3D;
        s.invert_zoom_wheel     = true;
        s.middle_dclick_action  = CameraMiddleDClickAction::ZoomToSelectionOrFit;
        s.show_pivot_indicator  = true;
        s.allow_orbit_below_bed = true;
        break;

    case CameraControlPreset::Blender:
        s.bindings = {
            { CameraMouseButton::Middle, CameraModNone,  CameraNavAction::Orbit },
            { CameraMouseButton::Middle, CameraModShift, CameraNavAction::Pan },
            { CameraMouseButton::Middle, CameraModCtrl,  CameraNavAction::ZoomDolly },
            { CameraMouseButton::Left,   CameraModNone,  CameraNavAction::BoxSelect },
            { CameraMouseButton::Right,  CameraModNone,  CameraNavAction::None },
        };
        s.orbit_mode            = CameraOrbitMode::ConstrainedTurntable;
        s.orbit_pivot           = CameraOrbitPivotMode::CursorHit;
        s.zoom_target           = CameraZoomTargetMode::CursorHit3D;
        s.middle_dclick_action  = CameraMiddleDClickAction::ZoomToSelectionOrFit;
        s.show_pivot_indicator  = true;
        s.allow_orbit_below_bed = true;
        break;

    case CameraControlPreset::SolidWorks:
        s.bindings = {
            { CameraMouseButton::Middle, CameraModNone,  CameraNavAction::Orbit },
            { CameraMouseButton::Middle, CameraModCtrl,  CameraNavAction::Pan },
            { CameraMouseButton::Middle, CameraModShift, CameraNavAction::ZoomDolly },
            { CameraMouseButton::Left,   CameraModNone,  CameraNavAction::BoxSelect },
            { CameraMouseButton::Right,  CameraModNone,  CameraNavAction::None },
        };
        s.orbit_mode            = CameraOrbitMode::FreeTrackball;
        s.orbit_pivot           = CameraOrbitPivotMode::CursorHit;
        s.zoom_target           = CameraZoomTargetMode::CursorHit3D;
        s.middle_dclick_action  = CameraMiddleDClickAction::ZoomToFitPlate;
        s.show_pivot_indicator  = true;
        s.allow_orbit_below_bed = true;
        break;

    case CameraControlPreset::Tinkercad:
        s.bindings = {
            { CameraMouseButton::Right,  CameraModNone,  CameraNavAction::Orbit },
            { CameraMouseButton::Middle, CameraModNone,  CameraNavAction::Pan },
            { CameraMouseButton::Right,  CameraModShift, CameraNavAction::Pan },
            { CameraMouseButton::Left,   CameraModNone,  CameraNavAction::BoxSelect },
        };
        s.orbit_mode            = CameraOrbitMode::ConstrainedTurntable;
        s.orbit_pivot           = CameraOrbitPivotMode::CursorHit;
        s.zoom_target           = CameraZoomTargetMode::CursorHit3D;
        s.middle_dclick_action  = CameraMiddleDClickAction::ZoomToFitPlate;
        s.show_pivot_indicator  = true;
        s.allow_orbit_below_bed = false;
        break;
    }

    deduplicate_bindings(s.bindings);
    s.clamp_speeds();
    return s;
}

void CameraControlSettings::clamp_speeds()
{
    orbit_speed = std::clamp(std::isfinite(orbit_speed) ? orbit_speed : 1.0, kMinSpeed, kMaxSpeed);
    pan_speed   = std::clamp(std::isfinite(pan_speed)   ? pan_speed   : 1.0, kMinSpeed, kMaxSpeed);
    zoom_speed  = std::clamp(std::isfinite(zoom_speed)  ? zoom_speed  : 1.0, kMinSpeed, kMaxSpeed);
}

CameraNavAction CameraControlSettings::get_binding(CameraMouseButton button, uint8_t mods) const
{
    const uint8_t clean_mods = mods & kValidModMask;
    for (const CameraBinding &b : bindings) {
        if (b.button == button && (b.mods & kValidModMask) == clean_mods)
            return b.action;
    }
    return CameraNavAction::None;
}

void CameraControlSettings::set_binding(CameraMouseButton button, uint8_t mods, CameraNavAction action)
{
    const uint8_t clean_mods = mods & kValidModMask;
    for (CameraBinding &b : bindings) {
        if (b.button == button && (b.mods & kValidModMask) == clean_mods) {
            b.action = action;
            return;
        }
    }
    bindings.push_back({ button, clean_mods, action });
}

bool CameraControlSettings::matches_preset(CameraControlPreset target) const
{
    if (target == CameraControlPreset::Custom)
        return false;
    const CameraControlSettings ref = from_preset(target);
    if (touchpad_mode != ref.touchpad_mode ||
        orbit_mode != ref.orbit_mode ||
        orbit_pivot != ref.orbit_pivot ||
        allow_orbit_below_bed != ref.allow_orbit_below_bed ||
        show_pivot_indicator != ref.show_pivot_indicator ||
        zoom_target != ref.zoom_target ||
        middle_dclick_action != ref.middle_dclick_action ||
        smooth_damping != ref.smooth_damping ||
        invert_orbit_x != ref.invert_orbit_x ||
        invert_orbit_y != ref.invert_orbit_y ||
        invert_pan_x != ref.invert_pan_x ||
        invert_pan_y != ref.invert_pan_y ||
        invert_zoom_wheel != ref.invert_zoom_wheel ||
        invert_drag_zoom != ref.invert_drag_zoom ||
        std::abs(orbit_speed - ref.orbit_speed) > 1e-4 ||
        std::abs(pan_speed - ref.pan_speed) > 1e-4 ||
        std::abs(zoom_speed - ref.zoom_speed) > 1e-4)
        return false;

    // Compare effective binding map for all standard button/mod combinations.
    static constexpr std::pair<CameraMouseButton, uint8_t> kCheckedSlots[] = {
        { CameraMouseButton::Left,           CameraModNone  },
        { CameraMouseButton::Left,           CameraModShift },
        { CameraMouseButton::Middle,         CameraModNone  },
        { CameraMouseButton::Middle,         CameraModShift },
        { CameraMouseButton::Middle,         CameraModCtrl  },
        { CameraMouseButton::Middle,         CameraModAlt   },
        { CameraMouseButton::Right,          CameraModNone  },
        { CameraMouseButton::Right,          CameraModShift },
        { CameraMouseButton::LeftPlusMiddle, CameraModNone  },
    };
    for (const auto &[btn, mod] : kCheckedSlots) {
        if (get_binding(btn, mod) != ref.get_binding(btn, mod))
            return false;
    }
    return true;
}

CameraControlPreset CameraControlSettings::detect_preset() const
{
    static constexpr CameraControlPreset kNamedPresets[] = {
        CameraControlPreset::OrcaDefault,
        CameraControlPreset::SketchUp,
        CameraControlPreset::Fusion360,
        CameraControlPreset::Blender,
        CameraControlPreset::SolidWorks,
        CameraControlPreset::Tinkercad,
    };
    for (CameraControlPreset p : kNamedPresets) {
        if (matches_preset(p))
            return p;
    }
    return CameraControlPreset::Custom;
}

CameraControlSettings CameraControlSettings::load_from_app_config(const AppConfig &app_config)
{
    const std::string preset_str = app_config.get("camera_control_preset");
    if (preset_str.empty()) {
        // Legacy backward-compatibility hydration from pre-existing AppConfig keys.
        CameraControlSettings s = from_preset(CameraControlPreset::OrcaDefault);
        s.touchpad_mode = app_config.get_bool("camera_navigation_style");

        const std::string l_str = app_config.get("left_mouse_drag_action");
        const std::string m_str = app_config.get("middle_mouse_drag_action");
        const std::string r_str = app_config.get("right_mouse_drag_action");
        if (!l_str.empty())
            s.set_binding(CameraMouseButton::Left,   CameraModNone, legacy_mouse_action_to_nav(std::atoi(l_str.c_str())));
        if (!m_str.empty())
            s.set_binding(CameraMouseButton::Middle, CameraModNone, legacy_mouse_action_to_nav(std::atoi(m_str.c_str())));
        if (!r_str.empty())
            s.set_binding(CameraMouseButton::Right,  CameraModNone, legacy_mouse_action_to_nav(std::atoi(r_str.c_str())));

        if (app_config.get_bool("use_free_camera"))
            s.orbit_mode = CameraOrbitMode::FreeTrackball;
        if (app_config.get_bool("reverse_mouse_wheel_zoom"))
            s.invert_zoom_wheel = true;
        if (app_config.get("zoom_to_mouse") == "true" || app_config.get_bool("zoom_to_mouse"))
            s.zoom_target = CameraZoomTargetMode::CursorHit3D;
        s.orbit_speed = parse_speed(app_config.get("camera_orbit_mult"), 1.0);
        s.clamp_speeds();
        s.preset = s.detect_preset();
        return s;
    }

    const CameraControlPreset loaded_preset = camera_preset_from_string(preset_str);
    CameraControlSettings s = from_preset(loaded_preset);
    s.preset = loaded_preset;
    s.touchpad_mode = app_config.get_bool("camera_navigation_style");

    const std::string bindings_str = app_config.get("camera_control_bindings");
    if (!bindings_str.empty()) {
        std::vector<CameraBinding> parsed;
        if (deserialize_camera_bindings(bindings_str, parsed)) {
            deduplicate_bindings(parsed);
            s.bindings = std::move(parsed);
        }
    }

    const std::string orbit_mode_str = app_config.get("camera_orbit_mode");
    if (!orbit_mode_str.empty())
        s.orbit_mode = camera_orbit_mode_from_string(orbit_mode_str);
    else if (app_config.get_bool("use_free_camera"))
        s.orbit_mode = CameraOrbitMode::FreeTrackball;

    const std::string pivot_str = app_config.get("camera_orbit_pivot_mode");
    if (!pivot_str.empty())
        s.orbit_pivot = camera_orbit_pivot_from_string(pivot_str);

    const std::string below_str = app_config.get("camera_allow_orbit_below_bed");
    if (!below_str.empty())
        s.allow_orbit_below_bed = app_config.get_bool("camera_allow_orbit_below_bed");

    const std::string indicator_str = app_config.get("camera_show_pivot_indicator");
    if (!indicator_str.empty())
        s.show_pivot_indicator = app_config.get_bool("camera_show_pivot_indicator");

    const std::string zoom_target_str = app_config.get("camera_zoom_target_mode");
    if (!zoom_target_str.empty())
        s.zoom_target = camera_zoom_target_from_string(zoom_target_str);

    const std::string mdclick_str = app_config.get("camera_middle_dclick_action");
    if (!mdclick_str.empty())
        s.middle_dclick_action = camera_middle_dclick_from_string(mdclick_str);

    if (!app_config.get("camera_invert_orbit_x").empty())
        s.invert_orbit_x = app_config.get_bool("camera_invert_orbit_x");
    if (!app_config.get("camera_invert_orbit_y").empty())
        s.invert_orbit_y = app_config.get_bool("camera_invert_orbit_y");
    if (!app_config.get("camera_invert_pan_x").empty())
        s.invert_pan_x = app_config.get_bool("camera_invert_pan_x");
    if (!app_config.get("camera_invert_pan_y").empty())
        s.invert_pan_y = app_config.get_bool("camera_invert_pan_y");
    if (!app_config.get("reverse_mouse_wheel_zoom").empty())
        s.invert_zoom_wheel = app_config.get_bool("reverse_mouse_wheel_zoom");
    if (!app_config.get("camera_invert_drag_zoom").empty())
        s.invert_drag_zoom = app_config.get_bool("camera_invert_drag_zoom");

    s.orbit_speed = parse_speed(app_config.get("camera_orbit_mult"), s.orbit_speed);
    s.pan_speed   = parse_speed(app_config.get("camera_pan_mult"),   s.pan_speed);
    s.zoom_speed  = parse_speed(app_config.get("camera_zoom_mult"),  s.zoom_speed);
    s.clamp_speeds();
    return s;
}

void CameraControlSettings::save_to_app_config(AppConfig &app_config) const
{
    CameraControlSettings clamped = *this;
    clamped.clamp_speeds();
    deduplicate_bindings(clamped.bindings);

    app_config.set("camera_control_preset",        camera_preset_to_string(clamped.preset));
    app_config.set("camera_control_bindings",      serialize_camera_bindings(clamped.bindings));
    app_config.set("camera_orbit_mode",            camera_orbit_mode_to_string(clamped.orbit_mode));
    app_config.set("camera_orbit_pivot_mode",      camera_orbit_pivot_to_string(clamped.orbit_pivot));
    app_config.set_bool("camera_allow_orbit_below_bed", clamped.allow_orbit_below_bed);
    app_config.set_bool("camera_show_pivot_indicator",  clamped.show_pivot_indicator);
    app_config.set("camera_zoom_target_mode",      camera_zoom_target_to_string(clamped.zoom_target));
    app_config.set("camera_middle_dclick_action",  camera_middle_dclick_to_string(clamped.middle_dclick_action));
    app_config.set_bool("camera_invert_orbit_x",   clamped.invert_orbit_x);
    app_config.set_bool("camera_invert_orbit_y",   clamped.invert_orbit_y);
    app_config.set_bool("camera_invert_pan_x",     clamped.invert_pan_x);
    app_config.set_bool("camera_invert_pan_y",     clamped.invert_pan_y);
    app_config.set_bool("camera_invert_drag_zoom", clamped.invert_drag_zoom);
    app_config.set("camera_pan_mult",              format_speed(clamped.pan_speed));
    app_config.set("camera_zoom_mult",             format_speed(clamped.zoom_speed));

    // Mirror back to legacy AppConfig keys so older code paths (KBShortcutsDialog,
    // DesignSketchTool, Plater, etc.) remain 100% consistent.
    app_config.set("camera_navigation_style", clamped.touchpad_mode ? "1" : "0");
    app_config.set_bool("use_free_camera",          clamped.orbit_mode == CameraOrbitMode::FreeTrackball);
    app_config.set_bool("reverse_mouse_wheel_zoom", clamped.invert_zoom_wheel);
    app_config.set_bool("zoom_to_mouse",            clamped.zoom_target == CameraZoomTargetMode::CursorHit3D);
    app_config.set("camera_orbit_mult",             format_speed(clamped.orbit_speed));
    app_config.set("left_mouse_drag_action",   std::to_string(nav_action_to_legacy_mouse_action(clamped.get_binding(CameraMouseButton::Left,   CameraModNone))));
    app_config.set("middle_mouse_drag_action", std::to_string(nav_action_to_legacy_mouse_action(clamped.get_binding(CameraMouseButton::Middle, CameraModNone))));
    app_config.set("right_mouse_drag_action",  std::to_string(nav_action_to_legacy_mouse_action(clamped.get_binding(CameraMouseButton::Right,  CameraModNone))));
}

CameraNavAction resolve_camera_action(
    const CameraControlSettings &cfg,
    bool left_down,
    bool middle_down,
    bool right_down,
    uint8_t mods,
    bool is_moving,
    bool is_dragging)
{
    const uint8_t clean_mods = mods & kValidModMask;

    if (cfg.touchpad_mode) {
        if (is_moving && !is_dragging) {
            const bool alt   = (clean_mods & CameraModAlt) != 0;
            const bool shift = (clean_mods & CameraModShift) != 0;
            if (alt && !shift)
                return CameraNavAction::Orbit;
            if (shift && !alt)
                return CameraNavAction::Pan;
        }
        return CameraNavAction::None;
    }

    if (!is_dragging)
        return CameraNavAction::None;

    auto find_exact = [&](CameraMouseButton btn, uint8_t m, bool &found) -> CameraNavAction {
        for (const CameraBinding &b : cfg.bindings) {
            if (b.button == btn && (b.mods & kValidModMask) == m) {
                found = true;
                return b.action;
            }
        }
        found = false;
        return CameraNavAction::None;
    };

    // 1. Highest specificity: chorded LMB+MMB.
    if (left_down && middle_down) {
        bool found = false;
        const CameraNavAction act = find_exact(CameraMouseButton::LeftPlusMiddle, clean_mods, found);
        if (found)
            return act;
    }

    // 2. Single active button with exact modifier bitmask (never fall back from Shift+MMB to bare MMB).
    if (middle_down) {
        bool found = false;
        const CameraNavAction act = find_exact(CameraMouseButton::Middle, clean_mods, found);
        if (found)
            return act;
    }
    if (right_down) {
        bool found = false;
        const CameraNavAction act = find_exact(CameraMouseButton::Right, clean_mods, found);
        if (found)
            return act;
    }
    if (left_down) {
        bool found = false;
        const CameraNavAction act = find_exact(CameraMouseButton::Left, clean_mods, found);
        if (found)
            return act;
    }

    return CameraNavAction::None;
}

CameraNavAction resolve_button_down_action(
    const CameraControlSettings &cfg,
    CameraMouseButton button,
    uint8_t mods)
{
    if (cfg.touchpad_mode)
        return CameraNavAction::None;
    return cfg.get_binding(button, mods);
}

bool has_binding_conflict(const std::vector<CameraBinding> &bindings)
{
    for (size_t i = 0; i < bindings.size(); ++i) {
        const uint8_t mi = bindings[i].mods & kValidModMask;
        for (size_t j = i + 1; j < bindings.size(); ++j) {
            if (bindings[i].button == bindings[j].button && mi == (bindings[j].mods & kValidModMask))
                return true;
        }
    }
    return false;
}

void deduplicate_bindings(std::vector<CameraBinding> &bindings)
{
    std::vector<CameraBinding> out;
    out.reserve(bindings.size());
    for (const CameraBinding &b : bindings) {
        CameraBinding clean = b;
        clean.mods &= kValidModMask;
        auto it = std::find_if(out.begin(), out.end(), [&](const CameraBinding &existing) {
            return existing.button == clean.button && existing.mods == clean.mods;
        });
        if (it != out.end())
            *it = clean;
        else
            out.push_back(clean);
    }
    bindings = std::move(out);
}

std::string camera_preset_to_string(CameraControlPreset preset)
{
    switch (preset) {
    case CameraControlPreset::OrcaDefault: return "orca_default";
    case CameraControlPreset::SketchUp:    return "sketchup";
    case CameraControlPreset::Fusion360:   return "fusion360";
    case CameraControlPreset::Blender:     return "blender";
    case CameraControlPreset::SolidWorks:  return "solidworks";
    case CameraControlPreset::Tinkercad:   return "tinkercad";
    case CameraControlPreset::Custom:      return "custom";
    }
    return "orca_default";
}

CameraControlPreset camera_preset_from_string(const std::string &str)
{
    if (str == "sketchup")   return CameraControlPreset::SketchUp;
    if (str == "fusion360")  return CameraControlPreset::Fusion360;
    if (str == "blender")    return CameraControlPreset::Blender;
    if (str == "solidworks") return CameraControlPreset::SolidWorks;
    if (str == "tinkercad")  return CameraControlPreset::Tinkercad;
    if (str == "custom")     return CameraControlPreset::Custom;
    return CameraControlPreset::OrcaDefault;
}

std::string camera_orbit_mode_to_string(CameraOrbitMode mode)
{
    return mode == CameraOrbitMode::FreeTrackball ? "trackball" : "turntable";
}

CameraOrbitMode camera_orbit_mode_from_string(const std::string &str)
{
    return str == "trackball" ? CameraOrbitMode::FreeTrackball : CameraOrbitMode::ConstrainedTurntable;
}

std::string camera_orbit_pivot_to_string(CameraOrbitPivotMode mode)
{
    switch (mode) {
    case CameraOrbitPivotMode::SelectionOrPlate:  return "selection_or_plate";
    case CameraOrbitPivotMode::CursorHit:         return "cursor_hit";
    case CameraOrbitPivotMode::ScreenCenterHit:   return "screen_center_hit";
    case CameraOrbitPivotMode::ActivePlateCenter: return "plate_center";
    case CameraOrbitPivotMode::CameraTarget:      return "camera_target";
    }
    return "selection_or_plate";
}

CameraOrbitPivotMode camera_orbit_pivot_from_string(const std::string &str)
{
    if (str == "cursor_hit")        return CameraOrbitPivotMode::CursorHit;
    if (str == "screen_center_hit") return CameraOrbitPivotMode::ScreenCenterHit;
    if (str == "plate_center")      return CameraOrbitPivotMode::ActivePlateCenter;
    if (str == "camera_target")     return CameraOrbitPivotMode::CameraTarget;
    return CameraOrbitPivotMode::SelectionOrPlate;
}

std::string camera_zoom_target_to_string(CameraZoomTargetMode mode)
{
    switch (mode) {
    case CameraZoomTargetMode::ScreenCenter:    return "screen_center";
    case CameraZoomTargetMode::CursorHit3D:     return "cursor_hit_3d";
    case CameraZoomTargetMode::SelectionCenter: return "selection_center";
    }
    return "screen_center";
}

CameraZoomTargetMode camera_zoom_target_from_string(const std::string &str)
{
    if (str == "cursor_hit_3d")    return CameraZoomTargetMode::CursorHit3D;
    if (str == "selection_center") return CameraZoomTargetMode::SelectionCenter;
    return CameraZoomTargetMode::ScreenCenter;
}

std::string camera_middle_dclick_to_string(CameraMiddleDClickAction action)
{
    switch (action) {
    case CameraMiddleDClickAction::None:                 return "none";
    case CameraMiddleDClickAction::ZoomToFitPlate:       return "fit_plate";
    case CameraMiddleDClickAction::ZoomToSelectionOrFit: return "fit_selection";
    case CameraMiddleDClickAction::ResetView:            return "reset_view";
    }
    return "none";
}

CameraMiddleDClickAction camera_middle_dclick_from_string(const std::string &str)
{
    if (str == "fit_plate")     return CameraMiddleDClickAction::ZoomToFitPlate;
    if (str == "fit_selection") return CameraMiddleDClickAction::ZoomToSelectionOrFit;
    if (str == "reset_view")    return CameraMiddleDClickAction::ResetView;
    return CameraMiddleDClickAction::None;
}

std::string serialize_camera_bindings(const std::vector<CameraBinding> &bindings)
{
    nlohmann::json arr = nlohmann::json::array();
    for (const CameraBinding &b : bindings) {
        arr.push_back({
            {"b", static_cast<int>(b.button)},
            {"m", static_cast<int>(b.mods & kValidModMask)},
            {"a", static_cast<int>(b.action)}
        });
    }
    return arr.dump();
}

bool deserialize_camera_bindings(const std::string &json_str, std::vector<CameraBinding> &out)
{
    out.clear();
    if (json_str.empty())
        return false;
    try {
        nlohmann::json j = nlohmann::json::parse(json_str);
        if (!j.is_array())
            return false;
        for (const auto &item : j) {
            if (!item.is_object() || !item.contains("b") || !item.contains("m") || !item.contains("a"))
                continue;
            const int b = item["b"].get<int>();
            const int m = item["m"].get<int>();
            const int a = item["a"].get<int>();
            if (b < static_cast<int>(CameraMouseButton::Left) || b > static_cast<int>(CameraMouseButton::LeftPlusMiddle))
                continue;
            if (a < static_cast<int>(CameraNavAction::None) || a > static_cast<int>(CameraNavAction::BoxSelect))
                continue;
            out.push_back({
                static_cast<CameraMouseButton>(b),
                static_cast<uint8_t>(m & kValidModMask),
                static_cast<CameraNavAction>(a)
            });
        }
        deduplicate_bindings(out);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace Slic3r::GUI
