#pragma once

#include <utility>

#include "FillBase.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Polyline.hpp"

namespace Slic3r {

class Point;

// Variant 1: Strictly inside-out concentric (ignores SurfaceFillOrder::Default).
class FillConcentricOutward : public Fill
{
public:
    ~FillConcentricOutward() override = default;
    bool is_self_crossing() override { return false; }

protected:
    Fill *clone() const override { return new FillConcentricOutward(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
    bool  no_sort() const override { return true; }
};

// Variant 2: Skip-loop bidirectional concentric (even depths inward, odd depths outward).
class FillConcentricInterleaved : public Fill
{
public:
    ~FillConcentricInterleaved() override = default;
    bool is_self_crossing() override { return false; }

protected:
    Fill *clone() const override { return new FillConcentricInterleaved(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
    bool  no_sort() const override { return true; }
};

// Variant 3: Center-free open-arc concentric wavefront expanding from a bounding-box corner.
class FillCornerWavefront : public Fill
{
public:
    ~FillCornerWavefront() override = default;
    bool is_self_crossing() override { return false; }

protected:
    Fill *clone() const override { return new FillCornerWavefront(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
    bool  no_sort() const override { return true; }
};

// Variant 4: Center-free linear sweep reordered inside-out alternating opposite sides.
class FillBilateralRectilinear : public Fill
{
public:
    ~FillBilateralRectilinear() override = default;
    bool is_self_crossing() override { return false; }

protected:
    Fill *clone() const override { return new FillBilateralRectilinear(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
    bool  no_sort() const override { return true; }
};

} // namespace Slic3r
