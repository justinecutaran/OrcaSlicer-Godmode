#include "SupportPaintSelector.hpp"

#include "../libslic3r.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace Slic3r {

namespace {

inline float deg_to_rad(float deg) { return deg * float(M_PI / 180.0); }

inline uint64_t make_edge_key(int a, int b)
{
    const uint32_t lo = uint32_t(std::min(a, b));
    const uint32_t hi = uint32_t(std::max(a, b));
    return (uint64_t(lo) << 32) | uint64_t(hi);
}

inline Vec3f compute_world_normal(const Matrix3f &normal_mat, const Vec3f &local_n)
{
    Vec3f wn = normal_mat * local_n;
    const float len = wn.norm();
    return (len > 1e-7f) ? Vec3f(wn / len) : Vec3f(Vec3f::Zero());
}

inline float point_to_segment_dist_sq(const Vec3f &p, const Vec3f &a, const Vec3f &b)
{
    const Vec3f ab = b - a;
    const float ab_len_sq = ab.squaredNorm();
    if (ab_len_sq <= 1e-12f)
        return (p - a).squaredNorm();
    const float t = std::clamp((p - a).dot(ab) / ab_len_sq, 0.0f, 1.0f);
    const Vec3f proj = a + t * ab;
    return (p - proj).squaredNorm();
}

struct DynamicMeshClassifier {
    const SupportPaintMeshCache &cache;
    Transform3d                  trafo_matrix;
    Matrix3f                     normal_mat;
    Vec3f                        up_dir;
    Vec3f                        down_dir;
    float                        crease_angle_rad;
    float                        overhang_cos_limit;
    std::vector<Vec3f>           world_normals;
    std::vector<uint8_t>         is_overhang_face;

    DynamicMeshClassifier(
        const SupportPaintMeshCache &c,
        const Transform3d           &trafo,
        const Vec3f                 &up,
        float                        crease_deg,
        float                        overhang_deg)
        : cache(c)
        , trafo_matrix(trafo)
        , normal_mat(support_paint_normal_matrix(trafo))
        , up_dir(up.normalized())
        , down_dir(-up.normalized())
        , crease_angle_rad(deg_to_rad(std::clamp(crease_deg, 0.0f, 180.0f)))
        , overhang_cos_limit(std::cos(deg_to_rad(std::clamp(overhang_deg, 0.0f, 89.9f))) - 1e-4f)
    {
        const size_t nf = cache.face_normals.size();
        world_normals.resize(nf);
        is_overhang_face.resize(nf, 0);
        for (size_t f = 0; f < nf; ++f) {
            const Vec3f wn = compute_world_normal(normal_mat, cache.face_normals[f]);
            world_normals[f] = wn;
            if (wn.dot(down_dir) >= overhang_cos_limit)
                is_overhang_face[f] = 1;
        }
    }

    Vec3f world_pos(int v) const
    {
        return (trafo_matrix * cache.its->vertices[v].cast<double>()).cast<float>();
    }

    bool is_crease_edge(int e_idx) const
    {
        const SupportPaintEdge &e = cache.all_edges[e_idx];
        if (e.is_boundary || e.f1 < 0)
            return true;
        if (e.dihedral_rad >= crease_angle_rad - 1e-4f)
            return true;
        // Overhang-boundary edge: exactly one adjacent triangle is an overhang.
        if (is_overhang_face[e.f0] != is_overhang_face[e.f1])
            return true;
        return false;
    }

    bool is_edge_overhang_or_lower_rim(int e_idx) const
    {
        const SupportPaintEdge &e = cache.all_edges[e_idx];
        if (e.f0 >= 0 && is_overhang_face[e.f0])
            return true;
        if (e.f1 >= 0 && is_overhang_face[e.f1])
            return true;

        // Lower-rim check: every opposite vertex of adjacent facets lies >= edge height along up_dir.
        const Vec3f p0 = world_pos(e.v0);
        const Vec3f p1 = world_pos(e.v1);
        const float edge_h = 0.5f * (p0.dot(up_dir) + p1.dot(up_dir));
        auto facet_opposite_is_higher = [&](int f) {
            if (f < 0)
                return true;
            const stl_triangle_vertex_indices &tri = cache.its->indices[f];
            for (int k = 0; k < 3; ++k) {
                const int v = tri[k];
                if (v == e.v0 || v == e.v1)
                    continue;
                if (world_pos(v).dot(up_dir) < edge_h - 1e-3f)
                    return false;
            }
            return true;
        };
        // Require at least one adjacent vertex strictly above so horizontal top rims never pass.
        auto facet_opposite_strictly_higher = [&](int f) {
            if (f < 0)
                return false;
            const stl_triangle_vertex_indices &tri = cache.its->indices[f];
            for (int k = 0; k < 3; ++k) {
                const int v = tri[k];
                if (v == e.v0 || v == e.v1)
                    continue;
                if (world_pos(v).dot(up_dir) > edge_h + 1e-3f)
                    return true;
            }
            return false;
        };
        return facet_opposite_is_higher(e.f0) && facet_opposite_is_higher(e.f1)
            && (facet_opposite_strictly_higher(e.f0) || facet_opposite_strictly_higher(e.f1));
    }

    bool is_local_z_minimum(int v) const
    {
        const auto &inc_edges = cache.vertex_edges[v];
        if (inc_edges.empty())
            return false;
        const float vh = world_pos(v).dot(up_dir);
        bool has_strictly_higher = false;
        for (int e_idx : inc_edges) {
            const SupportPaintEdge &e = cache.all_edges[e_idx];
            const int nb = (e.v0 == v) ? e.v1 : e.v0;
            const float nbh = world_pos(nb).dot(up_dir);
            if (nbh < vh - 1e-3f)
                return false;
            if (nbh > vh + 1e-3f)
                has_strictly_higher = true;
        }
        return has_strictly_higher;
    }

    int count_crease_edges_at_vertex(int v) const
    {
        int cnt = 0;
        for (int e_idx : cache.vertex_edges[v])
            if (is_crease_edge(e_idx))
                ++cnt;
        return cnt;
    }

    bool is_corner_vertex(int v) const
    {
        if (count_crease_edges_at_vertex(v) >= 3)
            return true;

        // Sharp downward-pointing tip (e.g. inverted pyramid/cone apex):
        // all incident facets face downward AND vertex is a local minimum along up_dir.
        const auto &inc_f = cache.vertex_facets[v];
        if (!inc_f.empty()) {
            bool all_downward = true;
            for (int f : inc_f) {
                if (world_normals[f].dot(down_dir) <= 0.05f) {
                    all_downward = false;
                    break;
                }
            }
            if (all_downward && is_local_z_minimum(v))
                return true;
        }

        // High discrete Gaussian curvature (angle defect >= 0.35 rad ~ 20 deg) on interior vertices.
        bool has_boundary = false;
        for (int e_idx : cache.vertex_edges[v])
            if (cache.all_edges[e_idx].is_boundary)
                has_boundary = true;
        if (!has_boundary && !inc_f.empty()) {
            const float angle_defect = std::abs(float(2.0 * M_PI) - cache.vertex_angle_sum[v]);
            if (angle_defect >= 0.35f)
                return true;
        }
        return false;
    }

    bool is_corner_overhang_or_lower_rim(int v) const
    {
        for (int f : cache.vertex_facets[v])
            if (is_overhang_face[f])
                return true;
        return is_local_z_minimum(v);
    }
};

} // namespace

Matrix3f support_paint_normal_matrix(const Transform3d &trafo_no_translate)
{
    const Matrix3d lin = trafo_no_translate.linear();
    const double det = lin.determinant();
    if (std::abs(det) < 1e-12)
        return Matrix3f::Identity();
    return lin.inverse().transpose().cast<float>();
}

void SupportPaintMeshCache::build(const indexed_triangle_set &mesh_its)
{
    its = &mesh_its;
    const size_t nf = mesh_its.indices.size();
    const size_t nv = mesh_its.vertices.size();

    face_neighbors = its_face_neighbors(mesh_its);
    face_normals.resize(nf);
    face_centroids.resize(nf);
    facet_edges.assign(nf, Vec3i32(-1, -1, -1));
    vertex_edges.assign(nv, {});
    vertex_facets.assign(nv, {});
    vertex_angle_sum.assign(nv, 0.0f);
    all_edges.clear();

    for (size_t f = 0; f < nf; ++f) {
        const stl_triangle_vertex_indices &tri = mesh_its.indices[f];
        const Vec3f &p0 = mesh_its.vertices[tri[0]];
        const Vec3f &p1 = mesh_its.vertices[tri[1]];
        const Vec3f &p2 = mesh_its.vertices[tri[2]];

        const Vec3f n = (p1 - p0).cross(p2 - p0);
        const float n_len = n.norm();
        face_normals[f]   = (n_len > 1e-9f) ? Vec3f(n / n_len) : Vec3f(Vec3f::Zero());
        face_centroids[f] = (p0 + p1 + p2) * (1.0f / 3.0f);

        for (int k = 0; k < 3; ++k) {
            const int v = tri[k];
            vertex_facets[v].push_back(int(f));
            const Vec3f &va = mesh_its.vertices[tri[k]];
            const Vec3f &vb = mesh_its.vertices[tri[(k + 1) % 3]];
            const Vec3f &vc = mesh_its.vertices[tri[(k + 2) % 3]];
            const Vec3f e1 = vb - va;
            const Vec3f e2 = vc - va;
            const float l1 = e1.norm();
            const float l2 = e2.norm();
            if (l1 > 1e-9f && l2 > 1e-9f) {
                const float c = std::clamp(e1.dot(e2) / (l1 * l2), -1.0f, 1.0f);
                vertex_angle_sum[v] += std::acos(c);
            }
        }
    }

    std::unordered_map<uint64_t, int> edge_map;
    edge_map.reserve(nf * 3 / 2 + 16);

    for (size_t f = 0; f < nf; ++f) {
        const stl_triangle_vertex_indices &tri = mesh_its.indices[f];
        for (int k = 0; k < 3; ++k) {
            const int a = tri[k];
            const int b = tri[(k + 1) % 3];
            const uint64_t key = make_edge_key(a, b);
            auto it = edge_map.find(key);
            if (it == edge_map.end()) {
                const int e_idx = int(all_edges.size());
                SupportPaintEdge e;
                e.v0          = std::min(a, b);
                e.v1          = std::max(a, b);
                e.f0          = int(f);
                e.f1          = -1;
                e.is_boundary = true;
                all_edges.push_back(e);
                edge_map.emplace(key, e_idx);
                facet_edges[f][k] = e_idx;
                vertex_edges[e.v0].push_back(e_idx);
                vertex_edges[e.v1].push_back(e_idx);
            } else {
                const int e_idx = it->second;
                SupportPaintEdge &e = all_edges[e_idx];
                if (e.f1 < 0) {
                    e.f1          = int(f);
                    e.is_boundary = false;
                    const float d = std::clamp(face_normals[e.f0].dot(face_normals[e.f1]), -1.0f, 1.0f);
                    e.dihedral_rad = std::acos(d);
                }
                facet_edges[f][k] = e_idx;
            }
        }
    }
}

std::vector<int> select_face_patch(
    const SupportPaintMeshCache &cache,
    int                          start_facet,
    const Transform3d           &trafo_no_translate,
    const Vec3f                 &up_dir,
    float                        coplanar_angle_deg,
    bool                         undersides_only,
    float                        overhang_angle_deg)
{
    if (cache.empty() || start_facet < 0 || start_facet >= int(cache.face_normals.size()))
        return {};

    const Matrix3f normal_mat = support_paint_normal_matrix(trafo_no_translate);
    const Vec3f    down_dir   = -up_dir.normalized();
    const float    coplanar_cos = std::cos(deg_to_rad(std::clamp(coplanar_angle_deg, 0.0f, 90.0f))) - 1e-5f;
    const float    overhang_cos = std::cos(deg_to_rad(std::clamp(overhang_angle_deg, 0.0f, 89.9f))) - 1e-4f;

    auto world_n = [&](int f) { return compute_world_normal(normal_mat, cache.face_normals[f]); };
    auto is_underside = [&](const Vec3f &wn) { return wn.dot(down_dir) >= overhang_cos; };

    const Vec3f start_wn = world_n(start_facet);
    if (undersides_only && !is_underside(start_wn))
        return {};

    std::vector<uint8_t> visited(cache.face_normals.size(), 0);
    std::queue<int>      q;
    std::vector<int>     result;

    visited[start_facet] = 1;
    q.push(start_facet);

    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        result.push_back(cur);

        const Vec3f cur_wn = world_n(cur);
        const Vec3i32 &nbs = cache.face_neighbors[cur];
        for (int k = 0; k < 3; ++k) {
            const int nb = nbs[k];
            if (nb < 0 || visited[nb])
                continue;
            const Vec3f nb_wn = world_n(nb);
            if (cur_wn.dot(nb_wn) < coplanar_cos)
                continue;
            if (undersides_only && !is_underside(nb_wn))
                continue;
            visited[nb] = 1;
            q.push(nb);
        }
    }

    std::sort(result.begin(), result.end());
    return result;
}

std::vector<int> select_all_underside_faces(
    const SupportPaintMeshCache &cache,
    const Transform3d           &trafo_no_translate,
    const Vec3f                 &up_dir,
    float                        overhang_angle_deg)
{
    if (cache.empty())
        return {};

    const Matrix3f normal_mat   = support_paint_normal_matrix(trafo_no_translate);
    const Vec3f    down_dir     = -up_dir.normalized();
    const float    overhang_cos = std::cos(deg_to_rad(std::clamp(overhang_angle_deg, 0.0f, 89.9f))) - 1e-4f;

    std::vector<int> out;
    out.reserve(cache.face_normals.size() / 4);
    for (size_t f = 0; f < cache.face_normals.size(); ++f) {
        if (compute_world_normal(normal_mat, cache.face_normals[f]).dot(down_dir) >= overhang_cos)
            out.push_back(int(f));
    }
    return out;
}

std::vector<int> select_all_flat_ceilings(
    const SupportPaintMeshCache &cache,
    const Transform3d           &trafo_no_translate,
    const Vec3f                 &up_dir,
    float                        max_tilt_deg)
{
    return select_all_underside_faces(cache, trafo_no_translate, up_dir, std::clamp(max_tilt_deg, 0.0f, 45.0f));
}

EdgeCornerPickResult pick_edge_or_corner(
    const SupportPaintMeshCache &cache,
    const Vec3f                 &ray_hit_mesh_space,
    int                          /*hit_facet*/,
    const Transform3d           &trafo_matrix,
    const Vec3f                 &up_dir,
    const EdgeCornerPickParams  &params)
{
    EdgeCornerPickResult res;
    if (cache.empty())
        return res;

    const DynamicMeshClassifier cls(cache, trafo_matrix, up_dir, params.crease_angle_deg, params.overhang_angle_deg);
    const Vec3f hit_world = (trafo_matrix * ray_hit_mesh_space.cast<double>()).cast<float>();
    const float search_r  = std::max(0.1f, params.search_radius_mm);

    // 1. Check Corner priority first (CornersOnly uses full search_r; Auto uses 0.35 * search_r).
    if (params.mode == EdgeCornerMode::CornersOnly || params.mode == EdgeCornerMode::Auto) {
        const float corner_r    = (params.mode == EdgeCornerMode::CornersOnly) ? search_r : (0.35f * search_r);
        const float corner_r_sq = corner_r * corner_r;

        int   best_v       = -1;
        float best_dist_sq = corner_r_sq;
        const size_t nv    = cache.its->vertices.size();
        for (size_t v = 0; v < nv; ++v) {
            const Vec3f vw = cls.world_pos(int(v));
            const float dsq = (vw - hit_world).squaredNorm();
            if (dsq > best_dist_sq)
                continue;
            if (!cls.is_corner_vertex(int(v)))
                continue;
            if (params.overhang_edges_only && !cls.is_corner_overhang_or_lower_rim(int(v)))
                continue;
            best_dist_sq = dsq;
            best_v       = int(v);
        }

        if (best_v >= 0) {
            res.kind            = EdgeCornerPickResult::Kind::Corner;
            res.corner_vertex   = best_v;
            res.corner_pos      = cache.its->vertices[best_v];
            res.incident_facets = cache.vertex_facets[best_v];
            res.preview_polyline.push_back(res.corner_pos);
            return res;
        }
        if (params.mode == EdgeCornerMode::CornersOnly)
            return res;
    }

    // 2. Find closest qualifying crease edge within search_radius_mm.
    const float search_r_sq = search_r * search_r;
    int   best_e            = -1;
    float best_e_dist_sq    = search_r_sq;

    for (size_t e_idx = 0; e_idx < cache.all_edges.size(); ++e_idx) {
        const SupportPaintEdge &e = cache.all_edges[e_idx];
        const Vec3f p0 = cls.world_pos(e.v0);
        const Vec3f p1 = cls.world_pos(e.v1);

        // Quick AABB reject before exact distance + classification
        if (hit_world.x() < std::min(p0.x(), p1.x()) - search_r || hit_world.x() > std::max(p0.x(), p1.x()) + search_r ||
            hit_world.y() < std::min(p0.y(), p1.y()) - search_r || hit_world.y() > std::max(p0.y(), p1.y()) + search_r ||
            hit_world.z() < std::min(p0.z(), p1.z()) - search_r || hit_world.z() > std::max(p0.z(), p1.z()) + search_r)
            continue;

        const float dsq = point_to_segment_dist_sq(hit_world, p0, p1);
        if (dsq > best_e_dist_sq)
            continue;
        if (!cls.is_crease_edge(int(e_idx)))
            continue;
        if (params.overhang_edges_only && !cls.is_edge_overhang_or_lower_rim(int(e_idx)))
            continue;

        best_e_dist_sq = dsq;
        best_e         = int(e_idx);
    }

    if (best_e < 0)
        return res;

    // 3. Trace connected crease edges forward & backward.
    const float break_angle_rad = params.loop_select
        ? float(M_PI) // allow turning corners to close full loop
        : (params.chain_smooth_edges ? deg_to_rad(std::clamp(params.corner_break_angle_deg, 1.0f, 179.0f))
                                     : deg_to_rad(2.0f)); // single-edge mode still joins collinear subdivided segments

    std::unordered_set<int> visited_edges;
    visited_edges.insert(best_e);

    // Ordered chain of vertex indices and edge indices
    std::vector<int> chain_verts = { cache.all_edges[best_e].v0, cache.all_edges[best_e].v1 };
    std::vector<int> chain_edges = { best_e };

    auto edge_overhang_normal = [&](int e_idx) -> Vec3f {
        const SupportPaintEdge &e = cache.all_edges[e_idx];
        if (e.f0 >= 0 && cls.is_overhang_face[e.f0])
            return cls.world_normals[e.f0];
        if (e.f1 >= 0 && cls.is_overhang_face[e.f1])
            return cls.world_normals[e.f1];
        return Vec3f::Zero();
    };

    auto trace_direction = [&](bool forward) {
        while (true) {
            const int cur_v     = forward ? chain_verts.back() : chain_verts.front();
            const int prev_v    = forward ? chain_verts[chain_verts.size() - 2] : chain_verts[1];
            const int prev_edge = forward ? chain_edges.back() : chain_edges.front();
            const int other_end = forward ? chain_verts.front() : chain_verts.back();

            // Stop at corner vertices when not loop-selecting and not smoothly continuing past a collinear edge.
            const Vec3f p_prev = cls.world_pos(prev_v);
            const Vec3f p_cur  = cls.world_pos(cur_v);
            Vec3f dir_in       = p_cur - p_prev;
            const float in_len = dir_in.norm();
            if (in_len <= 1e-7f)
                break;
            dir_in /= in_len;

            const Vec3f ref_oh_n = edge_overhang_normal(prev_edge);
            const bool  at_corner = cls.is_corner_vertex(cur_v);

            int   best_next_e    = -1;
            int   best_next_v    = -1;
            float best_score     = std::numeric_limits<float>::max();

            for (int cand_e : cache.vertex_edges[cur_v]) {
                if (visited_edges.count(cand_e))
                    continue;
                if (!cls.is_crease_edge(cand_e))
                    continue;
                if (params.overhang_edges_only && !cls.is_edge_overhang_or_lower_rim(cand_e))
                    continue;

                const SupportPaintEdge &ce = cache.all_edges[cand_e];
                const int next_v = (ce.v0 == cur_v) ? ce.v1 : ce.v0;
                Vec3f dir_out = cls.world_pos(next_v) - p_cur;
                const float out_len = dir_out.norm();
                if (out_len <= 1e-7f)
                    continue;
                dir_out /= out_len;

                const float turn = std::acos(std::clamp(dir_in.dot(dir_out), -1.0f, 1.0f));
                if (turn > break_angle_rad + 1e-4f)
                    continue;

                // In non-loop single-edge mode, stop at genuine corners unless collinear (< 2 deg).
                if (!params.loop_select && !params.chain_smooth_edges && at_corner && turn > deg_to_rad(2.0f))
                    continue;

                // Score: primarily minimal turn angle; in loop mode break ties by staying on the same
                // overhang plane / lower-rim plane so box perimeter loops don't climb vertical edges!
                float score = turn;
                if (params.loop_select) {
                    const Vec3f cand_oh_n = edge_overhang_normal(cand_e);
                    if (ref_oh_n.squaredNorm() > 0.5f && cand_oh_n.squaredNorm() > 0.5f) {
                        const float plane_diff = 1.0f - std::clamp(ref_oh_n.dot(cand_oh_n), -1.0f, 1.0f);
                        score = plane_diff * 4.0f + turn * 0.25f;
                    } else if (ref_oh_n.squaredNorm() > 0.5f && cand_oh_n.squaredNorm() <= 0.5f) {
                        score += 10.0f;
                    }
                }

                if (score < best_score) {
                    best_score  = score;
                    best_next_e = cand_e;
                    best_next_v = next_v;
                }
            }

            if (best_next_e < 0)
                break;

            visited_edges.insert(best_next_e);
            if (forward) {
                chain_edges.push_back(best_next_e);
                chain_verts.push_back(best_next_v);
            } else {
                chain_edges.insert(chain_edges.begin(), best_next_e);
                chain_verts.insert(chain_verts.begin(), best_next_v);
            }

            // Closed loop reached!
            if (best_next_v == other_end)
                break;
        }
    };

    trace_direction(true);
    // Only trace backward if forward didn't already close the loop.
    if (chain_verts.front() != chain_verts.back())
        trace_direction(false);

    res.edge_indices = std::move(chain_edges);
    res.preview_polyline.reserve(chain_verts.size());
    for (int v : chain_verts)
        res.preview_polyline.push_back(cache.its->vertices[v]);

    std::unordered_set<int> facet_set;
    for (int e_idx : res.edge_indices) {
        const SupportPaintEdge &e = cache.all_edges[e_idx];
        if (e.f0 >= 0) facet_set.insert(e.f0);
        if (e.f1 >= 0) facet_set.insert(e.f1);
    }
    res.incident_facets.assign(facet_set.begin(), facet_set.end());
    std::sort(res.incident_facets.begin(), res.incident_facets.end());

    res.kind = (res.edge_indices.size() > 1 || params.loop_select)
        ? EdgeCornerPickResult::Kind::EdgeChain
        : EdgeCornerPickResult::Kind::EdgeSingle;
    return res;
}

void paint_face_patch_into_selector(
    TriangleSelector       &selector,
    const std::vector<int> &facets,
    EnforcerBlockerType     state)
{
    for (int f : facets)
        selector.set_facet(f, state);
}

void paint_edge_chain_into_selector(
    TriangleSelector                      &selector,
    const SupportPaintMeshCache           &cache,
    const EdgeCornerPickResult            &pick,
    EnforcerBlockerType                    state,
    const Transform3d                     &trafo_matrix,
    const Transform3d                     &trafo_no_translate,
    const TriangleSelector::ClippingPlane &clp,
    float                                  edge_paint_width_mm,
    bool                                   paint_on_overhangs_only,
    float                                  highlight_angle_deg,
    const Vec3f                           &up_dir)
{
    if (cache.empty() || pick.edge_indices.empty())
        return;

    const float radius     = std::max(0.1f, 0.5f * edge_paint_width_mm);
    const float ovh_deg    = paint_on_overhangs_only ? highlight_angle_deg : 0.0f;
    const Vec3f up_unit    = up_dir.normalized();

    for (int e_idx : pick.edge_indices) {
        if (e_idx < 0 || e_idx >= int(cache.all_edges.size()))
            continue;
        const SupportPaintEdge &e  = cache.all_edges[e_idx];
        const Vec3f             p0 = cache.its->vertices[e.v0];
        const Vec3f             p1 = cache.its->vertices[e.v1];
        const Vec3f             cam_dummy = 0.5f * (p0 + p1) + Vec3f::UnitZ();

        auto apply_for_facet = [&](int f) {
            if (f < 0)
                return;
            std::unique_ptr<TriangleSelector::Cursor> cursor =
                TriangleSelector::DoublePointCursor::cursor_factory(
                    p0, p1, cam_dummy, radius, TriangleSelector::SPHERE, trafo_matrix, clp);
            selector.select_patch(f, std::move(cursor), state, trafo_no_translate,
                                  /*triangle_splitting=*/true, ovh_deg, up_unit);
        };

        apply_for_facet(e.f0);
        if (e.f1 >= 0)
            apply_for_facet(e.f1);
    }
}

void paint_corner_into_selector(
    TriangleSelector                      &selector,
    const SupportPaintMeshCache           &cache,
    const EdgeCornerPickResult            &pick,
    EnforcerBlockerType                    state,
    const Transform3d                     &trafo_matrix,
    const Transform3d                     &trafo_no_translate,
    const TriangleSelector::ClippingPlane &clp,
    float                                  corner_paint_radius_mm,
    bool                                   paint_on_overhangs_only,
    float                                  highlight_angle_deg,
    const Vec3f                           &up_dir)
{
    if (cache.empty() || pick.incident_facets.empty())
        return;

    const float radius    = std::max(0.1f, corner_paint_radius_mm);
    const float ovh_deg   = paint_on_overhangs_only ? highlight_angle_deg : 0.0f;
    const Vec3f up_unit   = up_dir.normalized();
    const Vec3f cam_dummy = pick.corner_pos + Vec3f::UnitZ();

    for (int f : pick.incident_facets) {
        if (f < 0)
            continue;
        std::unique_ptr<TriangleSelector::Cursor> cursor =
            TriangleSelector::SinglePointCursor::cursor_factory(
                pick.corner_pos, cam_dummy, radius, TriangleSelector::SPHERE, trafo_matrix, clp);
        selector.select_patch(f, std::move(cursor), state, trafo_no_translate,
                              /*triangle_splitting=*/true, ovh_deg, up_unit);
    }
}

} // namespace Slic3r
