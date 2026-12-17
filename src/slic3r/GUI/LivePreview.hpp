#pragma once

#include "libslic3r/LivePreviewGeometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/GUI/3DScene.hpp"
#include "slic3r/GUI/GLModel.hpp"
#include "slic3r/GUI/MeshUtils.hpp"
#include "slic3r/GUI/SceneRaycaster.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace Slic3r {

class Model;
class ModelObject;
class Print;

namespace GUI {

class GLCanvas3D;
class Plater;

struct LivePreviewResult {
    uint64_t                                 config_hash { 0 };
    uint64_t                                 generation { 0 };
    uint8_t                                  updated_tiers { 0 };
    std::optional<LivePreviewSupportsResult> supports;
    std::optional<LivePreviewBrimRaftResult> brim_raft;
    std::optional<LivePreviewInfillResult>   infill;
};

class LivePreviewService {
public:
    explicit LivePreviewService(Plater &plater);
    ~LivePreviewService();

    LivePreviewService(const LivePreviewService &)            = delete;
    LivePreviewService &operator=(const LivePreviewService &) = delete;

    // AppConfig-backed controls (defaults to disabled = stock behavior).
    bool is_enabled() const;
    void set_enabled(bool enabled);

    bool is_tier_enabled(LivePreviewTier tier) const;
    void set_tier_enabled(LivePreviewTier tier, bool enabled);

    bool is_tier_auto_paused(LivePreviewTier tier) const;
    void resume_tier(LivePreviewTier tier);

    float  infill_z_ratio() const { return m_infill_z_ratio; }
    void   set_infill_z_ratio(float ratio);
    double current_infill_z_mm() const { return m_last_infill_z_mm; }
    bool   is_regenerating() const { return m_regenerating.load(); }

    // Trigger hooks called from Plater / Gizmos (no-op when disabled).
    void on_config_changed(const t_config_option_keys &changed_keys);
    void on_model_changed(uint8_t tier_mask = to_tier_mask(LivePreviewTier::All));
    void on_selection_changed();
    void on_preferences_changed();

    void clear_overlays(GLCanvas3D *canvas = nullptr);
    void shutdown();

    // Main-thread OpenGL rendering & ImGui controls (called by GLCanvas3D in Prepare).
    void render_overlays(GLCanvas3D &canvas);
    void render_toolbar_dropdown(GLCanvas3D &canvas, float left, float right, float bottom, float top);
    void render_hud(GLCanvas3D &canvas);

    // S9/S10 island inspection & picking lookup.
    const std::vector<SupportIslandInfo> &support_islands() const { return m_islands_flat; }
    const SupportIslandInfo              *find_island_by_raycaster_id(int raycaster_id) const;
    const SupportIslandInfo              *find_island(ObjectID model_object_id, uint32_t deterministic_id) const;

    // S9: Transient Ctrl+click multi-island selection & Object List override highlight.
    bool                                  toggle_ctrl_selected_island_by_raycaster_id(int raycaster_id);
    void                                  clear_ctrl_selected_islands();
    const std::vector<SupportIslandInfo> &ctrl_selected_islands() const { return m_ctrl_selected_islands; }
    void                                  set_active_override_highlight(ObjectID model_object_id, uint32_t override_id);
    void                                  refresh_island_highlights_and_orphans();

    // Helper: convert S6 SupportIslandInfo -> S9/S10 SupportIslandSeed.
    static SupportIslandSeed              make_seed_from_island_info(const SupportIslandInfo &info);

    // Match an island against a ModelObject's SupportIslandOverrides (returns override.id or 0).
    static uint32_t                       match_island_info_to_override(const SupportIslandInfo &info, const ModelObject &mo);

    // Isolated Tier 1 support-preview mesh generator for a single ModelObject
    // (used by GLGizmoFdmSupports without touching Plater's real Print).
    static indexed_triangle_set build_support_preview_mesh_for_object(
        const ModelObject        &mo,
        const DynamicPrintConfig &config,
        std::function<bool()>     is_cancelled             = {},
        Print                   **active_scratch_print_out = nullptr,
        std::mutex               *scratch_mutex            = nullptr);

private:
    struct JobSnapshot {
        uint64_t              generation { 0 };
        uint64_t              config_hash { 0 };
        uint8_t               tier_mask { 0 };
        double                infill_z_mm { 0.0 };
        Model                                     model_copy;
        std::vector<ObjectID>                     orig_object_ids;
        DynamicPrintConfig                        config_copy;
        std::map<std::string, DynamicPrintConfig> support_preset_snapshots;
    };

    struct IslandPickEntry {
        int                                 raycaster_id { -1 };
        SupportIslandInfo                   info;
        Vec2d                               instance_shift_mm { Vec2d::Zero() };
        double                              layer_height_mm { 0.2 };
        std::unique_ptr<MeshRaycaster>      raycaster;
        std::shared_ptr<SceneRaycasterItem> item;
    };

    void ensure_worker_started();
    void stop_worker();
    void cancel_active_scratch();
    void schedule_tiers(uint8_t tier_mask);
    std::unique_ptr<JobSnapshot> capture_snapshot_on_main_thread(uint8_t tier_mask, uint64_t generation, uint64_t config_hash);
    void worker_loop();
    void sync_pending_result_to_gl(GLCanvas3D &canvas);
    void upload_supports_to_gl(const LivePreviewSupportsResult &res, GLCanvas3D &canvas);
    void upload_brim_raft_to_gl(const LivePreviewBrimRaftResult &res);
    void upload_infill_to_gl(const LivePreviewInfillResult &res);
    void unregister_island_raycasters(GLCanvas3D *canvas);
    void notify_auto_paused_on_main_thread(LivePreviewTier tier);

    static uint64_t compute_config_hash(const DynamicPrintConfig &cfg, float infill_z_ratio, size_t obj_count);

    Plater &m_plater;

    mutable std::mutex      m_mutex;
    std::condition_variable m_cv;
    std::thread             m_worker;
    bool                    m_stop_worker { false };
    bool                    m_worker_started { false };

    LivePreviewDebouncer         m_debouncer;
    std::unique_ptr<JobSnapshot> m_queued_snapshot;
    std::unique_ptr<LivePreviewResult> m_pending_result;

    std::mutex m_scratch_mutex;
    Print     *m_active_scratch_print { nullptr };

    std::atomic<bool>     m_regenerating { false };
    std::atomic<uint64_t> m_latest_generation { 0 };
    std::atomic<bool>     m_stale { false };

    float  m_infill_z_ratio { 0.5f };
    double m_last_infill_z_mm { 0.0 };
    double m_active_obj_z_min { 0.0 };
    double m_active_obj_z_max { 20.0 };
    bool   m_restricted_to_selection { false };

    // Dedicated GPU overlay volumes (NEVER added to GLCanvas3D::m_volumes).
    std::unique_ptr<GLVolume> m_support_base_vol;
    std::unique_ptr<GLVolume> m_support_iface_vol;
    std::unique_ptr<GLVolume> m_support_buttress_vol;
    std::unique_ptr<GLVolume> m_support_custom_painted_vol;
    std::unique_ptr<GLVolume> m_support_overridden_tint_vol;
    std::unique_ptr<GLVolume> m_support_selected_highlight_vol;
    std::unique_ptr<GLVolume> m_brim_vol;
    std::unique_ptr<GLVolume> m_raft_vol;
    std::unique_ptr<GLVolume> m_infill_plane_vol;
    GLModel                   m_infill_lines_model;
    bool                      m_has_infill_lines { false };
    bool                      m_supports_populated { false };

    std::vector<SupportIslandInfo> m_islands_flat;
    std::vector<IslandPickEntry>   m_island_pick_entries;
    std::vector<SupportIslandInfo> m_ctrl_selected_islands;
    ObjectID                       m_active_override_obj_id { 0 };
    uint32_t                       m_active_override_id { 0 };
    GLCanvas3D                    *m_raycaster_canvas { nullptr };
};

} // namespace GUI
} // namespace Slic3r
