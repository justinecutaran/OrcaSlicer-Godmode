#pragma once

#include "libslic3r.h"
#include "Point.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Slic3r {

struct VerticalButtressLine
{
    Vec3f anchor_pos { Vec3f::Zero() };      // object-local 3D hit point on model wall
    Vec2f outward_normal { 1.f, 0.f };       // object-local outward normal XY components
    float z_bottom { 0.f };                  // bottom Z in world mm above instance bed min Z (0 = build plate)
    float z_top { 0.f };                     // top Z in world mm above instance bed min Z
    // Optional per-line overrides (0 or negative = inherit object/global setting):
    float base_width_override { 0.f };
    // Z component of object-local 3D outward normal (0 for unrotated/Z-rotated walls;
    // non-zero when placed on X/Y-rotated instances so world XY direction is preserved).
    float outward_normal_z { 0.f };

    VerticalButtressLine() = default;

    VerticalButtressLine(const Vec3f &anchor, const Vec2f &normal, float zb, float zt, float width_override = 0.f, float normal_z = 0.f)
        : anchor_pos(anchor)
        , outward_normal(normal)
        , z_bottom(zb)
        , z_top(zt)
        , base_width_override(width_override)
        , outward_normal_z(normal_z)
    {
        normalize_outward();
    }

    VerticalButtressLine(const Vec3f &anchor, const Vec3f &normal_3d, float zb, float zt, float width_override = 0.f)
        : anchor_pos(anchor)
        , outward_normal(normal_3d.x(), normal_3d.y())
        , z_bottom(zb)
        , z_top(zt)
        , base_width_override(width_override)
        , outward_normal_z(normal_3d.z())
    {
        normalize_outward();
    }

    Vec3f outward_normal_3d() const
    {
        return Vec3f(outward_normal.x(), outward_normal.y(), outward_normal_z);
    }

    void set_outward_normal_3d(const Vec3f &n)
    {
        outward_normal   = Vec2f(n.x(), n.y());
        outward_normal_z = n.z();
        normalize_outward();
    }

    void normalize_outward()
    {
        const Vec3f n3(outward_normal.x(), outward_normal.y(), outward_normal_z);
        const float len = n3.norm();
        if (len > float(EPSILON)) {
            outward_normal   = Vec2f(n3.x() / len, n3.y() / len);
            outward_normal_z = n3.z() / len;
        } else {
            outward_normal   = Vec2f(1.f, 0.f);
            outward_normal_z = 0.f;
        }
    }

    // Transforms only the 3D object-local anchor and 3D outward normal without mutating world Z bounds.
    // Used when moving a transform between instance space and mesh space (bake_xy_rotation_into_meshes, Assemble).
    void transform_anchor_and_normal(const Transform3d &trsf)
    {
        anchor_pos = (trsf * anchor_pos.cast<double>()).cast<float>();

        const Eigen::Matrix3d lin = trsf.linear();
        Vec3d n3 = outward_normal_3d().cast<double>();
        if (std::abs(lin.determinant()) > 1e-12)
            n3 = lin.inverse().transpose() * n3;
        else
            n3 = lin * n3;
        set_outward_normal_3d(n3.cast<float>());
    }

    void transform(const Transform3d &trsf)
    {
        transform_anchor_and_normal(trsf);

        const Eigen::Matrix3d lin = trsf.linear();
        const double z_scale = lin.row(2).norm();
        const float new_zb = float(double(z_bottom) * z_scale);
        const float new_zt = float(double(z_top) * z_scale);
        z_bottom = std::min(new_zb, new_zt);
        z_top    = std::max(new_zb, new_zt);
    }

    void translate(const Vec3d &delta)
    {
        anchor_pos += delta.cast<float>();
    }

    void scale(const Vec3d &versor)
    {
        anchor_pos = anchor_pos.cwiseProduct(versor.cast<float>());
        const Vec3f n3(
            float(double(outward_normal.x()) * (std::abs(versor.x()) > EPSILON ? (1.0 / versor.x()) : 1.0)),
            float(double(outward_normal.y()) * (std::abs(versor.y()) > EPSILON ? (1.0 / versor.y()) : 1.0)),
            float(double(outward_normal_z)   * (std::abs(versor.z()) > EPSILON ? (1.0 / versor.z()) : 1.0)));
        set_outward_normal_3d(n3);

        const float new_zb = float(double(z_bottom) * std::abs(versor.z()));
        const float new_zt = float(double(z_top) * std::abs(versor.z()));
        z_bottom = std::min(new_zb, new_zt);
        z_top    = std::max(new_zb, new_zt);
    }

    void rotate(double angle, Axis axis)
    {
        Eigen::AngleAxisd aa(angle,
            axis == X ? Vec3d::UnitX() :
            axis == Y ? Vec3d::UnitY() :
                        Vec3d::UnitZ());
        Transform3d trsf = Transform3d::Identity();
        trsf.linear() = aa.toRotationMatrix();
        transform(trsf);
    }

    void rotate(double angle, const Vec3d &axis)
    {
        const double norm = axis.norm();
        if (norm <= EPSILON)
            return;
        Transform3d trsf = Transform3d::Identity();
        trsf.linear() = Eigen::AngleAxisd(angle, axis / norm).toRotationMatrix();
        transform(trsf);
    }

    void mirror(Axis axis, float object_height_z = 0.f)
    {
        if (axis == X) {
            anchor_pos.x()     = -anchor_pos.x();
            outward_normal.x() = -outward_normal.x();
        } else if (axis == Y) {
            anchor_pos.y()     = -anchor_pos.y();
            outward_normal.y() = -outward_normal.y();
        } else if (axis == Z) {
            anchor_pos.z()   = -anchor_pos.z();
            outward_normal_z = -outward_normal_z;
            if (object_height_z > float(EPSILON)) {
                const float new_zb = std::clamp(object_height_z - z_top, 0.f, object_height_z);
                const float new_zt = std::clamp(object_height_z - z_bottom, 0.f, object_height_z);
                z_bottom = std::min(new_zb, new_zt);
                z_top    = std::max(new_zb, new_zt);
            }
        }
        normalize_outward();
    }

    bool operator==(const VerticalButtressLine &rhs) const
    {
        return (anchor_pos - rhs.anchor_pos).norm() < float(EPSILON) &&
               (outward_normal - rhs.outward_normal).norm() < float(EPSILON) &&
               std::abs(outward_normal_z - rhs.outward_normal_z) < float(EPSILON) &&
               std::abs(z_bottom - rhs.z_bottom) < float(EPSILON) &&
               std::abs(z_top - rhs.z_top) < float(EPSILON) &&
               std::abs(base_width_override - rhs.base_width_override) < float(EPSILON);
    }

    bool operator!=(const VerticalButtressLine &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(anchor_pos, outward_normal, z_bottom, z_top, base_width_override, outward_normal_z);
    }
};

using VerticalButtressLines = std::vector<VerticalButtressLine>;

} // namespace Slic3r
