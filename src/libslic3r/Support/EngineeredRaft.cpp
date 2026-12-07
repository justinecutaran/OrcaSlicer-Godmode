#include "EngineeredRaft.hpp"

#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../ExPolygon.hpp"
#include "../Geometry/Circle.hpp"
#include "../Point.hpp"
#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Slic3r::FFFSupport {

namespace {

Polygon make_circle_polygon(const Vec2d &center, double radius_scaled, size_t segments = 64)
{
    Polygon poly;
    poly.points.reserve(segments);
    const double dtheta = (2.0 * PI) / static_cast<double>(segments);
    for (size_t i = 0; i < segments; ++i) {
        const double angle = dtheta * static_cast<double>(i);
        poly.points.emplace_back(
            static_cast<coord_t>(std::llround(center.x() + radius_scaled * std::cos(angle))),
            static_cast<coord_t>(std::llround(center.y() + radius_scaled * std::sin(angle))));
    }
    return poly;
}

Polygon make_rotated_rect(const Vec2d &center, double half_len, double half_wid, double angle_rad)
{
    const double c = std::cos(angle_rad);
    const double s = std::sin(angle_rad);
    const Vec2d  u(c * half_len, s * half_len);
    const Vec2d  v(-s * half_wid, c * half_wid);

    Polygon rect;
    rect.points.reserve(4);
    const Vec2d corners[4] = {
        center - u - v,
        center + u - v,
        center + u + v,
        center - u + v,
    };
    for (const Vec2d &pt : corners)
        rect.points.emplace_back(
            static_cast<coord_t>(std::llround(pt.x())),
            static_cast<coord_t>(std::llround(pt.y())));
    return rect;
}

} // namespace

Polygons shape_raft_footprint(const Polygons &footprint, bool circular, double corner_radius_mm)
{
    if (footprint.empty() || (!circular && corner_radius_mm <= EPSILON))
        return footprint;

    const ExPolygons islands = union_ex(footprint);
    if (islands.empty())
        return footprint;

    Polygons out;
    out.reserve(islands.size());

    if (circular) {
        for (const ExPolygon &ex : islands) {
            if (ex.contour.points.size() < 3)
                continue;
            const Geometry::Circled mec = Geometry::smallest_enclosing_circle_welzl<Vec2d>(
                ex.contour.points, static_cast<double>(SCALED_EPSILON));
            if (mec.radius > static_cast<double>(SCALED_EPSILON))
                out.emplace_back(make_circle_polygon(mec.center, mec.radius, 64));
        }
        return out.empty() ? footprint : union_(out);
    }

    // Morphological corner rounding: inset then round-outset per island, clamped so no island collapses.
    const double req_r = scale_(corner_radius_mm);
    const double tol   = scale_(0.05);
    for (const ExPolygon &ex : islands) {
        const BoundingBox bb   = get_extents(ex.contour);
        const double      min_dim = static_cast<double>(std::min(bb.size().x(), bb.size().y()));
        const double      r    = std::min(req_r, min_dim * 0.45);
        if (r <= static_cast<double>(SCALED_EPSILON)) {
            polygons_append(out, to_polygons(ex));
            continue;
        }
        Polygons rounded = offset2(ExPolygons{ex}, -static_cast<float>(r), static_cast<float>(r), jtRound, tol);
        if (rounded.empty())
            polygons_append(out, to_polygons(ex));
        else
            polygons_append(out, std::move(rounded));
    }
    return out.empty() ? footprint : union_(out);
}

Polygons apply_raft_first_layer_relief(
    const Polygons      &layer1,
    RaftFirstLayerRelief mode,
    double               margin_mm,
    double               slot_width_mm)
{
    if (layer1.empty() || mode == rflrNone)
        return layer1;

    const ExPolygons islands = union_ex(layer1);
    if (islands.empty())
        return layer1;

    const bool   do_hollow = (mode == rflrCenterHollow || mode == rflrCenterAndCross);
    const bool   do_cross  = (mode == rflrCrossX || mode == rflrCenterAndCross);
    const float  margin_s  = scaled<float>(std::max(0.5, margin_mm));
    const double half_slot = scale_(std::max(0.2, slot_width_mm) * 0.5);

    Polygons out;
    for (const ExPolygon &ex : islands) {
        Polygons cutouts;
        if (do_hollow) {
            Polygons core = offset(ex.contour, -margin_s, jtRound, static_cast<float>(scale_(0.1)));
            polygons_append(cutouts, std::move(core));
        }
        if (do_cross) {
            const BoundingBox bb = get_extents(ex.contour);
            const Vec2d center(
                0.5 * static_cast<double>(bb.min.x() + bb.max.x()),
                0.5 * static_cast<double>(bb.min.y() + bb.max.y()));
            const double half_diag = 0.6 * std::hypot(
                static_cast<double>(bb.size().x()),
                static_cast<double>(bb.size().y()));
            if (half_diag > half_slot) {
                cutouts.emplace_back(make_rotated_rect(center, half_diag, half_slot,  PI * 0.25));
                cutouts.emplace_back(make_rotated_rect(center, half_diag, half_slot, -PI * 0.25));
            }
        }

        Polygons island_polys = to_polygons(ex);
        if (cutouts.empty()) {
            polygons_append(out, std::move(island_polys));
        } else {
            Polygons relieved = diff(island_polys, union_(cutouts));
            if (relieved.empty())
                polygons_append(out, std::move(island_polys));
            else
                polygons_append(out, std::move(relieved));
        }
    }
    return out.empty() ? layer1 : union_(out);
}

Polygons apply_raft_contact_style(
    const Polygons  &contact_sheet,
    const Polygons  &model_footprint,
    RaftContactStyle style,
    double           strut_width_mm,
    double           strut_spacing_mm)
{
    if (contact_sheet.empty() || style == rcsStandard)
        return contact_sheet;

    const double w_mm = std::max(0.4, strut_width_mm);
    const double s_mm = std::max(w_mm + 0.4, strut_spacing_mm);
    const double w_s  = scale_(w_mm);
    const double s_s  = scale_(s_mm);

    const Polygons &ref_footprint = model_footprint.empty() ? contact_sheet : model_footprint;

    if (style == rcsBreakawayStruts) {
        const ExPolygons model_islands = union_ex(ref_footprint);
        Polygons struts;
        const double half_w = 0.5 * w_s;
        const double half_d = 0.75 * w_s;

        auto place_strut = [&](const Point &p, const Vec2d &tangent) {
            const double angle = std::atan2(tangent.y(), tangent.x());
            struts.emplace_back(make_rotated_rect(p.cast<double>(), half_w, half_d, angle));
        };

        for (const ExPolygon &ex : model_islands) {
            const Points &pts = ex.contour.points;
            if (pts.size() < 3)
                continue;
            double accum = 0.0;
            for (size_t i = 0; i < pts.size(); ++i) {
                const Point &a   = pts[i];
                const Point &b   = pts[(i + 1) % pts.size()];
                const Vec2d  d   = (b - a).cast<double>();
                const double len = d.norm();
                if (len < static_cast<double>(SCALED_EPSILON))
                    continue;
                const Vec2d dir = d / len;

                // Always place a tie-down strut at sharp vertices (warping focal points).
                const Point &prev = pts[(i + pts.size() - 1) % pts.size()];
                const Vec2d  d_prev = (a - prev).cast<double>();
                const double len_prev = d_prev.norm();
                if (len_prev > static_cast<double>(SCALED_EPSILON)) {
                    const double dot = (d_prev / len_prev).dot(dir);
                    if (dot < 0.85) { // > ~31 deg turn
                        place_strut(a, dir);
                        accum = 0.0;
                    }
                }

                double pos = (accum > 0.0) ? (s_s - accum) : s_s;
                while (pos < len - half_w) {
                    const Vec2d p = a.cast<double>() + dir * pos;
                    place_strut(Point(static_cast<coord_t>(std::llround(p.x())),
                                      static_cast<coord_t>(std::llround(p.y()))),
                                dir);
                    pos += s_s;
                }
                accum = std::fmod(accum + len, s_s);
            }
        }

        if (struts.empty())
            return contact_sheet;
        Polygons clipped = intersection(contact_sheet, union_(struts));
        return clipped.empty() ? contact_sheet : clipped;
    }

    if (style == rcsVelcroRows) {
        Polygons target = intersection(contact_sheet, expand(ref_footprint, static_cast<float>(0.5 * w_s)));
        if (target.empty())
            target = contact_sheet;

        const BoundingBox bb = get_extents(target);
        if (!bb.defined)
            return contact_sheet;

        const coord_t x0 = bb.min.x() - static_cast<coord_t>(w_s);
        const coord_t x1 = bb.max.x() + static_cast<coord_t>(w_s);
        const double  half_w = 0.5 * w_s;

        Polygons strips;
        for (double y = static_cast<double>(bb.min.y()) + half_w;
             y <= static_cast<double>(bb.max.y()) + half_w;
             y += s_s) {
            const coord_t y0 = static_cast<coord_t>(std::llround(y - half_w));
            const coord_t y1 = static_cast<coord_t>(std::llround(y + half_w));
            Polygon strip;
            strip.points = { {x0, y0}, {x1, y0}, {x1, y1}, {x0, y1} };
            strips.emplace_back(std::move(strip));
        }

        if (strips.empty())
            return contact_sheet;
        Polygons clipped = intersection(target, union_(strips));
        return clipped.empty() ? contact_sheet : clipped;
    }

    return contact_sheet;
}

} // namespace Slic3r::FFFSupport
