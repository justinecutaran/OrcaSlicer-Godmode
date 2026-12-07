#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Fill/Fill.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

Polygon make_rect_ccw(double x0, double y0, double x1, double y1)
{
    Polygon p;
    p.points = {
        { coord_t(scale_(x0)), coord_t(scale_(y0)) },
        { coord_t(scale_(x1)), coord_t(scale_(y0)) },
        { coord_t(scale_(x1)), coord_t(scale_(y1)) },
        { coord_t(scale_(x0)), coord_t(scale_(y1)) },
    };
    return p;
}

ExPolygon make_rect_ex(double x0, double y0, double x1, double y1)
{
    return ExPolygon(make_rect_ccw(x0, y0, x1, y1));
}

double area_mm2(const ExPolygons &exps)
{
    return area(exps) * SCALING_FACTOR * SCALING_FACTOR;
}

} // namespace

TEST_CASE("Isolated thin strip is dropped while wider strip is kept", "[IroningThinTops]")
{
    const ExPolygons thin_strip = { make_rect_ex(0.0, 0.0, 1.5, 50.0) };
    const ExPolygons wide_strip = { make_rect_ex(0.0, 0.0, 2.5, 50.0) };

    const ExPolygons filtered_thin = filter_isolated_thin_ironing_tops(thin_strip, 2.0);
    REQUIRE(filtered_thin.empty());

    const ExPolygons filtered_wide = filter_isolated_thin_ironing_tops(wide_strip, 2.0);
    REQUIRE(filtered_wide.size() == 1);
    REQUIRE_THAT(area_mm2(filtered_wide), WithinAbs(2.5 * 50.0, 1e-3));
}

TEST_CASE("Thin arm connected to a wider deck is preserved in full", "[IroningThinTops]")
{
    // 15x15 mm wide deck unioned with a 1.2x20 mm thin handle (L/T-shaped single island).
    const Polygons parts = {
        make_rect_ccw(0.0, 0.0, 15.0, 15.0),
        make_rect_ccw(15.0, 6.9, 35.0, 8.1)
    };
    const ExPolygons connected = union_safety_offset_ex(parts);
    REQUIRE(connected.size() == 1);
    const double expected_area = area_mm2(connected);
    REQUIRE_THAT(expected_area, WithinAbs(15.0 * 15.0 + 20.0 * 1.2, 0.2));

    const ExPolygons filtered = filter_isolated_thin_ironing_tops(connected, 2.0);
    REQUIRE(filtered.size() == 1);
    REQUIRE_THAT(area_mm2(filtered), WithinAbs(expected_area, 1e-3));
}

TEST_CASE("Mixed layer drops standalone thin rib and thin hollow frame while keeping wide deck with thin tab", "[IroningThinTops]")
{
    // (a) Standalone 1.2 x 10 mm rib
    const ExPolygon standalone_rib = make_rect_ex(0.0, 0.0, 1.2, 10.0);

    // (b) Standalone 20 x 20 mm square with 17 x 17 mm centered hole (1.5 mm frame wall thickness)
    ExPolygon thin_frame(make_rect_ccw(20.0, 0.0, 40.0, 20.0));
    Polygon hole = make_rect_ccw(21.5, 1.5, 38.5, 18.5);
    hole.reverse();
    thin_frame.holes.push_back(std::move(hole));

    // (c) 15 x 15 mm wide deck connected to a 1.2 x 10 mm thin tab
    const ExPolygons deck_with_tab = union_safety_offset_ex(Polygons{
        make_rect_ccw(60.0, 0.0, 75.0, 15.0),
        make_rect_ccw(75.0, 6.9, 85.0, 8.1)
    });
    REQUIRE(deck_with_tab.size() == 1);
    const double expected_deck_area = area_mm2(deck_with_tab);

    ExPolygons layer_islands;
    layer_islands.push_back(standalone_rib);
    layer_islands.push_back(thin_frame);
    layer_islands.push_back(deck_with_tab.front());

    const ExPolygons filtered = filter_isolated_thin_ironing_tops(layer_islands, 2.0);
    REQUIRE(filtered.size() == 1);
    REQUIRE_THAT(area_mm2(filtered), WithinAbs(expected_deck_area, 1e-3));
}
