#pragma once

#include <utility>

#include "FillBase.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Polyline.hpp"

namespace Slic3r {

class Point;

// Variant 5 (Flagship): Feature-aligned, one-sided (wall-to-wall) conformal monotonic sweep.
// Follows each feature's local long axis (medial axis decomposition) and advances one-sided
// wavefronts from one boundary wall across to the opposite wall so opposing fronts never collide.
class FillConformalMonotonic : public Fill
{
public:
    ~FillConformalMonotonic() override = default;
    bool is_self_crossing() override { return false; }

protected:
    Fill *clone() const override { return new FillConformalMonotonic(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
    bool  no_sort() const override { return true; }
};

} // namespace Slic3r
