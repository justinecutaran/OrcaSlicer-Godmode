#pragma once

#include <utility>

#include "FillBase.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Polyline.hpp"

namespace Slic3r {

class Point;

// Configurable Embedded 3D Internal Truss-Wall Infill.
// Builds a boolean-unioned 2D truss rib network (diagonal climbing webs + optional
// horizontal chord ties + optional internal boundary frame wall) and generates true
// continuous multi-loop perimeter walls around every truss rib and void pocket,
// mimicking CAD-cutout internal structural trusses with zero crossing blobs.
class FillTrussWall : public Fill
{
public:
    ~FillTrussWall() override = default;
    bool is_self_crossing() override { return false; }

protected:
    Fill *clone() const override { return new FillTrussWall(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
};

} // namespace Slic3r
