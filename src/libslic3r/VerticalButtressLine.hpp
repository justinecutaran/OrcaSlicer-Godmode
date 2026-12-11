#pragma once

#include "libslic3r.h"
#include "Point.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Slic3r {

struct VerticalButtressLine
{
    Vec3f anchor_pos { Vec3f::Zero() };      // object-local hit point on model wall (XY anchor)
    Vec2f outward_normal { 1.f, 0.f };       // unit XY outward direction of buttress fin
    float z_bottom { 0.f };                  // bottom Z in object-local mm (0 = build plate / lowest surface)
    float z_top { 0.f };                     // top Z in object-local mm
    // Optional per-line overrides (0 or negative = inherit object/global setting):
    float base_width_override { 0.f };

    VerticalButtressLine() = default;

    VerticalButtressLine(const Vec3f &anchor, const Vec2f &normal, float zb, float zt, float width_override = 0.f)
        : anchor_pos(anchor)
        , outward_normal(normal)
        , z_bottom(zb)
        , z_top(zt)
        , base_width_override(width_override)
    {
        normalize_outward();
    }

    void normalize_outward()
    {
        const float len = outward_normal.norm();
        if (len > float(EPSILON))
            outward_normal /= len;
        else
            outward_normal = Vec2f(1.f, 0.f);
    }

    void transform(const Transform3d &trsf)
    {
        anchor_pos = (trsf * anchor_pos.cast<double>()).cast<float>();

        const Eigen::Matrix3d lin = trsf.linear();
        Vec3d n3(double(outward_normal.x()), double(outward_normal.y()), 0.0);
        if (std::abs(lin.determinant()) > 1e-12)
            n3 = lin.inverse().transpose() * n3;
        else
            n3 = lin * n3;
        outward_normal = Vec2f(float(n3.x()), float(n3.y()));
        normalize_outward();

        const double z_scale = lin.col(2).norm();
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
        outward_normal = Vec2f(
            float(double(outward_normal.x()) * (std::abs(versor.x()) > EPSILON ? (1.0 / versor.x()) : 1.0)),
            float(double(outward_normal.y()) * (std::abs(versor.y()) > EPSILON ? (1.0 / versor.y()) : 1.0)));
        normalize_outward();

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

    void mirror(Axis axis)
    {
        if (axis == X) {
            anchor_pos.x()     = -anchor_pos.x();
            outward_normal.x() = -outward_normal.x();
        } else if (axis == Y) {
            anchor_pos.y()     = -anchor_pos.y();
            outward_normal.y() = -outward_normal.y();
        } else if (axis == Z) {
            anchor_pos.z() = -anchor_pos.z();
        }
        normalize_outward();
    }

    bool operator==(const VerticalButtressLine &rhs) const
    {
        return (anchor_pos - rhs.anchor_pos).norm() < float(EPSILON) &&
               (outward_normal - rhs.outward_normal).norm() < float(EPSILON) &&
               std::abs(z_bottom - rhs.z_bottom) < float(EPSILON) &&
               std::abs(z_top - rhs.z_top) < float(EPSILON) &&
               std::abs(base_width_override - rhs.base_width_override) < float(EPSILON);
    }

    bool operator!=(const VerticalButtressLine &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(anchor_pos, outward_normal, z_bottom, z_top, base_width_override);
    }
};

using VerticalButtressLines = std::vector<VerticalButtressLine>;

} // namespace Slic3r
