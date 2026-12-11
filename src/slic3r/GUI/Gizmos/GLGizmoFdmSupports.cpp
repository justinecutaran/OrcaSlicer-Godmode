#include "GLGizmoFdmSupports.hpp"

#include "libslic3r/Model.hpp"
//BBS
#include "libslic3r/Layer.hpp"
#include "libslic3r/Thread.hpp"

//#include "slic3r/GUI/3DScene.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/Shortcuts.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/LivePreview.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/Utils/UndoRedo.hpp"
#include "GLGizmoUtils.hpp"

#include <boost/chrono/duration.hpp>
#include <cstddef>
#include <algorithm>
#include <array>
#include <cmath>
#include <glad/gl.h>

#include <boost/log/trivial.hpp>
#include <string>
#include "slic3r/GUI/Gizmos/GLGizmoPainterBase.hpp"
#include <utility>
#include "slic3r/GUI/Gizmos/GLGizmoBase.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include <imgui.h>
#include <vector>
#include "libslic3r/PrintConfig.hpp"
#include <math.h>
#include "libslic3r/Point.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "slic3r/GUI/Event.hpp"
#include <wx/busycursor.h>
#include <memory>
#include <mutex>
#include "slic3r/GUI/GLModel.hpp"
#include "slic3r/GUI/GLShader.hpp"
#include "slic3r/GUI/Camera.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "slic3r/GUI/3DScene.hpp"
#include <wx/event.h>
#include "libslic3r/Color.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/CutUtils.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/ObjectID.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Print.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosCommon.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosManager.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/Selection.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"

namespace Slic3r::GUI {

GLGizmoFdmSupports::GLGizmoFdmSupports(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id)
    : GLGizmoPainterBase(parent, icon_filename, sprite_id), m_current_tool(ImGui::CircleButtonIcon)
{
    m_tool_type = ToolType::BRUSH;
    m_cursor_type = TriangleSelector::CursorType::CIRCLE;
}

void GLGizmoFdmSupports::on_shutdown()
{
    //BBS
    //wait the thread
    if (m_thread.joinable()) {
        Print *print = m_print_instance.print_object->print();
        if (print) {
            BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "cancel the print";
            print->cancel();
        }
        //join the thread
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "try to join thread for 2000 ms";
        auto ret = m_thread.try_join_for(boost::chrono::milliseconds(2000));
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "join thread returns "<<ret;
    }

    m_print_instance.print_object = NULL;
    m_print_instance.model_instance = NULL;

    m_highlight_by_angle_threshold_deg = 0.f;
    m_paint_mesh_caches.clear();
    clear_custom_tool_hover();
    m_parent.use_slope(false);
    m_parent.toggle_model_objects_visibility(true);
}

//BBS: add on_open
void GLGizmoFdmSupports::on_opening()
{
    m_angle_threshold_deg = 40;
    m_parent.set_slope_normal_angle(90.f - m_angle_threshold_deg);
    if (! m_parent.is_using_slope()) {
        m_parent.use_slope(true);
        m_parent.set_as_dirty();
    }
    m_print_instance.print_object = NULL;
    m_print_instance.model_instance = NULL;
    m_edit_state = state_idle;

    m_volume_ready = false;
    m_volume_valid = false;
}

std::string GLGizmoFdmSupports::on_get_name() const
{
    return _u8L("Support Painting");
}

bool GLGizmoFdmSupports::on_init()
{
    // BBS
    m_shortcut = Shortcut::GizmoFdmSupports;

    m_desc["perform"]            = _L("Apply");
    m_desc["on_overhangs_only"]  = _L("On highlighted overhangs only");
    m_desc["remove_all"]         = _L("Erase all");
    m_desc["highlight_by_angle"] = _L("Highlight overhangs");
    m_desc["tool_type"]          = _L("Tool type");
    m_desc["gap_fill"]           = _L("Gap fill");
    m_desc["cursor_size"]        = _L("Brush size");
    m_desc["smart_fill_angle"]   = _L("Smart fill angle");
    m_desc["gap_area"]           = _L("Gap area");


    const wxString ctrl  = GUI::shortkey_ctrl_prefix();
    const wxString shift = GUI::shortkey_shift_prefix();

    std::pair<wxString, wxString> enforce_shortcut  = {_L("Left mouse button"),         _L("Enforce supports")};
    std::pair<wxString, wxString> block_shortcut    = {_L("Right mouse button"),        _L("Block supports")};
    std::pair<wxString, wxString> remove_shortcut   = {shift + _L("Left mouse button"), _L("Erase")};

    m_shortcuts_brush = {
        enforce_shortcut, 
        block_shortcut, 
        remove_shortcut,
        {ctrl + _L("Mouse wheel"), m_desc["cursor_size"]}
    };

    m_shortcuts_bucket_fill = {
        enforce_shortcut, 
        block_shortcut, 
        remove_shortcut,
        {ctrl + _L("Mouse wheel"),  m_desc["smart_fill_angle"]}
    };

    m_shortcuts_gap_fill = {
        {ctrl + _L("Mouse wheel"), _L("Gap area")}
    };

    const wxString alt = GUI::shortkey_alt_prefix();
    m_shortcuts_face_select = {
        enforce_shortcut,
        block_shortcut,
        remove_shortcut,
        {shift + _L("Right mouse button"), _L("Erase")},
        {ctrl + _L("Mouse wheel"), _L("Coplanar angle")}
    };

    m_shortcuts_edge_select = {
        enforce_shortcut,
        block_shortcut,
        remove_shortcut,
        {shift + _L("Right mouse button"), _L("Erase")},
        {alt + _L("Click"), _L("Select full edge loop")},
        {ctrl + _L("Mouse wheel"), _L("Edge strip width / Corner radius")}
    };

    m_print_instance = PrintInstance();
    return true;
}

void GLGizmoFdmSupports::render_painter_gizmo()
{
    const Selection& selection = m_parent.get_selection();

    glsafe(::glEnable(GL_BLEND));
    glsafe(::glEnable(GL_DEPTH_TEST));

    render_triangles(selection);
    //BBS: draw support volumes
    if (m_volume_ready && m_support_volume && (m_edit_state != state_generating))
    {
        // TODO: FIXME
        m_support_volume->set_render_color({0.f, 0.7f, 0.f, 0.7f});
        m_support_volume->render();
    }

    m_c->object_clipper()->render_cut();
    m_c->instances_hider()->render_cut();
    render_cursor();
    render_edge_corner_hover_preview();

    glsafe(::glDisable(GL_BLEND));
}

bool GLGizmoFdmSupports::on_tool_shortcut(Shortcut shortcut)
{
    switch (shortcut) {
    case Shortcut::PaintToolFill:    m_current_tool = ImGui::FillButtonIcon; break;
    case Shortcut::PaintToolSphere:  m_current_tool = ImGui::SphereButtonIcon; break;
    case Shortcut::PaintToolCircle:  m_current_tool = ImGui::CircleButtonIcon; break;
    case Shortcut::PaintToolGapFill: m_current_tool = ImGui::GapFillIcon; break;
    default: return false;
    }
    return true;
}

void GLGizmoFdmSupports::on_set_state()
{
    GLGizmoPainterBase::on_set_state();

    if (get_state() == On) {
        m_support_threshold_angle = -1;
    }
    else if (get_state() == Off) {
        ModelObject* mo = m_c->selection_info()->model_object();
        if (mo) Slic3r::save_object_mesh(*mo);
    }
}

void GLGizmoFdmSupports::on_render_input_window(float x, float y, float bottom_limit)
{
    init_print_instance();
    if (! m_c->selection_info()->model_object())
        return;

    float  scale       = m_parent.get_scale();
    #ifdef WIN32
        int dpi = get_dpi_for_window(wxGetApp().GetTopWindow());
        scale *= (float) dpi / (float) DPI_DEFAULT;
    #endif // WIN32

    // BBS
    wchar_t old_tool = m_current_tool;

    int support_threshold_angle = get_selection_support_threshold_angle();
    // when support painting tool is on, reset highlight threshold angle
    if (m_support_threshold_angle == -1) {
        m_highlight_by_angle_threshold_deg = support_threshold_angle;
        m_face_overhang_angle_deg = (support_threshold_angle > 0) ? float(support_threshold_angle) : 45.f;
        m_parent.set_slope_normal_angle(90.f - m_highlight_by_angle_threshold_deg);
    }
    m_support_threshold_angle = support_threshold_angle;

    const float approx_height = m_imgui->scaled(23.f);
    y = std::min(y, bottom_limit - approx_height);

    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 0.0f, 0.0f);

    //BBS
    ImGuiWrapper::push_toolbar_style(m_parent.get_scale());
    float f_scale = m_parent.get_gizmos_manager().get_layout_scale();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f * f_scale));

    GizmoImguiBegin(get_name(), ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    // First calculate width of all the texts that are could possibly be shown. We will decide set the dialog width based on that:
    const float space_size = m_imgui->get_style_scaling() * 8;
    const float cursor_slider_left      = m_imgui->calc_text_size(m_desc.at("cursor_size")).x + m_imgui->scaled(1.5f);
    const float gap_fill_slider_left    = m_imgui->calc_text_size(m_desc.at("gap_fill")).x + m_imgui->scaled(1.5f);
    const float highlight_slider_left   = m_imgui->calc_text_size(m_desc.at("highlight_by_angle")).x + m_imgui->scaled(1.5f);
    const float on_overhangs_only_width  = m_imgui->calc_text_size(m_desc["on_overhangs_only"]).x + m_imgui->scaled(1.5f);
    const float filter_btn_width        = m_imgui->calc_text_size(m_desc.at("perform")).x + m_imgui->scaled(1.5f);
    const float gap_area_txt_width = m_imgui->calc_text_size(m_desc.at("gap_area")).x + m_imgui->scaled(1.5f);
    const float smart_fill_angle_txt_width = m_imgui->calc_text_size(m_desc.at("smart_fill_angle")).x + m_imgui->scaled(1.5f);
    const float buttons_width           = filter_btn_width + m_imgui->scaled(1.5f);
    const float empty_button_width      = m_imgui->calc_button_size("").x;

    const float tips_width           = m_imgui->calc_text_size(_L("Auto support threshold angle: ") + " 90 ").x + m_imgui->scaled(1.5f);
    const float minimal_slider_width = m_imgui->scaled(4.f);

    float caption_max    = 0.f;
    float total_text_max = 0.f;
    for (const auto &t : std::array<std::string, 4>{"enforce", "block", "remove", "cursor_size"}) {
        caption_max    = std::max(caption_max, m_imgui->calc_text_size(m_desc[t + "_caption"]).x);
        total_text_max = std::max(total_text_max, m_imgui->calc_text_size(m_desc[t]).x);
    }
    total_text_max += caption_max + m_imgui->scaled(1.f);
    caption_max += m_imgui->scaled(1.f);

    const float sliders_left_width = std::max(gap_area_txt_width, std::max(smart_fill_angle_txt_width, std::max(cursor_slider_left, std::max(highlight_slider_left, gap_fill_slider_left))));
    const float slider_icon_width  = m_imgui->get_slider_icon_size().x;
    const float max_tooltip_width = ImGui::GetFontSize() * 20.0f;

    const float sliders_width = m_imgui->scaled(7.0f);
    const float drag_left_width = ImGui::GetStyle().WindowPadding.x + sliders_width - space_size;

    float drag_pos_times     = 0.7;

    ImGui::AlignTextToFramePadding();
    m_imgui->text(m_desc.at("tool_type"));
    std::array<wchar_t, 6> tool_ids = {
        ImGui::CircleButtonIcon,
        ImGui::SphereButtonIcon,
        ImGui::FillButtonIcon,
        ImGui::GapFillIcon,
        k_tool_face_select,
        k_tool_edge_select
    };
    std::array<wchar_t, 4> icons;
    if (m_is_dark_mode)
        icons = { ImGui::CircleButtonDarkIcon, ImGui::SphereButtonDarkIcon, ImGui::FillButtonDarkIcon, ImGui::GapFillDarkIcon };
    else
        icons = { ImGui::CircleButtonIcon, ImGui::SphereButtonIcon, ImGui::FillButtonIcon, ImGui::GapFillIcon };

    std::array<wxString, 6> tool_tips = {
        _L("Circle"),
        _L("Sphere"),
        _L("Fill"),
        _L("Gap Fill"),
        _L("Underside / Face Select"),
        _L("Corner / Edge Select")
    };
    for (int i = 0; i < int(tool_ids.size()); i++) {
        if (i != 0) ImGui::SameLine((empty_button_width + m_imgui->scaled(1.75f)) * i + m_imgui->scaled(1.3f));

        bool is_active = m_current_tool == tool_ids[i];
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding  , 3.f * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding   , ImVec2(4.f * scale, 4.f * scale));
        ImGui::PushStyleColor(ImGuiCol_Text         , ImVec4(1,1,1,1)); // ORCA Fixes icon rendered without colors while using Light theme
        ImGui::PushStyleColor(ImGuiCol_Button       , is_active ? ImVec4(0.f, .59f, .53f, .25f) : ImVec4(0,0,0,0));         // ORCA
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, is_active ? ImVec4(0.f, .59f, .53f, .25f) : ImVec4(.6f,.6f,.6f,.2f)); // ORCA
        ImGui::PushStyleColor(ImGuiCol_ButtonActive , is_active ? ImVec4(0.f, .59f, .53f, .30f) : ImVec4(0,0,0,0));         // ORCA
        ImGui::PushStyleColor(ImGuiCol_Border       , is_active ? ImGuiWrapper::COL_ORCA        : ImVec4(0,0,0,0));         // ORCA
        ImGui::PushStyleColor(ImGuiCol_BorderActive , is_active ? ImGuiWrapper::COL_ORCA        : ImVec4(0,0,0,0));         // ORCA matched color for fixing flicker on click

        bool btn_clicked = false;
        if (i < 4) {
            btn_clicked = m_imgui->glyph_button(icons[i], ImVec2(16.f * scale, 16.f * scale)); // ORCA glyph_button for fixing unequal paddings
        } else {
            const ImVec2 btn_sz(24.f * scale, 24.f * scale);
            const char *btn_id = (tool_ids[i] == k_tool_face_select) ? "##s11_face_select_btn" : "##s11_edge_select_btn";
            btn_clicked = ImGui::Button(btn_id, btn_sz);
            const ImVec2 p0 = ImGui::GetItemRectMin();
            const ImVec2 p1 = ImGui::GetItemRectMax();
            const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
            const float r = 7.0f * scale;
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const ImU32 fg = m_is_dark_mode ? IM_COL32(235, 240, 245, 255) : IM_COL32(45, 52, 60, 255);
            const ImU32 accent = IM_COL32(0, 174, 155, 255);
            if (tool_ids[i] == k_tool_face_select) {
                // Crisp underside plane diamond + downward indicator arrow
                const ImVec2 pts[4] = {
                    ImVec2(c.x, c.y - r * 0.75f),
                    ImVec2(c.x + r, c.y - r * 0.15f),
                    ImVec2(c.x, c.y + r * 0.45f),
                    ImVec2(c.x - r, c.y - r * 0.15f)
                };
                dl->AddConvexPolyFilled(pts, 4, IM_COL32(0, 174, 155, 110));
                dl->AddPolyline(pts, 4, is_active ? accent : fg, ImDrawFlags_Closed, 1.5f * scale);
                dl->AddLine(ImVec2(c.x, c.y + r * 0.45f), ImVec2(c.x, c.y + r * 0.95f), is_active ? accent : fg, 1.5f * scale);
            } else {
                // Crisp angled crease edge chain with glowing corner vertices
                const ImVec2 e0(c.x - r * 0.9f, c.y + r * 0.55f);
                const ImVec2 e1(c.x, c.y - r * 0.55f);
                const ImVec2 e2(c.x + r * 0.9f, c.y + r * 0.35f);
                dl->AddLine(e0, e1, is_active ? accent : fg, 1.8f * scale);
                dl->AddLine(e1, e2, is_active ? accent : fg, 1.8f * scale);
                dl->AddCircleFilled(e0, 2.2f * scale, accent);
                dl->AddCircleFilled(e1, 2.5f * scale, accent);
                dl->AddCircleFilled(e2, 2.2f * scale, accent);
            }
        }

        ImGui::PopStyleColor(6);
        ImGui::PopStyleVar(3);

        if (btn_clicked && m_current_tool != tool_ids[i]) {
            m_current_tool = tool_ids[i];
            clear_custom_tool_hover();
            for (auto& triangle_selector : m_triangle_selectors) {
                triangle_selector->seed_fill_unselect_all_triangles();
                triangle_selector->request_update_render_data();
            }
        }

        if (ImGui::IsItemHovered()) {
            m_imgui->tooltip(tool_tips[i], max_tooltip_width);
        }
    }

    if (m_current_tool != old_tool)
        this->tool_changed(old_tool, m_current_tool);

    ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize() * 0.1));

    if (m_current_tool == ImGui::CircleButtonIcon) {
        m_cursor_type = TriangleSelector::CursorType::CIRCLE;
        m_tool_type = ToolType::BRUSH;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc.at("cursor_size"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##cursor_radius", &m_cursor_radius, CursorRadiusMin, CursorRadiusMax, "%.2f", 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##cursor_radius_input", &m_cursor_radius, 0.05f, 0.0f, 0.0f, "%.2f");

        if (m_imgui->bbl_checkbox(_L("Vertical"), m_vertical_only)) {
            if (m_vertical_only) {
                m_horizontal_only = false;
            }
        }
        if (m_imgui->bbl_checkbox(_L("Horizontal"), m_horizontal_only)) {
            if (m_horizontal_only) {
                m_vertical_only = false;
            }
        }
    } else if (m_current_tool == ImGui::SphereButtonIcon) {
        m_cursor_type = TriangleSelector::CursorType::SPHERE;
        m_tool_type = ToolType::BRUSH;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc.at("cursor_size"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##cursor_radius", &m_cursor_radius, CursorRadiusMin, CursorRadiusMax, "%.2f", 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##cursor_radius_input", &m_cursor_radius, 0.05f, 0.0f, 0.0f, "%.2f");

        if (m_imgui->bbl_checkbox(_L("Vertical"), m_vertical_only)) {
            if (m_vertical_only) {
                m_horizontal_only = false;
            }
        }
        if (m_imgui->bbl_checkbox(_L("Horizontal"), m_horizontal_only)) {
            if (m_horizontal_only) {
                m_vertical_only = false;
            }
        }
    } else if (m_current_tool == ImGui::FillButtonIcon) {
        m_cursor_type = TriangleSelector::CursorType::POINTER;
        m_tool_type = ToolType::SMART_FILL;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc["smart_fill_angle"]);
        std::string format_str = std::string("%.f") + I18N::translate_utf8("°",
                                                                            "Face angle threshold,"
                                                                            "placed after the number with no whitespace in between.");
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        if (m_imgui->bbl_slider_float_style("##smart_fill_angle", &m_smart_fill_angle, SmartFillAngleMin, SmartFillAngleMax,
                                            format_str.data(), 1.0f, true))
            for (auto& triangle_selector : m_triangle_selectors) {
                triangle_selector->seed_fill_unselect_all_triangles();
                triangle_selector->request_update_render_data();
            }
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##smart_fill_angle_input", &m_smart_fill_angle, 0.05f, 0.0f, 0.0f, "%.2f");
    } else if (m_current_tool == ImGui::GapFillIcon) {
        m_tool_type = ToolType::GAP_FILL;
        m_cursor_type = TriangleSelector::CursorType::POINTER;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc["gap_area"]);
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        std::string format_str = std::string("%.2f") + I18N::translate_utf8("", "Triangle patch area threshold,""triangle patch will be merged to neighbor if its area is less than threshold");
        m_imgui->bbl_slider_float_style("##gap_area", &TriangleSelectorPatch::gap_area, TriangleSelectorPatch::GapAreaMin, TriangleSelectorPatch::GapAreaMax, format_str.data(), 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##gap_area_input", &TriangleSelectorPatch::gap_area, 0.05f, 0.0f, 0.0f, "%.2f");

        // Apply gap fill button
        if (m_imgui->button(m_desc.at("perform"))) {
            Plater::TakeSnapshot snapshot(wxGetApp().plater(), "Reset selection", UndoRedo::SnapshotType::GizmoAction);

            for (int i = 0; i < m_triangle_selectors.size(); i++) {
                TriangleSelectorPatch* ts_mm = dynamic_cast<TriangleSelectorPatch*>(m_triangle_selectors[i].get());
                ts_mm->update_selector_triangles();
                ts_mm->request_update_render_data(true);
            }
            update_model_object();
            m_parent.set_as_dirty();
        }
    } else if (m_current_tool == k_tool_face_select) {
        m_tool_type   = ToolType::FACE_SELECT;
        m_cursor_type = TriangleSelector::CursorType::POINTER;

        std::string deg_fmt = std::string("%.f") + I18N::translate_utf8("°", "Face angle threshold, placed after the number with no whitespace in between.");

        ImGui::AlignTextToFramePadding();
        m_imgui->text(_L("Coplanar angle"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##s11_coplanar_angle", &m_face_coplanar_angle_deg, 0.f, 90.f, deg_fmt.data(), 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##s11_coplanar_angle_input", &m_face_coplanar_angle_deg, 0.5f, 0.f, 90.f, "%.1f");

        m_imgui->bbl_checkbox(_L("Undersides only"), m_face_undersides_only);

        ImGui::AlignTextToFramePadding();
        m_imgui->text(_L("Overhang angle"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        if (m_imgui->bbl_slider_float_style("##s11_face_overhang_angle", &m_face_overhang_angle_deg, 0.f, 89.f, deg_fmt.data(), 1.0f, true)) {
            m_highlight_by_angle_threshold_deg = m_face_overhang_angle_deg;
            m_parent.set_slope_normal_angle(90.f - m_highlight_by_angle_threshold_deg);
            if (!m_parent.is_using_slope())
                m_parent.use_slope(true);
            m_parent.set_as_dirty();
        }
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        if (ImGui::BBLDragFloat("##s11_face_overhang_angle_input", &m_face_overhang_angle_deg, 0.5f, 0.f, 89.f, "%.1f")) {
            m_highlight_by_angle_threshold_deg = m_face_overhang_angle_deg;
            m_parent.set_slope_normal_angle(90.f - m_highlight_by_angle_threshold_deg);
            m_parent.set_as_dirty();
        }

        if (m_imgui->button(_L("Select all undersides")))
            apply_batch_face_selection(/*flat_ceilings_only=*/false, /*block=*/false);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            apply_batch_face_selection(/*flat_ceilings_only=*/false, /*block=*/true);
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(_L("Left-click: enforce all undersides matching overhang angle. Right-click: block."), max_tooltip_width);

        ImGui::SameLine();
        if (m_imgui->button(_L("Select flat ceilings")))
            apply_batch_face_selection(/*flat_ceilings_only=*/true, /*block=*/false);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            apply_batch_face_selection(/*flat_ceilings_only=*/true, /*block=*/true);
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(_L("Left-click: enforce horizontal undersides (within 5°). Right-click: block."), max_tooltip_width);
    } else if (m_current_tool == k_tool_edge_select) {
        m_tool_type   = ToolType::EDGE_SELECT;
        m_cursor_type = TriangleSelector::CursorType::POINTER;

        // Mode selector: Auto / Edges only / Corners only
        auto mode_btn = [&](const wxString &label, EdgeCornerMode mode) {
            const bool active = (m_edge_corner_mode == mode);
            ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(0.f, .59f, .53f, .35f) : ImVec4(.4f, .4f, .4f, .15f));
            if (m_imgui->button(label)) {
                m_edge_corner_mode = mode;
                clear_custom_tool_hover();
            }
            ImGui::PopStyleColor();
        };
        mode_btn(_L("Auto"), EdgeCornerMode::Auto);
        ImGui::SameLine();
        mode_btn(_L("Edges only"), EdgeCornerMode::EdgesOnly);
        ImGui::SameLine();
        mode_btn(_L("Corners only"), EdgeCornerMode::CornersOnly);

        m_imgui->bbl_checkbox(_L("Chain along smooth edges"), m_edge_chain_smooth);
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(_L("Trace connected crease edges automatically. Hold Alt while hovering or clicking to select a full closed edge loop."), max_tooltip_width);

        m_imgui->bbl_checkbox(_L("Overhang edges/corners only"), m_edge_overhang_only);
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(_L("Snap only to edges and corners touching overhangs or bottom rims (ignores top rims)."), max_tooltip_width);

        std::string deg_fmt = std::string("%.f") + I18N::translate_utf8("°", "Face angle threshold, placed after the number with no whitespace in between.");

        ImGui::AlignTextToFramePadding();
        m_imgui->text(_L("Crease angle"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##s11_crease_angle", &m_edge_crease_angle_deg, 5.f, 120.f, deg_fmt.data(), 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##s11_crease_angle_input", &m_edge_crease_angle_deg, 0.5f, 5.f, 120.f, "%.1f");

        ImGui::AlignTextToFramePadding();
        m_imgui->text(_L("Edge strip width"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##s11_edge_width", &m_edge_paint_width_mm, 0.2f, 10.0f, "%.1f mm", 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##s11_edge_width_input", &m_edge_paint_width_mm, 0.1f, 0.2f, 10.0f, "%.2f");

        ImGui::AlignTextToFramePadding();
        m_imgui->text(_L("Corner radius"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##s11_corner_radius", &m_corner_paint_radius_mm, 0.3f, 10.0f, "%.1f mm", 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##s11_corner_radius_input", &m_corner_paint_radius_mm, 0.1f, 0.3f, 10.0f, "%.2f");
    }

    if (m_current_tool != ImGui::GapFillIcon && m_current_tool != k_tool_face_select) {
        m_imgui->bbl_checkbox(m_desc["on_overhangs_only"], m_paint_on_overhangs_only);
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(format_wxstr(_L("Allows painting only on facets selected by: \"%1%\""), m_desc["highlight_by_angle"]),
                             max_tooltip_width);
    }


    ImGui::Separator();
    float position_before_text_y = ImGui::GetCursorPos().y;
    ImGui::AlignTextToFramePadding();
    m_imgui->text(m_desc["highlight_by_angle"]);
    ImGui::AlignTextToFramePadding();
    float position_after_text_y = ImGui::GetCursorPos().y;
    ImGui::SameLine(sliders_left_width);

    float slider_height = m_imgui->get_slider_float_height();
    // Makes slider to be aligned to bottom of the multi-line text.
    float slider_start_position_y = std::max(position_before_text_y, position_after_text_y - slider_height);
    ImGui::SetCursorPosY(slider_start_position_y);

    std::string format_str = std::string("%.f");
    ImGui::PushItemWidth(sliders_width);
    wxString tooltip = _L("Highlight faces according to overhang angle.");
    if (m_imgui->bbl_slider_float_style("##angle_threshold_deg", &m_highlight_by_angle_threshold_deg, 0.f, 90.f, format_str.data(), 1.0f, true, tooltip)) {
        m_face_overhang_angle_deg = std::clamp(m_highlight_by_angle_threshold_deg, 0.f, 89.f);
        m_parent.set_slope_normal_angle(90.f - m_highlight_by_angle_threshold_deg);
        if (!m_parent.is_using_slope()) {
            m_parent.use_slope(true);
            m_parent.set_as_dirty();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        if (m_support_threshold_angle != 0) {
            wxString str_tooltip = (_L("Auto support threshold angle: ") + std::to_string(m_support_threshold_angle));
            m_imgui->text_colored(ImGuiWrapper::COL_WINDOW_BG, str_tooltip);
        } else {
            wxString s_tooltip = (_L("No auto support"));
            m_imgui->text_colored(ImGuiWrapper::COL_WINDOW_BG, s_tooltip);
        }
        ImGui::EndTooltip();
    }
    ImGui::SameLine(drag_left_width + sliders_left_width);
    ImGui::PushItemWidth(1.5 * slider_icon_width);
    ImGui::BBLDragFloat("##angle_threshold_deg_input", &m_highlight_by_angle_threshold_deg, 0.05f, 0.0f, 0.0f, "%.2f");

    ImGui::Separator();

    render_tooltip_button(x, y);

    ImGui::SameLine();
    m_imgui->disabled_begin(m_c->selection_info()->model_object()->is_fdm_support_painted() == false);
    if (m_imgui->button(m_desc.at("remove_all"))) {
        Plater::TakeSnapshot snapshot(wxGetApp().plater(), "Reset selection", UndoRedo::SnapshotType::GizmoAction);
        ModelObject *        mo  = m_c->selection_info()->model_object();
        int                  idx = -1;
        for (ModelVolume *mv : mo->volumes)
            if (mv->is_model_part()) {
                ++idx;
                m_triangle_selectors[idx]->reset();
                m_triangle_selectors[idx]->request_update_render_data(true);
            }

        update_model_object();
        m_parent.set_as_dirty();
    }
    m_imgui->disabled_end();

    ImGui::SameLine();
    GLGizmoUtils::begin_right_aligned_buttons({_L("Done")});
    if (m_imgui->button(_L("Done"))) {
        m_parent.reset_all_gizmos();
    }

    GizmoImguiEnd();

    // BBS
    ImGui::PopStyleVar(1); // ImGuiStyleVar_FramePadding
    ImGuiWrapper::pop_toolbar_style();
}

void GLGizmoFdmSupports::tool_changed(wchar_t old_tool, wchar_t new_tool)
{
    if ((old_tool == ImGui::GapFillIcon && new_tool == ImGui::GapFillIcon) ||
        (old_tool != ImGui::GapFillIcon && new_tool != ImGui::GapFillIcon))
        return;

    for (auto& selector_ptr : m_triangle_selectors) {
        TriangleSelectorPatch* tsp = dynamic_cast<TriangleSelectorPatch*>(selector_ptr.get());
        tsp->set_filter_state(new_tool == ImGui::GapFillIcon);
    }
}

void GLGizmoFdmSupports::render_tooltip_button(float x, float y) {
    auto get_shortcuts = [this]() -> std::vector<std::pair<wxString, wxString>> {
        switch (m_current_tool) {
            case ImGui::CircleButtonIcon:
            case ImGui::SphereButtonIcon:
                return m_shortcuts_brush;
            case ImGui::FillButtonIcon:
                return m_shortcuts_bucket_fill;
            case ImGui::GapFillIcon:
                return m_shortcuts_gap_fill;
            case k_tool_face_select:
                return m_shortcuts_face_select;
            case k_tool_edge_select:
                return m_shortcuts_edge_select;
            default:
                return {};
        }
    };
    
    GLGizmoUtils::render_tooltip_button(m_imgui, m_parent, get_shortcuts(), x, y);
}

// BBS
int GLGizmoFdmSupports::get_selection_support_threshold_angle()
{
    auto sel_info = m_c->selection_info();
    if (sel_info == nullptr)
        return -1;

    const DynamicPrintConfig& obj_cfg = sel_info->model_object()->config.get();
    const DynamicPrintConfig& glb_cfg = wxGetApp().preset_bundle->prints.get_edited_preset().config;
    bool enable_support = obj_cfg.option("enable_support") ? obj_cfg.opt_bool("enable_support") : glb_cfg.opt_bool("enable_support");
    SupportType support_type = obj_cfg.option("support_type") ? obj_cfg.opt_enum<SupportType>("support_type") : glb_cfg.opt_enum<SupportType>("support_type");
    int support_threshold_angle = obj_cfg.option("support_threshold_angle") ? obj_cfg.opt_int("support_threshold_angle") : glb_cfg.opt_int("support_threshold_angle");

    bool auto_support = enable_support && is_auto(support_type);
    return auto_support ? support_threshold_angle : 0;
}

void GLGizmoFdmSupports::select_facets_by_angle(float threshold_deg, bool block)
{
    float threshold = (float(M_PI)/180.f)*threshold_deg;
    const Selection& selection = m_parent.get_selection();
    const ModelObject* mo = m_c->selection_info()->model_object();
    const ModelInstance* mi = mo->instances[selection.get_instance_idx()];

    // Compute gravity direction accounting for build plate tilt
    const Vec3d up_dir      = build_plate_tilt_up_direction();
    const bool  has_tilt    = up_dir != Vec3d::UnitZ();
    const Vec3d gravity_dir = -up_dir;

    int mesh_id = -1;
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;

        ++mesh_id;

        const Transform3d trafo_matrix = mi->get_matrix_no_offset() * mv->get_matrix_no_offset();
        Vec3f down  = (trafo_matrix.inverse() * gravity_dir).cast<float>().normalized();
        float dot_limit;
        if (!has_tilt) {
            // Exact upstream computation: threshold derived from a tilted limit
            // vector transformed into mesh space, so non-uniform/mirror/shear
            // transforms behave identically to upstream.
            Vec3f limit = (trafo_matrix.inverse() * Vec3d(std::sin(threshold), 0, -std::cos(threshold))).cast<float>().normalized();
            dot_limit = limit.dot(down);
        } else {
            dot_limit = std::cos(threshold);
        }

        // Now calculate dot product of vert_direction and facets' normals.
        int idx = 0;
        const indexed_triangle_set &its = mv->mesh().its;
        for (const stl_triangle_vertex_indices &face : its.indices) {
            if (its_face_normal(its, face).dot(down) > dot_limit) {
                m_triangle_selectors[mesh_id]->set_facet(idx, block ? EnforcerBlockerType::BLOCKER : EnforcerBlockerType::ENFORCER);
                m_triangle_selectors.back()->request_update_render_data();
            }
            ++ idx;
        }
    }

    Plater::TakeSnapshot snapshot(wxGetApp().plater(), block ? "Block supports by angle"
                                                    : "Add supports by angle");
    update_model_object();
    m_parent.set_as_dirty();
}

void GLGizmoFdmSupports::ensure_paint_mesh_caches()
{
    const ModelObject *mo = m_c->selection_info()->model_object();
    if (!mo)
        return;

    size_t part_count = 0;
    for (const ModelVolume *mv : mo->volumes)
        if (mv->is_model_part())
            ++part_count;

    if (m_paint_mesh_caches.size() == part_count) {
        bool all_valid = true;
        size_t idx = 0;
        for (const ModelVolume *mv : mo->volumes) {
            if (!mv->is_model_part())
                continue;
            if (m_paint_mesh_caches[idx].its != &mv->mesh().its) {
                all_valid = false;
                break;
            }
            ++idx;
        }
        if (all_valid)
            return;
    }

    m_paint_mesh_caches.clear();
    m_paint_mesh_caches.resize(part_count);
    size_t idx = 0;
    for (const ModelVolume *mv : mo->volumes) {
        if (!mv->is_model_part())
            continue;
        m_paint_mesh_caches[idx].build(mv->mesh().its);
        ++idx;
    }
}

void GLGizmoFdmSupports::apply_batch_face_selection(bool flat_ceilings_only, bool block)
{
    ensure_paint_mesh_caches();
    const Selection &selection = m_parent.get_selection();
    const ModelObject *mo = m_c->selection_info()->model_object();
    if (!mo || mo->instances.empty())
        return;
    const ModelInstance *mi = mo->instances[selection.get_instance_idx()];
    const Vec3f up_dir = get_tilt_up_direction();
    const EnforcerBlockerType state = block ? EnforcerBlockerType::BLOCKER : EnforcerBlockerType::ENFORCER;

    int mesh_id = -1;
    bool any_changed = false;
    for (const ModelVolume *mv : mo->volumes) {
        if (!mv->is_model_part())
            continue;
        ++mesh_id;
        if (mesh_id >= int(m_paint_mesh_caches.size()) || mesh_id >= int(m_triangle_selectors.size()))
            continue;

        const Transform3d trafo_no_translate = mi->get_matrix_no_offset() * mv->get_matrix_no_offset();
        const std::vector<int> facets = flat_ceilings_only
            ? select_all_flat_ceilings(m_paint_mesh_caches[mesh_id], trafo_no_translate, up_dir, 5.0f)
            : select_all_underside_faces(m_paint_mesh_caches[mesh_id], trafo_no_translate, up_dir, m_face_overhang_angle_deg);

        if (!facets.empty()) {
            paint_face_patch_into_selector(*m_triangle_selectors[mesh_id], facets, state);
            m_triangle_selectors[mesh_id]->request_update_render_data(true);
            any_changed = true;
        }
    }

    if (any_changed) {
        const std::string snap_name = flat_ceilings_only
            ? (block ? "Block flat ceilings" : "Enforce flat ceilings")
            : (block ? "Block all undersides" : "Enforce all undersides");
        Plater::TakeSnapshot snapshot(wxGetApp().plater(), snap_name, UndoRedo::SnapshotType::GizmoAction);
        update_model_object();
        m_parent.set_as_dirty();
    }
}

void GLGizmoFdmSupports::clear_custom_tool_hover()
{
    m_edge_hover_pick    = {};
    m_edge_hover_mesh_id = -1;
    m_edge_hover_loop    = false;
}

bool GLGizmoFdmSupports::on_custom_tool_hover(
    const ProjectedMousePosition &hit,
    const Transform3d            &trafo_matrix,
    const Transform3d            &trafo_no_translate,
    bool                          alt_down)
{
    ensure_paint_mesh_caches();
    if (hit.mesh_idx < 0 || hit.mesh_idx >= int(m_paint_mesh_caches.size()) || hit.mesh_idx >= int(m_triangle_selectors.size()))
        return false;

    const Vec3f up_dir = get_tilt_up_direction();
    if (m_tool_type == ToolType::FACE_SELECT) {
        clear_custom_tool_hover();
        const std::vector<int> facets = select_face_patch(
            m_paint_mesh_caches[hit.mesh_idx],
            int(hit.facet_idx),
            trafo_no_translate,
            up_dir,
            m_face_coplanar_angle_deg,
            m_face_undersides_only,
            m_face_overhang_angle_deg);
        m_triangle_selectors[hit.mesh_idx]->seed_fill_select_facets(facets);
        return !facets.empty();
    }

    if (m_tool_type == ToolType::EDGE_SELECT) {
        m_triangle_selectors[hit.mesh_idx]->seed_fill_unselect_all_triangles();
        EdgeCornerPickParams params;
        params.mode                   = m_edge_corner_mode;
        params.search_radius_mm       = std::max(3.5f, 3.0f * std::max(m_edge_paint_width_mm, m_corner_paint_radius_mm));
        params.crease_angle_deg       = m_edge_crease_angle_deg;
        params.corner_break_angle_deg = m_edge_crease_angle_deg;
        params.chain_smooth_edges     = m_edge_chain_smooth;
        params.loop_select            = alt_down;
        params.overhang_edges_only    = m_edge_overhang_only;
        params.overhang_angle_deg     = m_face_overhang_angle_deg;

        m_edge_hover_pick    = pick_edge_or_corner(m_paint_mesh_caches[hit.mesh_idx], hit.mesh_hit, int(hit.facet_idx), trafo_matrix, up_dir, params);
        m_edge_hover_trafo   = trafo_matrix;
        m_edge_hover_mesh_id = hit.mesh_idx;
        m_edge_hover_loop    = alt_down;
        return m_edge_hover_pick.valid();
    }

    return false;
}

bool GLGizmoFdmSupports::on_custom_tool_click(
    const ProjectedMousePosition &hit,
    const Transform3d            &trafo_matrix,
    const Transform3d            &trafo_no_translate,
    EnforcerBlockerType           new_state,
    bool                          alt_down)
{
    ensure_paint_mesh_caches();
    if (hit.mesh_idx < 0 || hit.mesh_idx >= int(m_paint_mesh_caches.size()) || hit.mesh_idx >= int(m_triangle_selectors.size()))
        return false;

    const Vec3f up_dir = get_tilt_up_direction();
    if (m_tool_type == ToolType::FACE_SELECT) {
        const std::vector<int> facets = select_face_patch(
            m_paint_mesh_caches[hit.mesh_idx],
            int(hit.facet_idx),
            trafo_no_translate,
            up_dir,
            m_face_coplanar_angle_deg,
            m_face_undersides_only,
            m_face_overhang_angle_deg);
        if (facets.empty())
            return false;
        paint_face_patch_into_selector(*m_triangle_selectors[hit.mesh_idx], facets, new_state);
        m_triangle_selectors[hit.mesh_idx]->seed_fill_select_facets(facets);
        return true;
    }

    if (m_tool_type == ToolType::EDGE_SELECT) {
        EdgeCornerPickParams params;
        params.mode                   = m_edge_corner_mode;
        params.search_radius_mm       = std::max(3.5f, 3.0f * std::max(m_edge_paint_width_mm, m_corner_paint_radius_mm));
        params.crease_angle_deg       = m_edge_crease_angle_deg;
        params.corner_break_angle_deg = m_edge_crease_angle_deg;
        params.chain_smooth_edges     = m_edge_chain_smooth;
        params.loop_select            = alt_down;
        params.overhang_edges_only    = m_edge_overhang_only;
        params.overhang_angle_deg     = m_face_overhang_angle_deg;

        const EdgeCornerPickResult pick = pick_edge_or_corner(
            m_paint_mesh_caches[hit.mesh_idx], hit.mesh_hit, int(hit.facet_idx), trafo_matrix, up_dir, params);
        if (!pick.valid())
            return false;

        const TriangleSelector::ClippingPlane clp = this->get_clipping_plane_in_volume_coordinates(trafo_matrix);
        const float ovh_limit = m_paint_on_overhangs_only ? get_highlight_angle_limit_deg() : 0.0f;

        if (pick.kind == EdgeCornerPickResult::Kind::Corner) {
            paint_corner_into_selector(
                *m_triangle_selectors[hit.mesh_idx],
                m_paint_mesh_caches[hit.mesh_idx],
                pick,
                new_state,
                trafo_matrix,
                trafo_no_translate,
                clp,
                m_corner_paint_radius_mm,
                m_paint_on_overhangs_only,
                ovh_limit,
                up_dir);
        } else {
            paint_edge_chain_into_selector(
                *m_triangle_selectors[hit.mesh_idx],
                m_paint_mesh_caches[hit.mesh_idx],
                pick,
                new_state,
                trafo_matrix,
                trafo_no_translate,
                clp,
                m_edge_paint_width_mm,
                m_paint_on_overhangs_only,
                ovh_limit,
                up_dir);
        }

        m_edge_hover_pick    = pick;
        m_edge_hover_trafo   = trafo_matrix;
        m_edge_hover_mesh_id = hit.mesh_idx;
        m_edge_hover_loop    = alt_down;
        return true;
    }

    return false;
}

bool GLGizmoFdmSupports::on_custom_tool_wheel(bool wheel_down)
{
    if (m_tool_type == ToolType::FACE_SELECT) {
        m_face_coplanar_angle_deg = std::clamp(m_face_coplanar_angle_deg + (wheel_down ? -1.0f : 1.0f), 0.0f, 90.0f);
        return true;
    }
    if (m_tool_type == ToolType::EDGE_SELECT) {
        if (m_edge_corner_mode == EdgeCornerMode::CornersOnly)
            m_corner_paint_radius_mm = std::clamp(m_corner_paint_radius_mm + (wheel_down ? -0.2f : 0.2f), 0.3f, 10.0f);
        else
            m_edge_paint_width_mm = std::clamp(m_edge_paint_width_mm + (wheel_down ? -0.2f : 0.2f), 0.2f, 10.0f);
        return true;
    }
    return false;
}

void GLGizmoFdmSupports::render_edge_corner_hover_preview()
{
    if (m_tool_type != ToolType::EDGE_SELECT || !m_edge_hover_pick.valid())
        return;

    const Camera &camera = wxGetApp().plater()->get_camera();
    const Transform3d &view_mat = camera.get_view_matrix();
    const Transform3d &proj_mat = camera.get_projection_matrix();

    const ColorRGBA glow_color = m_edge_hover_loop
        ? ColorRGBA(1.0f, 0.72f, 0.12f, 0.95f)  // amber for Alt full-loop hover
        : ColorRGBA(0.0f, 0.92f, 0.85f, 0.95f); // cyan for normal edge/corner hover

    glsafe(::glDisable(GL_DEPTH_TEST));

    if (m_edge_hover_pick.kind == EdgeCornerPickResult::Kind::Corner) {
        if (GLShaderProgram *shader = wxGetApp().get_shader("gouraud_light")) {
            const Vec3d world_pos = m_edge_hover_trafo * m_edge_hover_pick.corner_pos.cast<double>();
            GLModel sphere;
            sphere.init_from(smooth_sphere(16, m_corner_paint_radius_mm));
            sphere.set_color(ColorRGBA(glow_color.r(), glow_color.g(), glow_color.b(), 0.45f));

            const Transform3d model_mat = Geometry::translation_transform(world_pos);
            const Transform3d mv = view_mat * model_mat;
            shader->start_using();
            shader->set_uniform("view_model_matrix", mv);
            shader->set_uniform("projection_matrix", proj_mat);
            const Matrix3d view_normal_matrix = mv.matrix().block(0, 0, 3, 3).inverse().transpose();
            shader->set_uniform("view_normal_matrix", view_normal_matrix);
            sphere.render();
            shader->stop_using();
        }
    } else if (m_edge_hover_pick.preview_polyline.size() >= 2) {
        if (GLShaderProgram *shader = wxGetApp().get_shader("flat")) {
            GLModel::Geometry line_geom;
            line_geom.format = { GLModel::Geometry::EPrimitiveType::Lines, GLModel::Geometry::EVertexLayout::P3 };
            line_geom.color  = glow_color;

            const size_t n = m_edge_hover_pick.preview_polyline.size();
            line_geom.reserve_vertices(n);
            line_geom.reserve_indices((n - 1) * 2);
            for (size_t i = 0; i < n; ++i) {
                const Vec3f wp = (m_edge_hover_trafo * m_edge_hover_pick.preview_polyline[i].cast<double>()).cast<float>();
                line_geom.add_vertex(wp);
            }
            for (size_t i = 0; i + 1 < n; ++i)
                line_geom.add_line(uint32_t(i), uint32_t(i + 1));

            GLModel line_model;
            line_model.init_from(std::move(line_geom));

            shader->start_using();
            shader->set_uniform("view_model_matrix", view_mat);
            shader->set_uniform("projection_matrix", proj_mat);
            glsafe(::glLineWidth(3.5f));
            line_model.render();
            glsafe(::glLineWidth(1.0f));
            shader->stop_using();
        }
    }

    glsafe(::glEnable(GL_DEPTH_TEST));
}

//BBS: remove const
void GLGizmoFdmSupports::update_model_object()
{
    bool updated = false;
    ModelObject* mo = m_c->selection_info()->model_object();
    int idx = -1;
    for (ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;
        ++idx;
        updated |= mv->supported_facets.set(*m_triangle_selectors[idx].get());
    }

    if (updated) {
        const ModelObjectPtrs& mos = wxGetApp().model().objects;
        wxGetApp().obj_list()->update_info_items(std::find(mos.begin(), mos.end(), mo) - mos.begin());

        m_parent.post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
        if (Plater *plater = wxGetApp().plater()) {
            if (LivePreviewService *lp = plater->live_preview())
                lp->on_model_changed(to_tier_mask(LivePreviewTier::Supports));
        }
    }

    //BBS: invalid volume_support status
    invalid_support_volumes(true);
}

//BBS
void GLGizmoFdmSupports::update_from_model_object(bool first_update)
{
    wxBusyCursor wait;

    const ModelObject* mo = m_c->selection_info()->model_object();
    m_triangle_selectors.clear();
    m_paint_mesh_caches.clear();
    clear_custom_tool_hover();
    //BBS: add timestamp logic
    m_volume_timestamps.clear();

    int volume_id = -1;
    std::vector<ColorRGBA> ebt_colors;
    ebt_colors.push_back(GLVolume::NEUTRAL_COLOR);
    ebt_colors.push_back(TriangleSelectorGUI::enforcers_color);
    ebt_colors.push_back(TriangleSelectorGUI::blockers_color);
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;

        ++volume_id;

        // This mesh does not account for the possible Z up SLA offset.
        const TriangleMesh* mesh = &mv->mesh();
        m_triangle_selectors.emplace_back(std::make_unique<TriangleSelectorPatch>(*mesh, ebt_colors));
        // Reset of TriangleSelector is done inside TriangleSelectorGUI's constructor, so we don't need it to perform it again in deserialize().
        // The colour table has NONE/ENFORCER/BLOCKER only: a higher state in the file is reset to NONE.
        m_triangle_selectors.back()->deserialize(mv->supported_facets.get_data(), false, EnforcerBlockerType::BLOCKER);
        m_triangle_selectors.back()->request_update_render_data();

        //BBS: add timestamp logic
        m_volume_timestamps.emplace_back(mv->supported_facets.timestamp());
    }

    //BBS: invalid volume_support status
    invalid_support_volumes(true);
}

PainterGizmoType GLGizmoFdmSupports::get_painter_type() const
{
    return PainterGizmoType::FDM_SUPPORTS;
}

wxString GLGizmoFdmSupports::handle_snapshot_action_name(bool shift_down, GLGizmoPainterBase::Button button_down) const
{
    // BBS remove _L()
    wxString action_name;
    if (shift_down)
        action_name = ("Unselect all");
    else {
        if (button_down == Button::Left)
            action_name = ("Enforce supports");
        else
            action_name = ("Block supports");
    }
    return action_name;
}

//BBS
void GLGizmoFdmSupports::init_print_instance()
{
    const PrintObject* print_object = NULL;
    PrintInstance print_instance = { 0 };
    const Print *print = m_parent.fff_print();

    if (!m_c->selection_info() || (m_print_instance.print_object))
    {
        //no selection or already got a print instance before
        return;
    }
    const ModelObject* model_object = m_c->selection_info()->model_object();
    int instance_index = m_c->selection_info()->get_active_instance();
    const ModelInstance* model_instance = model_object->instances[instance_index];

    //check the print
    if (!print)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",print invalid\n";
        return;
    }

    for (const PrintObject* object : print->objects())
    {
        if (object->model_object()->id() == model_object->id())
        {
            BOOST_LOG_TRIVIAL(trace) << __FUNCTION__ << ",found a PrintObject, id is" << model_object->id().id;
            print_object = object;
            break;
        }
    }

    //check the pring object
    if (!print_object)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",can not find a PrintObject\n";
        return;
    }

    //find the print instance
    for (const PrintInstance &instance : print_object->instances())
    {
        if (instance.model_instance->id() == model_instance->id())
        {
            BOOST_LOG_TRIVIAL(trace) << __FUNCTION__ << ",found a PrintInstance, id is" << model_instance->id().id;
            m_print_instance = instance;
            break;
        }
    }

    //check the pring object
    if (!m_print_instance.print_object)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",can not find a PrintInstance\n";
        return;
    }

    const PrintObjectConfig& config = m_print_instance.print_object->config();
    m_angle_threshold_deg = config.support_angle;
    m_is_tree_support = config.enable_support.value && is_tree(config.support_type.value);
    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",get support_angle "<< m_angle_threshold_deg<<", is_tree "<<m_is_tree_support;

    return;
}

void GLGizmoFdmSupports::invalid_support_volumes(bool invalid_step)
{
    std::unique_lock<std::mutex> lck(m_mutex);
    m_volume_valid = false;

    if ((invalid_step) && (m_edit_state == state_generating)) {
        m_cancel = true;
        std::lock_guard<std::mutex> scratch_lck(m_scratch_mutex);
        if (m_active_scratch_print != nullptr) {
            BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << " cancel scratch live support preview";
            m_active_scratch_print->cancel();
        }
    }
    m_edit_state = state_idle;
    lck.unlock();

    return;
}

bool GLGizmoFdmSupports::need_regenerate_support_volumes()
{
    if (!m_support_volume)
        return true;

    const ModelObject* mo = m_c->selection_info()->model_object();

    if (m_object_id != m_print_instance.print_object->id().id)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",object_id changed from " << m_object_id << " to " << m_print_instance.print_object->id().id << ", need to regenerate";
        return true;
    }

    int volume_id = -1;
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;

        ++volume_id;
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",volume_id "<<volume_id<<", record_timestamp "<< m_volume_timestamps[volume_id]
                <<", current_timestamp "<<mv->supported_facets.timestamp();
        if (m_volume_timestamps[volume_id] != mv->supported_facets.timestamp())
        {
            return true;
        }
    }

    return false;
}

void GLGizmoFdmSupports::update_support_volumes()
{
    //PrintInstance m_print_instance = get_current_print_instance();

    if ((!m_print_instance.print_object))
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",invalid param, m_volume_ready="<< m_volume_ready;
        return;
    }

    if (m_volume_valid || !need_regenerate_support_volumes())
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",no need to regenerate support volume, return directly";

        std::unique_lock<std::mutex> lck(m_mutex);
        m_volume_ready = true;
        m_volume_valid = true;
        m_edit_state = state_ready;
        lck.unlock();
        return;
    }

    //generate_support_preview in async mode
    std::unique_lock<std::mutex> lck(m_mutex);
    m_volume_ready = false;
    //destroy previous support volume
    if (m_support_volume)
    {
        delete m_support_volume;
        m_support_volume = NULL;
    }
    lck.unlock();

    if (m_thread.joinable()) {
        //join the thread in ui thread
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "try to join thread for 100 ms";
        auto ret = m_thread.try_join_for(boost::chrono::milliseconds(100));
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "join thread returns "<<ret;
    }
    m_cancel = false;
    m_thread = create_thread([this]{this->run_thread();});
    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",created thread to generate support volumes";
    return;
}

void GLGizmoFdmSupports::run_thread()
{
    try {
        // S6: Route FDM support gizmo preview through isolated scratch Tier 1 builder —
        // NEVER calls print->restart() or mutates Plater's real Print state!
        const ModelObject *mo = m_c->selection_info()->model_object();
        if (!mo || wxGetApp().preset_bundle == nullptr)
            goto _finished;

        const DynamicPrintConfig cfg_copy = wxGetApp().preset_bundle->full_config();
        Model                    single_model;
        ModelObject             *mo_copy = single_model.add_object(*mo);
        if (!mo_copy)
            goto _finished;

        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ", before isolated scratch support preview";
        indexed_triangle_set preview_its = LivePreviewService::build_support_preview_mesh_for_object(
            *mo_copy,
            cfg_copy,
            [this]() { return m_cancel; },
            &m_active_scratch_print,
            &m_scratch_mutex);
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ", after isolated scratch support preview";

        if (m_cancel)
        {
            BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ", cancelled";
            goto _finished;
        }

        auto record_timestamp = [this]()
        {
            const ModelObject* cur_mo = m_c->selection_info()->model_object();
            if (!cur_mo)
                return;

            int volume_id = -1;
            for (const ModelVolume* mv : cur_mo->volumes) {
                if (!mv->is_model_part())
                    continue;

                ++volume_id;
                m_volume_timestamps[volume_id] = mv->supported_facets.timestamp();
            }
        };

        if (preview_its.indices.empty())
        {
            BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ", no support geometry found";
            record_timestamp();
            goto _finished;
        }

        std::unique_ptr<GLVolume> new_vol = std::make_unique<GLVolume>(0.f, 0.7f, 0.f, 0.7f);
        new_vol->is_preview_overlay = true;
        new_vol->force_native_color = true;
        new_vol->set_render_color({ 0.f, 0.7f, 0.f, 0.7f });
        new_vol->model.init_from(preview_its);

        {
            std::unique_lock<std::mutex> lck(m_mutex);
            if (m_support_volume)
                delete m_support_volume;
            m_support_volume = new_vol.release();
        }

        record_timestamp();
    }
    catch (...) {
        BOOST_LOG_TRIVIAL(error) << __FUNCTION__ << ", exception caught in isolated support preview";
    }

_finished:
    std::unique_lock<std::mutex> lck(m_mutex);
    if (m_edit_state == state_generating)
        m_edit_state = state_ready;

    lck.unlock();
    m_parent.set_as_dirty();
    m_parent.post_event(SimpleEvent(wxEVT_PAINT));
    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ", finished all";
    return;
}

void GLGizmoFdmSupports::generate_support_volume()
{
    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",before finalize_geometry";

    std::unique_lock<std::mutex> lck(m_mutex);
    m_volume_ready = true;
    m_volume_valid = true;
    m_object_id = m_print_instance.print_object->id().id;
    lck.unlock();

    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",finished finalize_geometry";
}

} // namespace Slic3r::GUI
