#pragma once

#include "GLGizmoBase.hpp"
#include "libslic3r/ObjectID.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/VerticalButtressLine.hpp"
#include "slic3r/GUI/GLModel.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MeshUtils.hpp"
#include "slic3r/GUI/SceneRaycaster.hpp"

#include <cereal/archives/binary.hpp>
#include <wx/event.h>
#include <wx/string.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

class ModelObject;

namespace GUI {

enum class SLAGizmoEventType : unsigned char;

class GLGizmoVerticalSupport : public GLGizmoBase
{
public:
    GLGizmoVerticalSupport(GLCanvas3D &parent, const std::string &icon_filename, unsigned int sprite_id);
    ~GLGizmoVerticalSupport() override = default;

    void data_changed(bool is_serializing) override;
    bool on_mouse(const wxMouseEvent &mouse_event) override;
    bool gizmo_event(SLAGizmoEventType action, const Vec2d &mouse_position, bool shift_down, bool alt_down, bool control_down);

    void update_model_object();
    void delete_selected_line();
    void clear_all_lines();

    bool wants_enter_leave_snapshots() const override { return true; }
    std::string get_gizmo_entering_text() const override { return _u8L("Entering Vertical support"); }
    std::string get_gizmo_leaving_text() const override { return _u8L("Leaving Vertical support"); }

private:
    enum class HitPart {
        None,
        TopHandle,
        BottomHandle,
        Stem,
    };

    struct HitTarget {
        int     line_idx = -1;
        HitPart part     = HitPart::None;
        bool    valid() const { return line_idx >= 0 && part != HitPart::None; }
    };

    enum class DragMode {
        None,
        NewLine,
        TopHandle,
        BottomHandle,
        StemSlide,
    };

    struct ResolvedButtressPreviewParams {
        float                 base_width        = 8.f;
        float                 top_width         = 0.f;
        SupportStabilityTaper taper             = sstLinear;
        float                 extend            = 0.f;
        float                 thickness         = 1.6f;
        float                 standoff          = 0.35f;
        float                 min_reach         = 1.2f;
        float                 base_boost_ratio  = 0.35f;
        float                 base_boost_height = 0.15f;
        float                 height_ratio_pct  = 60.f;
        int                   connector_lines   = 1;
        float                 connector_spacing = 1.5f;
        float                 connector_width   = 0.42f;
        bool                  build_plate_only  = false;
    };

    using PickRaycaster = SceneRaycasterItem;

    bool on_init() override;
    void on_render() override;
    void on_render_input_window(float x, float y, float bottom_limit) override;
    void on_set_state() override;
    void on_load(cereal::BinaryInputArchive &ar) override;
    void on_save(cereal::BinaryOutputArchive &ar) const override;
    std::string on_get_name() const override;
    bool on_is_activable() const override;
    bool render_follows_cursor() const override { return m_hover_preview.has_value() || m_drag_mode == DragMode::NewLine; }
    CommonGizmosDataID on_get_requirements() const override;

    void register_mesh_raycasters();
    void reset_mesh_raycasters();
    void reload_from_model_object();
    void commit_to_model_object(const std::string &snapshot_name);
    void notify_buttress_ui_changed();

    ResolvedButtressPreviewParams read_preview_params(const ModelObject *mo) const;
    bool get_instance_z_bounds(const ModelObject *mo, size_t instance_idx, float &z_min_world, float &height_world) const;
    bool unproject_on_mesh_world(const Vec2d &mouse_pos, Vec3f &out_world_pos, Vec3f &out_world_normal) const;
    std::optional<VerticalButtressLine> find_opposing_line(const VerticalButtressLine &src, const Transform3d &instance_mat, float z_min_world) const;
    float find_lower_surface_z_world(const Vec2d &anchor_world_xy, double start_z_world, float z_min_world) const;
    bool raycast_wall_offset_world(const Vec2d &anchor_world_xy, const Vec2d &out_xy_world, double z_world, double ray_standoff_mm, float &out_w_mm) const;

    bool project_mouse_to_vertical_z(const Vec2d &mouse_pos, const Vec2d &anchor_world_xy, float z_min_world, float height_world, float &out_z_above_base) const;
    HitTarget hit_test_lines(const Vec2d &mouse_pos, const Transform3d &instance_mat, float z_min_world) const;

    void render_buttress_fin(const VerticalButtressLine &line, const ResolvedButtressPreviewParams &params, const Transform3d &instance_mat, float z_min_world, float height_world, const ColorRGBA &fin_color, const ColorRGBA &stem_color, const ColorRGBA &handle_color, bool draw_handles, bool highlight_top, bool highlight_bottom);

    VerticalButtressLines m_lines;
    VerticalButtressLines m_lines_before_drag;
    int                   m_selected_idx = -1;
    HitTarget             m_hover_target;
    std::optional<VerticalButtressLine> m_hover_preview;

    DragMode              m_drag_mode = DragMode::None;
    int                   m_drag_line_idx = -1;
    VerticalButtressLine  m_drag_preview_line;
    float                 m_drag_start_z = 0.f;
    bool                  m_drag_moved_vertically = false;

    bool                  m_mirror_opposing   = false;
    bool                  m_auto_height_ratio = false;

    ObjectID              m_old_mo_id;
    EState                m_old_state = Off;
    std::map<GLVolume *, std::shared_ptr<PickRaycaster>> m_mesh_raycaster_map;

    GLModel               m_stem_cylinder;
    GLModel               m_handle_sphere;
    GLModel               m_fin_model;

    std::vector<std::pair<wxString, wxString>> m_shortcuts;
};

} // namespace GUI
} // namespace Slic3r
