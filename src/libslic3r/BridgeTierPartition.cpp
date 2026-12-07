#include "BridgeTierPartition.hpp"

#include "BoundingBox.hpp"
#include "ClipperUtils.hpp"
#include "Point.hpp"
#include "Polygon.hpp"
#include "libslic3r.h"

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

} // namespace Slic3r
