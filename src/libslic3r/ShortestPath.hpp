#ifndef slic3r_ShortestPath_hpp_
#define slic3r_ShortestPath_hpp_

#include "Polyline.hpp"
#include "Point.hpp"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>
#include "ExPolygon.hpp"

namespace Slic3r { class ExtrusionEntity; }
namespace Slic3r { class ExtrusionPath; }
namespace Slic3r { class Line; }

namespace Slic3r {

// Physics-calibrated travel cost model for chain optimization.
// When `travel_speed_mm_s <= 0.0`, evaluates pure Euclidean distance (exact stock behavior).
struct TravelCostModel
{
    double            travel_speed_mm_s         { 0.0 };
    double            travel_accel_mm_s2        { 0.0 };
    double            retract_min_travel_scaled { 0.0 };
    double            retract_penalty_s         { 0.0 };
    double            wall_cross_penalty_s      { 0.0 };
    const ExPolygons *infill_region             { nullptr };

    bool is_euclidean() const { return travel_speed_mm_s <= 0.0; }

    // Monotonic non-decreasing lower bound wrt Euclidean distance d_scaled (sound K-nearest pruning).
    double time_for_distance(double d_scaled) const;
    double edge_cost(const Vec2d *a, const Vec2d *b) const;
};

std::vector<size_t> 				 chain_points(const Points &points, const Point *start_near = nullptr);
// Variant with post-processing (crossing removal + 2-opt) for object ordering.
std::vector<size_t> 				 chain_points_with_postprocessing(const Points &points, const Point *start_near = nullptr);
std::vector<size_t> 				 chain_expolygons(const ExPolygons &input_exploy);

std::vector<std::pair<size_t, bool>> chain_extrusion_entities(std::vector<ExtrusionEntity*> &entities, const Point *start_near = nullptr);
void                                 reorder_extrusion_entities(std::vector<ExtrusionEntity*> &entities, const std::vector<std::pair<size_t, bool>> &chain);
// From start_near, the greedy chain is refined by 2-opt and or-opt moves, which shortens the travel at some extra cost.
// Optional `end_near` steers the chain exit toward the next island/feature; optional `cost_model` minimizes real travel time & retractions.
void                                 chain_and_reorder_extrusion_entities(std::vector<ExtrusionEntity*> &entities, const Point &start_near,
                                                                          const Point *end_near = nullptr, const TravelCostModel *cost_model = nullptr);
// The greedy chain only.
void                                 chain_and_reorder_extrusion_entities(std::vector<ExtrusionEntity*> &entities, const Point *start_near = nullptr);
// Refined as above. Each entity the chain reverses is replaced by a reversed clone that reversed_clones owns, so the
// originals stay unchanged.
void                                 chain_and_reorder_extrusion_entities(std::vector<const ExtrusionEntity*> &entities, const Point &start_near,
                                                                          std::vector<std::unique_ptr<ExtrusionEntity>> &reversed_clones,
                                                                          const Point *end_near = nullptr, const TravelCostModel *cost_model = nullptr);

std::vector<std::pair<size_t, bool>> chain_extrusion_paths(std::vector<ExtrusionPath> &extrusion_paths, const Point *start_near = nullptr);
void                                 reorder_extrusion_paths(std::vector<ExtrusionPath> &extrusion_paths, std::vector<std::pair<size_t, bool>> &chain);
void                                 chain_and_reorder_extrusion_paths(std::vector<ExtrusionPath> &extrusion_paths, const Point *start_near = nullptr);

Polylines 							 chain_polylines(Polylines &&src, const Point *start_near = nullptr);
inline Polylines 					 chain_polylines(const Polylines& src, const Point* start_near = nullptr) { Polylines tmp(src); return chain_polylines(std::move(tmp), start_near); }
template<typename T> inline void reorder_by_shortest_traverse(std::vector<T> &polylines_out)
{
    Points start_point;
    start_point.reserve(polylines_out.size());
    for (const T& contour : polylines_out) start_point.push_back(contour.points.front());

    std::vector<Points::size_type> order = chain_points(start_point);

    std::vector<T> Temp = polylines_out;
    polylines_out.erase(polylines_out.begin(), polylines_out.end());

    for (size_t i:order) polylines_out.emplace_back(std::move(Temp[i]));
}


// Chain instances of print objects by an approximate shortest path.
// Returns pairs of PrintObject idx and instance of that PrintObject.
class Print;
struct PrintInstance;
// BBS
class PrintObject;
std::vector<const PrintInstance*> chain_print_object_instances(const std::vector<const PrintObject*>& print_objects, const Point* start_near);
std::vector<const PrintInstance*> 	 chain_print_object_instances(const Print &print);

// Chain lines into polylines.
Polylines 							 chain_lines(const std::vector<Line> &lines, const double point_distance_epsilon);

} // namespace Slic3r

#endif /* slic3r_ShortestPath_hpp_ */
