#include "FillTrussWall.hpp"

#include "../BoundingBox.hpp"
#include "../ClipperUtils.hpp"
#include "../Point.hpp"
#include "../Polygon.hpp"
#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Slic3r {

namespace {

// Positive modulo returning value in [0, period).
double pos_fmod(double value, double period)
{
    double r = std::fmod(value, period);
    return r < 0.0 ? r + period : r;
}

// Emit centerline polylines across `bb` for a parallel rib family.
void append_rib_centerlines(
    Polylines         &dst,
    const BoundingBox &bb,
    double             angle_rad,
    double             pitch,
    double             phase)
{
    if (!bb.defined || pitch <= 1.0)
        return;

    const double ca = std::cos(angle_rad);
    const double sa = std::sin(angle_rad);
    const Vec2d u(ca, sa);
    const Vec2d n(-sa, ca);

    const Vec2d corners[4] = {
        Vec2d(static_cast<double>(bb.min.x()), static_cast<double>(bb.min.y())),
        Vec2d(static_cast<double>(bb.max.x()), static_cast<double>(bb.min.y())),
        Vec2d(static_cast<double>(bb.max.x()), static_cast<double>(bb.max.y())),
        Vec2d(static_cast<double>(bb.min.x()), static_cast<double>(bb.max.y())),
    };

    double u_min = corners[0].dot(u), u_max = u_min;
    double n_min = corners[0].dot(n), n_max = n_min;
    for (int i = 1; i < 4; ++i) {
        const double du = corners[i].dot(u);
        const double dn = corners[i].dot(n);
        u_min = std::min(u_min, du);
        u_max = std::max(u_max, du);
        n_min = std::min(n_min, dn);
        n_max = std::max(n_max, dn);
    }

    const double pad = pitch;
    u_min -= pad;
    u_max += pad;

    const double first_k = std::floor((n_min - phase) / pitch) - 1.0;
    const double last_k  = std::ceil((n_max - phase) / pitch) + 1.0;

    bool flip = false;
    for (double k = first_k; k <= last_k; k += 1.0) {
        const double center_n = phase + k * pitch;
        const Vec2d  p0       = u * u_min + n * center_n;
        const Vec2d  p1       = u * u_max + n * center_n;
        Polyline pl;
        pl.points.reserve(2);
        if (!flip) {
            pl.points.emplace_back(static_cast<coord_t>(std::llround(p0.x())), static_cast<coord_t>(std::llround(p0.y())));
            pl.points.emplace_back(static_cast<coord_t>(std::llround(p1.x())), static_cast<coord_t>(std::llround(p1.y())));
        } else {
            pl.points.emplace_back(static_cast<coord_t>(std::llround(p1.x())), static_cast<coord_t>(std::llround(p1.y())));
            pl.points.emplace_back(static_cast<coord_t>(std::llround(p0.x())), static_cast<coord_t>(std::llround(p0.y())));
        }
        dst.emplace_back(std::move(pl));
        flip = !flip;
    }
}

void emit_closed_loop(Polylines &out, const Polygon &poly, float rotate_angle)
{
    if (poly.points.size() < 3)
        return;
    Polyline pl = poly.split_at_first_point();
    if (pl.points.size() >= 2) {
        pl.rotate(rotate_angle);
        out.emplace_back(std::move(pl));
    }
}

} // namespace

void FillTrussWall::_fill_surface_single(
    const FillParams              &params,
    unsigned int                   thickness_layers,
    const std::pair<float, Point> &direction,
    ExPolygon                      expolygon,
    Polylines                     &polylines_out)
{
    if (expolygon.contour.points.size() < 3 || params.density <= 0.f)
        return;

    const int    wall_loops  = std::clamp(params.truss_infill_wall_loops, 1, 6);
    const double angle_deg   = std::clamp(static_cast<double>(params.truss_infill_angle), 15.0, 75.0);
    const double angle_rad   = angle_deg * (PI / 180.0);
    const double density     = std::clamp(static_cast<double>(params.density), 0.02, 1.0);
    const double spacing_s   = std::max(scale_(0.1), scale_(this->spacing));
    const double z_s         = scale_(std::max(0.0, this->z));

    // Cell pitch: explicit mm override when > 0, otherwise calibrated to target density & wall count.
    const double min_pitch_s = spacing_s * (static_cast<double>(wall_loops) + 2.5);
    double pitch_s = min_pitch_s;
    if (params.truss_infill_cell_size > 0.f) {
        pitch_s = std::max(min_pitch_s, scale_(static_cast<double>(params.truss_infill_cell_size)));
    } else {
        const double nominal_rib_factor = static_cast<double>(wall_loops) * 2.4 + (params.truss_infill_chord_ties ? 1.2 : 0.0);
        pitch_s = std::max(min_pitch_s, (spacing_s * nominal_rib_factor) / density);
    }

    // Rotate expolygon into the pattern frame.
    expolygon.rotate(-direction.first);
    const BoundingBox bb = get_extents(expolygon);
    if (!bb.defined)
        return;

    // 3D Z-climbing shift along the truss web normal.
    const double z_shift = params.truss_infill_z_shift ? (z_s / std::max(0.2, std::tan(angle_rad))) : 0.0;

    Polylines diag_centerlines;
    const double phase_pos = pos_fmod(z_shift, pitch_s);
    append_rib_centerlines(diag_centerlines, bb,  angle_rad, pitch_s, phase_pos);
    const double phase_neg = pos_fmod(-z_shift, pitch_s);
    append_rib_centerlines(diag_centerlines, bb, -angle_rad, pitch_s, phase_neg);

    Polylines chord_centerlines;
    if (params.truss_infill_chord_ties) {
        const double chord_pitch = pitch_s / std::max(0.25, std::sin(angle_rad));
        const double chord_phase = params.truss_infill_z_shift ? pos_fmod(z_s * 0.5, chord_pitch) : 0.0;
        append_rib_centerlines(chord_centerlines, bb, 0.0, chord_pitch, chord_phase);
    }

    // Single-wall mode (wall_loops == 1): emit optional closed boundary wall loop + clipped single-wall spines.
    if (wall_loops == 1) {
        ExPolygons spine_clip = { expolygon };
        if (params.truss_infill_boundary_wall) {
            ExPolygons outer_ring = offset_ex(expolygon, -static_cast<float>(0.5 * spacing_s), jtMiter);
            for (const ExPolygon &ex : outer_ring) {
                emit_closed_loop(polylines_out, ex.contour, direction.first);
                for (const Polygon &hole : ex.holes)
                    emit_closed_loop(polylines_out, hole, direction.first);
            }
            spine_clip = offset_ex(expolygon, -static_cast<float>(1.0 * spacing_s), jtMiter);
        }

        Polylines all_lines = diag_centerlines;
        all_lines.insert(all_lines.end(), chord_centerlines.begin(), chord_centerlines.end());
        Polylines clipped = intersection_pl(all_lines, to_polygons(spine_clip));
        for (Polyline &pl : clipped) {
            if (pl.points.size() >= 2) {
                pl.rotate(direction.first);
                polylines_out.emplace_back(std::move(pl));
            }
        }
        (void)thickness_layers;
        return;
    }

    // Multi-wall CAD-cutout Truss mode (wall_loops >= 2):
    // Build the exact unioned 2D solid truss rib network (width = wall_loops * spacing_s + tiny epsilon
    // so concentric inward wall offsets never degenerate at exact half-width), then extract continuous
    // non-overlapping closed perimeter wall loops around every truss rib and void pocket!
    const float rib_half_w = static_cast<float>(0.5 * static_cast<double>(wall_loops) * spacing_s + scale_(0.01));
    Polygons solid_ribs = offset(diag_centerlines, rib_half_w, jtMiter);

    if (!chord_centerlines.empty()) {
        Polygons chord_ribs = offset(chord_centerlines, rib_half_w, jtMiter);
        polygons_append(solid_ribs, std::move(chord_ribs));
    }

    if (params.truss_infill_boundary_wall) {
        const float frame_w = static_cast<float>(static_cast<double>(wall_loops) * spacing_s + scale_(0.02));
        ExPolygons inner_core = offset_ex(expolygon, -frame_w, jtMiter);
        Polygons frame_ring = diff(to_polygons(expolygon), to_polygons(inner_core));
        polygons_append(solid_ribs, std::move(frame_ring));
    }

    ExPolygons truss_network = intersection_ex(expolygon, union_(solid_ribs));
    if (truss_network.empty()) {
        (void)thickness_layers;
        return;
    }

    // Extract paired closed wall loops (each concentric offset traces both sides of every rib + void pockets).
    const int paired_rings = wall_loops / 2;
    for (int ring = 0; ring < paired_rings; ++ring) {
        const float inset_d = static_cast<float>((static_cast<double>(ring) + 0.5) * spacing_s);
        ExPolygons wall_loops_ex = offset_ex(truss_network, -inset_d, jtMiter);
        for (const ExPolygon &ex : wall_loops_ex) {
            emit_closed_loop(polylines_out, ex.contour, direction.first);
            for (const Polygon &hole : ex.holes)
                emit_closed_loop(polylines_out, hole, direction.first);
        }
    }

    // For odd wall counts (3, 5), emit the exact medial centerline spine inside the remaining rib core.
    if ((wall_loops % 2) == 1) {
        const float core_inset = static_cast<float>(static_cast<double>(paired_rings) * spacing_s);
        ExPolygons inner_rib_core = offset_ex(truss_network, -core_inset, jtMiter);
        if (!inner_rib_core.empty()) {
            Polylines all_lines = diag_centerlines;
            all_lines.insert(all_lines.end(), chord_centerlines.begin(), chord_centerlines.end());
            Polylines clipped = intersection_pl(all_lines, to_polygons(inner_rib_core));
            for (Polyline &pl : clipped) {
                if (pl.points.size() >= 2) {
                    pl.rotate(direction.first);
                    polylines_out.emplace_back(std::move(pl));
                }
            }
        }
    }

    (void)thickness_layers;
}

} // namespace Slic3r
