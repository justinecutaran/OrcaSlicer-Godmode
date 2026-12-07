#ifndef slic3r_Fill_hpp_
#define slic3r_Fill_hpp_

#include <cstddef>
#include <memory.h>
#include <float.h>
#include <stdint.h>
#include <string>

#include "../libslic3r.h"
#include "../ExPolygon.hpp"
#include "../PrintConfig.hpp"

#include "FillBase.hpp"

namespace Slic3r {

class ExtrusionEntityCollection;
class LayerRegion;
class PrintObject;

// Orca: Share the layer rotation calculation between infill generation and internal
// bridge angle selection so both interpret rotation templates in the same way.
double calculate_infill_rotation_angle(const PrintObject *object, size_t layer_id,
                                      const double &fixed_infill_angle, const std::string &template_string);

// Keep every connected top island whose maximum inscribed diameter is at least
// min_width_mm (preserving thin arms/tabs connected to a wider top surface in full).
ExPolygons filter_isolated_thin_ironing_tops(const ExPolygons &top_islands, double min_width_mm);

// An interface class to Perl, aggregating an instance of a Fill and a FillData.
class Filler
{
public:
    Filler() : fill(nullptr) {}
    ~Filler() { 
        delete fill; 
        fill = nullptr;
    }
    Fill        *fill;
    FillParams   params;
};

} // namespace Slic3r

#endif // slic3r_Fill_hpp_
