#include "WeakZPlaneAnalyzer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace Slic3r {

namespace {

struct RawLayerAccum
{
    double z_mm          = 0.0;
    double area_mm2      = 0.0;
    double fan_weighted  = 0.0;
    double len_sum       = 0.0;
    double duration_sec  = 0.0;
    float  min_x         = 1e9f;
    float  max_x         = -1e9f;
    float  min_y         = 1e9f;
    float  max_y         = -1e9f;
    bool   has_extrusion = false;
    bool   prev_outer    = false;
    std::vector<Vec2f> seams;
};

float clamp01(double v)
{
    return static_cast<float>(std::clamp(v, 0.0, 1.0));
}

} // namespace

const char *weak_z_reason_label(WeakZReason reason)
{
    switch (reason) {
    case WeakZReason::CrossSectionNeck: return "Cross-Section Neck / Step";
    case WeakZReason::ColdWeldBonding:  return "Cold-Weld Thermal Plane";
    case WeakZReason::ThermalOverheat:  return "Short-Layer Overheating";
    case WeakZReason::AlignedSeamStack: return "Aligned Seam Stress Stack";
    default:                            return "Nominal";
    }
}

WeakZPlaneReport analyze_weak_z_planes(const GCodeProcessorResult &gcode_result)
{
    WeakZPlaneReport rep;
    if (gcode_result.moves.empty())
        return rep;

    std::map<unsigned int, RawLayerAccum> by_layer;
    Vec3f prev_pos     = Vec3f::Zero();
    bool  has_prev_pos = false;
    ExtrusionRole prev_role = erNone;
    unsigned int  prev_lid  = 0;

    for (const auto &mv : gcode_result.moves) {
        if (mv.layer_id >= 1) {
            if (mv.type == EMoveType::Seam) {
                by_layer[mv.layer_id].seams.emplace_back(mv.position.x(), mv.position.y());
            } else if (mv.type == EMoveType::Extrude && mv.mm3_per_mm > 1e-5f && has_prev_pos) {
                const bool is_aux = mv.extrusion_role == erCustom ||
                                    mv.extrusion_role == erWipeTower ||
                                    mv.extrusion_role == erSkirt ||
                                    mv.extrusion_role == erBrim ||
                                    mv.extrusion_role == erSupportMaterial ||
                                    mv.extrusion_role == erSupportMaterialInterface;
                if (!is_aux) {
                    const float seg_len = (mv.position - prev_pos).norm();
                    if (seg_len > 1e-4f) {
                        RawLayerAccum &acc = by_layer[mv.layer_id];
                        acc.has_extrusion  = true;
                        acc.z_mm           = mv.print_z > 0.f ? double(mv.print_z) : double(mv.position.z());
                        acc.area_mm2      += double(seg_len) * double(std::max(0.2f, mv.width));
                        acc.fan_weighted  += double(seg_len) * double(std::clamp(mv.fan_speed, 0.f, 100.f));
                        acc.len_sum       += double(seg_len);
                        if (mv.layer_duration > 0.f)
                            acc.duration_sec = std::max(acc.duration_sec, double(mv.layer_duration));
                        else if (mv.actual_feedrate > 0.5f)
                            acc.duration_sec += double(seg_len) / double(mv.actual_feedrate);
                        else if (mv.feedrate > 0.5f)
                            acc.duration_sec += double(seg_len) / double(mv.feedrate);

                        acc.min_x = std::min({ acc.min_x, prev_pos.x(), mv.position.x() });
                        acc.max_x = std::max({ acc.max_x, prev_pos.x(), mv.position.x() });
                        acc.min_y = std::min({ acc.min_y, prev_pos.y(), mv.position.y() });
                        acc.max_y = std::max({ acc.max_y, prev_pos.y(), mv.position.y() });

                        // Record implicit outer-wall loop start as seam candidate when explicit Seam vertex is absent
                        if (mv.extrusion_role == erExternalPerimeter && (prev_lid != mv.layer_id || prev_role != erExternalPerimeter))
                            acc.seams.emplace_back(prev_pos.x(), prev_pos.y());
                    }
                }
            }
        }
        prev_pos     = mv.position;
        has_prev_pos = true;
        prev_role    = mv.extrusion_role;
        prev_lid     = mv.layer_id;
    }

    std::vector<std::pair<unsigned int, RawLayerAccum>> valid_layers;
    valid_layers.reserve(by_layer.size());
    std::vector<double> areas;
    for (auto &[lid, acc] : by_layer) {
        if (acc.has_extrusion && acc.area_mm2 > 0.1) {
            areas.push_back(acc.area_mm2);
            valid_layers.emplace_back(lid, std::move(acc));
        }
    }
    if (valid_layers.size() < 3)
        return rep;

    rep.analyzed = true;
    std::sort(areas.begin(), areas.end());
    const double median_area = areas[areas.size() / 2];

    const size_t n = valid_layers.size();
    rep.layers.resize(n);

    for (size_t i = 0; i < n; ++i) {
        const auto &[lid, acc] = valid_layers[i];
        WeakZLayerScore &sc    = rep.layers[i];
        sc.layer_1based        = static_cast<int>(lid);
        sc.z_mm                = acc.z_mm;
        sc.area_mm2            = acc.area_mm2;
        sc.layer_time_sec      = acc.duration_sec;
        sc.avg_fan_pct         = acc.len_sum > 1e-6 ? (acc.fan_weighted / acc.len_sum) : 0.0;
        sc.min_x               = acc.min_x;
        sc.max_x               = acc.max_x;
        sc.min_y               = acc.min_y;
        sc.max_y               = acc.max_y;

        if (i == 0)
            continue; // Layer 1 bed adhesion is governed by PreFlightGuard rather than inter-layer Z bonding

        // 1. Cross-section neck & abrupt step-change risk
        double neighbor_max = acc.area_mm2;
        for (size_t j = (i > 4 ? i - 4 : 0); j <= std::min(n - 1, i + 4); ++j)
            neighbor_max = std::max(neighbor_max, valid_layers[j].second.area_mm2);
        const double prev_area  = valid_layers[i - 1].second.area_mm2;
        const double step_ratio = std::abs(acc.area_mm2 - prev_area) / std::max({ 1.0, acc.area_mm2, prev_area });
        const double neck_ratio = neighbor_max > 1.0 ? (1.0 - acc.area_mm2 / neighbor_max) : 0.0;
        const double thin_bonus = median_area > 1.0 && acc.area_mm2 < 0.45 * median_area ? 0.20 : 0.0;
        sc.neck_risk = clamp01(std::max((step_ratio - 0.18) / 0.45, (neck_ratio - 0.30) / 0.50) + thin_bonus);

        // 2. Cold-weld thermal risk: long previous layer cooldown (> 18 s) + high part-cooling fan (>= 60%)
        const double prev_t = valid_layers[i - 1].second.duration_sec;
        if (prev_t > 18.0 && sc.avg_fan_pct >= 55.0) {
            const double cool_f = std::clamp((prev_t - 18.0) / 32.0, 0.0, 1.0);
            const double fan_f  = std::clamp((sc.avg_fan_pct - 55.0) / 45.0, 0.0, 1.0);
            sc.cold_weld_risk   = clamp01(cool_f * (0.45 + 0.55 * fan_f));
        }

        // 3. Short-layer overheating / slumping risk (< 4.5 s layer time with inadequate fan)
        if (sc.layer_time_sec > 0.05 && sc.layer_time_sec < 4.5) {
            const double short_f  = std::clamp((4.5 - sc.layer_time_sec) / 3.5, 0.0, 1.0);
            const double lowfan_f = std::clamp((85.0 - sc.avg_fan_pct) / 60.0, 0.25, 1.0);
            sc.overheat_risk      = clamp01(short_f * lowfan_f);
        }

        // 4. Aligned seam stress-riser stack on slender cross-sections
        const double min_span = std::min(double(acc.max_x - acc.min_x), double(acc.max_y - acc.min_y));
        if (!acc.seams.empty() && (min_span <= 16.0 || acc.area_mm2 <= 140.0)) {
            int aligned_neighbors = 0;
            for (size_t j = (i >= 2 ? i - 2 : 0); j <= std::min(n - 1, i + 2); ++j) {
                if (j == i || valid_layers[j].second.seams.empty())
                    continue;
                bool matched = false;
                for (const Vec2f &s0 : acc.seams) {
                    for (const Vec2f &s1 : valid_layers[j].second.seams) {
                        if ((s0 - s1).squaredNorm() <= 0.81f) { // <= 0.9 mm XY alignment
                            matched = true;
                            break;
                        }
                    }
                    if (matched)
                        break;
                }
                if (matched)
                    ++aligned_neighbors;
            }
            if (aligned_neighbors >= 2) {
                const double slenderness = std::clamp((18.0 - min_span) / 14.0, 0.35, 1.0);
                sc.seam_stack_risk       = clamp01((aligned_neighbors / 4.0) * slenderness);
            }
        }

        // Determine dominant risk & combined score
        sc.dominant_reason = WeakZReason::CrossSectionNeck;
        float top_r        = sc.neck_risk;
        if (sc.cold_weld_risk > top_r) { top_r = sc.cold_weld_risk; sc.dominant_reason = WeakZReason::ColdWeldBonding; }
        if (sc.overheat_risk > top_r)  { top_r = sc.overheat_risk;  sc.dominant_reason = WeakZReason::ThermalOverheat; }
        if (sc.seam_stack_risk > top_r){ top_r = sc.seam_stack_risk;sc.dominant_reason = WeakZReason::AlignedSeamStack; }

        const float second_sum = (sc.neck_risk + sc.cold_weld_risk + sc.overheat_risk + sc.seam_stack_risk) - top_r;
        sc.combined_risk       = clamp01(top_r + 0.25f * second_sum);
        if (sc.combined_risk < 0.20f)
            sc.dominant_reason = WeakZReason::Nominal;
        if (sc.combined_risk >= 0.38f)
            ++rep.elevated_layers;
        rep.max_risk = std::max(rep.max_risk, sc.combined_risk);
    }

    // Cluster contiguous elevated-risk layers (>= 0.38, bridging 1-layer gaps) into actionable Z-bands
    constexpr float kBandThreshold = 0.38f;
    size_t i = 1;
    while (i < n) {
        if (rep.layers[i].combined_risk < kBandThreshold) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j + 1 < n) {
            if (rep.layers[j + 1].combined_risk >= kBandThreshold) {
                ++j;
            } else if (j + 2 < n && rep.layers[j + 2].combined_risk >= kBandThreshold) {
                j += 2;
            } else {
                break;
            }
        }

        size_t peak_idx = i;
        for (size_t k = i + 1; k <= j; ++k)
            if (rep.layers[k].combined_risk > rep.layers[peak_idx].combined_risk)
                peak_idx = k;

        const WeakZLayerScore &pk = rep.layers[peak_idx];
        WeakZBand band;
        band.start_layer_1based = rep.layers[i].layer_1based;
        band.end_layer_1based   = rep.layers[j].layer_1based;
        const double z0         = rep.layers[i > 0 ? i - 1 : i].z_mm;
        const double z1         = rep.layers[std::min(n - 1, j + 1)].z_mm;
        band.z_low_mm           = std::max(0.0, std::floor((z0 - 0.2) * 100.0) / 100.0);
        band.z_high_mm          = std::max(band.z_low_mm + 0.4, std::ceil((z1 + 0.2) * 100.0) / 100.0);
        band.peak_risk          = pk.combined_risk;
        band.dominant_reason    = pk.dominant_reason;

        char lbl[128];
        std::snprintf(lbl, sizeof(lbl), "Z %.2f - %.2f mm (L%d-L%d) · %s (%.0f%%)",
            band.z_low_mm, band.z_high_mm, band.start_layer_1based, band.end_layer_1based,
            weak_z_reason_label(band.dominant_reason), pk.combined_risk * 100.0f);
        band.summary_label = lbl;

        char diag[240];
        switch (band.dominant_reason) {
        case WeakZReason::CrossSectionNeck:
            std::snprintf(diag, sizeof(diag),
                "Abrupt cross-section bottleneck (area %.1f mm^2 at L%d). Reinforce with +2 walls, Stagger Perimeters, and Interlocking Solid.",
                pk.area_mm2, pk.layer_1based);
            band.extra_wall_loops          = 2;
            band.enable_stagger_perimeters = true;
            band.enable_interlocking_solid = true;
            break;
        case WeakZReason::ColdWeldBonding:
            std::snprintf(diag, sizeof(diag),
                "Substrate cooled %.1f s with %.0f%% fan at L%d — high cold-weld Z-delamination risk. Reinforce with +1 wall, Stagger Perimeters, and 70%% outer wall speed.",
                pk.layer_time_sec, pk.avg_fan_pct, pk.layer_1based);
            band.extra_wall_loops          = 1;
            band.enable_stagger_perimeters = true;
            band.enable_interlocking_solid = false;
            band.outer_wall_speed_scale    = 0.70;
            break;
        case WeakZReason::ThermalOverheat:
            std::snprintf(diag, sizeof(diag),
                "Short %.2f s layer time with %.0f%% fan at L%d risks soft-wall slumping. Slow outer walls to 65%% across this Z band.",
                pk.layer_time_sec, pk.avg_fan_pct, pk.layer_1based);
            band.extra_wall_loops          = 1;
            band.enable_stagger_perimeters = false;
            band.enable_interlocking_solid = false;
            band.outer_wall_speed_scale    = 0.65;
            break;
        case WeakZReason::AlignedSeamStack:
            std::snprintf(diag, sizeof(diag),
                "Vertically stacked seams on a slender cross-section (%.1f mm^2 at L%d) act as a vertical crack starter. Reinforce with +1 wall, Stagger Perimeters, and Random seams.",
                pk.area_mm2, pk.layer_1based);
            band.extra_wall_loops          = 1;
            band.enable_stagger_perimeters = true;
            band.enable_interlocking_solid = false;
            band.randomize_seams           = true;
            break;
        default:
            diag[0] = '\0';
            break;
        }
        band.diagnosis = diag;
        rep.bands.push_back(std::move(band));
        i = j + 1;
    }

    std::sort(rep.bands.begin(), rep.bands.end(), [](const WeakZBand &a, const WeakZBand &b) {
        return a.peak_risk > b.peak_risk;
    });
    return rep;
}

} // namespace Slic3r
