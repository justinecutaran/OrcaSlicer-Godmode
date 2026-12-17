#pragma once

#include "BoundingBox.hpp"
#include "ExPolygon.hpp"
#include "ObjectID.hpp"
#include "Point.hpp"
#include "Polygon.hpp"
#include "Polyline.hpp"
#include "PrintConfig.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

class Model;
class Print;

// Bitmask of live preview tiers (S6).
enum class LivePreviewTier : uint8_t {
    None     = 0,
    Supports = 1 << 0,
    BrimRaft = 1 << 1,
    Infill   = 1 << 2,
    All      = Supports | BrimRaft | Infill
};

inline uint8_t to_tier_mask(LivePreviewTier tier) { return static_cast<uint8_t>(tier); }

// Cross-spec key lists that trigger each live preview tier.
// Support keys come from `support_affecting_keys()` in `Support/SupportPreset.hpp`.
const std::vector<std::string>& brim_affecting_keys();
const std::vector<std::string>& raft_affecting_keys();
const std::vector<std::string>& infill_affecting_keys();

// Returns a bitmask of `LivePreviewTier` values affected by `changed_keys`.
uint8_t classify_live_preview_tiers(const t_config_option_keys &changed_keys);

// Connected 3D support island extracted from Tier 1 support layers (consumed by S9/S10).
struct SupportIslandInfo {
    uint32_t                                 deterministic_id { 0 }; // 1-based stable order by (min_z_layer, bbox_xy.min.x, bbox_xy.min.y)
    ObjectID                                 model_object_id;
    Vec3d                                    seed_point_obj { Vec3d::Zero() };
    Vec3d                                    seed_normal_obj { Vec3d::UnitZ() };
    double                                   z_min { 0.0 };
    double                                   z_max { 0.0 };
    BoundingBoxf                             bbox_xy;
    Polygons                                 overhang_footprint_xy;  // top-contact projection (used by S10 partitioning)
    std::vector<std::pair<double, Polygons>> polygons_by_layer;      // (print_z_mm, scaled polygons in PrintObject slice frame)
};

struct LivePreviewLayerPolygons {
    double   bottom_z { 0.0 };
    double   print_z { 0.0 };
    double   height { 0.2 };
    Polygons base_polygons;
    Polygons interface_polygons;
    Polygons buttress_polygons;
    Polygons custom_painted_polygons;
};

struct LivePreviewObjectSupports {
    ObjectID                              model_object_id;
    // Scaled-to-unscaled world XY shifts (mm) for each printable instance of this object.
    std::vector<Vec2d>                    instance_shifts_mm;
    Vec2d                                 center_offset_mm { Vec2d::Zero() };
    std::vector<LivePreviewLayerPolygons> layers;
    std::vector<SupportIslandInfo>        islands;
};

struct LivePreviewSupportsResult {
    std::vector<LivePreviewObjectSupports> objects;
    bool                                   cancelled { false };
};

struct LivePreviewFlatLayer {
    double   z_bottom { 0.0 };
    double   z_top { 0.0 };
    Polygons polygons; // scaled polygons in plate world XY
    bool     is_raft { false };
};

struct LivePreviewBrimRaftResult {
    std::vector<LivePreviewFlatLayer> brim_layers;
    std::vector<LivePreviewFlatLayer> raft_layers;
    bool                              cancelled { false };
};

struct LivePreviewInfillResult {
    double     slice_z { 0.0 };
    ExPolygons slice_contours;    // scaled object contour(s) at slice_z in plate world XY
    ExPolygons infill_region;     // scaled inset infill cavity in plate world XY
    Polylines  infill_polylines;  // scaled real Fill pattern polylines in plate world XY
    bool       cancelled { false };
};

// Pure backend builders — strictly isolated on a private scratch `Print`, never touching any
// external `Print` or `BackgroundSlicingProcess`.
// If `active_scratch_print_out` and `scratch_mutex` are provided, the scratch `Print*` is
// registered while active so another thread can call `scratch_print->cancel()` immediately.
LivePreviewSupportsResult build_live_preview_supports(
    const Model                                      &model,
    const DynamicPrintConfig                         &config,
    std::function<bool()>                             is_cancelled             = {},
    Print                                           **active_scratch_print_out = nullptr,
    std::mutex                                       *scratch_mutex            = nullptr,
    const std::map<std::string, DynamicPrintConfig>  *support_preset_snapshots = nullptr);

LivePreviewBrimRaftResult build_live_preview_brim_raft(
    const Model              &model,
    const DynamicPrintConfig &config,
    std::function<bool()>     is_cancelled             = {},
    Print                   **active_scratch_print_out = nullptr,
    std::mutex               *scratch_mutex            = nullptr);

LivePreviewInfillResult build_live_preview_infill_slice(
    const Model              &model,
    const DynamicPrintConfig &config,
    double                    slice_z_mm,
    std::function<bool()>     is_cancelled = {});

// Pure connected-component support island extractor (deterministic ordering).
std::vector<SupportIslandInfo> extract_support_islands(
    ObjectID                                     model_object_id,
    const std::vector<LivePreviewLayerPolygons> &layers,
    const Vec2d                                 &center_offset_mm = Vec2d::Zero());

// Deterministic debounce, cancellation, and soft-budget auto-pause state machine with
// injectable clock for headless unit testing.
class LivePreviewDebouncer {
public:
    struct PendingJob {
        uint64_t generation { 0 };
        uint8_t  tier_mask { 0 };
        uint64_t config_hash { 0 };
    };

    explicit LivePreviewDebouncer(std::function<int64_t()> clock_ms,
                                  int64_t                  debounce_ms = 250,
                                  int64_t                  budget_ms   = 1500);

    void set_debounce_ms(int64_t ms) { m_debounce_ms = std::max<int64_t>(0, ms); }
    void set_budget_ms(int64_t ms) { m_budget_ms = std::max<int64_t>(100, ms); }

    // Schedules (or coalesces) a preview regeneration. Returns true if an in-flight job
    // should be cancelled immediately.
    bool schedule(uint8_t tier_mask, uint64_t config_hash);

    // Polls whether the debounce deadline has elapsed. When ready, marks the job in-flight
    // and returns its descriptor.
    std::optional<PendingJob> poll_ready();

    // Milliseconds remaining until the pending job becomes ready (0 if ready, -1 if none pending).
    int64_t ms_until_ready() const;

    // Cancels any pending or in-flight job.
    void cancel_all();

    // Records completion of one tier within a job. Returns true if the tier just crossed
    // 2x soft budget twice in a row and was auto-paused.
    bool record_tier_timing(uint64_t generation, LivePreviewTier tier, int64_t elapsed_ms);
    void mark_job_finished(uint64_t generation);

    bool is_tier_auto_paused(LivePreviewTier tier) const;
    void resume_tier(LivePreviewTier tier);
    void resume_all_tiers();

    uint64_t current_generation() const { return m_generation; }
    bool     has_in_flight() const { return m_in_flight_generation != 0; }
    bool     has_pending() const { return m_pending.has_value(); }

private:
    static size_t tier_index(LivePreviewTier tier);

    std::function<int64_t()>  m_clock_ms;
    int64_t                   m_debounce_ms { 250 };
    int64_t                   m_budget_ms { 1500 };
    uint64_t                  m_generation { 0 };
    uint64_t                  m_in_flight_generation { 0 };
    std::optional<PendingJob> m_pending;
    int64_t                   m_deadline_ms { 0 };
    int                       m_over_budget_streak[3] { 0, 0, 0 };
    bool                      m_auto_paused[3] { false, false, false };
};

} // namespace Slic3r
