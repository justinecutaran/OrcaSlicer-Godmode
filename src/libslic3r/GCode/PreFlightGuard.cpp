#include "PreFlightGuard.hpp"

#include "../ExPolygon.hpp"
#include "../Layer.hpp"
#include "../Print.hpp"
#include "../PrintConfig.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace Slic3r {

namespace {

struct ObjectFootprintStats
{
    double min_x_l1   = 1e9,  max_x_l1   = -1e9;
    double min_y_l1   = 1e9,  max_y_l1   = -1e9;
    double area_l1_mm2 = 0.0;
    double min_z      = 1e9,  max_z      = -1e9;
    double vol_sum    = 0.0;
    double z_vol_sum  = 0.0;
    bool   has_l1     = false;
    bool   has_any    = false;
};

void push_issue(PreFlightReport &rep, PreFlightIssue &&issue)
{
    if (issue.severity == PreFlightSeverity::Critical)
        ++rep.critical_count;
    else if (issue.severity == PreFlightSeverity::Warning)
        ++rep.warning_count;
    else
        ++rep.info_count;
    rep.issues.push_back(std::move(issue));
}

} // namespace

PreFlightReport evaluate_preflight_guard(
    const GCodeProcessorResult      &gcode_result,
    const Print                     *print,
    const EffectiveSliceAuditReport *slice_audit)
{
    PreFlightReport rep;
    if (gcode_result.moves.empty())
        return rep;
    rep.analyzed = true;

    std::map<int, ObjectFootprintStats> obj_stats;
    double brim_min_x = 1e9, brim_max_x = -1e9, brim_min_y = 1e9, brim_max_y = -1e9;
    bool   has_brim_or_raft_l1 = false;

    int    worst_flow_layer = 0;
    double worst_flow_z     = 0.0;
    double worst_flow_from  = 0.0;
    double worst_flow_to    = 0.0;

    Vec3f         prev_pos          = Vec3f::Zero();
    bool          has_prev_pos      = false;
    bool          prev_was_extrude  = false;
    ExtrusionRole prev_role         = erNone;
    unsigned int  prev_layer        = 0;
    float         prev_flow_mm3_s   = 0.0f;
    float         prev_seg_len      = 0.0f;

    for (const auto &mv : gcode_result.moves) {
        if (mv.type == EMoveType::Extrude && mv.mm3_per_mm > 1e-5f && has_prev_pos) {
            const float seg_len = (mv.position - prev_pos).norm();
            if (seg_len > 1e-4f && mv.extrusion_role != erCustom && mv.extrusion_role != erWipeTower) {
                const double seg_vol = double(seg_len) * double(mv.mm3_per_mm);
                const bool is_brim_or_support =
                    mv.extrusion_role == erBrim ||
                    mv.extrusion_role == erSkirt ||
                    mv.extrusion_role == erSupportMaterial ||
                    mv.extrusion_role == erSupportMaterialInterface;

                const double z_val = mv.print_z > 0.f ? double(mv.print_z) : double(mv.position.z());
                const bool   is_bed_layer = (mv.layer_id <= 1 || z_val <= 0.45);
                if (is_bed_layer && is_brim_or_support) {
                    has_brim_or_raft_l1 = true;
                    brim_min_x = std::min({ brim_min_x, double(prev_pos.x()), double(mv.position.x()) });
                    brim_max_x = std::max({ brim_max_x, double(prev_pos.x()), double(mv.position.x()) });
                    brim_min_y = std::min({ brim_min_y, double(prev_pos.y()), double(mv.position.y()) });
                    brim_max_y = std::max({ brim_max_y, double(prev_pos.y()), double(mv.position.y()) });
                }

                if (!is_brim_or_support) {
                    const int oid = mv.object_label_id >= 0 ? mv.object_label_id : 0;
                    ObjectFootprintStats &st = obj_stats[oid];
                    st.has_any  = true;
                    st.min_z     = std::min(st.min_z, z_val);
                    st.max_z     = std::max(st.max_z, z_val);
                    st.vol_sum  += seg_vol;
                    st.z_vol_sum += seg_vol * z_val;
                    if (is_bed_layer) {
                        st.has_l1      = true;
                        st.min_x_l1    = std::min({ st.min_x_l1, double(prev_pos.x()), double(mv.position.x()) });
                        st.max_x_l1    = std::max({ st.max_x_l1, double(prev_pos.x()), double(mv.position.x()) });
                        st.min_y_l1    = std::min({ st.min_y_l1, double(prev_pos.y()), double(mv.position.y()) });
                        st.max_y_l1    = std::max({ st.max_y_l1, double(prev_pos.y()), double(mv.position.y()) });
                        st.area_l1_mm2 += double(seg_len) * double(std::max(0.2f, mv.width));
                    }
                }

                // Volumetric flow shock detector entering outer walls (skipping short scarf/wipe micro-ramps < 0.8mm)
                const float cur_flow = mv.actual_feedrate > 0.1f ? mv.actual_volumetric_rate() : mv.volumetric_rate();
                if (mv.layer_id >= 2 && prev_was_extrude && prev_layer == mv.layer_id &&
                    mv.extrusion_role == erExternalPerimeter && prev_role != erExternalPerimeter &&
                    seg_len >= 0.8f && prev_seg_len >= 0.8f &&
                    cur_flow > 0.5f && prev_flow_mm3_s > 0.5f) {
                    const double hi    = std::max(cur_flow, prev_flow_mm3_s);
                    const double lo    = std::max(0.35, double(std::min(cur_flow, prev_flow_mm3_s)));
                    const double ratio = hi / lo;
                    const double delta = std::abs(double(cur_flow) - double(prev_flow_mm3_s));
                    if (delta >= 4.0 && ratio > rep.worst_flow_jump_ratio) {
                        rep.worst_flow_jump_ratio = ratio;
                        worst_flow_layer          = static_cast<int>(mv.layer_id);
                        worst_flow_z              = mv.print_z > 0.f ? double(mv.print_z) : double(mv.position.z());
                        worst_flow_from           = prev_flow_mm3_s;
                        worst_flow_to             = cur_flow;
                    }
                }

                prev_was_extrude = true;
                prev_role        = mv.extrusion_role;
                prev_layer       = mv.layer_id;
                prev_flow_mm3_s  = cur_flow;
                prev_seg_len     = seg_len;
            }
        } else if (mv.type == EMoveType::Travel || mv.type == EMoveType::Retract) {
            prev_was_extrude = false;
        }
        prev_pos     = mv.position;
        has_prev_pos = true;
    }

    bool any_z_dynamics = false;
    bool has_outer_brim = has_brim_or_raft_l1;
    if (print) {
        for (const PrintObject *po : print->objects()) {
            if (po->config().enable_z_height_dynamics.value)
                any_z_dynamics = true;
            const BrimType bt = po->config().brim_type.value;
            if ((bt == btOuterOnly || bt == btOuterAndInner) && po->config().brim_width.value >= 2.0)
                has_outer_brim = true;
        }
    }

    // 1. Bedslinger Y-axis tip-over & tall wobble + 4. Tiny unbrimmed first-layer islands
    for (const auto &[oid, st] : obj_stats) {
        if (!st.has_any || st.vol_sum <= 1e-6)
            continue;
        const double com_z  = st.z_vol_sum / st.vol_sum;
        const double height = std::max(0.0, st.max_z - std::min(0.0, st.min_z));
        double y_span = st.has_l1 ? std::max(0.4, st.max_y_l1 - st.min_y_l1) : 1.0;
        double x_span = st.has_l1 ? std::max(0.4, st.max_x_l1 - st.min_x_l1) : 1.0;

        // Credit attached brim/support base if only a single object group or overlapping Layer 1 bounds
        if (has_brim_or_raft_l1 && obj_stats.size() == 1 && brim_max_y > brim_min_y) {
            y_span = std::max(y_span, brim_max_y - brim_min_y);
            x_span = std::max(x_span, brim_max_x - brim_min_x);
        }

        rep.max_com_height_mm = std::max(rep.max_com_height_mm, com_z);
        if (rep.min_y_base_span_mm <= 0.0 || y_span < rep.min_y_base_span_mm)
            rep.min_y_base_span_mm = y_span;

        const double tipover_idx = com_z / std::max(1.0, y_span);
        rep.worst_tipover_index  = std::max(rep.worst_tipover_index, tipover_idx);

        if (height >= 35.0 && tipover_idx >= 1.8 && !any_z_dynamics) {
            char buf[280];
            std::snprintf(buf, sizeof(buf),
                "Center of mass Z = %.1f mm over a %.1f mm Y-axis base (tip-over ratio %.2fx, total height %.1f mm). "
                "Rapid Y bed reversals at upper layers risk ringing, layer shifts, or levering the part off the plate.",
                com_z, y_span, tipover_idx, height);
            PreFlightIssue iss;
            iss.severity     = (tipover_idx >= 2.8 && !has_outer_brim) ? PreFlightSeverity::Critical : PreFlightSeverity::Warning;
            iss.code         = "BEDSLINGER_TIPOVER_RISK";
            iss.category     = "Bedslinger Stability";
            iss.title        = tipover_idx >= 2.8 ? "High Bedslinger Y-Axis Tip-Over Risk" : "Tall Slender Part Y-Axis Wobble Risk";
            iss.detail       = buf;
            iss.z_mm         = com_z;
            iss.fix_action   = has_outer_brim ? PreFlightFixAction::EnableZDynamicsOnly : PreFlightFixAction::EnableBrimAndZDynamics;
            iss.fix_button_label = has_outer_brim ? "Enable Z-Dynamics Taper" : "Enable 6mm Brim + Z-Dynamics";
            push_issue(rep, std::move(iss));
        }

        if (st.has_l1 && height >= 15.0 && !has_outer_brim && (st.area_l1_mm2 < 35.0 || std::min(x_span, y_span) < 5.0)) {
            char buf[240];
            std::snprintf(buf, sizeof(buf),
                "First-layer bed contact is only %.1f mm^2 (%.1f x %.1f mm span) for a %.1f mm tall object with no outer brim.",
                st.area_l1_mm2, x_span, y_span, height);
            PreFlightIssue iss;
            iss.severity         = st.area_l1_mm2 < 16.0 ? PreFlightSeverity::Critical : PreFlightSeverity::Warning;
            iss.code             = "TINY_UNBRIMMED_FIRST_LAYER";
            iss.category         = "First-Layer Adhesion";
            iss.title            = "Tiny Unbrimmed First-Layer Contact Patch";
            iss.detail           = buf;
            iss.z_mm             = 0.2;
            iss.layer_1based     = 1;
            iss.fix_action       = PreFlightFixAction::EnableOuterBrim;
            iss.fix_button_label = "Enable 6mm Outer Brim";
            push_issue(rep, std::move(iss));
        }
    }

    // 2. Stacked / conflicting compensations via EffectiveSliceAuditReport
    if (slice_audit) {
        for (const SliceAuditWarning &w : slice_audit->warnings) {
            if (w.code == "ANNEALED_UNSET_100")
                continue;
            PreFlightIssue iss;
            iss.severity = (w.severity == SliceAuditSeverity::Critical) ? PreFlightSeverity::Critical : PreFlightSeverity::Warning;
            iss.code     = w.code;
            iss.category = "Compensation Stack";
            iss.title    = w.title.empty() ? "Stacked Dimensional / Z-Offset Warning" : w.title;
            iss.detail   = w.detail;
            if (w.code == "DOUBLE_STACK_POST_PROCESS" || w.code == "LEGACY_POST_PROCESS_ACTIVE") {
                iss.fix_action       = PreFlightFixAction::RemoveLegacyPostProcess;
                iss.fix_button_label = "Remove Legacy Script";
            } else {
                iss.fix_action       = PreFlightFixAction::OpenSliceAudit;
                iss.fix_button_label = "Open Slice Audit";
            }
            push_issue(rep, std::move(iss));
        }
    }

    // 3. Severe volumetric flow shock entering outer walls
    if (rep.worst_flow_jump_ratio >= 2.2 && worst_flow_layer > 0) {
        char buf[260];
        std::snprintf(buf, sizeof(buf),
            "Layer %d (Z = %.2f mm) jumps %.2fx in volumetric flow (%.1f -> %.1f mm^3/s) directly into an outer wall, "
            "which can cause transient under/over-extrusion or seam bulges before hotend pressure stabilizes.",
            worst_flow_layer, worst_flow_z, rep.worst_flow_jump_ratio, worst_flow_from, worst_flow_to);
        PreFlightIssue iss;
        iss.severity     = rep.worst_flow_jump_ratio >= 3.2 ? PreFlightSeverity::Critical : PreFlightSeverity::Warning;
        iss.code         = "OUTER_WALL_FLOW_SHOCK";
        iss.category     = "Flow Shock";
        iss.title        = "Abrupt Volumetric Flow Step Into Outer Wall";
        iss.detail       = buf;
        iss.z_mm         = worst_flow_z;
        iss.layer_1based = worst_flow_layer;
        push_issue(rep, std::move(iss));
    }

    // 5. Vanished sub-line-width features across sliced PrintObject layers
    if (print) {
        const double kScale2 = SCALING_FACTOR * SCALING_FACTOR;
        for (const PrintObject *po : print->objects()) {
            int vanished_count = 0;
            int first_layer_1b = 0;
            double first_z     = 0.0;
            for (size_t li = 0; li < po->layers().size(); ++li) {
                const Layer *lay = po->layers()[li];
                if (!lay || lay->lslices.empty())
                    continue;
                double slice_area_mm2 = 0.0;
                for (const ExPolygon &ex : lay->lslices)
                    slice_area_mm2 += ex.area() * kScale2;
                if (slice_area_mm2 < 0.35)
                    continue;
                bool has_extrusions = false;
                for (const LayerRegion *lr : lay->regions()) {
                    if (lr && lr->has_extrusions()) {
                        has_extrusions = true;
                        break;
                    }
                }
                if (!has_extrusions) {
                    if (vanished_count == 0) {
                        first_layer_1b = static_cast<int>(li + 1);
                        first_z        = lay->print_z;
                    }
                    ++vanished_count;
                }
            }
            if (vanished_count > 0) {
                char buf[240];
                std::snprintf(buf, sizeof(buf),
                    "%d sliced layer(s) starting at Layer %d (Z = %.2f mm) have non-empty model cross-section but zero toolpaths (sub-line-width feature dropped).",
                    vanished_count, first_layer_1b, first_z);
                PreFlightIssue iss;
                iss.severity         = PreFlightSeverity::Critical;
                iss.code             = "VANISHED_THIN_FEATURE";
                iss.category         = "Vanished Feature";
                iss.title            = "Sub-Line-Width Feature Vanished After Slicing";
                iss.detail           = buf;
                iss.z_mm             = first_z;
                iss.layer_1based     = first_layer_1b;
                iss.fix_action       = PreFlightFixAction::EnableArachneThinWalls;
                iss.fix_button_label = "Use Arachne + Thin Walls";
                push_issue(rep, std::move(iss));
                break;
            }
        }
    }

    std::sort(rep.issues.begin(), rep.issues.end(), [](const PreFlightIssue &a, const PreFlightIssue &b) {
        return static_cast<int>(a.severity) > static_cast<int>(b.severity);
    });
    return rep;
}

} // namespace Slic3r
