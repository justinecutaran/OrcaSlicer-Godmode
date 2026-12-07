#pragma once

#include "../ExPolygon.hpp"
#include "../ExtrusionEntity.hpp"
#include "../Flow.hpp"
#include "../Point.hpp"
#include "../PrintConfig.hpp"
#include "../SurfaceCollection.hpp"

#include <cstddef>
#include <vector>

namespace Slic3r {

struct SpiralFermatParams
{
    Flow          ext_perimeter_flow;
    Flow          perimeter_flow;
    WallDirection wall_direction      { WallDirection::CounterClockwise };
    int           target_walls        { 1 };
    coord_t       blend_length_scaled { coord_t(scale_(4.0)) };
    Point         anchor_origin       { 0, 0 };
};

// Returns the Fermat radial visit order for `num_rings` concentric walls (W_0 = outermost):
// even rings inward (0, 2, 4, ...), then odd rings outward (..., 5, 3, 1).
std::vector<size_t> fermat_ring_order(size_t num_rings);

// Pure geometry generator for a single continuous Fermat-helix multi-wall spiral layer.
// Returns an empty ExtrusionMultiPath if fewer than 2 valid single-loop concentric rings can
// be formed (caller should fall back to standard single-wall PerimeterGenerator::process_classic).
ExtrusionMultiPath generate_fermat_spiral_layer(const ExPolygons &slices, const SpiralFermatParams &params);
ExtrusionMultiPath generate_fermat_spiral_layer(const SurfaceCollection &slices, const SpiralFermatParams &params);

} // namespace Slic3r
