#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Fill/FillBase.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/Polyline.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Surface.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;

namespace {

Polygon make_rect_ccw(double x0, double y0, double x1, double y1)
{
    Polygon p;
    p.points = {
        Point(scale_(x0), scale_(y0)),
        Point(scale_(x1), scale_(y0)),
        Point(scale_(x1), scale_(y1)),
        Point(scale_(x0), scale_(y1)),
    };
    return p;
}

// Builds a rounded rectangle polygon (CCW if !cw, CW if cw for holes).
Polygon make_rounded_rect(double x0, double y0, double x1, double y1, double r, bool cw, int arc_steps = 8)
{
    r = std::min(r, 0.45 * std::min(x1 - x0, y1 - y0));
    Polygon p;
    auto add_arc = [&](double cx, double cy, double a0, double a1) {
        for (int i = 0; i <= arc_steps; ++i) {
            const double a = a0 + (a1 - a0) * (double(i) / double(arc_steps));
            p.points.emplace_back(scale_(cx + r * std::cos(a)), scale_(cy + r * std::sin(a)));
        }
    };
    // Bottom-right, top-right, top-left, bottom-left corners (CCW).
    add_arc(x1 - r, y0 + r, -0.5 * M_PI, 0.0);
    add_arc(x1 - r, y1 - r, 0.0, 0.5 * M_PI);
    add_arc(x0 + r, y1 - r, 0.5 * M_PI, M_PI);
    add_arc(x0 + r, y0 + r, M_PI, 1.5 * M_PI);
    if (cw)
        p.reverse();
    return p;
}

Polygon make_circle_ccw(double cx, double cy, double r, int steps = 48)
{
    Polygon p;
    p.points.reserve(static_cast<size_t>(steps));
    for (int i = 0; i < steps; ++i) {
        const double a = (2.0 * M_PI * double(i)) / double(steps);
        p.points.emplace_back(scale_(cx + r * std::cos(a)), scale_(cy + r * std::sin(a)));
    }
    return p;
}

// Canonical filleted ladder:
//   Outer: [0, 60] x [0, 70] mm
//   Left leg:  [0, 6] x [0, 70], Right leg: [54, 60] x [0, 70]
//   Bottom rung: [0, 60] x [0, 6], Mid rung: [6, 54] x [32, 38], Top rung: [0, 60] x [64, 70]
//   2 rounded-rectangle holes with r = 2 mm: [6, 54] x [6, 32] and [6, 54] x [38, 64]
ExPolygon make_filleted_ladder()
{
    ExPolygon ladder;
    ladder.contour = make_rect_ccw(0.0, 0.0, 60.0, 70.0);
    ladder.holes.push_back(make_rounded_rect(6.0, 6.0, 54.0, 32.0, 2.0, /*cw=*/true));
    ladder.holes.push_back(make_rounded_rect(6.0, 38.0, 54.0, 64.0, 2.0, /*cw=*/true));
    return ladder;
}

// L-shape without holes: vertical arm [0, 8] x [0, 36] U horizontal arm [0, 36] x [0, 8].
ExPolygon make_l_shape()
{
    Polygons parts;
    parts.push_back(make_rect_ccw(0.0, 0.0, 8.0, 36.0));
    parts.push_back(make_rect_ccw(0.0, 0.0, 36.0, 8.0));
    ExPolygons u = union_ex(parts);
    REQUIRE(u.size() == 1);
    return u.front();
}

// T-junction without holes: horizontal top bar [0, 40] x [24, 32] U vertical stem [16, 24] x [0, 24].
ExPolygon make_t_junction()
{
    Polygons parts;
    parts.push_back(make_rect_ccw(0.0, 24.0, 40.0, 32.0));
    parts.push_back(make_rect_ccw(16.0, 0.0, 24.0, 24.0));
    ExPolygons u = union_ex(parts);
    REQUIRE(u.size() == 1);
    return u.front();
}

Polylines run_fill(InfillPattern pattern,
                   const ExPolygon &expoly,
                   double spacing_mm,
                   float angle_rad = 0.f,
                   bool dont_adjust = true,
                   double overlap_mm = 0.0)
{
    std::unique_ptr<Fill> f(Fill::new_from_type(pattern));
    REQUIRE(f != nullptr);
    f->spacing        = spacing_mm;
    f->overlap        = overlap_mm;
    f->angle          = angle_rad;
    f->fixed_angle    = true;
    f->loop_clipping  = scale_(0.05);
    f->layer_id       = 0;
    f->z              = 0.2;
    f->set_bounding_box(expoly.contour.bounding_box());

    FillParams params;
    params.density     = 1.0f;
    params.dont_adjust = dont_adjust;
    params.fill_order  = SurfaceFillOrder::Default;

    Surface surface(stTop, expoly);
    return f->fill_surface(&surface, params);
}

// Computes fraction of `target` area covered by buffering `paths` with half-width `half_w_mm`.
double coverage_ratio(const ExPolygon &target, const Polylines &paths, double half_w_mm)
{
    const double target_area = target.area();
    if (target_area <= 0.0 || paths.empty())
        return 0.0;
    const Polygons   buf     = offset(paths, float(scale_(half_w_mm)), jtRound, 0., etOpenRound);
    const ExPolygons covered = intersection_ex(target, buf);
    double           cov_a   = 0.0;
    for (const ExPolygon &e : covered)
        cov_a += e.area();
    return cov_a / target_area;
}

// Computes fraction of polyline segment length inside `region_box` whose direction is within
// `max_deg` of horizontal (if !check_vertical) or vertical (if check_vertical).
struct AlignmentStats
{
    double total_len   = 0.0;
    double aligned_len = 0.0;
    double ratio() const { return total_len > 0.0 ? aligned_len / total_len : 0.0; }
};

AlignmentStats measure_alignment_in_box(const Polylines &paths, const Polygon &box, bool check_vertical, double max_deg = 15.0)
{
    AlignmentStats stats;
    const Polylines clipped = intersection_pl(paths, box);
    const double    cos_lim = std::cos(max_deg * M_PI / 180.0);
    for (const Polyline &pl : clipped) {
        for (size_t i = 0; i + 1 < pl.points.size(); ++i) {
            const Vec2d  d = (pl.points[i + 1] - pl.points[i]).cast<double>();
            const double l = d.norm();
            if (l <= 1e-6)
                continue;
            stats.total_len += l;
            const double align = check_vertical ? (std::abs(d.y()) / l) : (std::abs(d.x()) / l);
            if (align >= cos_lim)
                stats.aligned_len += l;
        }
    }
    return stats;
}

#ifdef ORCA_CONFORMAL_FILL_DEBUG_SVG
void dump_toolpath_svg(const std::string &filepath, const ExPolygon &expoly, const Polylines &paths)
{
    const BoundingBox bb = expoly.contour.bounding_box();
    const double      x0 = unscale<double>(bb.min.x()) - 2.0;
    const double      y0 = unscale<double>(bb.min.y()) - 2.0;
    const double      w  = unscale<double>(bb.size().x()) + 4.0;
    const double      h  = unscale<double>(bb.size().y()) + 4.0;

    std::ofstream ofs(filepath);
    if (!ofs)
        return;
    ofs << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"" << x0 << " " << y0 << " " << w << " " << h << "\">\n";
    ofs << "<g transform=\"translate(0," << (2.0 * y0 + h) << ") scale(1,-1)\">\n";

    auto write_poly = [&](const Polygon &poly, const char *fill_col) {
        ofs << "<polygon points=\"";
        for (const Point &pt : poly.points)
            ofs << unscale<double>(pt.x()) << "," << unscale<double>(pt.y()) << " ";
        ofs << "\" fill=\"" << fill_col << "\" stroke=\"#222\" stroke-width=\"0.12\"/>\n";
    };
    write_poly(expoly.contour, "#eeeeee");
    for (const Polygon &hole : expoly.holes)
        write_poly(hole, "#ffffff");

    const size_t n = std::max<size_t>(1, paths.size());
    for (size_t i = 0; i < paths.size(); ++i) {
        const double t = double(i) / double(std::max<size_t>(1, n - 1));
        const int    r = int(255.0 * t);
        const int    b = int(255.0 * (1.0 - t));
        ofs << "<polyline points=\"";
        for (const Point &pt : paths[i].points)
            ofs << unscale<double>(pt.x()) << "," << unscale<double>(pt.y()) << " ";
        ofs << "\" fill=\"none\" stroke=\"rgb(" << r << ",40," << b << ")\" stroke-width=\"0.18\" stroke-linecap=\"round\"/>\n";
    }
    ofs << "</g></svg>\n";
}
#endif

} // namespace

// ============================================================================
// 1. Config round-trip, defaults preservation, and Fill::new_from_type
// ============================================================================
TEST_CASE("Anti-bulge fill patterns config round-trip and no_sort invariant", "[Fill][AntiBulge]")
{
    const std::vector<std::pair<InfillPattern, std::string>> variants = {
        { ipConcentricOutward,     "concentric_outward"     },
        { ipConcentricInterleaved, "concentric_interleaved" },
        { ipCornerWavefront,       "corner_wavefront"       },
        { ipBilateralRectilinear,  "bilateral_rectilinear"  },
        { ipConformalMonotonic,    "conformal_monotonic"    },
    };

    // Defaults must remain untouched for backward compatibility.
    const PrintRegionConfig default_cfg;
    CHECK(default_cfg.top_surface_pattern.value == ipMonotonicLine);
    CHECK(default_cfg.bottom_surface_pattern.value == ipMonotonic);
    CHECK(default_cfg.ironing_pattern.value == ipRectilinear);

    const ConfigOptionDef *top_def     = print_config_def.get("top_surface_pattern");
    const ConfigOptionDef *bottom_def  = print_config_def.get("bottom_surface_pattern");
    const ConfigOptionDef *ironing_def = print_config_def.get("ironing_pattern");
    REQUIRE(top_def != nullptr);
    REQUIRE(bottom_def != nullptr);
    REQUIRE(ironing_def != nullptr);

    for (const auto &[pat, key] : variants) {
        INFO("Testing variant: " << key);
        CHECK(top_def->has_enum_value(key));
        CHECK(bottom_def->has_enum_value(key));
        CHECK(ironing_def->has_enum_value(key));

        // Deserialize & re-serialize through PrintRegionConfig.
        PrintRegionConfig cfg;
        REQUIRE(cfg.top_surface_pattern.deserialize(key));
        REQUIRE(cfg.bottom_surface_pattern.deserialize(key));
        REQUIRE(cfg.ironing_pattern.deserialize(key));
        CHECK(cfg.top_surface_pattern.value == pat);
        CHECK(cfg.bottom_surface_pattern.value == pat);
        CHECK(cfg.ironing_pattern.value == pat);
        CHECK(cfg.top_surface_pattern.serialize() == key);
        CHECK(cfg.ironing_pattern.serialize() == key);

        // Factory instantiation and mandatory no_sort() == true.
        std::unique_ptr<Fill> f_by_enum(Fill::new_from_type(pat));
        std::unique_ptr<Fill> f_by_name(Fill::new_from_type(key));
        REQUIRE(f_by_enum != nullptr);
        REQUIRE(f_by_name != nullptr);
        CHECK(f_by_enum->no_sort());
        CHECK(f_by_name->no_sort());
        CHECK_FALSE(f_by_enum->is_self_crossing());
    }
}

// ============================================================================
// 2. Plain Rectangle — verifying all 5 variants' specific invariants
// ============================================================================
TEST_CASE("Anti-bulge fill patterns on plain rectangle", "[Fill][AntiBulge]")
{
    // 10 * s wide (5mm), 30 * s long (15mm) with s = 0.5mm.
    const double    s    = 0.5;
    const ExPolygon rect = ExPolygon(make_rect_ccw(0.0, 0.0, 15.0, 5.0));

    SECTION("Variant 1: ipConcentricOutward prints strictly inside-out")
    {
        const Polylines pls = run_fill(ipConcentricOutward, rect, s);
        REQUIRE(pls.size() >= 4);

        // Loop lengths must strictly increase from innermost to outermost.
        for (size_t i = 1; i < pls.size(); ++i)
            CHECK(pls[i].length() > pls[i - 1].length());
    }

    SECTION("Variant 2: ipConcentricInterleaved emits even depths inward then odd depths outward")
    {
        const Polylines pls = run_fill(ipConcentricInterleaved, rect, s);
        REQUIRE(pls.size() >= 4);

        // Assign rank by descending length (rank 0 = outermost, rank D-1 = innermost).
        std::vector<double> sorted_lens;
        sorted_lens.reserve(pls.size());
        for (const Polyline &pl : pls)
            sorted_lens.push_back(pl.length());
        std::sort(sorted_lens.begin(), sorted_lens.end(), std::greater<double>());

        std::vector<int> depths;
        depths.reserve(pls.size());
        for (const Polyline &pl : pls) {
            auto it = std::min_element(sorted_lens.begin(), sorted_lens.end(),
                                       [&](double a, double b) { return std::abs(a - pl.length()) < std::abs(b - pl.length()); });
            depths.push_back(static_cast<int>(it - sorted_lens.begin()));
        }

        const int D = static_cast<int>(depths.size());
        std::vector<int> expected;
        for (int d = 0; d < D; d += 2)
            expected.push_back(d);
        for (int d = (D % 2 == 0 ? D - 1 : D - 2); d >= 1; d -= 2)
            expected.push_back(d);

        CHECK(depths == expected);
    }

    SECTION("Variant 3: ipCornerWavefront expands monotonically with zero closed loops")
    {
        const Polylines pls = run_fill(ipCornerWavefront, rect, s, 0.f);
        REQUIRE(pls.size() >= 10);

        // Origin is near (0, 0): average radius from (0, 0) must be strictly non-decreasing.
        double prev_r = -1.0;
        for (const Polyline &pl : pls) {
            REQUIRE(pl.points.size() >= 2);
            // Open arcs only (never a closed loop).
            CHECK(pl.first_point() != pl.last_point());
            double r_sum = 0.0;
            for (const Point &pt : pl.points)
                r_sum += std::hypot(unscale<double>(pt.x()), unscale<double>(pt.y()));
            const double avg_r = r_sum / double(pl.points.size());
            CHECK(avg_r >= prev_r - 1e-3);
            prev_r = avg_r;
        }

        // Coverage of the inset fill region (what Fill::fill_surface passes to _fill_surface_single)
        // must be near-100%, and full surface with standard 15% overlap >= 98%.
        const ExPolygons inset_rect = offset_ex(rect, -float(scale_(0.5 * s)));
        REQUIRE(inset_rect.size() == 1);
        CHECK(coverage_ratio(inset_rect.front(), pls, 0.55 * s) >= 0.99);

        const Polylines pls_with_overlap = run_fill(ipCornerWavefront, rect, s, 0.f, true, 0.15 * s);
        CHECK(coverage_ratio(rect, pls_with_overlap, 0.55 * s) >= 0.98);
    }

    SECTION("Variant 4: ipBilateralRectilinear reorders rows inside-out alternating sides")
    {
        const Polylines pls = run_fill(ipBilateralRectilinear, rect, s, 0.f);
        REQUIRE(pls.size() == 10);

        std::vector<double> ys;
        ys.reserve(pls.size());
        for (const Polyline &pl : pls)
            ys.push_back(unscale<double>(pl.first_point().y()));

        // Expected bilateral sequence for 10 rows at y = 0.25, 0.75, ..., 4.75:
        // mid = 5 -> indices: 5, 4, 6, 3, 7, 2, 8, 1, 9, 0.
        std::vector<double> sorted_y = ys;
        std::sort(sorted_y.begin(), sorted_y.end());

        std::vector<int> row_order;
        for (double y : ys) {
            auto it = std::min_element(sorted_y.begin(), sorted_y.end(),
                                       [y](double a, double b) { return std::abs(a - y) < std::abs(b - y); });
            row_order.push_back(static_cast<int>(it - sorted_y.begin()));
        }
        const std::vector<int> expected = { 5, 4, 6, 3, 7, 2, 8, 1, 9, 0 };
        CHECK(row_order == expected);

        // Consecutive row gaps must strictly increase: 1, 2, 3, ..., 9.
        for (size_t i = 2; i < row_order.size(); ++i)
            CHECK(std::abs(row_order[i] - row_order[i - 1]) > std::abs(row_order[i - 1] - row_order[i - 2]));

        CHECK(coverage_ratio(rect, pls, 0.55 * s) >= 0.98);
    }

    SECTION("Variant 5: ipConformalMonotonic sweeps one-sided along long axis with zero center collision")
    {
        const Polylines pls = run_fill(ipConformalMonotonic, rect, s);
        REQUIRE(pls.size() == 10);

        // Every pass must be aligned horizontally (long axis) and advance monotonically in Y (no center collision).
        std::vector<double> pass_ys;
        for (const Polyline &pl : pls) {
            double y_sum = 0.0;
            for (const Point &pt : pl.points)
                y_sum += unscale<double>(pt.y());
            pass_ys.push_back(y_sum / double(pl.points.size()));
        }

        const bool strictly_inc = std::is_sorted(pass_ys.begin(), pass_ys.end(), [](double a, double b) { return a < b - 0.1; });
        const bool strictly_dec = std::is_sorted(pass_ys.begin(), pass_ys.end(), [](double a, double b) { return a > b + 0.1; });
        CHECK((strictly_inc || strictly_dec));

        const AlignmentStats horiz = measure_alignment_in_box(pls, make_rect_ccw(0.0, 0.0, 15.0, 5.0), /*check_vertical=*/false);
        CHECK(horiz.ratio() >= 0.95);
        CHECK(coverage_ratio(rect, pls, 0.55 * s) >= 0.98);
    }
}

// ============================================================================
// 3. Filleted Ladder ExPolygon (Flagship Test Case!)
// ============================================================================
TEST_CASE("Filleted ladder test case for ipConformalMonotonic and all variants", "[Fill][AntiBulge][Ladder]")
{
    const double    s      = 0.5;
    const ExPolygon ladder = make_filleted_ladder();

    const Polylines pls = run_fill(ipConformalMonotonic, ladder, s);
    REQUIRE(!pls.empty());

#ifdef ORCA_CONFORMAL_FILL_DEBUG_SVG
    dump_toolpath_svg("ladder_conformal_monotonic.svg", ladder, pls);
#endif

    // 1) Coverage invariant: >= 98% of ladder area covered by 0.55 * s half-width buffer.
    const double cov = coverage_ratio(ladder, pls, 0.55 * s);
    INFO("Ladder coverage ratio: " << cov);
    CHECK(cov >= 0.98);

    // 2) Local axis alignment: >90% vertical inside legs, >90% horizontal inside rungs.
    const Polygon left_leg_box  = make_rect_ccw(0.0, 6.0, 6.0, 64.0);
    const Polygon right_leg_box = make_rect_ccw(54.0, 6.0, 60.0, 64.0);
    const Polygon bot_rung_box  = make_rect_ccw(6.0, 0.0, 54.0, 6.0);
    const Polygon mid_rung_box  = make_rect_ccw(6.0, 32.0, 54.0, 38.0);
    const Polygon top_rung_box  = make_rect_ccw(6.0, 64.0, 54.0, 70.0);

    const AlignmentStats left_leg_align  = measure_alignment_in_box(pls, left_leg_box, /*check_vertical=*/true);
    const AlignmentStats right_leg_align = measure_alignment_in_box(pls, right_leg_box, /*check_vertical=*/true);
    const AlignmentStats bot_rung_align  = measure_alignment_in_box(pls, bot_rung_box, /*check_vertical=*/false);
    const AlignmentStats mid_rung_align  = measure_alignment_in_box(pls, mid_rung_box, /*check_vertical=*/false);
    const AlignmentStats top_rung_align  = measure_alignment_in_box(pls, top_rung_box, /*check_vertical=*/false);

    CHECK(left_leg_align.ratio() > 0.90);
    CHECK(right_leg_align.ratio() > 0.90);
    CHECK(bot_rung_align.ratio() > 0.90);
    CHECK(mid_rung_align.ratio() > 0.90);
    CHECK(top_rung_align.ratio() > 0.90);

    // 3) No center collision in Left Leg: passes inside mid-height of Left Leg [0, 6] x [12, 26]
    //    must advance monotonically from outer wall (x = 0) inward toward hole wall (x = 6).
    {
        const Polygon       leg_probe = make_rect_ccw(0.0, 12.0, 6.0, 26.0);
        std::vector<double> leg_xs;
        for (const Polyline &pl : pls) {
            const Polylines segs = intersection_pl(Polylines{ pl }, leg_probe);
            for (const Polyline &seg : segs) {
                if (seg.length() < scale_(5.0))
                    continue;
                double x_sum = 0.0;
                for (const Point &pt : seg.points)
                    x_sum += unscale<double>(pt.x());
                leg_xs.push_back(x_sum / double(seg.points.size()));
            }
        }
        REQUIRE(leg_xs.size() >= 10);
        for (size_t i = 1; i < leg_xs.size(); ++i)
            CHECK(leg_xs[i] > leg_xs[i - 1] + 0.1);
    }

    // 4) No center collision & no double-printing in Middle Rung [10, 50] x [32, 38]:
    //    passes must progress strictly monotonically in Y and appear ONCE (not twice!).
    {
        const Polygon       rung_probe = make_rect_ccw(10.0, 32.0, 50.0, 38.0);
        std::vector<double> rung_ys;
        double              total_rung_probe_len_mm = 0.0;
        for (const Polyline &pl : pls) {
            const Polylines segs = intersection_pl(Polylines{ pl }, rung_probe);
            for (const Polyline &seg : segs) {
                total_rung_probe_len_mm += unscale<double>(seg.length());
                if (seg.length() < scale_(20.0))
                    continue;
                double y_sum = 0.0;
                for (const Point &pt : seg.points)
                    y_sum += unscale<double>(pt.y());
                rung_ys.push_back(y_sum / double(seg.points.size()));
            }
        }
        // Expected 12 passes (6mm / 0.5mm) across 40mm probe = 480mm total (definitely NOT 960mm!).
        REQUIRE(rung_ys.size() >= 10);
        REQUIRE(rung_ys.size() <= 14);
        CHECK(total_rung_probe_len_mm < 600.0);

        const bool mono_dec = std::is_sorted(rung_ys.begin(), rung_ys.end(), [](double a, double b) { return a > b + 0.1; });
        const bool mono_inc = std::is_sorted(rung_ys.begin(), rung_ys.end(), [](double a, double b) { return a < b - 0.1; });
        CHECK((mono_dec || mono_inc));
    }

    // 5) Smoke-verify all 4 other variants on the filleted ladder as well.
    for (InfillPattern pat : { ipConcentricOutward, ipConcentricInterleaved, ipCornerWavefront, ipBilateralRectilinear }) {
        const Polylines other_pls = run_fill(pat, ladder, s);
        CHECK(!other_pls.empty());
        CHECK(coverage_ratio(ladder, other_pls, 0.55 * s) >= 0.85);
    }
}

// ============================================================================
// 4. Hole-free L-shape, T-junction, and Isotropic Bulk (Square & Circle)
// ============================================================================
TEST_CASE("ipConformalMonotonic on hole-free L-shape, T-junction, and isotropic shapes", "[Fill][AntiBulge]")
{
    const double s = 0.5;

    SECTION("L-shape conforms to both arms without center seam")
    {
        const ExPolygon l_shape = make_l_shape();
        const Polylines pls     = run_fill(ipConformalMonotonic, l_shape, s);
        REQUIRE(!pls.empty());
        CHECK(coverage_ratio(l_shape, pls, 0.55 * s) >= 0.98);

        const AlignmentStats vert_arm  = measure_alignment_in_box(pls, make_rect_ccw(0.0, 10.0, 8.0, 34.0), /*check_vertical=*/true);
        const AlignmentStats horiz_arm = measure_alignment_in_box(pls, make_rect_ccw(10.0, 0.0, 34.0, 8.0), /*check_vertical=*/false);
        CHECK(vert_arm.ratio() > 0.90);
        CHECK(horiz_arm.ratio() > 0.90);
    }

    SECTION("T-junction aligns horizontal bar and vertical stem cleanly")
    {
        const ExPolygon t_shape = make_t_junction();
        const Polylines pls     = run_fill(ipConformalMonotonic, t_shape, s);
        REQUIRE(!pls.empty());
        CHECK(coverage_ratio(t_shape, pls, 0.55 * s) >= 0.98);

        const AlignmentStats top_bar  = measure_alignment_in_box(pls, make_rect_ccw(2.0, 24.0, 38.0, 32.0), /*check_vertical=*/false);
        const AlignmentStats stem_bar = measure_alignment_in_box(pls, make_rect_ccw(16.0, 2.0, 24.0, 22.0), /*check_vertical=*/true);
        CHECK(top_bar.ratio() > 0.90);
        CHECK(stem_bar.ratio() > 0.90);
    }

    SECTION("Circle isotropic bulk covers >= 98% with zero closed center loops")
    {
        const ExPolygon circle = ExPolygon(make_circle_ccw(10.0, 10.0, 8.0));
        const Polylines pls    = run_fill(ipConformalMonotonic, circle, s);
        REQUIRE(!pls.empty());
        for (const Polyline &pl : pls)
            CHECK(pl.first_point() != pl.last_point());
        CHECK(coverage_ratio(circle, pls, 0.55 * s) >= 0.98);
    }
}

// ============================================================================
// 5. Degenerate & Tiny Polygons (must never crash or infinite-loop)
// ============================================================================
TEST_CASE("Anti-bulge fill patterns handle degenerate and tiny polygons safely", "[Fill][AntiBulge]")
{
    const double s = 0.5;
    const std::vector<ExPolygon> edge_cases = {
        ExPolygon(make_rect_ccw(0.0, 0.0, 0.2, 0.2)),   // smaller than spacing (width < spacing)
        ExPolygon(make_rect_ccw(0.0, 0.0, 0.4, 5.0)),   // thinner than spacing
        ExPolygon(make_rect_ccw(0.0, 0.0, 0.8, 0.8)),   // barely wider than 1 spacing
        ExPolygon(),                                     // empty
    };

    for (InfillPattern pat : { ipConcentricOutward, ipConcentricInterleaved, ipCornerWavefront, ipBilateralRectilinear, ipConformalMonotonic }) {
        for (const ExPolygon &poly : edge_cases) {
            REQUIRE_NOTHROW(run_fill(pat, poly, s));
        }
    }
}
