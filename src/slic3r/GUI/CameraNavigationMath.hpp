#pragma once

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Geometry.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/libslic3r.h"

#include <Eigen/Geometry>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace Slic3r::GUI {

// ============================================================================
// Pure camera target-pivot synchronization math (S7 — Root Cause B1)
// ============================================================================

struct SyncTargetResult
{
    Vec3d  target{ Vec3d::Zero() };
    double distance{ 1000.0 };
    double zoom{ 1.0 };
    float  zenit{ 45.0f };
};

// Re-synchronizes Camera::m_distance and Camera::m_target onto the camera's
// forward view ray at the active working depth of `pivot` after a cursor-pivot
// orbit (`rotate_on_sphere_with_target` / `rotate_local_with_target`).
//
// In Perspective mode, Camera::apply_projection computes the near-plane half-width
// proportional to `1 / (m_zoom * m_distance)`. Preserving `m_zoom * m_distance`
// when updating `m_distance` keeps the perspective FOV 100% invariant (zero
// visual jump during orbit) while matching the orthographic scale at the pivot depth.
inline SyncTargetResult compute_synced_target_for_pivot(
    const Vec3d& cam_pos,
    const Vec3d& cam_fwd_raw,
    double       old_distance,
    double       old_zoom,
    bool         is_perspective,
    double       zoom_min,
    double       zoom_max,
    const Vec3d& pivot)
{
    SyncTargetResult out;
    const double fwd_len = cam_fwd_raw.norm();
    const Vec3d  cam_fwd = (fwd_len > EPSILON) ? (cam_fwd_raw / fwd_len) : Vec3d(0.0, 0.0, -1.0);

    double new_distance = (old_distance > EPSILON) ? old_distance : 1000.0;
    double new_zoom     = old_zoom;

    const double proj = (pivot - cam_pos).dot(cam_fwd);
    if (proj > EPSILON && std::isfinite(proj)) {
        if (is_perspective && old_distance > EPSILON && old_zoom > EPSILON) {
            const double fov_product = old_zoom * old_distance;
            double       desired_zoom = fov_product / proj;
            if (zoom_min > 0.0)
                desired_zoom = std::max(desired_zoom, zoom_min);
            if (zoom_max > 0.0)
                desired_zoom = std::min(desired_zoom, zoom_max);
            desired_zoom = std::max(desired_zoom, EPSILON);
            new_zoom     = desired_zoom;
            new_distance = fov_product / new_zoom;
        } else {
            new_distance = proj;
        }
    }

    out.distance = new_distance;
    out.zoom     = new_zoom;
    out.target   = cam_pos + new_distance * cam_fwd;
    out.zenit    = float(Geometry::rad2deg(0.5 * M_PI - std::acos(std::clamp(-cam_fwd.dot(Vec3d::UnitZ()), -1.0, 1.0))));
    return out;
}

// Standalone pure-math mirror of Camera's view/rotation/target state so Catch2
// tests can verify orbit-around-pivot -> standard orbit -> select_view invariants
// without linking wxWidgets.
struct PureCameraOrbitModel
{
    bool               is_perspective{ true };
    Vec3d              target{ Vec3d::Zero() };
    double             distance{ 1000.0 };
    double             zoom{ 1.0 };
    float              zenit{ 45.0f };
    double             zoom_min{ 0.0 };
    double             zoom_max{ 250.0 };
    Transform3d        view_matrix{ Transform3d::Identity() };
    Eigen::Quaterniond view_rotation{ 1.0, 0.0, 0.0, 0.0 };

    Vec3d get_dir_right() const { return view_matrix.matrix().block(0, 0, 3, 3).row(0); }
    Vec3d get_dir_up() const { return view_matrix.matrix().block(0, 0, 3, 3).row(1); }
    Vec3d get_dir_forward() const { return -view_matrix.matrix().block(0, 0, 3, 3).row(2); }
    Vec3d get_position() const { return view_matrix.matrix().inverse().block(0, 3, 3, 1); }

    void look_at(const Vec3d& position, const Vec3d& new_target, const Vec3d& up)
    {
        const Vec3d unit_z = (position - new_target).normalized();
        const Vec3d unit_x = up.cross(unit_z).normalized();
        const Vec3d unit_y = unit_z.cross(unit_x).normalized();

        target   = new_target;
        distance = (position - new_target).norm();
        const Vec3d pos = target + distance * unit_z;

        view_matrix = Transform3d::Identity();
        view_matrix(0, 0) = unit_x.x(); view_matrix(0, 1) = unit_x.y(); view_matrix(0, 2) = unit_x.z(); view_matrix(0, 3) = -unit_x.dot(pos);
        view_matrix(1, 0) = unit_y.x(); view_matrix(1, 1) = unit_y.y(); view_matrix(1, 2) = unit_y.z(); view_matrix(1, 3) = -unit_y.dot(pos);
        view_matrix(2, 0) = unit_z.x(); view_matrix(2, 1) = unit_z.y(); view_matrix(2, 2) = unit_z.z(); view_matrix(2, 3) = -unit_z.dot(pos);

        view_rotation = Eigen::Quaterniond(view_matrix.matrix().template block<3, 3>(0, 0));
        view_rotation.normalize();
        zenit = float(Geometry::rad2deg(0.5 * M_PI - std::acos(std::clamp(-get_dir_forward().dot(Vec3d::UnitZ()), -1.0, 1.0))));
    }

    void sync_target_to_pivot(const Vec3d& pivot)
    {
        const SyncTargetResult synced = compute_synced_target_for_pivot(
            get_position(), get_dir_forward(), distance, zoom, is_perspective, zoom_min, zoom_max, pivot);
        distance = synced.distance;
        zoom     = synced.zoom;
        target   = synced.target;
        zenit    = synced.zenit;
    }

    void rotate_on_sphere_with_target(double delta_azimut_rad, double delta_zenit_rad, bool apply_limits, const Vec3d& pivot)
    {
        zenit += float(Geometry::rad2deg(delta_zenit_rad));
        if (apply_limits) {
            if (zenit > 90.0f) {
                delta_zenit_rad -= Geometry::deg2rad(zenit - 90.0f);
                zenit = 90.0f;
            } else if (zenit < -90.0f) {
                delta_zenit_rad -= Geometry::deg2rad(zenit + 90.0f);
                zenit = -90.0f;
            }
        }
        const Vec3d translation = view_matrix.translation() + view_rotation * pivot;
        const auto  rot_z       = Eigen::AngleAxisd(delta_azimut_rad, Vec3d::UnitZ());
        view_rotation *= rot_z * Eigen::AngleAxisd(delta_zenit_rad, rot_z.inverse() * get_dir_right());
        view_rotation.normalize();
        view_matrix.fromPositionOrientationScale(view_rotation * (-pivot) + translation, view_rotation, Vec3d(1., 1., 1.));
        sync_target_to_pivot(pivot);
    }

    void rotate_on_sphere(double delta_azimut_rad, double delta_zenit_rad, bool apply_limits)
    {
        zenit += float(Geometry::rad2deg(delta_zenit_rad));
        if (apply_limits) {
            if (zenit > 90.0f) {
                delta_zenit_rad -= Geometry::deg2rad(zenit - 90.0f);
                zenit = 90.0f;
            } else if (zenit < -90.0f) {
                delta_zenit_rad -= Geometry::deg2rad(zenit + 90.0f);
                zenit = -90.0f;
            }
        }
        const Vec3d translation = view_matrix.translation() + view_rotation * target;
        const auto  rot_z       = Eigen::AngleAxisd(delta_azimut_rad, Vec3d::UnitZ());
        view_rotation *= rot_z * Eigen::AngleAxisd(delta_zenit_rad, rot_z.inverse() * get_dir_right());
        view_rotation.normalize();
        view_matrix.fromPositionOrientationScale(view_rotation * (-target) + translation, view_rotation, Vec3d(1., 1., 1.));
    }

    void select_view_top()
    {
        look_at(target + distance * Vec3d::UnitZ(), target, Vec3d::UnitY());
        is_perspective = false;
    }
};

// ============================================================================
// Pure Preview toolpath ray/screen-space picking (S7 — Problem A)
// ============================================================================

struct ToolpathSegment3D
{
    Vec3f    p0{ Vec3f::Zero() };
    Vec3f    p1{ Vec3f::Zero() };
    float    half_width{ 0.2f };
    uint32_t layer_id{ 0 };
    bool     is_travel{ false };
    uint32_t vertex_idx{ 0 };
};

// Projects a world-space point into top-left-origin canvas screen pixels
// matching CameraUtils::project(). Returns false if behind the camera or
// outside NDC clip range.
inline bool project_world_to_screen(
    const Vec3d&              world_pt,
    const Transform3d&        view_matrix,
    const Transform3d&        proj_matrix,
    const std::array<int, 4>& viewport,
    Vec2d&                    out_screen,
    double&                   out_ndc_z)
{
    const Eigen::Vector4d eye  = view_matrix.matrix() * Eigen::Vector4d(world_pt.x(), world_pt.y(), world_pt.z(), 1.0);
    const Eigen::Vector4d clip = proj_matrix.matrix() * eye;
    if (!clip.allFinite() || std::abs(clip.w()) <= 1e-12)
        return false;
    // Reject points behind perspective camera (clip.w <= 0).
    if (clip.w() <= 0.0)
        return false;

    const double inv_w = 1.0 / clip.w();
    const double ndc_x = clip.x() * inv_w;
    const double ndc_y = clip.y() * inv_w;
    const double ndc_z = clip.z() * inv_w;
    if (ndc_z < -1.0001 || ndc_z > 1.0001)
        return false;

    const double gl_x = double(viewport[0]) + (ndc_x * 0.5 + 0.5) * double(viewport[2]);
    const double gl_y = double(viewport[1]) + (ndc_y * 0.5 + 0.5) * double(viewport[3]);
    out_screen = Vec2d(gl_x, double(viewport[3]) - gl_y);
    out_ndc_z  = ndc_z;
    return out_screen.allFinite();
}

// Analytical closest points between ray R(t) = ray_o + t * ray_d (t >= 0, |ray_d| == 1)
// and segment S(s) = a + s * (b - a) (s in [0, 1]).
inline void closest_ray_segment(
    const Vec3d& ray_o,
    const Vec3d& ray_d,
    const Vec3d& a,
    const Vec3d& b,
    double&      out_t_ray,
    double&      out_s_seg,
    Vec3d&       out_seg_pt)
{
    const Vec3d  v   = b - a;
    const Vec3d  w0  = ray_o - a;
    const double d_v = ray_d.dot(v);
    const double v_v = v.dot(v);
    const double d_w = ray_d.dot(w0);
    const double v_w = v.dot(w0);

    double t = 0.0;
    double s = 0.0;
    if (v_v <= 1e-12) {
        s = 0.0;
        t = std::max(0.0, -d_w);
    } else {
        const double denom = v_v - d_v * d_v; // ray_d is unit length (d_d == 1)
        if (denom > 1e-12) {
            t = (d_v * v_w - v_v * d_w) / denom;
            s = (v_w - d_v * d_w) / denom;
        } else {
            // Nearly parallel ray and segment: clamp s to endpoint closest to ray origin.
            s = std::clamp(v_w / v_v, 0.0, 1.0);
            t = std::max(0.0, (a + s * v - ray_o).dot(ray_d));
        }

        if (s < 0.0) {
            s = 0.0;
            t = std::max(0.0, -d_w);
        } else if (s > 1.0) {
            s = 1.0;
            t = std::max(0.0, (b - ray_o).dot(ray_d));
        } else if (t < 0.0) {
            t = 0.0;
            s = std::clamp(v_w / v_v, 0.0, 1.0);
        }
    }

    out_t_ray  = t;
    out_s_seg  = s;
    out_seg_pt = a + s * v;
}

inline bool ray_intersects_aabb(
    const Vec3d&        ray_o,
    const Vec3d&        ray_d,
    const BoundingBoxf3& box,
    double              expand,
    double&             out_t_enter,
    double&             out_t_exit)
{
    double t_min = 0.0;
    double t_max = std::numeric_limits<double>::max();
    for (int axis = 0; axis < 3; ++axis) {
        const double bmin = box.min[axis] - expand;
        const double bmax = box.max[axis] + expand;
        if (std::abs(ray_d[axis]) < 1e-12) {
            if (ray_o[axis] < bmin || ray_o[axis] > bmax)
                return false;
        } else {
            double t1 = (bmin - ray_o[axis]) / ray_d[axis];
            double t2 = (bmax - ray_o[axis]) / ray_d[axis];
            if (t1 > t2)
                std::swap(t1, t2);
            t_min = std::max(t_min, t1);
            t_max = std::min(t_max, t2);
            if (t_min > t_max)
                return false;
        }
    }
    out_t_enter = t_min;
    out_t_exit  = t_max;
    return t_max >= 0.0;
}

inline bool is_clipped_by_plane(const Vec3d& p, const std::array<float, 4>* clip_plane)
{
    if (!clip_plane)
        return false;
    // Matches libvgcode::Viewer::set_clipping_plane convention:
    // cuts away where dot(plane, (x, y, z, 1)) < 0; {0,0,0,1} keeps all.
    const double d = double((*clip_plane)[0]) * p.x() +
                     double((*clip_plane)[1]) * p.y() +
                     double((*clip_plane)[2]) * p.z() +
                     double((*clip_plane)[3]);
    return d < 0.0;
}

// Pure linear segment picker (tested directly in Catch2 and used as reference).
inline std::optional<Vec3d> pick_closest_visible_toolpath_point(
    const Vec3d&                        ray_origin,
    const Vec3d&                        ray_dir_raw,
    const Vec2d&                        screen_pos,
    const std::vector<ToolpathSegment3D>& segments,
    const Transform3d&                  view_matrix,
    const Transform3d&                  proj_matrix,
    const std::array<int, 4>&           viewport,
    double                              tolerance_px,
    uint32_t                            min_layer = 0,
    uint32_t                            max_layer = std::numeric_limits<uint32_t>::max(),
    bool                                include_travels = false,
    const std::array<float, 4>*         clip_plane = nullptr)
{
    const double rd_len = ray_dir_raw.norm();
    if (rd_len <= EPSILON || !ray_origin.allFinite() || !ray_dir_raw.allFinite() || segments.empty())
        return std::nullopt;
    const Vec3d  ray_d             = ray_dir_raw / rd_len;
    const double proj_00           = std::max(std::abs(proj_matrix.matrix()(0, 0)), 1e-6);
    const double proj_11           = std::max(std::abs(proj_matrix.matrix()(1, 1)), 1e-6);
    const double vp_w              = std::max(double(viewport[2]), 1.0);
    const double vp_h              = std::max(double(viewport[3]), 1.0);
    const bool   is_persp          = std::abs(proj_matrix.matrix()(3, 2)) > 1e-6;
    const double world_per_px_base = std::max(2.0 / (vp_w * proj_00), 2.0 / (vp_h * proj_11));

    bool   found   = false;
    double best_t  = std::numeric_limits<double>::max();
    double best_px = std::numeric_limits<double>::max();
    Vec3d  best_pt = Vec3d::Zero();

    for (const ToolpathSegment3D& seg : segments) {
        if (seg.is_travel && !include_travels)
            continue;
        if (seg.layer_id < min_layer || seg.layer_id > max_layer)
            continue;

        double t_ray = 0.0;
        double s_seg = 0.0;
        Vec3d  seg_pt;
        closest_ray_segment(ray_origin, ray_d, seg.p0.cast<double>(), seg.p1.cast<double>(), t_ray, s_seg, seg_pt);
        if (t_ray <= EPSILON)
            continue;
        if (is_clipped_by_plane(seg_pt, clip_plane))
            continue;

        Vec2d  proj_px;
        double ndc_z = 0.0;
        if (!project_world_to_screen(seg_pt, view_matrix, proj_matrix, viewport, proj_px, ndc_z))
            continue;

        const double denom_wpp = is_persp ? std::max(1.0, t_ray) * world_per_px_base : world_per_px_base;
        const double seg_hw_px = denom_wpp > 1e-9 ? double(std::max(0.0f, seg.half_width)) / denom_wpp : 0.0;
        const double eff_tol   = tolerance_px + seg_hw_px;
        const double dx        = proj_px.x() - screen_pos.x();
        const double dy        = proj_px.y() - screen_pos.y();
        const double d2        = dx * dx + dy * dy;
        if (d2 > eff_tol * eff_tol)
            continue;

        // Prefer the nearest segment along the camera ray (with small depth tie-break
        // by screen proximity so nearly coplanar extrusions pick the one directly under cursor).
        if (!found || t_ray < best_t - 0.15 || (std::abs(t_ray - best_t) <= 0.15 && d2 < best_px)) {
            found   = true;
            best_t  = t_ray;
            best_px = d2;
            best_pt = seg_pt;
        }
    }

    return found ? std::make_optional(best_pt) : std::nullopt;
}

// Fast O(N)-build spatial grid over visible Preview toolpath segments.
// Each segment is stored ONCE in the cell of its midpoint, while each non-empty
// cell maintains a tight BoundingBoxf3 enclosing BOTH endpoints of all segments
// assigned to it (guaranteeing zero missed long segments!).
class ToolpathPickGrid
{
public:
    struct Cell
    {
        BoundingBoxf3 bbox;
        uint32_t      begin{ 0 };
        uint32_t      count{ 0 };
    };

    void clear()
    {
        m_segments.clear();
        m_cells.clear();
        m_bounds = BoundingBoxf3();
    }

    bool empty() const { return m_segments.empty(); }
    size_t segment_count() const { return m_segments.size(); }

    void build(std::vector<ToolpathSegment3D>&& segments)
    {
        clear();
        if (segments.empty())
            return;

        BoundingBoxf3 bounds;
        for (const ToolpathSegment3D& s : segments) {
            bounds.merge(s.p0.cast<double>());
            bounds.merge(s.p1.cast<double>());
        }
        if (!bounds.defined)
            return;

        m_bounds = bounds;
        const Vec3d ext = bounds.size();
        const int   nx  = (ext.x() > 1e-3) ? 20 : 1;
        const int   ny  = (ext.y() > 1e-3) ? 20 : 1;
        const int   nz  = (ext.z() > 1e-3) ? 16 : 1;
        const int   num_buckets = nx * ny * nz;

        auto bucket_of = [&](const ToolpathSegment3D& s) -> int {
            const Vec3d mid = 0.5 * (s.p0.cast<double>() + s.p1.cast<double>());
            const int ix = (nx > 1) ? std::clamp(int((mid.x() - bounds.min.x()) / ext.x() * nx), 0, nx - 1) : 0;
            const int iy = (ny > 1) ? std::clamp(int((mid.y() - bounds.min.y()) / ext.y() * ny), 0, ny - 1) : 0;
            const int iz = (nz > 1) ? std::clamp(int((mid.z() - bounds.min.z()) / ext.z() * nz), 0, nz - 1) : 0;
            return (iz * ny + iy) * nx + ix;
        };

        std::vector<uint32_t> counts(size_t(num_buckets), 0);
        std::vector<int>      seg_bucket(segments.size(), 0);
        for (size_t i = 0; i < segments.size(); ++i) {
            const int b = bucket_of(segments[i]);
            seg_bucket[i] = b;
            counts[size_t(b)]++;
        }

        // Compact non-empty buckets into contiguous cells.
        std::vector<int> bucket_to_cell(size_t(num_buckets), -1);
        m_cells.reserve(256);
        uint32_t offset = 0;
        for (int b = 0; b < num_buckets; ++b) {
            if (counts[size_t(b)] == 0)
                continue;
            bucket_to_cell[size_t(b)] = int(m_cells.size());
            Cell c;
            c.begin = offset;
            c.count = counts[size_t(b)];
            m_cells.push_back(c);
            offset += counts[size_t(b)];
        }

        // Reorder segments by cell for cache-friendly traversal and compute tight per-cell AABBs.
        m_segments.resize(segments.size());
        std::vector<uint32_t> write_pos(m_cells.size(), 0);
        for (size_t ci = 0; ci < m_cells.size(); ++ci)
            write_pos[ci] = m_cells[ci].begin;

        for (size_t i = 0; i < segments.size(); ++i) {
            const int      ci  = bucket_to_cell[size_t(seg_bucket[i])];
            const uint32_t dst = write_pos[size_t(ci)]++;
            m_segments[dst]    = segments[i];
            const double hw    = double(std::max(0.0f, segments[i].half_width));
            const Vec3d  pad(hw, hw, hw);
            m_cells[size_t(ci)].bbox.merge(segments[i].p0.cast<double>() - pad);
            m_cells[size_t(ci)].bbox.merge(segments[i].p0.cast<double>() + pad);
            m_cells[size_t(ci)].bbox.merge(segments[i].p1.cast<double>() - pad);
            m_cells[size_t(ci)].bbox.merge(segments[i].p1.cast<double>() + pad);
        }
    }

    std::optional<Vec3d> pick(
        const Vec3d&                ray_origin,
        const Vec3d&                ray_dir_raw,
        const Vec2d&                screen_pos,
        const Transform3d&          view_matrix,
        const Transform3d&          proj_matrix,
        const std::array<int, 4>&   viewport,
        double                      tolerance_px,
        const std::array<float, 4>* clip_plane = nullptr) const
    {
        if (m_segments.empty() || m_cells.empty())
            return std::nullopt;
        const double rd_len = ray_dir_raw.norm();
        if (rd_len <= EPSILON || !ray_origin.allFinite() || !ray_dir_raw.allFinite())
            return std::nullopt;
        const Vec3d ray_d = ray_dir_raw / rd_len;

        // Estimate conservative world-space expansion for `tolerance_px` at a given ray depth.
        // Works for both Perspective (proj(3,2) != 0) and Orthographic (proj(3,2) == 0).
        const double proj_00   = std::max(std::abs(proj_matrix.matrix()(0, 0)), 1e-6);
        const double proj_11   = std::max(std::abs(proj_matrix.matrix()(1, 1)), 1e-6);
        const double vp_w      = std::max(double(viewport[2]), 1.0);
        const double vp_h      = std::max(double(viewport[3]), 1.0);
        const bool   is_persp  = std::abs(proj_matrix.matrix()(3, 2)) > 1e-6;
        // World units per pixel at unit depth (Perspective) or constant (Ortho).
        const double world_per_px_base = std::max(2.0 / (vp_w * proj_00), 2.0 / (vp_h * proj_11));
        const double tol_factor        = (tolerance_px + 2.0) * world_per_px_base;

        auto cell_expand_for_box = [&](const BoundingBoxf3& box) -> double {
            if (!is_persp)
                return tol_factor;
            // Conservative max depth along ray to any point in the cell.
            const double dist = std::max(1.0, (box.center() - ray_origin).norm() + box.radius());
            return dist * tol_factor;
        };

        struct HitCell
        {
            uint32_t cell_idx;
            double   t_enter;
        };
        std::vector<HitCell> hit_cells;
        hit_cells.reserve(64);

        for (size_t ci = 0; ci < m_cells.size(); ++ci) {
            const Cell&  c      = m_cells[ci];
            const double expand = cell_expand_for_box(c.bbox);
            double       t_ent  = 0.0;
            double       t_ext  = 0.0;
            if (ray_intersects_aabb(ray_origin, ray_d, c.bbox, expand, t_ent, t_ext))
                hit_cells.push_back({ uint32_t(ci), t_ent });
        }

        if (hit_cells.empty())
            return std::nullopt;

        std::sort(hit_cells.begin(), hit_cells.end(),
                  [](const HitCell& a, const HitCell& b) { return a.t_enter < b.t_enter; });

        bool         found   = false;
        double       best_t  = std::numeric_limits<double>::max();
        double       best_px = std::numeric_limits<double>::max();
        Vec3d        best_pt = Vec3d::Zero();

        for (const HitCell& hc : hit_cells) {
            // Front-to-back early exit once cells are strictly further than our best hit
            // (accounting for the 0.15 mm tie-break band).
            if (found && hc.t_enter > best_t + 0.25)
                break;

            const Cell&    c   = m_cells[hc.cell_idx];
            const uint32_t end = c.begin + c.count;
            for (uint32_t si = c.begin; si < end; ++si) {
                const ToolpathSegment3D& seg = m_segments[si];
                double t_ray = 0.0;
                double s_seg = 0.0;
                Vec3d  seg_pt;
                closest_ray_segment(ray_origin, ray_d, seg.p0.cast<double>(), seg.p1.cast<double>(), t_ray, s_seg, seg_pt);
                if (t_ray <= EPSILON || (found && t_ray > best_t + 0.15))
                    continue;
                if (is_clipped_by_plane(seg_pt, clip_plane))
                    continue;

                Vec2d  proj_px;
                double ndc_z = 0.0;
                if (!project_world_to_screen(seg_pt, view_matrix, proj_matrix, viewport, proj_px, ndc_z))
                    continue;

                const double denom_wpp = is_persp ? std::max(1.0, t_ray) * world_per_px_base : world_per_px_base;
                const double seg_hw_px = denom_wpp > 1e-9 ? double(std::max(0.0f, seg.half_width)) / denom_wpp : 0.0;
                const double eff_tol   = tolerance_px + seg_hw_px;
                const double dx        = proj_px.x() - screen_pos.x();
                const double dy        = proj_px.y() - screen_pos.y();
                const double d2        = dx * dx + dy * dy;
                if (d2 > eff_tol * eff_tol)
                    continue;

                if (!found || t_ray < best_t - 0.15 || (std::abs(t_ray - best_t) <= 0.15 && d2 < best_px)) {
                    found   = true;
                    best_t  = t_ray;
                    best_px = d2;
                    best_pt = seg_pt;
                }
            }
        }

        return found ? std::make_optional(best_pt) : std::nullopt;
    }

    std::optional<std::pair<Vec3d, ToolpathSegment3D>> pick_segment(
        const Vec3d&              ray_origin,
        const Vec3d&              ray_dir_raw,
        const Vec2d&              screen_pos,
        const Transform3d&        view_matrix,
        const Transform3d&        proj_matrix,
        const std::array<int, 4>& viewport,
        double                    tolerance_px,
        const std::array<float, 4>* clip_plane = nullptr) const
    {
        if (m_cells.empty() || m_segments.empty())
            return std::nullopt;

        const double rd_len = ray_dir_raw.norm();
        if (rd_len <= EPSILON || !ray_origin.allFinite() || !ray_dir_raw.allFinite())
            return std::nullopt;
        const Vec3d  ray_d             = ray_dir_raw / rd_len;
        const double proj_00           = std::max(std::abs(proj_matrix.matrix()(0, 0)), 1e-6);
        const double proj_11           = std::max(std::abs(proj_matrix.matrix()(1, 1)), 1e-6);
        const double vp_w              = std::max(double(viewport[2]), 1.0);
        const double vp_h              = std::max(double(viewport[3]), 1.0);
        const bool   is_persp          = std::abs(proj_matrix.matrix()(3, 2)) > 1e-6;
        const double world_per_px_base = std::max(2.0 / (vp_w * proj_00), 2.0 / (vp_h * proj_11));
        const double tol_factor        = (tolerance_px + 2.0) * world_per_px_base;

        auto cell_expand_for_box = [&](const BoundingBoxf3& box) -> double {
            if (!is_persp)
                return tol_factor;
            const double dist = std::max(1.0, (box.center() - ray_origin).norm() + box.radius());
            return dist * tol_factor;
        };

        double b_enter = 0.0, b_exit = 0.0;
        if (!ray_intersects_aabb(ray_origin, ray_d, m_bounds, cell_expand_for_box(m_bounds), b_enter, b_exit))
            return std::nullopt;

        bool              found    = false;
        double            best_t   = std::numeric_limits<double>::max();
        double            best_px  = std::numeric_limits<double>::max();
        Vec3d             best_pt  = Vec3d::Zero();
        ToolpathSegment3D best_seg;

        for (const Cell& cell : m_cells) {
            double c_enter = 0.0, c_exit = 0.0;
            if (!ray_intersects_aabb(ray_origin, ray_d, cell.bbox, cell_expand_for_box(cell.bbox), c_enter, c_exit))
                continue;
            if (found && c_enter > best_t + 0.25)
                continue;

            const uint32_t end_idx = cell.begin + cell.count;
            for (uint32_t i = cell.begin; i < end_idx; ++i) {
                const ToolpathSegment3D& seg = m_segments[i];
                double t_ray = 0.0, s_seg = 0.0;
                Vec3d  seg_pt;
                closest_ray_segment(ray_origin, ray_d, seg.p0.cast<double>(), seg.p1.cast<double>(), t_ray, s_seg, seg_pt);
                if (t_ray <= EPSILON || (found && t_ray > best_t + 0.15))
                    continue;
                if (is_clipped_by_plane(seg_pt, clip_plane))
                    continue;

                Vec2d  proj_px;
                double ndc_z = 0.0;
                if (!project_world_to_screen(seg_pt, view_matrix, proj_matrix, viewport, proj_px, ndc_z))
                    continue;

                const double denom_wpp = is_persp ? std::max(1.0, t_ray) * world_per_px_base : world_per_px_base;
                const double seg_hw_px = denom_wpp > 1e-9 ? double(std::max(0.0f, seg.half_width)) / denom_wpp : 0.0;
                const double eff_tol   = tolerance_px + seg_hw_px;
                const double dx        = proj_px.x() - screen_pos.x();
                const double dy        = proj_px.y() - screen_pos.y();
                const double d2        = dx * dx + dy * dy;
                if (d2 > eff_tol * eff_tol)
                    continue;

                if (!found || t_ray < best_t - 0.15 || (std::abs(t_ray - best_t) <= 0.15 && d2 < best_px)) {
                    found    = true;
                    best_t   = t_ray;
                    best_px  = d2;
                    best_pt  = seg_pt;
                    best_seg = seg;
                }
            }
        }

        if (!found)
            return std::nullopt;
        return std::make_pair(best_pt, best_seg);
    }

private:
    std::vector<ToolpathSegment3D> m_segments;
    std::vector<Cell>              m_cells;
    BoundingBoxf3                  m_bounds;
};

// ============================================================================
// Pure Auto-Zoom Recenter Guard (S7 — Root Cause B2)
// ============================================================================

struct AutoZoomSceneSignature
{
    BoundingBoxf3 bbox;
    uint64_t      object_signature{ 0 };
};

// Returns true when the scene's object set or bounding box changed materially
// (>= relative_threshold, default 10% of max scene extent) since `prev`.
inline bool scene_materially_changed(
    const AutoZoomSceneSignature& prev,
    const AutoZoomSceneSignature& curr,
    double                        relative_threshold = 0.10)
{
    if (prev.object_signature != 0 && curr.object_signature != 0 &&
        prev.object_signature != curr.object_signature)
        return true;

    if (!prev.bbox.defined && !curr.bbox.defined)
        return false;
    if (prev.bbox.defined != curr.bbox.defined)
        return true;

    const Vec3d  prev_size  = prev.bbox.size();
    const Vec3d  curr_size  = curr.bbox.size();
    const double max_extent = std::max({ prev_size.norm(), curr_size.norm(), 1.0 });

    const double center_delta = (curr.bbox.center() - prev.bbox.center()).norm();
    const double size_delta   = (curr_size - prev_size).norm();

    return (center_delta >= relative_threshold * max_extent) ||
           (size_delta   >= relative_threshold * max_extent);
}

// Determines whether an automatic zoom/recenter request should be suppressed
// so background reloads / slice refreshes do not snap the camera back to center
// while the user is manually zoomed in inspecting details.
inline bool should_skip_auto_zoom(
    bool                          user_navigated_since_auto_zoom,
    bool                          is_explicit_user_command,
    const AutoZoomSceneSignature& last_auto_zoom_scene,
    const AutoZoomSceneSignature& current_scene,
    double                        relative_threshold = 0.10)
{
    if (is_explicit_user_command)
        return false;
    if (!user_navigated_since_auto_zoom)
        return false;
    return !scene_materially_changed(last_auto_zoom_scene, current_scene, relative_threshold);
}

} // namespace Slic3r::GUI
