#pragma once

#include <utility>

#include "FillBase.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Polyline.hpp"

namespace Slic3r {

class Point;
class Surface;

// Huygens wavefront filler for support-free 90-degree flat overhangs.
// Seeds from lower-layer supported geometry adjacent to the overhang and expands
// circularly (jtRound) constrained inside the overhang domain, emitting successive
// wavefronts in strict outward order (no_sort() == true).
class FillWaveOverhang : public Fill
{
public:
    ~FillWaveOverhang() override = default;
    bool is_self_crossing() override { return false; }

    // Supported slices from the layer immediately below (non-owning; nullptr falls back cleanly).
    const ExPolygons *lower_slices    = nullptr;
    double            spacing_ratio   = 0.80;  // fraction of extrusion spacing between consecutive waves
    double            max_distance_mm = 25.0;  // maximum horizontal propagation reach (mm)
    double            flow_ratio      = 1.0;   // extrusion flow multiplier for wave paths

    void fill_surface_extrusion(const Surface *surface, const FillParams &params, ExtrusionEntitiesPtr &out) override;

protected:
    Fill *clone() const override { return new FillWaveOverhang(*this); }
    void  _fill_surface_single(const FillParams              &params,
                               unsigned int                   thickness_layers,
                               const std::pair<float, Point> &direction,
                               ExPolygon                      expolygon,
                               Polylines                     &polylines_out) override;
    bool  no_sort() const override { return true; }
};

} // namespace Slic3r
