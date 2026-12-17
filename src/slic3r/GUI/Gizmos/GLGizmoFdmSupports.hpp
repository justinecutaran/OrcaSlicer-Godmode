#ifndef slic3r_GLGizmoFdmSupports_hpp_
#define slic3r_GLGizmoFdmSupports_hpp_

#include "GLGizmoPainterBase.hpp"
//BBS
#include "libslic3r/Geometry/SupportPaintSelector.hpp"
#include "libslic3r/PaintedSupport.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/ObjectID.hpp"
#include "slic3r/GUI/3DScene.hpp"
#include "slic3r/GUI/I18N.hpp"

#include <boost/thread.hpp>
#include "slic3r/GUI/Gizmos/GLGizmoBase.hpp"
#include <optional>
#include <string>
#include <wx/string.h>
#include <cstddef>
#include <vector>
#include <mutex>
#include <map>
#include <utility>

namespace Slic3r::GUI {

class GLGizmoFdmSupports : public GLGizmoPainterBase
{
public:
    GLGizmoFdmSupports(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id);

    void render_painter_gizmo() override;

    //BBS: add edit state
    enum EditState {
        state_idle = 0,
        state_generating = 1,
        state_ready
    };

    bool on_tool_shortcut(Shortcut shortcut) override;

protected:
    void on_render_input_window(float x, float y, float bottom_limit) override;
    std::string on_get_name() const override;

    void on_set_state() override;
    void render_tooltip_button(float x, float y);
    wxString handle_snapshot_action_name(bool shift_down, Button button_down) const override;

    std::string get_gizmo_entering_text() const override { return _u8L("Entering Paint-on supports"); }
    std::string get_gizmo_leaving_text() const override { return _u8L("Leaving Paint-on supports"); }
    std::string get_action_snapshot_name() const override { return _u8L("Paint-on supports editing"); }

    // BBS
    wchar_t                           m_current_tool = 0;

private:
    bool on_init() override;

    //BBS: remove const
    void update_model_object() override;
    //BBS: add logic to distinguish the first_time_update and later_update
    void update_from_model_object(bool first_update) override;
    void tool_changed(wchar_t old_tool, wchar_t new_tool);

    void on_opening() override;
    void on_shutdown() override;
    PainterGizmoType get_painter_type() const override;

    void select_facets_by_angle(float threshold, bool block);
    void apply_batch_face_selection(bool flat_ceilings_only, bool block);
    void ensure_paint_mesh_caches();
    void render_edge_corner_hover_preview();

    // S11: Virtual hooks from GLGizmoPainterBase for FACE_SELECT, EDGE_SELECT & LINE_STROKE.
    bool on_custom_tool_hover(const ProjectedMousePosition &hit,
                              const Transform3d            &trafo_matrix,
                              const Transform3d            &trafo_no_translate,
                              bool                          alt_down) override;
    bool on_custom_tool_click(const ProjectedMousePosition &hit,
                              const Transform3d            &trafo_matrix,
                              const Transform3d            &trafo_no_translate,
                              EnforcerBlockerType           new_state,
                              bool                          alt_down) override;
    bool on_custom_tool_drag(const ProjectedMousePosition &hit,
                             const Transform3d            &trafo_matrix,
                             const Transform3d            &trafo_no_translate,
                             EnforcerBlockerType           new_state,
                             bool                          alt_down) override;
    void on_custom_tool_release() override;
    bool on_custom_tool_wheel(bool wheel_down) override;
    void clear_custom_tool_hover() override;

    // Unified Typed Support Painting helpers
    enum class PaintSupportMode : uint8_t {
        Auto = 0,
        Normal,
        Tree,
        SolidLineWall,
        TriangularFin,
        WallGusset,
    };

    void render_custom_painted_previews();
    void render_typed_support_controls(float sliders_left_width, float sliders_width, float drag_left_width, float slider_icon_width, float max_tooltip_width);
    void invalidate_custom_preview_cache();
    void rebuild_custom_preview_cache();
    void notify_painted_supports_changed(const std::string &snapshot_name);
    uint32_t find_nearest_painted_support(const Vec3f &pos_obj, float max_dist_mm = 5.0f) const;
    PaintedSupportEntity build_entity_template(PaintedSupportKind kind) const;
    double get_active_layer_height_mm() const;
    double get_active_first_layer_height_mm() const;
    double get_active_nozzle_diameter_mm() const;
    const ModelVolume *get_model_part_volume_by_mesh_idx(int mesh_idx) const;

    // S11 & Unified Typed Support Tool IDs (Unicode PUA, distinct from ImGui::*Icon codepoints)
    static constexpr wchar_t k_tool_face_select = 0xE901;
    static constexpr wchar_t k_tool_edge_select = 0xE902;
    static constexpr wchar_t k_tool_line_stroke = 0xE903;

    // Unified Typed Support Painting state
    PaintSupportMode           m_paint_support_mode { PaintSupportMode::Auto };
    SolidLineWallParams        m_solid_wall_defaults;
    TriangularFinParams        m_tri_fin_defaults;
    WallGussetParams           m_wall_gusset_defaults;
    TypedZoneSupportParams     m_normal_zone_defaults;
    TypedZoneSupportParams     m_tree_zone_defaults;
    uint32_t                   m_selected_entity_id { 0 };

    // Active freehand line stroke & pending commit (staged for Plater::TakeSnapshot in update_model_object)
    bool                                m_stroke_active { false };
    int                                 m_stroke_mesh_idx { -1 };
    PaintedSupportPolyline              m_active_stroke_poly;
    std::optional<PaintedSupportEntity> m_pending_add_entity;
    uint32_t                            m_pending_remove_id { 0 };
    bool                                m_pending_clear_custom { false };

    // Hover marker & 3D preview cache for custom painted supports
    bool                       m_line_hover_valid { false };
    Vec3f                      m_line_hover_world { Vec3f::Zero() };
    bool                       m_custom_preview_dirty { true };
    struct CustomPreviewEntry {
        uint32_t id { 0 };
        GLModel  model;
        bool     has_mesh { false };
    };
    std::vector<CustomPreviewEntry> m_custom_preview_models;
    GLModel                         m_active_stroke_preview_model;
    bool                            m_active_stroke_preview_valid { false };
    std::vector<std::pair<wxString, wxString>> m_shortcuts_line_stroke;

    // S11: Per-volume lazily built topology caches & FACE_SELECT / EDGE_SELECT parameters
    std::vector<SupportPaintMeshCache> m_paint_mesh_caches;
    float          m_face_coplanar_angle_deg  { 15.0f };
    bool           m_face_undersides_only     { true };
    float          m_face_overhang_angle_deg  { 45.0f };
    EdgeCornerMode m_edge_corner_mode         { EdgeCornerMode::Auto };
    bool           m_edge_chain_smooth        { true };
    bool           m_edge_overhang_only       { true };
    float          m_edge_crease_angle_deg    { 35.0f };
    float          m_edge_paint_width_mm      { 1.2f };
    float          m_corner_paint_radius_mm   { 1.5f };

    // S11: Live hover state for EDGE_SELECT OpenGL overlay
    EdgeCornerPickResult m_edge_hover_pick;
    Transform3d          m_edge_hover_trafo   { Transform3d::Identity() };
    int                  m_edge_hover_mesh_id { -1 };
    bool                 m_edge_hover_loop    { false };

    // BBS
    int get_selection_support_threshold_angle();

    int m_support_threshold_angle = -1;

    //BBS: add support preview logic
    void init_print_instance();
    void update_support_volumes();
    void invalid_support_volumes(bool invalid_step = false);
    bool need_regenerate_support_volumes();
    void generate_support_volume();
    void run_thread();
    float m_angle_threshold_deg = 40.f;
    bool m_volume_valid = false;


    GLVolume *m_support_volume = NULL;
    mutable bool m_volume_ready = false;
    bool m_is_tree_support = false;
    bool m_cancel = false;
    size_t m_object_id;
    std::vector<ObjectBase::Timestamp> m_volume_timestamps;
    PrintInstance m_print_instance;
    mutable EditState m_edit_state;
    //thread
    boost::thread   m_thread;
    // Mutex and condition variable to synchronize m_thread with the UI thread.
    std::mutex      m_mutex;
    std::mutex      m_scratch_mutex;
    Print          *m_active_scratch_print = nullptr;

    // This map holds all translated description texts, so they can be easily referenced during layout calculations
    // etc. When language changes, GUI is recreated and this class constructed again, so the change takes effect.
    std::map<std::string, wxString> m_desc;

    // Contains all shortcuts in the format of {shortcut, description}, e.g. {alt + _L("Left mouse button"), _L("Part_selection")}
    std::vector<std::pair<wxString, wxString>> m_shortcuts_brush;
    // Contains all shortcuts in the format of {shortcut, description}, e.g. {alt + _L("Left mouse button"), _L("Part_selection")}
    std::vector<std::pair<wxString, wxString>> m_shortcuts_bucket_fill;
    // Contains all shortcuts in the format of {shortcut, description}, e.g. {alt + _L("Left mouse button"), _L("Part_selection")}
    std::vector<std::pair<wxString, wxString>> m_shortcuts_gap_fill;
    std::vector<std::pair<wxString, wxString>> m_shortcuts_face_select;
    std::vector<std::pair<wxString, wxString>> m_shortcuts_edge_select;
};



} // namespace Slic3r::GUI


#endif // slic3r_GLGizmoFdmSupports_hpp_
