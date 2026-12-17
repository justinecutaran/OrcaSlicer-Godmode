#include "PaintedSupport.hpp"

#include "ClipperUtils.hpp"
#include "Geometry/MedialAxis.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace Slic3r {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool float_eq(float a, float b) { return std::abs(a - b) < 1e-5f; }

Vec3f normalize_or_fallback(const Vec3f &v, const Vec3f &fallback)
{
    const float n = v.norm();
    return (n > 1e-6f) ? (v / n) : fallback;
}

Eigen::Matrix3d normal_matrix_from_linear(const Eigen::Matrix3d &lin)
{
    if (std::abs(lin.determinant()) > 1e-12)
        return lin.inverse().transpose();
    return lin;
}

struct EdgeKey {
    int a { 0 };
    int b { 0 };
    EdgeKey(int u, int v) : a(std::min(u, v)), b(std::max(u, v)) {}
    bool operator<(const EdgeKey &rhs) const { return a < rhs.a || (a == rhs.a && b < rhs.b); }
};

struct UniqueEdgeInfo {
    int    v0 { -1 };
    int    v1 { -1 };
    Vec3f  avg_normal_obj { 0.f, 0.f, -1.f };
};

// Chain undirected mesh edges into clean polylines (breaking at T-junctions where degree != 2,
// marking pure degree-2 cycles as closed = true).
std::vector<PaintedSupportPolyline> chain_edges_into_polylines(
    const std::vector<UniqueEdgeInfo> &edges,
    const std::vector<Vec3f>          &verts_obj)
{
    std::vector<PaintedSupportPolyline> result;
    if (edges.empty())
        return result;

    std::unordered_map<int, std::vector<size_t>> adj;
    for (size_t i = 0; i < edges.size(); ++i) {
        adj[edges[i].v0].push_back(i);
        adj[edges[i].v1].push_back(i);
    }

    std::vector<bool> used(edges.size(), false);

    auto build_chain = [&](int start_v, size_t first_edge) {
        PaintedSupportPolyline pl;
        int cur_v = start_v;
        size_t cur_e = first_edge;

        auto push_sample = [&](int vid, const Vec3f &n) {
            PaintedSupportSample s;
            s.pos_obj    = verts_obj[vid];
            s.normal_obj = normalize_or_fallback(n, Vec3f(0.f, 0.f, -1.f));
            pl.samples.push_back(s);
        };

        push_sample(cur_v, edges[cur_e].avg_normal_obj);

        while (true) {
            used[cur_e] = true;
            const UniqueEdgeInfo &e = edges[cur_e];
            const int next_v = (e.v0 == cur_v) ? e.v1 : e.v0;
            push_sample(next_v, e.avg_normal_obj);
            cur_v = next_v;

            if (cur_v == start_v) {
                pl.closed = true;
                if (pl.samples.size() > 1)
                    pl.samples.pop_back(); // closed flag represents wrap back to samples[0]
                break;
            }

            // Stop at T-junctions / branch vertices (degree != 2) so seams stay crisp.
            const auto &inc = adj[cur_v];
            if (inc.size() != 2)
                break;

            size_t next_e = edges.size();
            for (size_t ei : inc) {
                if (!used[ei]) {
                    next_e = ei;
                    break;
                }
            }
            if (next_e == edges.size())
                break;
            cur_e = next_e;
        }

        if (pl.samples.size() >= 2)
            result.emplace_back(std::move(pl));
    };

    // Pass 1: start from all non-degree-2 vertices (open endpoints and T-junctions).
    for (const auto &[vid, inc] : adj) {
        if (inc.size() == 2)
            continue;
        for (size_t ei : inc) {
            if (!used[ei])
                build_chain(vid, ei);
        }
    }

    // Pass 2: remaining unused edges belong to pure closed loops (degree == 2 everywhere).
    for (size_t i = 0; i < edges.size(); ++i) {
        if (!used[i])
            build_chain(edges[i].v0, i);
    }

    return result;
}

// Compute barycentric coordinates of 2D point p in 2D triangle (a, b, c).
bool barycentric_2d(const Vec2d &p, const Vec2d &a, const Vec2d &b, const Vec2d &c, Vec3d &out_w)
{
    const Vec2d v0 = b - a;
    const Vec2d v1 = c - a;
    const Vec2d v2 = p - a;
    const double d00 = v0.dot(v0);
    const double d01 = v0.dot(v1);
    const double d11 = v1.dot(v1);
    const double d20 = v2.dot(v0);
    const double d21 = v2.dot(v1);
    const double denom = d00 * d11 - d01 * d01;
    if (std::abs(denom) < 1e-12)
        return false;
    const double v = (d11 * d20 - d01 * d21) / denom;
    const double w = (d00 * d21 - d01 * d20) / denom;
    const double u = 1.0 - v - w;
    out_w = Vec3d(u, v, w);
    return u >= -1e-4 && v >= -1e-4 && w >= -1e-4;
}

struct WorldTri {
    Vec3d v[3];
    Vec3f normal_obj;
};

// Lift a 2D world XY point onto the closest covering 3D triangle in `tris`, returning world XYZ + obj normal.
bool lift_xy_to_triangles(
    const Vec2d                 &xy_world,
    const std::vector<WorldTri> &tris,
    Vec3d                       &out_pos_world,
    Vec3f                       &out_normal_obj)
{
    bool found_inside = false;
    double best_z = std::numeric_limits<double>::max();
    Vec3f best_n(0.f, 0.f, -1.f);

    for (const WorldTri &t : tris) {
        Vec3d w;
        if (barycentric_2d(xy_world,
                           Vec2d(t.v[0].x(), t.v[0].y()),
                           Vec2d(t.v[1].x(), t.v[1].y()),
                           Vec2d(t.v[2].x(), t.v[2].y()),
                           w)) {
            const double z = w.x() * t.v[0].z() + w.y() * t.v[1].z() + w.z() * t.v[2].z();
            if (!found_inside || z < best_z) {
                found_inside = true;
                best_z       = z;
                best_n       = t.normal_obj;
            }
        }
    }

    if (found_inside) {
        out_pos_world  = Vec3d(xy_world.x(), xy_world.y(), best_z);
        out_normal_obj = best_n;
        return true;
    }

    // Fallback: closest triangle centroid in XY (handles boundary numerical rounding).
    double best_dist2 = std::numeric_limits<double>::max();
    for (const WorldTri &t : tris) {
        const Vec3d c = (t.v[0] + t.v[1] + t.v[2]) / 3.0;
        const double d2 = (Vec2d(c.x(), c.y()) - xy_world).squaredNorm();
        if (d2 < best_dist2) {
            best_dist2     = d2;
            out_pos_world  = Vec3d(xy_world.x(), xy_world.y(), c.z());
            out_normal_obj = t.normal_obj;
        }
    }
    return !tris.empty();
}

} // namespace

bool SolidLineWallParams::operator==(const SolidLineWallParams &rhs) const
{
    return float_eq(top_z_distance_mm, rhs.top_z_distance_mm) &&
           float_eq(bottom_z_distance_mm, rhs.bottom_z_distance_mm) &&
           line_count == rhs.line_count &&
           float_eq(line_width_mm, rhs.line_width_mm) &&
           float_eq(edge_xy_offset_mm, rhs.edge_xy_offset_mm) &&
           float_eq(xy_clearance_mm, rhs.xy_clearance_mm) &&
           conformal_top == rhs.conformal_top &&
           exact_top_z == rhs.exact_top_z &&
           build_plate_only == rhs.build_plate_only &&
           alternate_layer_direction == rhs.alternate_layer_direction &&
           float_eq(end_return_length_mm, rhs.end_return_length_mm) &&
           float_eq(base_foot_width_mm, rhs.base_foot_width_mm) &&
           base_foot_layers == rhs.base_foot_layers &&
           float_eq(stiffener_rib_spacing_mm, rhs.stiffener_rib_spacing_mm) &&
           float_eq(stiffener_rib_length_mm, rhs.stiffener_rib_length_mm) &&
           float_eq(wave_amplitude_mm, rhs.wave_amplitude_mm) &&
           float_eq(wave_wavelength_mm, rhs.wave_wavelength_mm) &&
           float_eq(wave_taper_top_mm, rhs.wave_taper_top_mm) &&
           face_projection_mode == rhs.face_projection_mode &&
           face_perimeter_merge_mode == rhs.face_perimeter_merge_mode;
}

bool TriangularFinParams::operator==(const TriangularFinParams &rhs) const
{
    return leg_count == rhs.leg_count &&
           include_center_leg == rhs.include_center_leg &&
           float_eq(leg_angle_deg, rhs.leg_angle_deg) &&
           longitudinal_mode == rhs.longitudinal_mode &&
           float_eq(fin_length_mm, rhs.fin_length_mm) &&
           float_eq(fin_tip_length_mm, rhs.fin_tip_length_mm) &&
           float_eq(fin_spacing_mm, rhs.fin_spacing_mm) &&
           leg_line_count == rhs.leg_line_count &&
           float_eq(line_width_mm, rhs.line_width_mm) &&
           float_eq(top_z_distance_mm, rhs.top_z_distance_mm) &&
           float_eq(bottom_z_distance_mm, rhs.bottom_z_distance_mm) &&
           float_eq(xy_clearance_mm, rhs.xy_clearance_mm) &&
           float_eq(tie_bar_interval_mm, rhs.tie_bar_interval_mm) &&
           float_eq(base_foot_width_mm, rhs.base_foot_width_mm) &&
           base_foot_layers == rhs.base_foot_layers &&
           exact_top_z == rhs.exact_top_z &&
           build_plate_only == rhs.build_plate_only &&
           alternate_layer_direction == rhs.alternate_layer_direction;
}

bool WallGussetParams::operator==(const WallGussetParams &rhs) const
{
    return float_eq(gusset_spacing_mm, rhs.gusset_spacing_mm) &&
           float_eq(edge_margin_mm, rhs.edge_margin_mm) &&
           float_eq(length_from_face_mm, rhs.length_from_face_mm) &&
           float_eq(gusset_angle_deg, rhs.gusset_angle_deg) &&
           float_eq(max_height_mm, rhs.max_height_mm) &&
           gusset_line_count == rhs.gusset_line_count &&
           float_eq(line_width_mm, rhs.line_width_mm) &&
           float_eq(top_z_distance_mm, rhs.top_z_distance_mm) &&
           exact_top_z == rhs.exact_top_z &&
           float_eq(top_lip_flat_mm, rhs.top_lip_flat_mm) &&
           float_eq(wall_xy_gap_mm, rhs.wall_xy_gap_mm) &&
           float_eq(wall_anchor_height_mm, rhs.wall_anchor_height_mm) &&
           float_eq(wall_anchor_gap_mm, rhs.wall_anchor_gap_mm) &&
           float_eq(wall_tack_tab_interval_mm, rhs.wall_tack_tab_interval_mm) &&
           float_eq(wall_tack_tab_height_mm, rhs.wall_tack_tab_height_mm) &&
           float_eq(top_contact_pad_length_mm, rhs.top_contact_pad_length_mm) &&
           alternate_layer_direction == rhs.alternate_layer_direction;
}

bool TypedZoneSupportParams::operator==(const TypedZoneSupportParams &rhs) const
{
    return style == rhs.style &&
           float_eq(top_z_distance_mm, rhs.top_z_distance_mm) &&
           interface_top_layers == rhs.interface_top_layers &&
           float_eq(tree_branch_angle_deg, rhs.tree_branch_angle_deg) &&
           build_plate_only_override == rhs.build_plate_only_override;
}

void PaintedSupportEntity::transform(const Transform3d &trsf)
{
    const Eigen::Matrix3d norm_mat = normal_matrix_from_linear(trsf.linear());

    for (PaintedSupportPolyline &pl : polylines) {
        for (PaintedSupportSample &s : pl.samples) {
            s.pos_obj = (trsf * s.pos_obj.cast<double>()).cast<float>();
            const Vec3d n = norm_mat * s.normal_obj.cast<double>();
            s.normal_obj = normalize_or_fallback(n.cast<float>(), Vec3f(0.f, 0.f, -1.f));
        }
    }

    for (Vec3f &p : region_points_obj)
        p = (trsf * p.cast<double>()).cast<float>();

    if (kind == PaintedSupportKind::WallGusset) {
        Vec3d ref_pt(0.0, 0.0, double(wall_bottom_z_obj));
        if (!polylines.empty() && !polylines.front().samples.empty()) {
            const Vec3f &s0 = polylines.front().samples.front().pos_obj;
            // Re-derive Z only from linear Z scaling + translation relative to origin when non-rotated;
            // when rotated, region_points_obj carries exact 3D wall bottom points.
            ref_pt = trsf * Vec3d(0.0, 0.0, double(wall_bottom_z_obj));
            (void)s0;
        } else {
            ref_pt = trsf * ref_pt;
        }
        wall_bottom_z_obj = float(ref_pt.z());
    }

    // Recompute 3D bounding box cleanly from transformed 3D geometry.
    region_bbox_obj = BoundingBoxf3();
    for (const PaintedSupportPolyline &pl : polylines)
        for (const PaintedSupportSample &s : pl.samples)
            region_bbox_obj.merge(s.pos_obj.cast<double>());
    for (const Vec3f &p : region_points_obj)
        region_bbox_obj.merge(p.cast<double>());

    // Transform XY overhang footprint if present (2D affine projection of XY linear + translation).
    if (!overhang_footprint_xy.empty()) {
        const Eigen::Matrix3d lin = trsf.linear();
        const Vec3d trans = trsf.translation();
        for (Polygon &poly : overhang_footprint_xy) {
            for (Point &pt : poly.points) {
                const Vec3d p3(unscale<double>(pt.x()), unscale<double>(pt.y()), 0.0);
                const Vec3d tp = lin * p3 + trans;
                pt = Point::new_scale(tp.x(), tp.y());
            }
            if (lin.topLeftCorner<2, 2>().determinant() < 0.0)
                poly.reverse();
        }
    }
}

void PaintedSupportEntity::translate(const Vec3d &delta)
{
    Transform3d trsf = Transform3d::Identity();
    trsf.translate(delta);
    transform(trsf);
}

void PaintedSupportEntity::scale(const Vec3d &versor)
{
    Transform3d trsf = Transform3d::Identity();
    trsf.scale(versor);
    transform(trsf);
}

void PaintedSupportEntity::rotate(double angle, Axis axis)
{
    Eigen::AngleAxisd aa(angle,
        axis == X ? Vec3d::UnitX() :
        axis == Y ? Vec3d::UnitY() :
                    Vec3d::UnitZ());
    Transform3d trsf = Transform3d::Identity();
    trsf.linear() = aa.toRotationMatrix();
    transform(trsf);
}

void PaintedSupportEntity::rotate(double angle, const Vec3d &axis)
{
    const double n = axis.norm();
    if (n <= EPSILON)
        return;
    Transform3d trsf = Transform3d::Identity();
    trsf.linear() = Eigen::AngleAxisd(angle, axis / n).toRotationMatrix();
    transform(trsf);
}

void PaintedSupportEntity::mirror(Axis axis)
{
    Vec3d s(1.0, 1.0, 1.0);
    if (axis == X) s.x() = -1.0;
    else if (axis == Y) s.y() = -1.0;
    else if (axis == Z) s.z() = -1.0;
    scale(s);
}

bool PaintedSupportEntity::operator==(const PaintedSupportEntity &rhs) const
{
    if (id != rhs.id || name != rhs.name || kind != rhs.kind ||
        polylines != rhs.polylines ||
        region_points_obj.size() != rhs.region_points_obj.size() ||
        !float_eq(wall_bottom_z_obj, rhs.wall_bottom_z_obj) ||
        !float_eq(auto_lip_reach_mm, rhs.auto_lip_reach_mm) ||
        volume_index != rhs.volume_index ||
        selected_facets != rhs.selected_facets ||
        solid_wall != rhs.solid_wall ||
        tri_fin != rhs.tri_fin ||
        wall_gusset != rhs.wall_gusset ||
        zone_params != rhs.zone_params)
        return false;

    for (size_t i = 0; i < region_points_obj.size(); ++i)
        if ((region_points_obj[i] - rhs.region_points_obj[i]).norm() >= float(EPSILON))
            return false;

    return overhang_footprint_xy == rhs.overhang_footprint_xy;
}

TriangularFinOverlapCheck check_triangular_fin_overlap_warning(
    double layer_height_mm,
    double leg_angle_deg,
    int    leg_line_count,
    double line_width_mm)
{
    TriangularFinOverlapCheck out;
    const double h = std::max(0.01, layer_height_mm);
    const double theta = std::clamp(leg_angle_deg, 0.0, 80.0) * (kPi / 180.0);
    const double w = std::max(0.1, line_width_mm) * std::max(1, leg_line_count);
    out.lateral_step_mm    = h * std::tan(theta);
    out.effective_width_mm = w;
    out.max_safe_step_mm   = 0.65 * w;
    out.warns              = out.lateral_step_mm > out.max_safe_step_mm + 1e-6;
    return out;
}

std::vector<PaintedSupportPolyline> extract_face_patch_polylines(
    const indexed_triangle_set          &its,
    const std::vector<std::vector<int>> &face_groups,
    const Transform3d                   &vol_to_obj,
    const Transform3d                   &obj_to_world_rot,
    FaceProjectionMode                   proj_mode,
    FacePerimeterMergeMode               merge_mode,
    double                               line_width_mm)
{
    std::vector<PaintedSupportPolyline> out;
    if (its.vertices.empty() || its.indices.empty() || face_groups.empty())
        return out;

    const Eigen::Matrix3d vol_norm_mat = normal_matrix_from_linear(vol_to_obj.linear());

    // Precompute object-space vertices once.
    std::vector<Vec3f> verts_obj(its.vertices.size());
    for (size_t i = 0; i < its.vertices.size(); ++i)
        verts_obj[i] = (vol_to_obj * its.vertices[i].cast<double>()).cast<float>();

    auto facet_normal_obj = [&](int fi) -> Vec3f {
        const stl_triangle_vertex_indices &tri = its.indices[fi];
        const Vec3d a = its.vertices[tri[0]].cast<double>();
        const Vec3d b = its.vertices[tri[1]].cast<double>();
        const Vec3d c = its.vertices[tri[2]].cast<double>();
        const Vec3d n = vol_norm_mat * (b - a).cross(c - a);
        return normalize_or_fallback(n.cast<float>(), Vec3f(0.f, 0.f, -1.f));
    };

    const bool want_perimeter  = (proj_mode == FaceProjectionMode::Perimeter || proj_mode == FaceProjectionMode::PerimeterAndCenterline);
    const bool want_centerline = (proj_mode == FaceProjectionMode::Centerline || proj_mode == FaceProjectionMode::PerimeterAndCenterline);

    if (want_perimeter) {
        // Track for every undirected edge: which groups touch it and how many facets within each group.
        struct EdgeIncidence {
            std::map<size_t, int> group_counts;
            int                   total_facets { 0 };
            Vec3f                 normal_sum { Vec3f::Zero() };
        };
        std::map<EdgeKey, EdgeIncidence> edge_map;

        for (size_t gi = 0; gi < face_groups.size(); ++gi) {
            std::set<int> unique_facets(face_groups[gi].begin(), face_groups[gi].end());
            for (int fi : unique_facets) {
                if (fi < 0 || fi >= int(its.indices.size()))
                    continue;
                const stl_triangle_vertex_indices &tri = its.indices[fi];
                const Vec3f n_obj = facet_normal_obj(fi);
                const int pairs[3][2] = { { tri[0], tri[1] }, { tri[1], tri[2] }, { tri[2], tri[0] } };
                for (const auto &pr : pairs) {
                    EdgeKey k(pr[0], pr[1]);
                    EdgeIncidence &inc = edge_map[k];
                    inc.group_counts[gi] += 1;
                    inc.total_facets     += 1;
                    inc.normal_sum       += n_obj;
                }
            }
        }

        std::vector<UniqueEdgeInfo> surviving_edges;
        surviving_edges.reserve(edge_map.size());
        for (const auto &[k, inc] : edge_map) {
            bool keep = false;
            if (merge_mode == FacePerimeterMergeMode::OuterPerimeterOnly) {
                // Only keep outer boundary of the union of ALL selected face groups.
                keep = (inc.total_facets == 1);
            } else {
                // MergeSharedSeam: keep outer edges (total_facets == 1) AND shared boundary seams
                // between distinct neighboring groups (each touching group has count == 1 on this edge),
                // emitting every shared seam EXACTLY ONCE so neighboring faces never double-extrude.
                if (inc.total_facets == 1) {
                    keep = true;
                } else if (inc.group_counts.size() >= 2) {
                    bool all_boundary_of_own_group = true;
                    for (const auto &[gi, cnt] : inc.group_counts) {
                        if (cnt != 1) {
                            all_boundary_of_own_group = false;
                            break;
                        }
                    }
                    keep = all_boundary_of_own_group;
                }
            }
            if (keep) {
                UniqueEdgeInfo info;
                info.v0             = k.a;
                info.v1             = k.b;
                info.avg_normal_obj = normalize_or_fallback(inc.normal_sum, Vec3f(0.f, 0.f, -1.f));
                surviving_edges.push_back(info);
            }
        }

        std::vector<PaintedSupportPolyline> perim_pls = chain_edges_into_polylines(surviving_edges, verts_obj);
        out.insert(out.end(), std::make_move_iterator(perim_pls.begin()), std::make_move_iterator(perim_pls.end()));
    }

    if (want_centerline) {
        const Transform3d world_to_obj = obj_to_world_rot.inverse();
        Polygons projected_tris;
        std::vector<WorldTri> world_tris;
        std::set<int> all_facets;
        for (const auto &grp : face_groups)
            all_facets.insert(grp.begin(), grp.end());

        projected_tris.reserve(all_facets.size());
        world_tris.reserve(all_facets.size());

        for (int fi : all_facets) {
            if (fi < 0 || fi >= int(its.indices.size()))
                continue;
            const stl_triangle_vertex_indices &tri = its.indices[fi];
            WorldTri wt;
            wt.normal_obj = facet_normal_obj(fi);
            Polygon poly;
            poly.points.reserve(3);
            for (int k = 0; k < 3; ++k) {
                wt.v[k] = obj_to_world_rot * verts_obj[tri[k]].cast<double>();
                poly.points.emplace_back(Point::new_scale(wt.v[k].x(), wt.v[k].y()));
            }
            const double area2 = poly.area();
            if (std::abs(area2) > double(SCALED_EPSILON) * double(SCALED_EPSILON)) {
                if (area2 < 0.0)
                    poly.reverse();
                projected_tris.emplace_back(std::move(poly));
                world_tris.push_back(wt);
            }
        }

        if (!projected_tris.empty()) {
            // Tiny close-up offset removes microscopic mesh cracks between adjacent faces before MedialAxis.
            const float weld_eps = float(scale_(0.02));
            ExPolygons unioned = union_ex(offset(projected_tris, weld_eps));
            unioned = offset_ex(unioned, -weld_eps);
            if (unioned.empty())
                unioned = union_ex(projected_tris);

            const double lw = std::max(0.2, line_width_mm);
            const double spur_min_len = std::max(0.8, 1.5 * lw);

            for (const ExPolygon &expoly : unioned) {
                BoundingBox bb = get_extents(expoly);
                const double diag_mm = unscale<double>(bb.size().cast<double>().norm());
                if (diag_mm < 0.2)
                    continue;

                Polylines medial_pls;
                Geometry::MedialAxis ma(
                    scale_(0.25 * lw),
                    scale_(std::max(diag_mm * 1.5, 4.0 * lw)),
                    expoly);
                ma.build(&medial_pls);

                // Compute max polyline length so short corner spurs can be pruned without wiping a short valid spine.
                double max_len_mm = 0.0;
                for (const Polyline &pl : medial_pls)
                    max_len_mm = std::max(max_len_mm, unscale<double>(pl.length()));

                std::vector<Polyline> kept;
                for (Polyline &pl : medial_pls) {
                    if (pl.points.size() < 2)
                        continue;
                    const double len_mm = unscale<double>(pl.length());
                    if (max_len_mm > spur_min_len * 1.5 && len_mm < spur_min_len)
                        continue;
                    pl.simplify(scale_(0.05));
                    kept.emplace_back(std::move(pl));
                }

                // Fallback for very simple rectangular/sliver polygons where MedialAxis filters out endpoints:
                // construct principal-axis centerline through polygon bounding extents.
                if (kept.empty()) {
                    const Vec2d sz(unscale<double>(bb.size().x()), unscale<double>(bb.size().y()));
                    const Vec2d mid(unscale<double>(bb.center().x()), unscale<double>(bb.center().y()));
                    Polyline fb;
                    constexpr int N = 8;
                    if (sz.x() >= sz.y()) {
                        for (int i = 0; i <= N; ++i) {
                            const double t = double(i) / double(N);
                            const double x = unscale<double>(bb.min.x()) + t * sz.x();
                            fb.points.emplace_back(Point::new_scale(x, mid.y()));
                        }
                    } else {
                        for (int i = 0; i <= N; ++i) {
                            const double t = double(i) / double(N);
                            const double y = unscale<double>(bb.min.y()) + t * sz.y();
                            fb.points.emplace_back(Point::new_scale(mid.x(), y));
                        }
                    }
                    kept.emplace_back(std::move(fb));
                }

                for (const Polyline &pl : kept) {
                    PaintedSupportPolyline out_pl;
                    out_pl.closed = (pl.points.size() >= 3 && pl.first_point() == pl.last_point());
                    const size_t count = out_pl.closed ? (pl.points.size() - 1) : pl.points.size();
                    out_pl.samples.reserve(count);
                    for (size_t i = 0; i < count; ++i) {
                        const Vec2d xy_w(unscale<double>(pl.points[i].x()), unscale<double>(pl.points[i].y()));
                        Vec3d pos_w;
                        Vec3f n_obj;
                        if (lift_xy_to_triangles(xy_w, world_tris, pos_w, n_obj)) {
                            PaintedSupportSample s;
                            s.pos_obj    = (world_to_obj * pos_w).cast<float>();
                            s.normal_obj = n_obj;
                            out_pl.samples.push_back(s);
                        }
                    }
                    if (out_pl.samples.size() >= 2)
                        out.emplace_back(std::move(out_pl));
                }
            }
        }
    }

    return out;
}

WallGussetFaceExtract extract_wall_gusset_span_from_face(
    const indexed_triangle_set &its,
    const std::vector<int>     &wall_facets,
    const Transform3d          &vol_to_obj,
    const Transform3d          &obj_to_world_rot)
{
    WallGussetFaceExtract res;
    if (its.vertices.empty() || its.indices.empty() || wall_facets.empty())
        return res;

    const Transform3d vol_to_world = obj_to_world_rot * vol_to_obj;
    const Eigen::Matrix3d vol_norm_obj   = normal_matrix_from_linear(vol_to_obj.linear());
    const Eigen::Matrix3d vol_norm_world = normal_matrix_from_linear(vol_to_world.linear());

    std::vector<Vec3f> verts_obj(its.vertices.size());
    std::vector<Vec3d> verts_world(its.vertices.size());
    for (size_t i = 0; i < its.vertices.size(); ++i) {
        const Vec3d v_obj = vol_to_obj * its.vertices[i].cast<double>();
        verts_obj[i]   = v_obj.cast<float>();
        verts_world[i] = obj_to_world_rot * v_obj;
    }

    std::set<int> selected_set(wall_facets.begin(), wall_facets.end());
    Vec3d avg_n_obj(0.0, 0.0, 0.0);
    Vec3d avg_n_world(0.0, 0.0, 0.0);
    double z_min_world = std::numeric_limits<double>::max();
    double z_max_world = -std::numeric_limits<double>::max();
    double z_min_obj   = std::numeric_limits<double>::max();

    struct BoundaryEdge {
        int count { 0 };
        Vec3f n_obj { Vec3f::Zero() };
    };
    std::map<EdgeKey, BoundaryEdge> patch_edges;

    for (int fi : selected_set) {
        if (fi < 0 || fi >= int(its.indices.size()))
            continue;
        const stl_triangle_vertex_indices &tri = its.indices[fi];
        const Vec3d a = its.vertices[tri[0]].cast<double>();
        const Vec3d b = its.vertices[tri[1]].cast<double>();
        const Vec3d c = its.vertices[tri[2]].cast<double>();
        const Vec3d cross_v = (b - a).cross(c - a);
        const double area = 0.5 * cross_v.norm();
        if (area < 1e-10)
            continue;

        const Vec3d n_obj = (vol_norm_obj * cross_v).normalized();
        const Vec3d n_w   = (vol_norm_world * cross_v).normalized();
        avg_n_obj   += n_obj * area;
        avg_n_world += n_w * area;

        for (int k = 0; k < 3; ++k) {
            z_min_world = std::min(z_min_world, verts_world[tri[k]].z());
            z_max_world = std::max(z_max_world, verts_world[tri[k]].z());
            z_min_obj   = std::min(z_min_obj, double(verts_obj[tri[k]].z()));
        }

        const int pairs[3][2] = { { tri[0], tri[1] }, { tri[1], tri[2] }, { tri[2], tri[0] } };
        for (const auto &pr : pairs) {
            EdgeKey k(pr[0], pr[1]);
            patch_edges[k].count += 1;
            patch_edges[k].n_obj += n_obj.cast<float>();
        }
    }

    if (z_min_world >= z_max_world - 1e-4)
        return res;

    res.avg_wall_normal_obj = normalize_or_fallback(avg_n_obj.cast<float>(), Vec3f(1.f, 0.f, 0.f));
    const Vec3d avg_nw = (avg_n_world.norm() > 1e-6) ? avg_n_world.normalized() : Vec3d(1.0, 0.0, 0.0);
    const Vec2d wall_n_xy = (Vec2d(avg_nw.x(), avg_nw.y()).norm() > 1e-6)
        ? Vec2d(avg_nw.x(), avg_nw.y()).normalized()
        : Vec2d(1.0, 0.0);

    res.wall_bottom_z_obj = float(z_min_obj);

    // Collect boundary edges near the top of the wall patch (horizontal or gently sloped top rim).
    const double wall_h = z_max_world - z_min_world;
    const double top_band = std::max(0.5, 0.15 * wall_h);
    std::vector<UniqueEdgeInfo> top_edges;
    std::set<int> top_verts;

    for (const auto &[k, be] : patch_edges) {
        if (be.count != 1)
            continue;
        const Vec3d &p0 = verts_world[k.a];
        const Vec3d &p1 = verts_world[k.b];
        const Vec3d d = p1 - p0;
        const double len = d.norm();
        if (len < 1e-4)
            continue;
        // Skip vertical side edges (|dz|/len > 0.7) and bottom edges.
        if (std::abs(d.z()) / len > 0.7)
            continue;
        const double mid_z = 0.5 * (p0.z() + p1.z());
        if (mid_z < z_max_world - top_band)
            continue;

        UniqueEdgeInfo ui;
        ui.v0             = k.a;
        ui.v1             = k.b;
        ui.avg_normal_obj = normalize_or_fallback(be.n_obj, res.avg_wall_normal_obj);
        top_edges.push_back(ui);
        top_verts.insert(k.a);
        top_verts.insert(k.b);
    }

    res.top_spans = chain_edges_into_polylines(top_edges, verts_obj);
    if (res.top_spans.empty())
        return res;

    // Auto-detect overhanging lip reach: scan downward-facing facets in the mesh near z_max_world
    // that lie outward along wall_n_xy from the top rim.
    double max_lip_reach = 0.0;
    double wall_plane_d  = 0.0;
    if (!top_verts.empty()) {
        for (int vi : top_verts)
            wall_plane_d += Vec2d(verts_world[vi].x(), verts_world[vi].y()).dot(wall_n_xy);
        wall_plane_d /= double(top_verts.size());

        for (size_t fi = 0; fi < its.indices.size(); ++fi) {
            if (selected_set.count(int(fi)))
                continue;
            const stl_triangle_vertex_indices &tri = its.indices[fi];
            const Vec3d a = its.vertices[tri[0]].cast<double>();
            const Vec3d b = its.vertices[tri[1]].cast<double>();
            const Vec3d c = its.vertices[tri[2]].cast<double>();
            const Vec3d nw = (vol_norm_world * (b - a).cross(c - a));
            if (nw.norm() < 1e-10)
                continue;
            // Downward-facing overhanging lip facet
            if (nw.normalized().z() > -0.5)
                continue;
            bool near_top_z = true;
            double tri_max_out = 0.0;
            for (int k = 0; k < 3; ++k) {
                const Vec3d &vw = verts_world[tri[k]];
                if (std::abs(vw.z() - z_max_world) > 1.5)
                    near_top_z = false;
                const double out_d = Vec2d(vw.x(), vw.y()).dot(wall_n_xy) - wall_plane_d;
                tri_max_out = std::max(tri_max_out, out_d);
            }
            if (near_top_z && tri_max_out > 0.5 && tri_max_out <= 60.0)
                max_lip_reach = std::max(max_lip_reach, tri_max_out);
        }
    }

    res.auto_lip_reach_mm = float(max_lip_reach);
    res.valid             = true;
    return res;
}

const char* painted_support_kind_to_string(PaintedSupportKind kind)
{
    switch (kind) {
    case PaintedSupportKind::Normal:        return "normal";
    case PaintedSupportKind::Tree:          return "tree";
    case PaintedSupportKind::SolidLineWall: return "solid_line_wall";
    case PaintedSupportKind::TriangularFin: return "triangular_fin";
    case PaintedSupportKind::WallGusset:    return "wall_gusset";
    }
    return "solid_line_wall";
}

PaintedSupportKind painted_support_kind_from_string(const std::string &s)
{
    if (s == "normal")          return PaintedSupportKind::Normal;
    if (s == "tree")            return PaintedSupportKind::Tree;
    if (s == "triangular_fin")  return PaintedSupportKind::TriangularFin;
    if (s == "wall_gusset")     return PaintedSupportKind::WallGusset;
    return PaintedSupportKind::SolidLineWall;
}

std::string painted_supports_entities_to_json(const PaintedSupportEntities &entities)
{
    nlohmann::json arr = nlohmann::json::array();
    for (const PaintedSupportEntity &e : entities) {
        nlohmann::json ej;
        ej["id"]                = e.id;
        ej["name"]              = e.name;
        ej["kind"]              = painted_support_kind_to_string(e.kind);
        ej["wall_bottom_z_obj"] = e.wall_bottom_z_obj;
        ej["auto_lip_reach_mm"] = e.auto_lip_reach_mm;
        ej["volume_index"]      = e.volume_index;

        if (!e.selected_facets.empty())
            ej["selected_facets"] = e.selected_facets;

        nlohmann::json pls_j = nlohmann::json::array();
        for (const PaintedSupportPolyline &pl : e.polylines) {
            nlohmann::json pj;
            pj["closed"] = pl.closed;
            nlohmann::json sj = nlohmann::json::array();
            for (const PaintedSupportSample &s : pl.samples) {
                sj.push_back({ s.pos_obj.x(), s.pos_obj.y(), s.pos_obj.z(),
                               s.normal_obj.x(), s.normal_obj.y(), s.normal_obj.z() });
            }
            pj["samples"] = std::move(sj);
            pls_j.push_back(std::move(pj));
        }
        ej["polylines"] = std::move(pls_j);

        if (!e.region_points_obj.empty()) {
            nlohmann::json rpj = nlohmann::json::array();
            for (const Vec3f &p : e.region_points_obj)
                rpj.push_back({ p.x(), p.y(), p.z() });
            ej["region_points_obj"] = std::move(rpj);
        }

        if (e.region_bbox_obj.defined) {
            ej["region_bbox_obj"] = {
                e.region_bbox_obj.min.x(), e.region_bbox_obj.min.y(), e.region_bbox_obj.min.z(),
                e.region_bbox_obj.max.x(), e.region_bbox_obj.max.y(), e.region_bbox_obj.max.z()
            };
        }

        if (!e.overhang_footprint_xy.empty()) {
            nlohmann::json fpj = nlohmann::json::array();
            for (const Polygon &poly : e.overhang_footprint_xy) {
                nlohmann::json pj = nlohmann::json::array();
                for (const Point &pt : poly.points)
                    pj.push_back({ int64_t(pt.x()), int64_t(pt.y()) });
                fpj.push_back(std::move(pj));
            }
            ej["overhang_footprint_xy"] = std::move(fpj);
        }

        ej["solid_wall"] = {
            { "top_z_distance_mm",         e.solid_wall.top_z_distance_mm },
            { "bottom_z_distance_mm",      e.solid_wall.bottom_z_distance_mm },
            { "line_count",                e.solid_wall.line_count },
            { "line_width_mm",             e.solid_wall.line_width_mm },
            { "edge_xy_offset_mm",         e.solid_wall.edge_xy_offset_mm },
            { "xy_clearance_mm",           e.solid_wall.xy_clearance_mm },
            { "conformal_top",             e.solid_wall.conformal_top },
            { "exact_top_z",               e.solid_wall.exact_top_z },
            { "build_plate_only",          e.solid_wall.build_plate_only },
            { "alternate_layer_direction", e.solid_wall.alternate_layer_direction },
            { "end_return_length_mm",      e.solid_wall.end_return_length_mm },
            { "base_foot_width_mm",        e.solid_wall.base_foot_width_mm },
            { "base_foot_layers",          e.solid_wall.base_foot_layers },
            { "stiffener_rib_spacing_mm",  e.solid_wall.stiffener_rib_spacing_mm },
            { "stiffener_rib_length_mm",   e.solid_wall.stiffener_rib_length_mm },
            { "wave_amplitude_mm",         e.solid_wall.wave_amplitude_mm },
            { "wave_wavelength_mm",        e.solid_wall.wave_wavelength_mm },
            { "wave_taper_top_mm",         e.solid_wall.wave_taper_top_mm },
            { "face_projection_mode",      int(e.solid_wall.face_projection_mode) },
            { "face_perimeter_merge_mode", int(e.solid_wall.face_perimeter_merge_mode) },
        };

        ej["tri_fin"] = {
            { "leg_count",                 e.tri_fin.leg_count },
            { "include_center_leg",        e.tri_fin.include_center_leg },
            { "leg_angle_deg",             e.tri_fin.leg_angle_deg },
            { "longitudinal_mode",         int(e.tri_fin.longitudinal_mode) },
            { "fin_length_mm",             e.tri_fin.fin_length_mm },
            { "fin_tip_length_mm",         e.tri_fin.fin_tip_length_mm },
            { "fin_spacing_mm",            e.tri_fin.fin_spacing_mm },
            { "leg_line_count",            e.tri_fin.leg_line_count },
            { "line_width_mm",             e.tri_fin.line_width_mm },
            { "top_z_distance_mm",         e.tri_fin.top_z_distance_mm },
            { "bottom_z_distance_mm",      e.tri_fin.bottom_z_distance_mm },
            { "xy_clearance_mm",           e.tri_fin.xy_clearance_mm },
            { "tie_bar_interval_mm",       e.tri_fin.tie_bar_interval_mm },
            { "base_foot_width_mm",        e.tri_fin.base_foot_width_mm },
            { "base_foot_layers",          e.tri_fin.base_foot_layers },
            { "exact_top_z",               e.tri_fin.exact_top_z },
            { "build_plate_only",          e.tri_fin.build_plate_only },
            { "alternate_layer_direction", e.tri_fin.alternate_layer_direction },
        };

        ej["wall_gusset"] = {
            { "gusset_spacing_mm",         e.wall_gusset.gusset_spacing_mm },
            { "edge_margin_mm",            e.wall_gusset.edge_margin_mm },
            { "length_from_face_mm",       e.wall_gusset.length_from_face_mm },
            { "gusset_angle_deg",          e.wall_gusset.gusset_angle_deg },
            { "max_height_mm",             e.wall_gusset.max_height_mm },
            { "gusset_line_count",         e.wall_gusset.gusset_line_count },
            { "line_width_mm",             e.wall_gusset.line_width_mm },
            { "top_z_distance_mm",         e.wall_gusset.top_z_distance_mm },
            { "exact_top_z",               e.wall_gusset.exact_top_z },
            { "top_lip_flat_mm",           e.wall_gusset.top_lip_flat_mm },
            { "wall_xy_gap_mm",            e.wall_gusset.wall_xy_gap_mm },
            { "wall_anchor_height_mm",     e.wall_gusset.wall_anchor_height_mm },
            { "wall_anchor_gap_mm",        e.wall_gusset.wall_anchor_gap_mm },
            { "wall_tack_tab_interval_mm", e.wall_gusset.wall_tack_tab_interval_mm },
            { "wall_tack_tab_height_mm",   e.wall_gusset.wall_tack_tab_height_mm },
            { "top_contact_pad_length_mm", e.wall_gusset.top_contact_pad_length_mm },
            { "alternate_layer_direction", e.wall_gusset.alternate_layer_direction },
        };

        ej["zone_params"] = {
            { "style",                     e.zone_params.style },
            { "top_z_distance_mm",         e.zone_params.top_z_distance_mm },
            { "interface_top_layers",      e.zone_params.interface_top_layers },
            { "tree_branch_angle_deg",     e.zone_params.tree_branch_angle_deg },
            { "build_plate_only_override", e.zone_params.build_plate_only_override },
        };

        arr.push_back(std::move(ej));
    }
    return arr.dump();
}

PaintedSupportEntities painted_supports_entities_from_json(const std::string &json_str)
{
    PaintedSupportEntities result;
    if (json_str.empty())
        return result;

    try {
        const nlohmann::json arr = nlohmann::json::parse(json_str);
        if (!arr.is_array())
            return result;

        for (const auto &ej : arr) {
            if (!ej.is_object())
                continue;
            PaintedSupportEntity e;
            e.id                = ej.value("id", uint32_t(0));
            e.name              = ej.value("name", std::string{});
            e.kind              = painted_support_kind_from_string(ej.value("kind", std::string("solid_line_wall")));
            e.wall_bottom_z_obj = ej.value("wall_bottom_z_obj", 0.0f);
            e.auto_lip_reach_mm = ej.value("auto_lip_reach_mm", 0.0f);
            e.volume_index      = ej.value("volume_index", -1);

            if (ej.contains("selected_facets") && ej["selected_facets"].is_array())
                e.selected_facets = ej["selected_facets"].get<std::vector<int>>();

            if (ej.contains("polylines") && ej["polylines"].is_array()) {
                for (const auto &pj : ej["polylines"]) {
                    if (!pj.is_object())
                        continue;
                    PaintedSupportPolyline pl;
                    pl.closed = pj.value("closed", false);
                    if (pj.contains("samples") && pj["samples"].is_array()) {
                        for (const auto &sj : pj["samples"]) {
                            if (sj.is_array() && sj.size() == 6) {
                                PaintedSupportSample s;
                                s.pos_obj    = Vec3f(sj[0].get<float>(), sj[1].get<float>(), sj[2].get<float>());
                                s.normal_obj = Vec3f(sj[3].get<float>(), sj[4].get<float>(), sj[5].get<float>());
                                pl.samples.push_back(s);
                            }
                        }
                    }
                    if (!pl.samples.empty())
                        e.polylines.emplace_back(std::move(pl));
                }
            }

            if (ej.contains("region_points_obj") && ej["region_points_obj"].is_array()) {
                for (const auto &rp : ej["region_points_obj"]) {
                    if (rp.is_array() && rp.size() == 3)
                        e.region_points_obj.emplace_back(rp[0].get<float>(), rp[1].get<float>(), rp[2].get<float>());
                }
            }

            if (ej.contains("region_bbox_obj") && ej["region_bbox_obj"].is_array() && ej["region_bbox_obj"].size() == 6) {
                e.region_bbox_obj = BoundingBoxf3(
                    Vec3d(ej["region_bbox_obj"][0].get<double>(), ej["region_bbox_obj"][1].get<double>(), ej["region_bbox_obj"][2].get<double>()),
                    Vec3d(ej["region_bbox_obj"][3].get<double>(), ej["region_bbox_obj"][4].get<double>(), ej["region_bbox_obj"][5].get<double>()));
            }

            if (ej.contains("overhang_footprint_xy") && ej["overhang_footprint_xy"].is_array()) {
                for (const auto &poly_j : ej["overhang_footprint_xy"]) {
                    if (!poly_j.is_array())
                        continue;
                    Polygon poly;
                    poly.points.reserve(poly_j.size());
                    for (const auto &pt_j : poly_j) {
                        if (pt_j.is_array() && pt_j.size() == 2)
                            poly.points.emplace_back(coord_t(pt_j[0].get<int64_t>()), coord_t(pt_j[1].get<int64_t>()));
                    }
                    if (!poly.empty())
                        e.overhang_footprint_xy.emplace_back(std::move(poly));
                }
            }

            if (ej.contains("solid_wall") && ej["solid_wall"].is_object()) {
                const auto &sw = ej["solid_wall"];
                e.solid_wall.top_z_distance_mm         = sw.value("top_z_distance_mm", e.solid_wall.top_z_distance_mm);
                e.solid_wall.bottom_z_distance_mm      = sw.value("bottom_z_distance_mm", e.solid_wall.bottom_z_distance_mm);
                e.solid_wall.line_count                = sw.value("line_count", e.solid_wall.line_count);
                e.solid_wall.line_width_mm             = sw.value("line_width_mm", e.solid_wall.line_width_mm);
                e.solid_wall.edge_xy_offset_mm         = sw.value("edge_xy_offset_mm", e.solid_wall.edge_xy_offset_mm);
                e.solid_wall.xy_clearance_mm           = sw.value("xy_clearance_mm", e.solid_wall.xy_clearance_mm);
                e.solid_wall.conformal_top             = sw.value("conformal_top", e.solid_wall.conformal_top);
                e.solid_wall.exact_top_z               = sw.value("exact_top_z", e.solid_wall.exact_top_z);
                e.solid_wall.build_plate_only          = sw.value("build_plate_only", e.solid_wall.build_plate_only);
                e.solid_wall.alternate_layer_direction = sw.value("alternate_layer_direction", e.solid_wall.alternate_layer_direction);
                e.solid_wall.end_return_length_mm      = sw.value("end_return_length_mm", e.solid_wall.end_return_length_mm);
                e.solid_wall.base_foot_width_mm        = sw.value("base_foot_width_mm", e.solid_wall.base_foot_width_mm);
                e.solid_wall.base_foot_layers          = sw.value("base_foot_layers", e.solid_wall.base_foot_layers);
                e.solid_wall.stiffener_rib_spacing_mm  = sw.value("stiffener_rib_spacing_mm", e.solid_wall.stiffener_rib_spacing_mm);
                e.solid_wall.stiffener_rib_length_mm   = sw.value("stiffener_rib_length_mm", e.solid_wall.stiffener_rib_length_mm);
                e.solid_wall.wave_amplitude_mm         = sw.value("wave_amplitude_mm", e.solid_wall.wave_amplitude_mm);
                e.solid_wall.wave_wavelength_mm        = sw.value("wave_wavelength_mm", e.solid_wall.wave_wavelength_mm);
                e.solid_wall.wave_taper_top_mm         = sw.value("wave_taper_top_mm", e.solid_wall.wave_taper_top_mm);
                e.solid_wall.face_projection_mode      = FaceProjectionMode(sw.value("face_projection_mode", int(e.solid_wall.face_projection_mode)));
                e.solid_wall.face_perimeter_merge_mode = FacePerimeterMergeMode(sw.value("face_perimeter_merge_mode", int(e.solid_wall.face_perimeter_merge_mode)));
            }

            if (ej.contains("tri_fin") && ej["tri_fin"].is_object()) {
                const auto &tf = ej["tri_fin"];
                e.tri_fin.leg_count                 = tf.value("leg_count", e.tri_fin.leg_count);
                e.tri_fin.include_center_leg        = tf.value("include_center_leg", e.tri_fin.include_center_leg);
                e.tri_fin.leg_angle_deg             = tf.value("leg_angle_deg", e.tri_fin.leg_angle_deg);
                e.tri_fin.longitudinal_mode         = TriangularLongitudinalMode(tf.value("longitudinal_mode", int(e.tri_fin.longitudinal_mode)));
                e.tri_fin.fin_length_mm             = tf.value("fin_length_mm", e.tri_fin.fin_length_mm);
                e.tri_fin.fin_tip_length_mm         = tf.value("fin_tip_length_mm", e.tri_fin.fin_tip_length_mm);
                e.tri_fin.fin_spacing_mm            = tf.value("fin_spacing_mm", e.tri_fin.fin_spacing_mm);
                e.tri_fin.leg_line_count            = tf.value("leg_line_count", e.tri_fin.leg_line_count);
                e.tri_fin.line_width_mm             = tf.value("line_width_mm", e.tri_fin.line_width_mm);
                e.tri_fin.top_z_distance_mm         = tf.value("top_z_distance_mm", e.tri_fin.top_z_distance_mm);
                e.tri_fin.bottom_z_distance_mm      = tf.value("bottom_z_distance_mm", e.tri_fin.bottom_z_distance_mm);
                e.tri_fin.xy_clearance_mm           = tf.value("xy_clearance_mm", e.tri_fin.xy_clearance_mm);
                e.tri_fin.tie_bar_interval_mm       = tf.value("tie_bar_interval_mm", e.tri_fin.tie_bar_interval_mm);
                e.tri_fin.base_foot_width_mm        = tf.value("base_foot_width_mm", e.tri_fin.base_foot_width_mm);
                e.tri_fin.base_foot_layers          = tf.value("base_foot_layers", e.tri_fin.base_foot_layers);
                e.tri_fin.exact_top_z               = tf.value("exact_top_z", e.tri_fin.exact_top_z);
                e.tri_fin.build_plate_only          = tf.value("build_plate_only", e.tri_fin.build_plate_only);
                e.tri_fin.alternate_layer_direction = tf.value("alternate_layer_direction", e.tri_fin.alternate_layer_direction);
            }

            if (ej.contains("wall_gusset") && ej["wall_gusset"].is_object()) {
                const auto &wg = ej["wall_gusset"];
                e.wall_gusset.gusset_spacing_mm         = wg.value("gusset_spacing_mm", e.wall_gusset.gusset_spacing_mm);
                e.wall_gusset.edge_margin_mm            = wg.value("edge_margin_mm", e.wall_gusset.edge_margin_mm);
                e.wall_gusset.length_from_face_mm       = wg.value("length_from_face_mm", e.wall_gusset.length_from_face_mm);
                e.wall_gusset.gusset_angle_deg          = wg.value("gusset_angle_deg", e.wall_gusset.gusset_angle_deg);
                e.wall_gusset.max_height_mm             = wg.value("max_height_mm", e.wall_gusset.max_height_mm);
                e.wall_gusset.gusset_line_count         = wg.value("gusset_line_count", e.wall_gusset.gusset_line_count);
                e.wall_gusset.line_width_mm             = wg.value("line_width_mm", e.wall_gusset.line_width_mm);
                e.wall_gusset.top_z_distance_mm         = wg.value("top_z_distance_mm", e.wall_gusset.top_z_distance_mm);
                e.wall_gusset.exact_top_z               = wg.value("exact_top_z", e.wall_gusset.exact_top_z);
                e.wall_gusset.top_lip_flat_mm           = wg.value("top_lip_flat_mm", e.wall_gusset.top_lip_flat_mm);
                e.wall_gusset.wall_xy_gap_mm            = wg.value("wall_xy_gap_mm", e.wall_gusset.wall_xy_gap_mm);
                e.wall_gusset.wall_anchor_height_mm     = wg.value("wall_anchor_height_mm", e.wall_gusset.wall_anchor_height_mm);
                e.wall_gusset.wall_anchor_gap_mm        = wg.value("wall_anchor_gap_mm", e.wall_gusset.wall_anchor_gap_mm);
                e.wall_gusset.wall_tack_tab_interval_mm = wg.value("wall_tack_tab_interval_mm", e.wall_gusset.wall_tack_tab_interval_mm);
                e.wall_gusset.wall_tack_tab_height_mm   = wg.value("wall_tack_tab_height_mm", e.wall_gusset.wall_tack_tab_height_mm);
                e.wall_gusset.top_contact_pad_length_mm = wg.value("top_contact_pad_length_mm", e.wall_gusset.top_contact_pad_length_mm);
                e.wall_gusset.alternate_layer_direction = wg.value("alternate_layer_direction", e.wall_gusset.alternate_layer_direction);
            }

            if (ej.contains("zone_params") && ej["zone_params"].is_object()) {
                const auto &zp = ej["zone_params"];
                e.zone_params.style                     = zp.value("style", e.zone_params.style);
                e.zone_params.top_z_distance_mm         = zp.value("top_z_distance_mm", e.zone_params.top_z_distance_mm);
                e.zone_params.interface_top_layers      = zp.value("interface_top_layers", e.zone_params.interface_top_layers);
                e.zone_params.tree_branch_angle_deg     = zp.value("tree_branch_angle_deg", e.zone_params.tree_branch_angle_deg);
                e.zone_params.build_plate_only_override = zp.value("build_plate_only_override", e.zone_params.build_plate_only_override);
            }

            if (e.id != 0)
                result.emplace_back(std::move(e));
        }
    } catch (...) {
        // Ignore malformed JSON gracefully to preserve project loading resilience.
    }
    return result;
}

} // namespace Slic3r
