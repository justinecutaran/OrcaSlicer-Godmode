#include "BridgeTierPartition.hpp"

#include "BoundingBox.hpp"
#include "ClipperUtils.hpp"
#include "ExtrusionEntity.hpp"
#include "ExtrusionEntityCollection.hpp"
#include "Point.hpp"
#include "Polygon.hpp"
#include "PrintConfig.hpp"
#include "libslic3r.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace Slic3r {

namespace {

// Intersect horizontal scanline y = y_scan with all edges of poly (half-open Y rule),
// appending X coordinates of crossings into crossings_x.
void collect_scanline_crossings(const Polygon &poly, coord_t y_scan, std::vector<double> &crossings_x)
{
    const Points &pts = poly.points;
    const size_t  n   = pts.size();
    if (n < 2)
        return;

    for (size_t i = 0; i < n; ++i) {
        const Point &a = pts[i];
        const Point &b = pts[(i + 1 == n) ? 0 : i + 1];
        const coord_t ya = a.y();
        const coord_t yb = b.y();
        if ((ya <= y_scan && yb > y_scan) || (yb <= y_scan && ya > y_scan)) {
            const double t = double(y_scan - ya) / double(yb - ya);
            crossings_x.push_back(double(a.x()) + t * double(b.x() - a.x()));
        }
    }
}

int8_t classify_span_initial(double span_mm, double short_max, double medium_max)
{
    if (span_mm <= short_max)
        return 0;
    if (span_mm <= medium_max)
        return 1;
    return 2;
}

int8_t classify_span_hysteresis(double span_mm, int8_t prev_tier, double short_max, double medium_max, double h)
{
    if (prev_tier < 0)
        return classify_span_initial(span_mm, short_max, medium_max);

    if (prev_tier == 0) {
        if (span_mm <= short_max + h)
            return 0;
        return (span_mm <= medium_max) ? 1 : 2;
    }
    if (prev_tier == 1) {
        if (span_mm < short_max - h)
            return 0;
        if (span_mm > medium_max + h)
            return 2;
        return 1;
    }
    // prev_tier == 2
    if (span_mm >= medium_max - h)
        return 2;
    return (span_mm <= short_max) ? 0 : 1;
}

float compute_median(std::vector<double> values)
{
    if (values.empty())
        return 0.f;
    const size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + mid, values.end());
    if (values.size() % 2 == 1)
        return float(values[mid]);
    const double upper = values[mid];
    const double lower = *std::max_element(values.begin(), values.begin() + mid);
    return float(0.5 * (lower + upper));
}

struct ScanlineSample {
    coord_t y       { 0 };
    double  span_mm { 0.0 };
    int8_t  tier    { 0 };
};

struct TierBand {
    coord_t             y_start { 0 };
    coord_t             y_end   { 0 };
    int8_t              tier    { 0 };
    std::vector<double> spans;
};

} // namespace

std::vector<TieredBridgeFragment> partition_bridge_by_span_length(
    const ExPolygon                 &unsupported_bridge,
    double                           bridge_angle_rad,
    const BridgeTierPartitionParams &params)
{
    std::vector<TieredBridgeFragment> out;
    if (unsupported_bridge.empty())
        return out;

    const double short_max  = std::max(0.1, params.short_max_mm);
    const double medium_max = std::max(short_max + 0.1, params.medium_max_mm);
    const double hysteresis = std::max(0.0, params.hysteresis_mm);
    const double spacing_mm = std::max(0.05, params.scan_spacing_mm);

    ExPolygon rot = unsupported_bridge;
    if (std::abs(bridge_angle_rad) > EPSILON)
        rot.rotate(-bridge_angle_rad);

    const BoundingBox bb = get_extents(rot);
    const coord_t bb_h = bb.max.y() - bb.min.y();
    const coord_t bb_w = bb.max.x() - bb.min.x();

    if (bb_h <= coord_t(SCALED_EPSILON)) {
        const double span = unscale<double>(std::max<coord_t>(0, bb_w));
        TieredBridgeFragment frag;
        frag.expolygon      = unsupported_bridge;
        frag.tier           = classify_span_initial(span, short_max, medium_max);
        frag.median_span_mm = float(span);
        out.emplace_back(std::move(frag));
        return out;
    }

    const double dy_scaled = std::max(1.0, scale_(spacing_mm));
    const size_t n_lines   = std::max<size_t>(1, size_t(std::ceil(double(bb_h) / dy_scaled)));

    std::vector<ScanlineSample> samples;
    samples.reserve(n_lines);
    std::vector<double> crossings_x;
    crossings_x.reserve(16);

    int8_t prev_tier = -1;
    for (size_t k = 0; k < n_lines; ++k) {
        const coord_t y_k = bb.min.y() + coord_t(std::llround((double(k) + 0.5) * double(bb_h) / double(n_lines)));
        crossings_x.clear();
        collect_scanline_crossings(rot.contour, y_k, crossings_x);
        for (const Polygon &hole : rot.holes)
            collect_scanline_crossings(hole, y_k, crossings_x);

        if (crossings_x.size() < 2)
            continue;

        std::sort(crossings_x.begin(), crossings_x.end());
        double max_chord_mm = 0.0;
        for (size_t c = 0; c + 1 < crossings_x.size(); c += 2) {
            const double len_mm = unscale<double>(std::max(0.0, crossings_x[c + 1] - crossings_x[c]));
            if (len_mm > max_chord_mm)
                max_chord_mm = len_mm;
        }
        if (max_chord_mm <= EPSILON)
            continue;

        const int8_t tier = classify_span_hysteresis(max_chord_mm, prev_tier, short_max, medium_max, hysteresis);
        samples.push_back(ScanlineSample{ y_k, max_chord_mm, tier });
        prev_tier = tier;
    }

    if (samples.empty()) {
        const double span = unscale<double>(std::max<coord_t>(0, bb_w));
        TieredBridgeFragment frag;
        frag.expolygon      = unsupported_bridge;
        frag.tier           = classify_span_initial(span, short_max, medium_max);
        frag.median_span_mm = float(span);
        out.emplace_back(std::move(frag));
        return out;
    }

    const coord_t pad = coord_t(scale_(1.0));
    std::vector<TierBand> bands;
    bands.reserve(8);
    {
        TierBand cur;
        cur.y_start = bb.min.y() - pad;
        cur.tier    = samples.front().tier;
        cur.spans.push_back(samples.front().span_mm);

        for (size_t i = 1; i < samples.size(); ++i) {
            if (samples[i].tier == cur.tier) {
                cur.spans.push_back(samples[i].span_mm);
            } else {
                const coord_t y_cut = coord_t((int64_t(samples[i - 1].y) + int64_t(samples[i].y)) / 2);
                cur.y_end = y_cut;
                bands.emplace_back(std::move(cur));

                cur         = TierBand{};
                cur.y_start = y_cut;
                cur.tier    = samples[i].tier;
                cur.spans.push_back(samples[i].span_mm);
            }
        }
        cur.y_end = bb.max.y() + pad;
        bands.emplace_back(std::move(cur));
    }

    auto effective_band_height = [&bb](const TierBand &b) -> coord_t {
        const coord_t lo = std::max(b.y_start, bb.min.y());
        const coord_t hi = std::min(b.y_end, bb.max.y());
        return std::max<coord_t>(0, hi - lo);
    };

    auto coalesce_adjacent_same_tier = [&bands]() {
        if (bands.size() < 2)
            return;
        size_t w = 0;
        for (size_t r = 1; r < bands.size(); ++r) {
            if (bands[r].tier == bands[w].tier) {
                bands[w].y_end = bands[r].y_end;
                bands[w].spans.insert(bands[w].spans.end(), bands[r].spans.begin(), bands[r].spans.end());
            } else {
                ++w;
                if (w != r)
                    bands[w] = std::move(bands[r]);
            }
        }
        bands.resize(w + 1);
    };

    // Band smoothing: merge any strip narrower than min_band_width_mm into its wider adjacent neighbor.
    const coord_t min_band_scaled = coord_t(scale_(std::max(0.0, params.min_band_width_mm)));
    if (min_band_scaled > 0) {
        while (bands.size() > 1) {
            size_t  narrowest_idx = bands.size();
            coord_t narrowest_h   = min_band_scaled;
            for (size_t i = 0; i < bands.size(); ++i) {
                const coord_t h = effective_band_height(bands[i]);
                if (h < narrowest_h) {
                    narrowest_h   = h;
                    narrowest_idx = i;
                }
            }
            if (narrowest_idx == bands.size())
                break;

            size_t target_idx = 0;
            if (narrowest_idx == 0) {
                target_idx = 1;
            } else if (narrowest_idx + 1 == bands.size()) {
                target_idx = narrowest_idx - 1;
            } else {
                const coord_t left_h  = effective_band_height(bands[narrowest_idx - 1]);
                const coord_t right_h = effective_band_height(bands[narrowest_idx + 1]);
                target_idx = (left_h >= right_h) ? (narrowest_idx - 1) : (narrowest_idx + 1);
            }

            if (target_idx < narrowest_idx) {
                bands[target_idx].y_end = bands[narrowest_idx].y_end;
            } else {
                bands[target_idx].y_start = bands[narrowest_idx].y_start;
            }
            bands[target_idx].spans.insert(
                bands[target_idx].spans.end(),
                bands[narrowest_idx].spans.begin(),
                bands[narrowest_idx].spans.end());
            bands.erase(bands.begin() + ptrdiff_t(narrowest_idx));
            coalesce_adjacent_same_tier();
        }
    }

    // Fast path: uniform single-tier bridge -> return original ExPolygon untouched (zero distortion).
    if (bands.size() == 1) {
        TieredBridgeFragment frag;
        frag.expolygon      = unsupported_bridge;
        frag.tier           = bands.front().tier;
        frag.median_span_mm = compute_median(bands.front().spans);
        out.emplace_back(std::move(frag));
        return out;
    }

    // Lossless horizontal band clipping at exact shared y_cut coordinates.
    const coord_t x_min = bb.min.x() - pad;
    const coord_t x_max = bb.max.x() + pad;
    const ExPolygons rot_vec{ rot };

    for (const TierBand &band : bands) {
        Polygon band_rect;
        band_rect.points = {
            Point(x_min, band.y_start),
            Point(x_max, band.y_start),
            Point(x_max, band.y_end),
            Point(x_min, band.y_end),
        };
        ExPolygons clipped = intersection_ex(rot_vec, Polygons{ band_rect });
        const float med_span = compute_median(band.spans);
        for (ExPolygon &frag_poly : clipped) {
            if (frag_poly.empty())
                continue;
            if (std::abs(bridge_angle_rad) > EPSILON)
                frag_poly.rotate(bridge_angle_rad);
            TieredBridgeFragment frag;
            frag.expolygon      = std::move(frag_poly);
            frag.tier           = band.tier;
            frag.median_span_mm = med_span;
            out.emplace_back(std::move(frag));
        }
    }

    // Safety fallback if numerical clipping dropped everything.
    if (out.empty()) {
        TieredBridgeFragment frag;
        frag.expolygon      = unsupported_bridge;
        frag.tier           = bands.front().tier;
        frag.median_span_mm = compute_median(bands.front().spans);
        out.emplace_back(std::move(frag));
    }

    return out;
}

std::vector<BridgeCurveKnot> parse_bridge_length_curve(const std::string &curve_json)
{
    std::vector<BridgeCurveKnot> knots;
    if (curve_json.empty())
        return knots;

    try {
        const nlohmann::json j = nlohmann::json::parse(curve_json);
        if (!j.is_array())
            return knots;

        knots.reserve(j.size());
        for (const auto &item : j) {
            if (!item.is_object())
                continue;
            if (!item.contains("span") || !item["span"].is_number())
                continue;
            const double span = item["span"].get<double>();
            if (!std::isfinite(span) || span <= 0.0)
                continue;

            BridgeCurveKnot k;
            k.span_mm = span;
            if (item.contains("speed") && item["speed"].is_number()) {
                const double v = item["speed"].get<double>();
                if (std::isfinite(v) && v > 0.0)
                    k.speed = v;
            }
            if (item.contains("flow") && item["flow"].is_number()) {
                const double v = item["flow"].get<double>();
                if (std::isfinite(v) && v > 0.0)
                    k.flow = v;
            }
            if (item.contains("density") && item["density"].is_number()) {
                const double v = item["density"].get<double>();
                if (std::isfinite(v) && v > 0.0)
                    k.density = v;
            }
            if (item.contains("accel") && item["accel"].is_number()) {
                const double v = item["accel"].get<double>();
                if (std::isfinite(v) && v > 0.0)
                    k.accel = v;
            }
            if (item.contains("fan") && item["fan"].is_number()) {
                const double v = item["fan"].get<double>();
                if (std::isfinite(v) && v >= 0.0)
                    k.fan = std::clamp(static_cast<int>(std::llround(v)), 0, 100);
            }
            knots.push_back(k);
        }
    } catch (...) {
        return {};
    }

    std::stable_sort(knots.begin(), knots.end(),
                     [](const BridgeCurveKnot &a, const BridgeCurveKnot &b) { return a.span_mm < b.span_mm; });

    // Deduplicate knots with nearly identical span lengths (keep later entry).
    std::vector<BridgeCurveKnot> dedup;
    dedup.reserve(knots.size());
    for (const BridgeCurveKnot &k : knots) {
        if (!dedup.empty() && std::abs(k.span_mm - dedup.back().span_mm) < 1e-3)
            dedup.back() = k;
        else
            dedup.push_back(k);
    }
    return dedup;
}

std::vector<BridgeCurveKnot> resolve_bridge_length_curve(const PrintRegionBridgeTierConfig &cfg)
{
    auto parsed = parse_bridge_length_curve(cfg.bridge_length_curve.value);
    if (!parsed.empty())
        return parsed;

    const double s_span = std::max(0.5, cfg.bridge_tier_short_max_len.value);
    const double m_span = std::max(s_span + 0.5, cfg.bridge_tier_medium_max_len.value);
    const double l_span = std::max(m_span * 2.0, m_span + 15.0);

    BridgeCurveKnot ks;
    ks.span_mm = s_span;
    ks.speed   = cfg.bridge_short_speed.value;
    ks.flow    = cfg.bridge_short_flow.value;
    ks.density = cfg.bridge_short_density.value;
    ks.accel   = cfg.bridge_short_acceleration.value;
    ks.fan     = cfg.bridge_short_fan_speed.value;

    BridgeCurveKnot km;
    km.span_mm = m_span;
    km.speed   = cfg.bridge_medium_speed.value;
    km.flow    = cfg.bridge_medium_flow.value;
    km.density = cfg.bridge_medium_density.value;
    km.accel   = cfg.bridge_medium_acceleration.value;
    km.fan     = cfg.bridge_medium_fan_speed.value;

    BridgeCurveKnot kl;
    kl.span_mm = l_span;
    kl.speed   = cfg.bridge_long_speed.value;
    kl.flow    = cfg.bridge_long_flow.value;
    kl.density = cfg.bridge_long_density.value;
    kl.accel   = cfg.bridge_long_acceleration.value;
    kl.fan     = cfg.bridge_long_fan_speed.value;

    return { ks, km, kl };
}

BridgeInterpolatedParams eval_bridge_curve(const std::vector<BridgeCurveKnot> &knots, double span_mm)
{
    BridgeInterpolatedParams out;
    if (knots.empty() || !std::isfinite(span_mm))
        return out;

    auto interp_double = [&](auto getter) -> double {
        double prev_s = 0.0, prev_v = 0.0;
        bool   has_prev = false;
        for (const BridgeCurveKnot &k : knots) {
            const double v = getter(k);
            if (!(v > 0.0) || !std::isfinite(v))
                continue;
            if (!has_prev) {
                if (span_mm <= k.span_mm)
                    return v;
                prev_s   = k.span_mm;
                prev_v   = v;
                has_prev = true;
            } else {
                if (span_mm <= k.span_mm) {
                    const double ds = k.span_mm - prev_s;
                    const double t  = (ds > 1e-9) ? std::clamp((span_mm - prev_s) / ds, 0.0, 1.0) : 1.0;
                    return prev_v + t * (v - prev_v);
                }
                prev_s = k.span_mm;
                prev_v = v;
            }
        }
        return has_prev ? prev_v : 0.0;
    };

    out.speed   = interp_double([](const BridgeCurveKnot &k) { return k.speed; });
    out.flow    = interp_double([](const BridgeCurveKnot &k) { return k.flow; });
    out.density = interp_double([](const BridgeCurveKnot &k) { return k.density; });
    out.accel   = interp_double([](const BridgeCurveKnot &k) { return k.accel; });

    // Fan speed allows 0% as an explicit valid override, with < 0 meaning inherit.
    {
        double prev_s = 0.0, prev_v = -1.0;
        bool   has_prev = false;
        bool   resolved = false;
        for (const BridgeCurveKnot &k : knots) {
            if (k.fan < 0)
                continue;
            const double v = static_cast<double>(std::clamp(k.fan, 0, 100));
            if (!has_prev) {
                if (span_mm <= k.span_mm) {
                    out.fan  = static_cast<int>(std::llround(v));
                    resolved = true;
                    break;
                }
                prev_s   = k.span_mm;
                prev_v   = v;
                has_prev = true;
            } else {
                if (span_mm <= k.span_mm) {
                    const double ds = k.span_mm - prev_s;
                    const double t  = (ds > 1e-9) ? std::clamp((span_mm - prev_s) / ds, 0.0, 1.0) : 1.0;
                    out.fan  = std::clamp(static_cast<int>(std::llround(prev_v + t * (v - prev_v))), 0, 100);
                    resolved = true;
                    break;
                }
                prev_s = k.span_mm;
                prev_v = v;
            }
        }
        if (!resolved && has_prev)
            out.fan = std::clamp(static_cast<int>(std::llround(prev_v)), 0, 100);
    }

    return out;
}

bool generate_interpolated_bridge_infill(
    const ExPolygon                  &expanded_bridge,
    const ExPolygons                 &unsupported_bridges,
    const InterpolatedBridgeFillSpec &spec,
    ExtrusionEntitiesPtr             &out_entities)
{
    if (expanded_bridge.empty() || spec.knots.empty())
        return false;

    const BoundingBox raw_bb = get_extents(expanded_bridge);

    // Rotate expanded bridge and overlapping unsupported polygons into horizontal-strand frame.
    ExPolygon exp_rot = expanded_bridge;
    if (std::abs(spec.bridge_angle_rad) > EPSILON)
        exp_rot.rotate(-spec.bridge_angle_rad);

    const BoundingBox bb = get_extents(exp_rot);
    if (bb.max.y() <= bb.min.y() || bb.max.x() <= bb.min.x())
        return false;

    ExPolygons unsup_rot;
    BoundingBox unsup_bb;
    for (const ExPolygon &up : unsupported_bridges) {
        if (up.empty())
            continue;
        if (!get_extents(up).overlap(raw_bb))
            continue;
        ExPolygon ur = up;
        if (std::abs(spec.bridge_angle_rad) > EPSILON)
            ur.rotate(-spec.bridge_angle_rad);
        unsup_bb.merge(get_extents(ur));
        unsup_rot.emplace_back(std::move(ur));
    }

    auto collect_expoly_intervals = [](const ExPolygon &ep, coord_t y_scan, std::vector<std::pair<double, double>> &intervals) {
        std::vector<double> xs;
        collect_scanline_crossings(ep.contour, y_scan, xs);
        for (const Polygon &hole : ep.holes)
            collect_scanline_crossings(hole, y_scan, xs);
        if (xs.size() < 2)
            return;
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2) {
            if (xs[i + 1] > xs[i] + 1.0)
                intervals.emplace_back(xs[i], xs[i + 1]);
        }
    };

    auto measure_span_mm = [&](coord_t y_scan, double x0, double x1) -> double {
        const double fallback_mm = std::max(0.1, unscale<double>(x1 - x0));
        if (unsup_rot.empty() || !unsup_bb.defined || unsup_bb.max.y() <= unsup_bb.min.y())
            return fallback_mm;

        // Clamp probe Y inside unsupported bbox so strands near the anchor edge inherit the true
        // adjacent free-hanging span rather than reading zero on the pillar lip.
        const coord_t y_probe = std::clamp(y_scan, unsup_bb.min.y() + 1, unsup_bb.max.y() - 1);
        double best_overlap_mm = 0.0;
        double nearest_mm      = 0.0;
        double nearest_dist    = std::numeric_limits<double>::max();
        const double x_mid     = 0.5 * (x0 + x1);

        std::vector<std::pair<double, double>> u_ints;
        for (const ExPolygon &ur : unsup_rot) {
            u_ints.clear();
            collect_expoly_intervals(ur, y_probe, u_ints);
            for (const auto &[ux0, ux1] : u_ints) {
                const double span_len = unscale<double>(ux1 - ux0);
                const double ov = std::min(x1, ux1) - std::max(x0, ux0);
                if (ov > 0.0) {
                    best_overlap_mm = std::max(best_overlap_mm, span_len);
                } else {
                    const double d = (x_mid < ux0) ? (ux0 - x_mid) : (x_mid - ux1);
                    if (d < nearest_dist) {
                        nearest_dist = d;
                        nearest_mm   = span_len;
                    }
                }
            }
        }
        if (best_overlap_mm > 0.05)
            return best_overlap_mm;
        if (nearest_mm > 0.05)
            return nearest_mm;
        return fallback_mm;
    };

    auto make_strand_flow = [&](double flow_ratio) -> Flow {
        const double eff_flow = (flow_ratio > 0.0) ? flow_ratio : std::max(0.1, spec.base_bridge_flow);
        if (spec.thick_bridges) {
            float thread_d = (spec.base_line_width > 0.f) ? spec.base_line_width : spec.nozzle_diameter;
            thread_d *= static_cast<float>(std::sqrt(std::max(0.1, eff_flow)));
            return Flow::bridging_flow(thread_d, spec.nozzle_diameter);
        }
        Flow f = spec.base_flow;
        if (spec.base_line_width > 0.f)
            f = Flow(spec.base_line_width, f.height(), spec.nozzle_diameter);
        return f.with_flow_ratio(eff_flow);
    };

    auto pitch_for_params = [&](const BridgeInterpolatedParams &p, const Flow &sf) -> coord_t {
        const double dens_frac = std::clamp(
            (p.density > 0.0) ? (p.density * 0.01) : std::max(0.1, spec.base_bridge_density),
            0.40, 2.50);
        const double pitch_mm = std::max(0.12, static_cast<double>(sf.spacing()) / dens_frac);
        return std::max<coord_t>(scale_(0.12), coord_t(std::llround(scale_(pitch_mm))));
    };

    // Estimate initial pitch at bottom of bridge so the first strand starts cleanly inside bb.min.y().
    const double init_span_mm = measure_span_mm(bb.min.y() + 1, double(bb.min.x()), double(bb.max.x()));
    const BridgeInterpolatedParams init_p = eval_bridge_curve(spec.knots, init_span_mm);
    const Flow init_flow = make_strand_flow(init_p.flow);
    coord_t cur_pitch = pitch_for_params(init_p, init_flow);

    std::vector<ExtrusionPath> paths;
    std::vector<std::pair<double, double>> row_ints;
    const coord_t min_seg_len = std::max<coord_t>(scale_(0.15), coord_t(std::llround(0.25 * double(init_flow.scaled_width()))));

    coord_t y = bb.min.y() + cur_pitch / 2;
    size_t  row_idx = 0;
    while (y <= bb.max.y() - cur_pitch / 2 + 1) {
        row_ints.clear();
        collect_expoly_intervals(exp_rot, y, row_ints);

        coord_t row_min_pitch = cur_pitch;
        bool    row_has_seg   = false;
        const bool reverse_row = (row_idx % 2) == 1;

        if (!row_ints.empty()) {
            const size_t n_ints = row_ints.size();
            for (size_t idx = 0; idx < n_ints; ++idx) {
                const size_t ii = reverse_row ? (n_ints - 1 - idx) : idx;
                const double x0 = row_ints[ii].first;
                const double x1 = row_ints[ii].second;
                if (coord_t(std::llround(x1 - x0)) < min_seg_len)
                    continue;

                const double L_mm = measure_span_mm(y, x0, x1);
                const BridgeInterpolatedParams ip = eval_bridge_curve(spec.knots, L_mm);
                const Flow sf = make_strand_flow(ip.flow);
                const coord_t p_seg = pitch_for_params(ip, sf);
                row_min_pitch = row_has_seg ? std::min(row_min_pitch, p_seg) : p_seg;
                row_has_seg = true;

                Point pa(coord_t(std::llround(x0)), y);
                Point pb(coord_t(std::llround(x1)), y);
                if (reverse_row)
                    std::swap(pa, pb);
                if (std::abs(spec.bridge_angle_rad) > EPSILON) {
                    pa.rotate(spec.bridge_angle_rad);
                    pb.rotate(spec.bridge_angle_rad);
                }

                ExtrusionPath ep(spec.role, sf.mm3_per_mm(), sf.width(), sf.height());
                ep.polyline.points.emplace_back(pa.x(), pa.y(), coord_t(0));
                ep.polyline.points.emplace_back(pb.x(), pb.y(), coord_t(0));
                ep.bridge_tier    = 0;
                ep.bridge_span_mm = static_cast<float>(L_mm);
                paths.emplace_back(std::move(ep));
            }
            if (row_has_seg)
                ++row_idx;
        }

        cur_pitch = std::max<coord_t>(scale_(0.12), row_min_pitch);
        y += cur_pitch;
    }

    if (paths.empty())
        return false;

    auto *coll = new ExtrusionEntityCollection();
    coll->no_sort = true;
    coll->entities.reserve(paths.size());
    for (ExtrusionPath &p : paths)
        coll->entities.push_back(new ExtrusionPath(std::move(p)));
    out_entities.push_back(coll);
    return true;
}

} // namespace Slic3r
