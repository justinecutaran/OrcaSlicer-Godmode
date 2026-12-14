#include "GLGizmoVerticalSupport.hpp"

#include "libslic3r/AABBMesh.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "slic3r/GUI/Camera.hpp"
#include "slic3r/GUI/CameraUtils.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/Gizmos/GLGizmoUtils.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/LivePreview.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Selection.hpp"
#include "slic3r/GUI/Shortcuts.hpp"
#include "slic3r/GUI/Tab.hpp"
#include "slic3r/GUI/format.hpp"

#include <glad/gl.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Slic3r::GUI {

namespace {

constexpr float WALL_NORMAL_Z_MAX      = 0.92f;
constexpr float MIN_DRAG_VERTICAL_MM   = 1.0f;
constexpr float MIN_LINE_SPAN_MM       = 1.0f;
constexpr float HANDLE_HIT_RADIUS_PX   = 13.0f;
constexpr float STEM_HIT_RADIUS_PX     = 10.0f;

const ColorRGBA COLOR_FIN_DEFAULT  { 0.00f, 0.59f, 0.53f, 0.52f };
const ColorRGBA COLOR_FIN_SELECTED { 0.10f, 0.85f, 0.72f, 0.68f };
const ColorRGBA COLOR_FIN_HOVER    { 0.18f, 0.78f, 0.95f, 0.48f };
const ColorRGBA COLOR_FIN_GHOST    { 0.00f, 0.80f, 0.70f, 0.36f };

const ColorRGBA COLOR_STEM_DEFAULT  { 0.05f, 0.82f, 0.74f, 0.95f };
const ColorRGBA COLOR_STEM_SELECTED { 1.00f, 0.82f, 0.18f, 1.00f };
const ColorRGBA COLOR_STEM_GHOST    { 0.35f, 0.95f, 0.88f, 0.85f };

const ColorRGBA COLOR_HANDLE_DEFAULT   { 0.95f, 0.95f, 0.95f, 0.95f };
const ColorRGBA COLOR_HANDLE_HIGHLIGHT { 1.00f, 0.55f, 0.10f, 1.00f };

Vec2d project_world_to_screen(const Vec3d &world_pt, const Camera &camera, bool &in_front)
{
    const auto &vp = camera.get_viewport();
    const Eigen::Matrix4d mvp = camera.get_projection_matrix().matrix() * camera.get_view_matrix().matrix();
    const Eigen::Vector4d clip = mvp * Eigen::Vector4d(world_pt.x(), world_pt.y(), world_pt.z(), 1.0);
    if (clip.w() <= 1e-6) {
        in_front = false;
        return Vec2d(-1e6, -1e6);
    }
    in_front = true;
    const double ndc_x = clip.x() / clip.w();
    const double ndc_y = clip.y() / clip.w();
    const double sx = double(vp[0]) + (ndc_x * 0.5 + 0.5) * double(vp[2]);
    const double sy = double(vp[1]) + (0.5 - ndc_y * 0.5) * double(vp[3]);
    return Vec2d(sx, sy);
}

double point_to_segment_dist_2d(const Vec2d &p, const Vec2d &a, const Vec2d &b)
{
    const Vec2d ab = b - a;
    const double len_sq = ab.squaredNorm();
    if (len_sq < 1e-9)
        return (p - a).norm();
    const double t = std::clamp((p - a).dot(ab) / len_sq, 0.0, 1.0);
    return (p - (a + ab * t)).norm();
}

void append_quad(GLModel::Geometry &geom, const Vec3f &p0, const Vec3f &p1, const Vec3f &p2, const Vec3f &p3)
{
    const Vec3f n = (p1 - p0).cross(p2 - p0).normalized();
    const unsigned int base = static_cast<unsigned int>(geom.vertices_count());
    geom.add_vertex(p0, n);
    geom.add_vertex(p1, n);
    geom.add_vertex(p2, n);
    geom.add_vertex(p3, n);
    geom.add_triangle(base, base + 1, base + 2);
    geom.add_triangle(base, base + 2, base + 3);
}

Eigen::Matrix3d normal_matrix_for(const Transform3d &trsf)
{
    const Eigen::Matrix3d lin = trsf.linear();
    return (std::abs(lin.determinant()) > 1e-12) ? lin.inverse().transpose() : lin;
}

VerticalButtressLine make_line_from_world(
    const Vec3d       &anchor_world,
    const Vec2d       &out_xy_world,
    float              z_bot,
    float              z_top,
    const Transform3d &instance_mat,
    float              base_width_override = 0.f)
{
    const Transform3d inv_inst = instance_mat.inverse();
    const Vec3f anchor_local   = (inv_inst * anchor_world).cast<float>();
    // Inverse of normal transform (M^-1)^T is M^T so norm_mat * n_local recovers out_xy_world cleanly
    // under arbitrary 3D rotations, mirrors, and anisotropic scaling.
    const Vec3f n_local = (instance_mat.linear().transpose() * Vec3d(out_xy_world.x(), out_xy_world.y(), 0.0)).cast<float>();
    return VerticalButtressLine(anchor_local, n_local, z_bot, z_top, base_width_override);
}

bool line_to_world(
    const VerticalButtressLine &line,
    const Transform3d          &instance_mat,
    Vec3d                      &out_anchor_world,
    Vec2d                      &out_xy_world)
{
    out_anchor_world = instance_mat * line.anchor_pos.cast<double>();
    const Vec3d n3   = normal_matrix_for(instance_mat) * line.outward_normal_3d().cast<double>();
    const double n3_len = n3.norm();
    out_xy_world     = Vec2d(n3.x(), n3.y());
    const double n2_len = out_xy_world.norm();
    if (n3_len > EPSILON && n2_len / n3_len < 0.1)
        return false;
    if (n2_len <= EPSILON)
        return false;
    out_xy_world /= n2_len;
    return true;
}

bool compute_safe_z_span(
    float  z_click,
    float  z_bot_raw,
    float  height_world,
    bool   auto_height_ratio,
    float  height_ratio_pct,
    float &out_z_bot,
    float &out_z_top)
{
    if (height_world < MIN_LINE_SPAN_MM)
        return false;
    const float max_bot = std::max(0.f, height_world - MIN_LINE_SPAN_MM);
    out_z_bot = std::clamp(z_bot_raw, 0.f, max_bot);
    const float lo = out_z_bot + MIN_LINE_SPAN_MM;
    const float hi = std::max(lo, height_world);
    const float target_top = auto_height_ratio ? (height_world * (height_ratio_pct * 0.01f)) : z_click;
    out_z_top = std::clamp(target_top, lo, hi);
    return true;
}

} // namespace

GLGizmoVerticalSupport::GLGizmoVerticalSupport(GLCanvas3D &parent, const std::string &icon_filename, unsigned int sprite_id)
    : GLGizmoBase(parent, icon_filename, sprite_id)
{
    m_stem_cylinder.init_from(smooth_cylinder(16, 1.0f, 1.0f));
    m_handle_sphere.init_from(smooth_sphere(16, 1.0f));
}

bool GLGizmoVerticalSupport::on_init()
{
    m_shortcut = Shortcut::GizmoVerticalSupport;
    m_shortcuts = {
        { _L("Left-click on wall"),         _L("Place vertical support") },
        { _L("Left-drag vertically"),       _L("Place with custom Z span") },
        { _L("Drag top/bottom handles"),    _L("Adjust Z top / Z bottom") },
        { _L("Drag stem"),                  _L("Slide along wall perimeter") },
        { _L("Right-click / Delete"),       _L("Remove vertical support") },
    };
    return true;
}

std::string GLGizmoVerticalSupport::on_get_name() const
{
    if (!on_is_activable() && m_state == EState::Off)
        return _u8L("Vertical support") + ":\n" + _u8L("Please select single object.");
    return _u8L("Vertical support");
}

bool GLGizmoVerticalSupport::on_is_activable() const
{
    const Selection &selection = m_parent.get_selection();
    return selection.is_single_full_instance();
}

CommonGizmosDataID GLGizmoVerticalSupport::on_get_requirements() const
{
    return CommonGizmosDataID(
        int(CommonGizmosDataID::SelectionInfo) |
        int(CommonGizmosDataID::InstancesHider) |
        int(CommonGizmosDataID::Raycaster) |
        int(CommonGizmosDataID::ObjectClipper));
}

void GLGizmoVerticalSupport::data_changed(bool /*is_serializing*/)
{
    if (!m_c || !m_c->selection_info())
        return;

    ModelObject *mo = m_c->selection_info()->model_object();
    if (mo) {
        reset_mesh_raycasters();
        register_mesh_raycasters();
        if (m_state == On) {
            reload_from_model_object();
            m_old_mo_id = mo->id();
        }
    }
}

void GLGizmoVerticalSupport::on_set_state()
{
    if (m_state == m_old_state)
        return;

    if (m_state == On && m_old_state != On) {
        wxGetApp().plater()->enter_gizmos_stack();
        reset_mesh_raycasters();
        register_mesh_raycasters();
        reload_from_model_object();
        m_drag_mode = DragMode::None;
        m_hover_preview.reset();
        m_hover_target = {};
    } else if (m_state == Off && m_old_state != Off) {
        m_drag_mode = DragMode::None;
        m_hover_preview.reset();
        m_hover_target = {};
        update_model_object();
        wxGetApp().plater()->leave_gizmos_stack();
        notify_buttress_ui_changed();
    }
    m_old_state = m_state;
}

void GLGizmoVerticalSupport::on_load(cereal::BinaryInputArchive &ar)
{
    ar(m_lines, m_selected_idx, m_mirror_opposing, m_auto_height_ratio);
    if (m_selected_idx >= int(m_lines.size()))
        m_selected_idx = -1;
}

void GLGizmoVerticalSupport::on_save(cereal::BinaryOutputArchive &ar) const
{
    ar(m_lines, m_selected_idx, m_mirror_opposing, m_auto_height_ratio);
}

void GLGizmoVerticalSupport::register_mesh_raycasters()
{
    const Selection &selection = m_parent.get_selection();
    const Selection::IndicesList &idxs = selection.get_volume_idxs();
    for (unsigned int idx : idxs) {
        GLVolume *v = const_cast<GLVolume *>(selection.get_volume(idx));
        if (!v || v->is_modifier || !v->mesh_raycaster)
            continue;
        const ModelVolume *mv = get_model_volume(*v, wxGetApp().model());
        if (!mv || !mv->is_model_part())
            continue;
        const Geometry::Transformation world_tran = v->get_instance_transformation() * v->get_volume_transformation();
        auto it = m_mesh_raycaster_map.find(v);
        if (it != m_mesh_raycaster_map.end())
            it->second->set_transform(world_tran.get_matrix());
        else
            m_mesh_raycaster_map[v] = std::make_shared<PickRaycaster>(-1, *v->mesh_raycaster, world_tran.get_matrix());
    }
}

void GLGizmoVerticalSupport::reset_mesh_raycasters()
{
    m_mesh_raycaster_map.clear();
}

void GLGizmoVerticalSupport::reload_from_model_object()
{
    ModelObject *mo = m_c && m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    if (!mo) {
        m_lines.clear();
        m_selected_idx = -1;
        return;
    }
    m_lines = mo->buttress_lines;
    if (m_selected_idx >= int(m_lines.size()))
        m_selected_idx = -1;
}

void GLGizmoVerticalSupport::update_model_object()
{
    ModelObject *mo = m_c && m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    if (mo) {
        mo->buttress_lines = m_lines;
        wxGetApp().plater()->set_plater_dirty(true);
    }
    m_parent.post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
}

void GLGizmoVerticalSupport::commit_to_model_object(const std::string &snapshot_name)
{
    Plater *plater = wxGetApp().plater();
    ModelObject *mo = m_c && m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    if (plater && mo) {
        Plater::TakeSnapshot snapshot(plater, snapshot_name);
        mo->buttress_lines = m_lines;
        plater->set_plater_dirty(true);
    }
    m_parent.post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
    notify_buttress_ui_changed();
    m_parent.set_as_dirty();
}

void GLGizmoVerticalSupport::notify_buttress_ui_changed()
{
    if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_PRINT))
        tab->update_changed_ui();
    if (Plater *plater = wxGetApp().plater()) {
        plater->update_ui_from_settings();
        if (LivePreviewService *lp = plater->live_preview())
            lp->on_model_changed(to_tier_mask(LivePreviewTier::Supports));
    }
}

GLGizmoVerticalSupport::ResolvedButtressPreviewParams GLGizmoVerticalSupport::read_preview_params(const ModelObject *mo) const
{
    ResolvedButtressPreviewParams p;
    const DynamicPrintConfig &glb = wxGetApp().preset_bundle->prints.get_edited_preset().config;
    const DynamicPrintConfig *obj = mo ? &mo->config.get() : nullptr;

    auto read_float = [&](const char *key, float fallback) -> float {
        if (obj && obj->has(key)) {
            if (const auto *opt = obj->option<ConfigOptionFloat>(key))
                return float(opt->value);
            if (const auto *opt = obj->option<ConfigOptionPercent>(key))
                return float(opt->value);
        }
        if (const auto *opt = glb.option<ConfigOptionFloat>(key))
            return float(opt->value);
        if (const auto *opt = glb.option<ConfigOptionPercent>(key))
            return float(opt->value);
        return fallback;
    };
    auto read_int = [&](const char *key, int fallback) -> int {
        if (obj && obj->has(key)) {
            if (const auto *opt = obj->option<ConfigOptionInt>(key))
                return opt->value;
        }
        if (const auto *opt = glb.option<ConfigOptionInt>(key))
            return opt->value;
        return fallback;
    };
    auto read_bool = [&](const char *key, bool fallback) -> bool {
        if (obj && obj->has(key)) {
            if (const auto *opt = obj->option<ConfigOptionBool>(key))
                return opt->value;
        }
        if (const auto *opt = glb.option<ConfigOptionBool>(key))
            return opt->value;
        return fallback;
    };

    p.base_width        = std::clamp(read_float("support_stability_buttress_width", 8.f), 0.4f, 200.f);
    p.top_width         = std::clamp(read_float("support_stability_top_width", 0.f), 0.f, 100.f);
    p.extend            = std::clamp(read_float("support_stability_extend", 0.f), 0.f, 50.f);
    p.thickness         = std::clamp(read_float("support_stability_thickness", 1.6f), 0.4f, 30.f);
    const float st      = std::clamp(read_float("support_stability_standoff", 0.f), 0.f, 20.f);
    p.standoff          = (st > float(EPSILON)) ? st : std::max(0.f, read_float("support_object_xy_distance", 0.35f));
    p.min_reach         = std::clamp(read_float("support_stability_min_reach", 1.2f), 0.4f, 20.f);
    p.base_boost_ratio  = std::clamp(read_float("support_stability_base_boost", 35.f), 0.f, 200.f) * 0.01f;
    p.base_boost_height = std::clamp(read_float("support_stability_base_boost_height", 15.f), 0.f, 50.f) * 0.01f;
    p.height_ratio_pct  = std::clamp(read_float("support_stability_height_ratio", 60.f), 5.f, 100.f);
    p.connector_lines   = std::clamp(read_int("support_stability_connector_lines", 1), 0, 3);
    p.connector_spacing = std::clamp(read_float("support_stability_connector_spacing", 1.5f), 0.2f, 20.f);
    const float cw      = std::clamp(read_float("support_stability_connector_width", 0.f), 0.f, 10.f);
    p.connector_width   = (cw > float(EPSILON)) ? cw : 0.42f;
    p.build_plate_only  = read_bool("support_on_build_plate_only", false);

    if (obj && obj->has("support_stability_taper"))
        p.taper = obj->opt_enum<SupportStabilityTaper>("support_stability_taper");
    else if (glb.has("support_stability_taper"))
        p.taper = glb.opt_enum<SupportStabilityTaper>("support_stability_taper");

    return p;
}

bool GLGizmoVerticalSupport::get_instance_z_bounds(const ModelObject *mo, size_t instance_idx, float &z_min_world, float &height_world) const
{
    if (!mo || instance_idx >= mo->instances.size())
        return false;
    const BoundingBoxf3 bb = mo->instance_bounding_box(instance_idx);
    if (!bb.defined)
        return false;
    z_min_world  = float(bb.min.z());
    height_world = float(bb.size().z());
    return height_world > float(EPSILON);
}

bool GLGizmoVerticalSupport::unproject_on_mesh_world(const Vec2d &mouse_pos, Vec3f &out_world_pos, Vec3f &out_world_normal) const
{
    const Plater *plater = wxGetApp().plater();
    if (!plater)
        return false;

    const Camera        &camera   = plater->get_camera();
    const double         clp_dist = m_c && m_c->object_clipper() ? m_c->object_clipper()->get_position() : 0.0;
    const ClippingPlane *clp      = (clp_dist != 0.0 && m_c && m_c->object_clipper()) ? m_c->object_clipper()->get_clipping_plane() : nullptr;

    bool   found = false;
    double best_dist = std::numeric_limits<double>::max();

    for (const auto &[vol, pick_rc] : m_mesh_raycaster_map) {
        if (!vol || !pick_rc || !pick_rc->get_raycaster())
            continue;
        const Transform3d &world_tran = pick_rc->get_transform();
        Vec3f hit_mesh = Vec3f::Zero();
        Vec3f norm_mesh = Vec3f::Zero();
        if (pick_rc->get_raycaster()->unproject_on_mesh(mouse_pos, world_tran, camera, hit_mesh, norm_mesh, clp)) {
            const Vec3d hit_world = world_tran * hit_mesh.cast<double>();
            const double dist = (camera.get_position() - hit_world).norm();
            if (dist < best_dist) {
                best_dist = dist;
                found = true;
                out_world_pos = hit_world.cast<float>();
                const Vec3d n3 = normal_matrix_for(world_tran) * norm_mesh.cast<double>();
                out_world_normal = n3.normalized().cast<float>();
            }
        }
    }
    return found;
}

std::optional<VerticalButtressLine> GLGizmoVerticalSupport::find_opposing_line(
    const VerticalButtressLine &src,
    const Transform3d          &instance_mat,
    float                       z_min_world) const
{
    Vec3d anchor_world;
    Vec2d out_xy_world;
    if (!line_to_world(src, instance_mat, anchor_world, out_xy_world))
        return std::nullopt;

    const double z_mid_world = double(z_min_world) + 0.5 * double(src.z_bottom + src.z_top);
    const Vec3d  ray_dir_world(out_xy_world.x(), out_xy_world.y(), 0.0);
    // Start far outside on the opposite side and shoot back along +out_xy_world to find the opposing exterior wall.
    const Vec3d  ray_origin_world(
        anchor_world.x() - ray_dir_world.x() * 1000.0,
        anchor_world.y() - ray_dir_world.y() * 1000.0,
        z_mid_world);

    bool   found = false;
    double best_dist = std::numeric_limits<double>::max();
    Vec3d  best_hit_world = Vec3d::Zero();
    Vec2d  best_norm_xy = -out_xy_world;

    for (const auto &[vol, pick_rc] : m_mesh_raycaster_map) {
        if (!vol || !pick_rc || !pick_rc->get_raycaster())
            continue;
        const Transform3d &world_tran = pick_rc->get_transform();
        const Transform3d  inv_world  = world_tran.inverse();
        const Vec3d origin_mesh = inv_world * ray_origin_world;
        const Vec3d dir_mesh    = (inv_world.linear() * ray_dir_world).normalized();

        const auto hits = pick_rc->get_raycaster()->get_aabb_mesh().query_ray_hits(origin_mesh, dir_mesh);
        for (const auto &h : hits) {
            if (!h.is_hit())
                continue;
            const Vec3d hit_world = world_tran * h.position();
            // Reject hits that are essentially the original anchor wall itself.
            if ((Vec2d(hit_world.x(), hit_world.y()) - Vec2d(anchor_world.x(), anchor_world.y())).norm() < 0.5)
                continue;
            const double d = (hit_world - ray_origin_world).dot(ray_dir_world);
            if (d >= 0.0 && d < best_dist) {
                best_dist = d;
                found = true;
                best_hit_world = hit_world;
                const Vec3d n3 = (normal_matrix_for(world_tran) * h.normal()).normalized();
                const Vec2d n2(n3.x(), n3.y());
                best_norm_xy = (n2.norm() > 0.1) ? n2.normalized() : (-out_xy_world);
            }
        }
    }

    if (!found)
        return std::nullopt;

    return make_line_from_world(best_hit_world, best_norm_xy, src.z_bottom, src.z_top, instance_mat, src.base_width_override);
}

float GLGizmoVerticalSupport::find_lower_surface_z_world(const Vec2d &anchor_world_xy, double start_z_world, float z_min_world) const
{
    const Vec3d ray_origin_world(anchor_world_xy.x(), anchor_world_xy.y(), start_z_world - 0.1);
    const Vec3d ray_dir_world(0.0, 0.0, -1.0);

    bool   found = false;
    double best_z_world = double(z_min_world);

    for (const auto &[vol, pick_rc] : m_mesh_raycaster_map) {
        if (!vol || !pick_rc || !pick_rc->get_raycaster())
            continue;
        const Transform3d &world_tran = pick_rc->get_transform();
        const Transform3d  inv_world  = world_tran.inverse();
        const Vec3d origin_mesh = inv_world * ray_origin_world;
        const Vec3d dir_mesh    = (inv_world.linear() * ray_dir_world).normalized();

        const auto hits = pick_rc->get_raycaster()->get_aabb_mesh().query_ray_hits(origin_mesh, dir_mesh);
        for (const auto &h : hits) {
            if (!h.is_hit())
                continue;
            const Vec3d hit_world = world_tran * h.position();
            if (hit_world.z() < start_z_world - 0.25 && hit_world.z() > double(z_min_world) + 0.1) {
                // Only stop on upward-facing surfaces below the wall point in world space.
                const Vec3d n3 = (normal_matrix_for(world_tran) * h.normal()).normalized();
                if (n3.z() > 0.3 && (!found || hit_world.z() > best_z_world)) {
                    found = true;
                    best_z_world = hit_world.z();
                }
            }
        }
    }

    return found ? std::max(0.f, float(best_z_world - double(z_min_world))) : 0.f;
}

bool GLGizmoVerticalSupport::raycast_wall_offset_world(
    const Vec2d &anchor_world_xy,
    const Vec2d &out_xy_world,
    double       z_world,
    double       ray_standoff_mm,
    float       &out_w_mm) const
{
    const Vec3d ray_origin_world(
        anchor_world_xy.x() + out_xy_world.x() * ray_standoff_mm,
        anchor_world_xy.y() + out_xy_world.y() * ray_standoff_mm,
        z_world);
    const Vec3d ray_dir_world(-out_xy_world.x(), -out_xy_world.y(), 0.0);

    bool   found = false;
    double best_t = std::numeric_limits<double>::max();
    double best_w = 0.0;

    for (const auto &[vol, pick_rc] : m_mesh_raycaster_map) {
        if (!vol || !pick_rc || !pick_rc->get_raycaster())
            continue;
        const Transform3d &world_tran = pick_rc->get_transform();
        const Transform3d  inv_world  = world_tran.inverse();
        const Vec3d origin_mesh = inv_world * ray_origin_world;
        const Vec3d dir_mesh    = (inv_world.linear() * ray_dir_world).normalized();

        const auto hits = pick_rc->get_raycaster()->get_aabb_mesh().query_ray_hits(origin_mesh, dir_mesh);
        for (const auto &h : hits) {
            if (!h.is_hit())
                continue;
            const Vec3d hit_world = world_tran * h.position();
            const double t = (hit_world - ray_origin_world).dot(ray_dir_world);
            if (t >= -1e-4 && t < best_t) {
                best_t = t;
                best_w = (Vec2d(hit_world.x(), hit_world.y()) - anchor_world_xy).dot(out_xy_world);
                found = true;
            }
        }
    }

    if (found)
        out_w_mm = float(best_w);
    return found;
}

bool GLGizmoVerticalSupport::project_mouse_to_vertical_z(
    const Vec2d &mouse_pos,
    const Vec2d &anchor_world_xy,
    float z_min_world,
    float height_world,
    float &out_z_above_base) const
{
    const Plater *plater = wxGetApp().plater();
    if (!plater)
        return false;
    const Camera &camera = plater->get_camera();

    Vec3d ray_origin, ray_dir;
    CameraUtils::ray_from_screen_pos(camera, mouse_pos, ray_origin, ray_dir);
    ray_dir.normalize();

    const Vec3d p_bot_world(anchor_world_xy.x(), anchor_world_xy.y(), double(z_min_world));
    const Vec3d p_top_world(anchor_world_xy.x(), anchor_world_xy.y(), double(z_min_world + height_world));
    const Vec3d line_vec    = p_top_world - p_bot_world;
    const double line_len   = line_vec.norm();
    if (line_len < 1e-6)
        return false;
    const Vec3d line_dir = line_vec / line_len;

    // Closest point on vertical world-Z line (p_bot_world + s * line_dir) to camera ray (ray_origin + t * ray_dir).
    const Vec3d w0 = p_bot_world - ray_origin;
    const double b = line_dir.dot(ray_dir);
    const double d = line_dir.dot(w0);
    const double e = ray_dir.dot(w0);
    const double denom = 1.0 - b * b;
    if (std::abs(denom) < 1e-6)
        return false;

    const double s = (b * e - d) / denom;
    const double frac = std::clamp(s / line_len, 0.0, 1.0);
    out_z_above_base = float(frac * double(height_world));
    return true;
}

GLGizmoVerticalSupport::HitTarget GLGizmoVerticalSupport::hit_test_lines(
    const Vec2d &mouse_pos,
    const Transform3d &instance_mat,
    float z_min_world) const
{
    HitTarget best;
    const Plater *plater = wxGetApp().plater();
    if (!plater)
        return best;

    const Camera &camera = plater->get_camera();
    const double  scale  = std::max(1.0, double(m_parent.get_scale()));
    const double  handle_thresh = double(HANDLE_HIT_RADIUS_PX) * scale;
    const double  stem_thresh   = double(STEM_HIT_RADIUS_PX) * scale;
    double        best_dist     = std::numeric_limits<double>::max();

    for (int i = 0; i < int(m_lines.size()); ++i) {
        const VerticalButtressLine &l = m_lines[i];
        const Vec3d anchor_w = instance_mat * l.anchor_pos.cast<double>();
        const Vec3d p_bot_w(anchor_w.x(), anchor_w.y(), double(z_min_world + l.z_bottom));
        const Vec3d p_top_w(anchor_w.x(), anchor_w.y(), double(z_min_world + l.z_top));

        bool bot_ok = false, top_ok = false;
        const Vec2d s_bot = project_world_to_screen(p_bot_w, camera, bot_ok);
        const Vec2d s_top = project_world_to_screen(p_top_w, camera, top_ok);

        if (top_ok) {
            const double d = (mouse_pos - s_top).norm();
            if (d <= handle_thresh && d < best_dist) {
                best_dist = d;
                best = { i, HitPart::TopHandle };
            }
        }
        if (bot_ok) {
            const double d = (mouse_pos - s_bot).norm();
            if (d <= handle_thresh && d < best_dist) {
                best_dist = d;
                best = { i, HitPart::BottomHandle };
            }
        }
        if (bot_ok && top_ok && best.part != HitPart::TopHandle && best.part != HitPart::BottomHandle) {
            const double d = point_to_segment_dist_2d(mouse_pos, s_bot, s_top);
            if (d <= stem_thresh && d < best_dist) {
                best_dist = d;
                best = { i, HitPart::Stem };
            }
        }
    }
    return best;
}

void GLGizmoVerticalSupport::delete_selected_line()
{
    if (m_selected_idx < 0 || m_selected_idx >= int(m_lines.size()))
        return;
    m_lines.erase(m_lines.begin() + m_selected_idx);
    m_selected_idx = -1;
    m_hover_target = {};
    commit_to_model_object(_u8L("Remove vertical support"));
}

void GLGizmoVerticalSupport::clear_all_lines()
{
    if (m_lines.empty())
        return;
    m_lines.clear();
    m_selected_idx = -1;
    m_hover_target = {};
    commit_to_model_object(_u8L("Clear all vertical supports"));
}

bool GLGizmoVerticalSupport::on_mouse(const wxMouseEvent &mouse_event)
{
    const Vec2d mouse_pos(double(mouse_event.GetX()), double(mouse_event.GetY()));
    const bool  ctrl = mouse_event.CmdDown();

    if (mouse_event.Moving()) {
        gizmo_event(SLAGizmoEventType::Moving, mouse_pos, mouse_event.ShiftDown(), mouse_event.AltDown(), ctrl);
        return false;
    }

    if (mouse_event.LeftDown()) {
        if (!ctrl && gizmo_event(SLAGizmoEventType::LeftDown, mouse_pos, mouse_event.ShiftDown(), mouse_event.AltDown(), false))
            return true;
    } else if (mouse_event.Dragging()) {
        if (m_drag_mode != DragMode::None) {
            gizmo_event(SLAGizmoEventType::Dragging, mouse_pos, mouse_event.ShiftDown(), mouse_event.AltDown(), ctrl);
            m_parent.set_as_dirty();
            return true;
        }
    } else if (mouse_event.LeftUp()) {
        if (m_drag_mode != DragMode::None &&
            gizmo_event(SLAGizmoEventType::LeftUp, mouse_pos, mouse_event.ShiftDown(), mouse_event.AltDown(), ctrl))
            return true;
    } else if (mouse_event.RightDown()) {
        if (!ctrl && gizmo_event(SLAGizmoEventType::RightDown, mouse_pos, mouse_event.ShiftDown(), mouse_event.AltDown(), false))
            return true;
    }

    return false;
}

bool GLGizmoVerticalSupport::gizmo_event(
    SLAGizmoEventType action,
    const Vec2d &mouse_position,
    bool /*shift_down*/,
    bool /*alt_down*/,
    bool /*control_down*/)
{
    ModelObject *mo = m_c && m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    if (!mo)
        return false;

    const Selection &selection = m_parent.get_selection();
    if (selection.get_volume_idxs().empty())
        return false;

    const GLVolume    *vol = selection.get_volume(*selection.get_volume_idxs().begin());
    const Transform3d  instance_mat = vol->get_instance_transformation().get_matrix();
    const int          inst_idx = selection.get_instance_idx();
    if (inst_idx < 0 || size_t(inst_idx) >= mo->instances.size())
        return false;
    float z_min_world = 0.f, height_world = 1.f;
    if (!get_instance_z_bounds(mo, size_t(inst_idx), z_min_world, height_world))
        return false;

    const ResolvedButtressPreviewParams params = read_preview_params(mo);

    if (action == SLAGizmoEventType::Delete) {
        if (m_selected_idx >= 0) {
            delete_selected_line();
            return true;
        }
        return false;
    }

    if (action == SLAGizmoEventType::Moving) {
        m_hover_target = hit_test_lines(mouse_position, instance_mat, z_min_world);
        if (m_hover_target.valid()) {
            m_hover_preview.reset();
        } else {
            Vec3f hit_world, hit_norm_world;
            if (unproject_on_mesh_world(mouse_position, hit_world, hit_norm_world) && std::abs(hit_norm_world.z()) <= WALL_NORMAL_Z_MAX) {
                Vec2d out_xy_world(hit_norm_world.x(), hit_norm_world.y());
                if (out_xy_world.norm() > EPSILON) {
                    out_xy_world.normalize();
                    const float z_click   = std::clamp(hit_world.z() - z_min_world, 0.f, height_world);
                    const float z_bot_raw = params.build_plate_only
                        ? 0.f
                        : find_lower_surface_z_world(Vec2d(hit_world.x(), hit_world.y()), double(hit_world.z()), z_min_world);
                    float z_bot = 0.f, z_top = 0.f;
                    if (compute_safe_z_span(z_click, z_bot_raw, height_world, m_auto_height_ratio, params.height_ratio_pct, z_bot, z_top))
                        m_hover_preview = make_line_from_world(hit_world.cast<double>(), out_xy_world, z_bot, z_top, instance_mat);
                    else
                        m_hover_preview.reset();
                } else {
                    m_hover_preview.reset();
                }
            } else {
                m_hover_preview.reset();
            }
        }
        m_parent.set_as_dirty();
        return false;
    }

    if (action == SLAGizmoEventType::RightDown) {
        const HitTarget ht = hit_test_lines(mouse_position, instance_mat, z_min_world);
        if (ht.valid()) {
            m_lines.erase(m_lines.begin() + ht.line_idx);
            if (m_selected_idx == ht.line_idx)
                m_selected_idx = -1;
            else if (m_selected_idx > ht.line_idx)
                --m_selected_idx;
            m_hover_target = {};
            commit_to_model_object(_u8L("Remove vertical support"));
            return true;
        }
        return false;
    }

    if (action == SLAGizmoEventType::LeftDown) {
        const HitTarget ht = hit_test_lines(mouse_position, instance_mat, z_min_world);
        if (ht.valid()) {
            m_selected_idx      = ht.line_idx;
            m_drag_line_idx     = ht.line_idx;
            m_lines_before_drag = m_lines;
            m_hover_preview.reset();
            if (ht.part == HitPart::TopHandle)
                m_drag_mode = DragMode::TopHandle;
            else if (ht.part == HitPart::BottomHandle)
                m_drag_mode = DragMode::BottomHandle;
            else
                m_drag_mode = DragMode::StemSlide;
            m_parent.set_as_dirty();
            return true;
        }

        // Start placing a new vertical buttress line if clicking on a model wall.
        Vec3f hit_world, hit_norm_world;
        if (unproject_on_mesh_world(mouse_position, hit_world, hit_norm_world) && std::abs(hit_norm_world.z()) <= WALL_NORMAL_Z_MAX) {
            Vec2d out_xy_world(hit_norm_world.x(), hit_norm_world.y());
            if (out_xy_world.norm() > EPSILON) {
                out_xy_world.normalize();
                const float z_click   = std::clamp(hit_world.z() - z_min_world, 0.f, height_world);
                const float z_bot_raw = params.build_plate_only
                    ? 0.f
                    : find_lower_surface_z_world(Vec2d(hit_world.x(), hit_world.y()), double(hit_world.z()), z_min_world);
                float z_bot = 0.f, z_top = 0.f;
                if (compute_safe_z_span(z_click, z_bot_raw, height_world, m_auto_height_ratio, params.height_ratio_pct, z_bot, z_top)) {
                    m_drag_mode             = DragMode::NewLine;
                    m_drag_start_z          = z_click;
                    m_drag_moved_vertically = false;
                    m_drag_preview_line     = make_line_from_world(hit_world.cast<double>(), out_xy_world, z_bot, z_top, instance_mat);
                    m_hover_preview.reset();
                    m_parent.set_as_dirty();
                    return true;
                }
            }
        }
        return false;
    }

    if (action == SLAGizmoEventType::Dragging) {
        if (m_drag_mode == DragMode::NewLine) {
            const Vec3d anchor_w = instance_mat * m_drag_preview_line.anchor_pos.cast<double>();
            float z_cur = m_drag_start_z;
            if (project_mouse_to_vertical_z(mouse_position, Vec2d(anchor_w.x(), anchor_w.y()), z_min_world, height_world, z_cur)) {
                if (std::abs(z_cur - m_drag_start_z) >= MIN_DRAG_VERTICAL_MM) {
                    m_drag_moved_vertically = true;
                    const float z_lo = std::min(m_drag_start_z, z_cur);
                    const float z_hi = std::max(m_drag_start_z, z_cur);
                    // Ground z_bottom on build plate or a real supporting surface below (BUG-5).
                    const float grounded_bot = params.build_plate_only
                        ? 0.f
                        : find_lower_surface_z_world(Vec2d(anchor_w.x(), anchor_w.y()), double(z_min_world + z_lo) + 0.35, z_min_world);
                    const float max_bot = std::max(0.f, height_world - MIN_LINE_SPAN_MM);
                    m_drag_preview_line.z_bottom = std::clamp(grounded_bot, 0.f, max_bot);
                    m_drag_preview_line.z_top    = std::clamp(z_hi, m_drag_preview_line.z_bottom + MIN_LINE_SPAN_MM, height_world);
                }
            }
            return true;
        }
        if (m_drag_mode == DragMode::TopHandle && m_drag_line_idx >= 0 && m_drag_line_idx < int(m_lines.size())) {
            VerticalButtressLine &l = m_lines[m_drag_line_idx];
            const Vec3d anchor_w = instance_mat * l.anchor_pos.cast<double>();
            float z_cur = l.z_top;
            if (project_mouse_to_vertical_z(mouse_position, Vec2d(anchor_w.x(), anchor_w.y()), z_min_world, height_world, z_cur)) {
                const float lo = std::min(height_world, l.z_bottom + MIN_LINE_SPAN_MM);
                l.z_top = std::clamp(z_cur, lo, height_world);
            }
            return true;
        }
        if (m_drag_mode == DragMode::BottomHandle && m_drag_line_idx >= 0 && m_drag_line_idx < int(m_lines.size())) {
            VerticalButtressLine &l = m_lines[m_drag_line_idx];
            if (params.build_plate_only) {
                l.z_bottom = 0.f;
                return true;
            }
            const Vec3d anchor_w = instance_mat * l.anchor_pos.cast<double>();
            float z_cur = l.z_bottom;
            if (project_mouse_to_vertical_z(mouse_position, Vec2d(anchor_w.x(), anchor_w.y()), z_min_world, height_world, z_cur)) {
                const float max_bot = std::max(0.f, l.z_top - MIN_LINE_SPAN_MM);
                const float target_z = std::clamp(z_cur, 0.f, max_bot);
                // Snap bottom handle to build plate or highest real upward-facing surface at/below cursor (BUG-5).
                const float grounded = find_lower_surface_z_world(
                    Vec2d(anchor_w.x(), anchor_w.y()),
                    double(z_min_world + target_z) + 0.35,
                    z_min_world);
                l.z_bottom = std::clamp(grounded, 0.f, max_bot);
            }
            return true;
        }
        if (m_drag_mode == DragMode::StemSlide && m_drag_line_idx >= 0 && m_drag_line_idx < int(m_lines.size())) {
            Vec3f hit_world, hit_norm_world;
            if (unproject_on_mesh_world(mouse_position, hit_world, hit_norm_world) && std::abs(hit_norm_world.z()) <= WALL_NORMAL_Z_MAX) {
                Vec2d out_xy_world(hit_norm_world.x(), hit_norm_world.y());
                if (out_xy_world.norm() > EPSILON) {
                    out_xy_world.normalize();
                    VerticalButtressLine &l = m_lines[m_drag_line_idx];
                    float new_bot = params.build_plate_only
                        ? 0.f
                        : find_lower_surface_z_world(Vec2d(hit_world.x(), hit_world.y()), double(z_min_world + l.z_bottom) + 0.35, z_min_world);
                    new_bot = std::clamp(new_bot, 0.f, std::max(0.f, l.z_top - MIN_LINE_SPAN_MM));
                    l = make_line_from_world(hit_world.cast<double>(), out_xy_world, new_bot, l.z_top, instance_mat, l.base_width_override);
                }
            }
            return true;
        }
        return false;
    }

    if (action == SLAGizmoEventType::LeftUp) {
        if (m_drag_mode == DragMode::NewLine) {
            VerticalButtressLine placed = m_drag_preview_line;
            if (placed.z_top - placed.z_bottom >= 0.5f) {
                m_lines.push_back(placed);
                m_selected_idx = int(m_lines.size()) - 1;
                if (m_mirror_opposing) {
                    if (auto opp = find_opposing_line(placed, instance_mat, z_min_world))
                        m_lines.push_back(*opp);
                }
                commit_to_model_object(_u8L("Add vertical support"));
            }
            m_drag_mode = DragMode::None;
            m_drag_moved_vertically = false;
            return true;
        }
        if (m_drag_mode == DragMode::TopHandle || m_drag_mode == DragMode::BottomHandle || m_drag_mode == DragMode::StemSlide) {
            const bool changed = (m_lines != m_lines_before_drag);
            m_drag_mode = DragMode::None;
            m_drag_line_idx = -1;
            if (changed) {
                // Restore pre-drag state briefly so TakeSnapshot captures the undo point cleanly.
                VerticalButtressLines edited = m_lines;
                mo->buttress_lines = m_lines_before_drag;
                m_lines = std::move(edited);
                commit_to_model_object(_u8L("Edit vertical support"));
            }
            m_lines_before_drag.clear();
            return true;
        }
    }

    return false;
}

void GLGizmoVerticalSupport::render_buttress_fin(
    const VerticalButtressLine &line,
    const ResolvedButtressPreviewParams &params,
    const Transform3d &instance_mat,
    float z_min_world,
    float height_world,
    const ColorRGBA &fin_color,
    const ColorRGBA &stem_color,
    const ColorRGBA &handle_color,
    bool draw_handles,
    bool highlight_top,
    bool highlight_bottom)
{
    auto *shader = wxGetApp().get_shader("gouraud_light");
    if (!shader)
        return;

    Vec3d anchor_world;
    Vec2d out_xy_world;
    if (!line_to_world(line, instance_mat, anchor_world, out_xy_world))
        return;

    const Camera &camera = wxGetApp().plater()->get_camera();
    const Transform3d &view_mat = camera.get_view_matrix();

    const float z_bot_rel = std::clamp(line.z_bottom, 0.f, std::max(0.f, height_world));
    const float z_top_rel = std::max(z_bot_rel + 0.1f, line.z_top);
    const float z_bot = z_min_world + z_bot_rel;
    const float z_top = z_min_world + z_top_rel + params.extend;
    const float span  = std::max(0.1f, z_top - z_bot);

    const float base_w = (line.base_width_override > float(EPSILON)) ? line.base_width_override : params.base_width;
    const Vec3f out_dir(float(out_xy_world.x()), float(out_xy_world.y()), 0.f);
    const Vec3f perp_dir(-out_dir.y(), out_dir.x(), 0.f);
    const Vec2d anchor_xy_w(anchor_world.x(), anchor_world.y());

    // Build tapered buttress fin prism directly in unscaled world-Z-up mm, matching the sliced
    // continuous stepped-overhang column envelope (BUG-1 & BUG-4).
    constexpr int N_SLICES = 16;
    struct SliceSample {
        float z         = 0.f;
        float reach     = 0.f;
        float half_t    = 0.f;
        float w_wall    = 0.f;
        float w_env     = 0.f;
        bool  wall_hit  = false;
    };
    SliceSample samples[N_SLICES + 1];
    const double ray_standoff_mm = std::max(double(base_w), 5.0) + 10.0;

    for (int idx = 0; idx <= N_SLICES; ++idx) {
        const float u = float(idx) / float(N_SLICES);
        SliceSample &s = samples[idx];
        s.z = z_bot + u * span;
        const float frac = (params.taper == sstEaseOut) ? ((1.f - u) * (1.f - u)) : (1.f - u);
        const float raw_r = (params.top_width > float(EPSILON))
            ? (params.top_width + (base_w - params.top_width) * frac)
            : (base_w * frac);
        s.reach = std::max(params.min_reach, raw_r);
        const float boost = (params.base_boost_height > float(EPSILON) && params.base_boost_ratio > float(EPSILON) && u < params.base_boost_height)
            ? (1.f + params.base_boost_ratio * ((params.base_boost_height - u) / params.base_boost_height))
            : 1.f;
        s.half_t = 0.5f * params.thickness * boost;

        float w_hit = 0.f;
        // Inset slightly from exact endpoints so horizontal rays hit wall faces cleanly.
        const double z_probe = std::clamp(double(s.z), double(z_bot) + 0.05, double(z_top) - 0.05);
        s.wall_hit = raycast_wall_offset_world(anchor_xy_w, out_xy_world, z_probe, ray_standoff_mm, w_hit);
        s.w_wall   = s.wall_hit ? w_hit : 0.f;
        s.w_env    = s.w_wall;
    }

    // Top-down monotonic outer envelope across stepped/overhanging walls.
    for (int idx = N_SLICES - 1; idx >= 0; --idx)
        samples[idx].w_env = std::max(samples[idx].w_env, samples[idx + 1].w_env);

    GLModel::Geometry fin_geom;
    fin_geom.format = { GLModel::Geometry::EPrimitiveType::Triangles, GLModel::Geometry::EVertexLayout::P3N3 };

    const float inner_off = params.standoff;
    for (int s = 0; s < N_SLICES; ++s) {
        const SliceSample &s0 = samples[s];
        const SliceSample &s1 = samples[s + 1];

        const float in0    = (s0.wall_hit ? s0.w_wall : s0.w_env) + inner_off;
        const float in1    = (s1.wall_hit ? s1.w_wall : s1.w_env) + inner_off;
        const float outer0 = std::max(in0 + 0.2f, s0.w_env + s0.reach);
        const float outer1 = std::max(in1 + 0.2f, s1.w_env + s1.reach);

        const Vec3f o0(float(anchor_xy_w.x()), float(anchor_xy_w.y()), s0.z);
        const Vec3f o1(float(anchor_xy_w.x()), float(anchor_xy_w.y()), s1.z);

        const Vec3f a0 = o0 + out_dir * in0    - perp_dir * s0.half_t;
        const Vec3f b0 = o0 + out_dir * outer0 - perp_dir * s0.half_t;
        const Vec3f c0 = o0 + out_dir * outer0 + perp_dir * s0.half_t;
        const Vec3f d0 = o0 + out_dir * in0    + perp_dir * s0.half_t;

        const Vec3f a1 = o1 + out_dir * in1    - perp_dir * s1.half_t;
        const Vec3f b1 = o1 + out_dir * outer1 - perp_dir * s1.half_t;
        const Vec3f c1 = o1 + out_dir * outer1 + perp_dir * s1.half_t;
        const Vec3f d1 = o1 + out_dir * in1    + perp_dir * s1.half_t;

        append_quad(fin_geom, a0, b0, b1, a1); // -perp side
        append_quad(fin_geom, b0, c0, c1, b1); // outer sloping face
        append_quad(fin_geom, c0, d0, d1, c1); // +perp side
        append_quad(fin_geom, d0, a0, a1, d1); // wall-facing inner face

        if (s == 0)
            append_quad(fin_geom, d0, c0, b0, a0); // bottom cap
        if (s == N_SLICES - 1)
            append_quad(fin_geom, a1, b1, c1, d1); // top cap
    }

    // Visual preview of connector bridges (1..3 bars) every ~6 mm vertically.
    if (params.connector_lines > 0 && inner_off > 0.05f) {
        const float cw_half = std::max(0.15f, 0.5f * params.connector_width);
        const float step_z  = std::max(4.f, span / 6.f);
        for (float zc = z_bot + 0.5f * step_z; zc < z_top - 0.5f; zc += step_z) {
            float w_hit = 0.f;
            if (!raycast_wall_offset_world(anchor_xy_w, out_xy_world, double(zc), ray_standoff_mm, w_hit))
                continue;
            for (int k = 0; k < params.connector_lines; ++k) {
                const float lat = (float(k) - 0.5f * float(params.connector_lines - 1)) * params.connector_spacing;
                const Vec3f oc = Vec3f(float(anchor_xy_w.x()), float(anchor_xy_w.y()), zc) + out_dir * w_hit;
                const float z_half = 0.25f;
                const Vec3f p00 = oc + perp_dir * (lat - cw_half) + Vec3f(0.f, 0.f, -z_half);
                const Vec3f p10 = oc + out_dir * (inner_off + 0.3f) + perp_dir * (lat - cw_half) + Vec3f(0.f, 0.f, -z_half);
                const Vec3f p20 = oc + out_dir * (inner_off + 0.3f) + perp_dir * (lat + cw_half) + Vec3f(0.f, 0.f, -z_half);
                const Vec3f p30 = oc + perp_dir * (lat + cw_half) + Vec3f(0.f, 0.f, -z_half);
                const Vec3f p01 = p00 + Vec3f(0.f, 0.f, 2.f * z_half);
                const Vec3f p11 = p10 + Vec3f(0.f, 0.f, 2.f * z_half);
                const Vec3f p21 = p20 + Vec3f(0.f, 0.f, 2.f * z_half);
                const Vec3f p31 = p30 + Vec3f(0.f, 0.f, 2.f * z_half);
                append_quad(fin_geom, p01, p11, p21, p31);
                append_quad(fin_geom, p00, p10, p11, p01);
                append_quad(fin_geom, p20, p30, p31, p21);
            }
        }
    }

    m_fin_model.reset();
    m_fin_model.init_from(std::move(fin_geom));
    m_fin_model.set_color(fin_color);

    shader->start_using();
    ScopeGuard guard([shader]() { shader->stop_using(); });
    shader->set_uniform("projection_matrix", camera.get_projection_matrix());
    shader->set_uniform("emission_factor", 0.35f);

    // Fin, stem, and handles are constructed directly in right-handed unscaled world mm.
    shader->set_uniform("view_model_matrix", view_mat);
    m_fin_model.render();

    // Render crisp vertical stem line right along the wall in unscaled world mm.
    const double stem_r = 0.32;
    const double stem_h = std::max(0.2, double(z_top_rel - z_bot_rel));
    const Transform3d stem_mat =
        Geometry::translation_transform(Vec3d(anchor_xy_w.x(), anchor_xy_w.y(), double(z_bot)))
        * Geometry::scale_transform(Vec3d(stem_r, stem_r, stem_h));
    m_stem_cylinder.set_color(stem_color);
    shader->set_uniform("emission_factor", 0.65f);
    shader->set_uniform("view_model_matrix", view_mat * stem_mat);
    m_stem_cylinder.render();

    // Render top & bottom draggable endpoint handle spheres in unscaled world mm.
    if (draw_handles) {
        const double r_top = highlight_top ? 1.15 : 0.85;
        const double r_bot = highlight_bottom ? 1.15 : 0.85;
        const Transform3d top_mat =
            Geometry::translation_transform(Vec3d(anchor_xy_w.x(), anchor_xy_w.y(), double(z_min_world + z_top_rel)))
            * Geometry::scale_transform(Vec3d(r_top, r_top, r_top));
        m_handle_sphere.set_color(highlight_top ? COLOR_HANDLE_HIGHLIGHT : handle_color);
        shader->set_uniform("view_model_matrix", view_mat * top_mat);
        m_handle_sphere.render();

        const Transform3d bot_mat =
            Geometry::translation_transform(Vec3d(anchor_xy_w.x(), anchor_xy_w.y(), double(z_bot)))
            * Geometry::scale_transform(Vec3d(r_bot, r_bot, r_bot));
        m_handle_sphere.set_color(highlight_bottom ? COLOR_HANDLE_HIGHLIGHT : handle_color);
        shader->set_uniform("view_model_matrix", view_mat * bot_mat);
        m_handle_sphere.render();
    }
}

void GLGizmoVerticalSupport::on_render()
{
    ModelObject *mo = m_c && m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    const Selection &selection = m_parent.get_selection();
    if (!mo || !selection.is_from_single_instance() || selection.get_volume_idxs().empty())
        return;

    if (m_state == On && (mo != selection.get_model()->objects[selection.get_object_idx()] ||
                          m_c->selection_info()->get_active_instance() != selection.get_instance_idx())) {
        m_parent.post_event(SimpleEvent(EVT_GLCANVAS_RESETGIZMOS));
        return;
    }

    const GLVolume    *vol          = selection.get_volume(*selection.get_volume_idxs().begin());
    const Transform3d  instance_mat = vol->get_instance_transformation().get_matrix();
    const int          inst_idx     = selection.get_instance_idx();
    if (inst_idx < 0 || size_t(inst_idx) >= mo->instances.size())
        return;

    float z_min_world = 0.f, height_world = 1.f;
    if (!get_instance_z_bounds(mo, size_t(inst_idx), z_min_world, height_world))
        return;

    const ResolvedButtressPreviewParams params = read_preview_params(mo);

    glsafe(::glEnable(GL_BLEND));
    glsafe(::glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
    glsafe(::glEnable(GL_DEPTH_TEST));

    for (int i = 0; i < int(m_lines.size()); ++i) {
        const bool is_sel = (i == m_selected_idx);
        const bool is_hov = (m_hover_target.line_idx == i);
        const bool hi_top = (is_hov && m_hover_target.part == HitPart::TopHandle) ||
                            (m_drag_mode == DragMode::TopHandle && m_drag_line_idx == i);
        const bool hi_bot = (is_hov && m_hover_target.part == HitPart::BottomHandle) ||
                            (m_drag_mode == DragMode::BottomHandle && m_drag_line_idx == i);

        const ColorRGBA &fin_col  = is_sel ? COLOR_FIN_SELECTED : (is_hov ? COLOR_FIN_HOVER : COLOR_FIN_DEFAULT);
        const ColorRGBA &stem_col = is_sel ? COLOR_STEM_SELECTED : COLOR_STEM_DEFAULT;
        render_buttress_fin(m_lines[i], params, instance_mat, z_min_world, height_world, fin_col, stem_col, COLOR_HANDLE_DEFAULT, true, hi_top, hi_bot);
    }

    if (m_drag_mode == DragMode::NewLine) {
        render_buttress_fin(m_drag_preview_line, params, instance_mat, z_min_world, height_world, COLOR_FIN_HOVER, COLOR_STEM_SELECTED, COLOR_HANDLE_HIGHLIGHT, true, true, true);
        if (m_mirror_opposing) {
            if (auto opp = find_opposing_line(m_drag_preview_line, instance_mat, z_min_world))
                render_buttress_fin(*opp, params, instance_mat, z_min_world, height_world, COLOR_FIN_GHOST, COLOR_STEM_GHOST, COLOR_HANDLE_DEFAULT, false, false, false);
        }
    } else if (m_hover_preview.has_value()) {
        render_buttress_fin(*m_hover_preview, params, instance_mat, z_min_world, height_world, COLOR_FIN_GHOST, COLOR_STEM_GHOST, COLOR_HANDLE_DEFAULT, false, false, false);
        if (m_mirror_opposing) {
            if (auto opp = find_opposing_line(*m_hover_preview, instance_mat, z_min_world))
                render_buttress_fin(*opp, params, instance_mat, z_min_world, height_world, COLOR_FIN_GHOST, COLOR_STEM_GHOST, COLOR_HANDLE_DEFAULT, false, false, false);
        }
    }

    if (m_c->object_clipper())
        m_c->object_clipper()->render_cut();

    glsafe(::glDisable(GL_BLEND));
}

void GLGizmoVerticalSupport::on_render_input_window(float x, float y, float bottom_limit)
{
    ModelObject *mo = m_c && m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    if (!mo)
        return;

    const float win_h = ImGui::GetWindowHeight();
    y = std::min(y, bottom_limit - win_h);
    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 0.0f, 0.0f);

    const float f_scale = m_parent.get_scale();
    ImGuiWrapper::push_toolbar_style(f_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f * f_scale));
    GizmoImguiBegin(get_name(),
                    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    m_imgui->text(_L("Vertical support"));
    ImGui::Separator();

    m_imgui->checkbox(_L("Mirror opposing side"), m_mirror_opposing);
    if (ImGui::IsItemHovered())
        m_imgui->tooltip(_L("Place a paired vertical support on the opposite wall for balanced bracing."), m_imgui->scaled(22.f));

    m_imgui->checkbox(_L("Auto height ratio"), m_auto_height_ratio);
    if (ImGui::IsItemHovered())
        m_imgui->tooltip(_L("Single-click uses Default height ratio instead of the clicked Z height."), m_imgui->scaled(22.f));

    ImGui::Separator();

    m_imgui->text(GUI::format(_L_PLURAL("%1% vertical support placed", "%1% vertical supports placed", int(m_lines.size())), int(m_lines.size())));
    if (m_selected_idx >= 0 && m_selected_idx < int(m_lines.size())) {
        const VerticalButtressLine &sel = m_lines[m_selected_idx];
        m_imgui->text(GUI::format(_L("Selected Z: %1$.1f - %2$.1f mm"), sel.z_bottom, sel.z_top));
    }

    m_imgui->disabled_begin(m_selected_idx < 0);
    if (m_imgui->button(_L("Remove selected")))
        delete_selected_line();
    m_imgui->disabled_end();

    ImGui::SameLine();
    m_imgui->disabled_begin(m_lines.empty());
    if (m_imgui->button(_L("Clear all")))
        clear_all_lines();
    m_imgui->disabled_end();

    ImGui::Separator();

    GLGizmoUtils::render_tooltip_button(m_imgui, m_parent, m_shortcuts, x, y);
    ImGui::SameLine();
    GLGizmoUtils::begin_right_aligned_buttons({ _L("Done") });
    if (m_imgui->button(_L("Done")))
        m_parent.get_gizmos_manager().reset_all_states();

    GizmoImguiEnd();
    ImGui::PopStyleVar();
    ImGuiWrapper::pop_toolbar_style();
}

} // namespace Slic3r::GUI
