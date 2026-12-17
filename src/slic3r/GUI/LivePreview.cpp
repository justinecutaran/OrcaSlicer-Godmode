#include "LivePreview.hpp"

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/Support/SupportIslandOverride.hpp"
#include "libslic3r/Support/SupportPreset.hpp"
#include "libslic3r/Tesselate.hpp"
#include "slic3r/GUI/Camera.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GLShader.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/NotificationManager.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Selection.hpp"
#include "slic3r/GUI/format.hpp"

#include <boost/log/trivial.hpp>
#include <glad/gl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

namespace Slic3r::GUI {

namespace {

int64_t steady_now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int read_app_config_int(const char *key, int fallback, int min_v, int max_v)
{
    AppConfig *ac = wxGetApp().app_config;
    if (!ac)
        return fallback;
    const std::string s = ac->get(key);
    if (s.empty())
        return fallback;
    try {
        return std::clamp(std::stoi(s), min_v, max_v);
    } catch (...) {
        return fallback;
    }
}

void append_triangle_its(indexed_triangle_set &its, const Vec3f &a, const Vec3f &b, const Vec3f &c)
{
    const uint32_t base = static_cast<uint32_t>(its.vertices.size());
    its.vertices.push_back(a);
    its.vertices.push_back(b);
    its.vertices.push_back(c);
    its.indices.emplace_back(base, base + 1, base + 2);
}

// Extrudes 2D scaled polygons into a closed 3D prism mesh spanning [z_bot, z_top] shifted by shift_mm.
void extrude_polygons_to_its(const Polygons        &polys,
                             double                 z_bot,
                             double                 z_top,
                             const Vec2d           &shift_mm,
                             indexed_triangle_set  &out_its)
{
    if (polys.empty() || z_top <= z_bot + 1e-4)
        return;

    const ExPolygons exs = union_ex(polys);
    const float zb = static_cast<float>(z_bot);
    const float zt = static_cast<float>(z_top);
    const float sx = static_cast<float>(shift_mm.x());
    const float sy = static_cast<float>(shift_mm.y());

    auto add_cap = [&](const std::vector<Vec3d> &tris) {
        for (size_t i = 0; i + 2 < tris.size(); i += 3) {
            append_triangle_its(
                out_its,
                Vec3f(static_cast<float>(tris[i].x()) + sx,     static_cast<float>(tris[i].y()) + sy,     static_cast<float>(tris[i].z())),
                Vec3f(static_cast<float>(tris[i + 1].x()) + sx, static_cast<float>(tris[i + 1].y()) + sy, static_cast<float>(tris[i + 1].z())),
                Vec3f(static_cast<float>(tris[i + 2].x()) + sx, static_cast<float>(tris[i + 2].y()) + sy, static_cast<float>(tris[i + 2].z())));
        }
    };

    auto add_ring_walls = [&](const Polygon &ring) {
        const size_t n = ring.points.size();
        if (n < 3)
            return;
        for (size_t i = 0; i < n; ++i) {
            const Point &p0 = ring.points[i];
            const Point &p1 = ring.points[(i + 1) % n];
            const float x0  = static_cast<float>(unscale<double>(p0.x())) + sx;
            const float y0  = static_cast<float>(unscale<double>(p0.y())) + sy;
            const float x1  = static_cast<float>(unscale<double>(p1.x())) + sx;
            const float y1  = static_cast<float>(unscale<double>(p1.y())) + sy;
            const Vec3f b0(x0, y0, zb);
            const Vec3f b1(x1, y1, zb);
            const Vec3f t1(x1, y1, zt);
            const Vec3f t0(x0, y0, zt);
            append_triangle_its(out_its, b0, b1, t1);
            append_triangle_its(out_its, b0, t1, t0);
        }
    };

    for (const ExPolygon &ex : exs) {
        if (ex.contour.points.size() < 3)
            continue;
        add_cap(triangulate_expolygon_3d(ex, z_top, NORMALS_UP));
        add_cap(triangulate_expolygon_3d(ex, z_bot, NORMALS_DOWN));
        add_ring_walls(ex.contour);
        for (const Polygon &hole : ex.holes)
            add_ring_walls(hole);
    }
}

std::unique_ptr<GLVolume> make_overlay_volume(const indexed_triangle_set &its, const ColorRGBA &color)
{
    if (its.indices.empty() || its.vertices.empty())
        return nullptr;
    auto vol = std::make_unique<GLVolume>(color.r(), color.g(), color.b(), color.a());
    vol->is_preview_overlay = true;
    vol->force_native_color = true;
    vol->force_transparent  = true;
    vol->zoom_to_volumes    = false;
    vol->is_active          = true;
    vol->model.init_from(its);
    vol->set_color(color);
    vol->set_render_color();
    return vol;
}

void render_overlay_gl_volume(GLVolume *vol, GLShaderProgram *shader, const Transform3d &view_matrix, bool stale)
{
    if (!vol || !vol->is_active || !shader)
        return;
    const Transform3d model_matrix = vol->world_matrix();
    shader->set_uniform("volume_world_matrix", model_matrix);
    shader->set_uniform("slope.volume_world_normal_matrix",
                        static_cast<Matrix3f>(model_matrix.matrix().block(0, 0, 3, 3).inverse().transpose().cast<float>()));
    shader->set_uniform("view_model_matrix", view_matrix * model_matrix);
    const Matrix3d view_normal_matrix = view_matrix.matrix().block(0, 0, 3, 3) *
                                        model_matrix.matrix().block(0, 0, 3, 3).inverse().transpose();
    shader->set_uniform("view_normal_matrix", view_normal_matrix);

    ColorRGBA c = vol->color;
    if (stale)
        c.a(std::min(c.a(), 0.25f));
    vol->set_render_color(c);
    vol->model.set_color(c);
    vol->render();
}

} // namespace

// ============================================================================
// LivePreviewService
// ============================================================================

LivePreviewService::LivePreviewService(Plater &plater)
    : m_plater(plater)
    , m_debouncer(
          []() { return steady_now_ms(); },
          read_app_config_int("live_preview_debounce_ms", 250, 0, 5000),
          read_app_config_int("live_preview_max_ms", 1500, 100, 60000))
{
    // Stock behavior by default: if disabled, do not start any worker thread.
    if (is_enabled())
        ensure_worker_started();
}

LivePreviewService::~LivePreviewService()
{
    shutdown();
}

bool LivePreviewService::is_enabled() const
{
    AppConfig *ac = wxGetApp().app_config;
    return ac != nullptr && ac->get_bool("live_preview_enabled");
}

void LivePreviewService::set_enabled(bool enabled)
{
    AppConfig *ac = wxGetApp().app_config;
    if (ac) {
        ac->set_bool("live_preview_enabled", enabled);
        ac->save();
    }

    if (enabled) {
        ensure_worker_started();
        schedule_tiers(to_tier_mask(LivePreviewTier::All));
    } else {
        clear_overlays(m_plater.canvas3D());
        stop_worker();
    }
    if (GLCanvas3D *canvas = m_plater.canvas3D())
        canvas->set_as_dirty();
}

bool LivePreviewService::is_tier_enabled(LivePreviewTier tier) const
{
    AppConfig *ac = wxGetApp().app_config;
    if (!ac)
        return true;
    switch (tier) {
    case LivePreviewTier::Supports: return ac->get_bool("live_preview_supports");
    case LivePreviewTier::BrimRaft: return ac->get_bool("live_preview_brim_raft");
    case LivePreviewTier::Infill:   return ac->get_bool("live_preview_infill");
    default:                        return false;
    }
}

void LivePreviewService::set_tier_enabled(LivePreviewTier tier, bool enabled)
{
    AppConfig *ac = wxGetApp().app_config;
    if (ac) {
        switch (tier) {
        case LivePreviewTier::Supports: ac->set_bool("live_preview_supports", enabled); break;
        case LivePreviewTier::BrimRaft: ac->set_bool("live_preview_brim_raft", enabled); break;
        case LivePreviewTier::Infill:   ac->set_bool("live_preview_infill", enabled); break;
        default: break;
        }
        ac->save();
    }

    if (!enabled) {
        // Clear GPU overlays for the disabled tier immediately.
        switch (tier) {
        case LivePreviewTier::Supports:
            m_support_base_vol.reset();
            m_support_iface_vol.reset();
            m_support_buttress_vol.reset();
            m_support_custom_painted_vol.reset();
            m_islands_flat.clear();
            unregister_island_raycasters(m_plater.canvas3D());
            break;
        case LivePreviewTier::BrimRaft:
            m_brim_vol.reset();
            m_raft_vol.reset();
            break;
        case LivePreviewTier::Infill:
            m_infill_plane_vol.reset();
            m_infill_lines_model.reset();
            m_has_infill_lines = false;
            break;
        default:
            break;
        }
        if (GLCanvas3D *canvas = m_plater.canvas3D())
            canvas->set_as_dirty();
    } else if (is_enabled()) {
        resume_tier(tier);
        schedule_tiers(to_tier_mask(tier));
    }
}

bool LivePreviewService::is_tier_auto_paused(LivePreviewTier tier) const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_debouncer.is_tier_auto_paused(tier);
}

void LivePreviewService::resume_tier(LivePreviewTier tier)
{
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_debouncer.resume_tier(tier);
    }
    if (is_enabled() && is_tier_enabled(tier))
        schedule_tiers(to_tier_mask(tier));
}

void LivePreviewService::set_infill_z_ratio(float ratio)
{
    const float clamped = std::clamp(ratio, 0.01f, 0.99f);
    if (std::abs(clamped - m_infill_z_ratio) < 1e-4f)
        return;
    m_infill_z_ratio = clamped;
    if (is_enabled() && is_tier_enabled(LivePreviewTier::Infill))
        schedule_tiers(to_tier_mask(LivePreviewTier::Infill));
}

void LivePreviewService::on_preferences_changed()
{
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_debouncer.set_debounce_ms(read_app_config_int("live_preview_debounce_ms", 250, 0, 5000));
        m_debouncer.set_budget_ms(read_app_config_int("live_preview_max_ms", 1500, 100, 60000));
    }
    if (is_enabled()) {
        ensure_worker_started();
        schedule_tiers(to_tier_mask(LivePreviewTier::All));
    } else {
        clear_overlays(m_plater.canvas3D());
        stop_worker();
    }
}

void LivePreviewService::on_config_changed(const t_config_option_keys &changed_keys)
{
    if (!is_enabled())
        return;
    const uint8_t mask = classify_live_preview_tiers(changed_keys);
    if (mask != 0)
        schedule_tiers(mask);
}

void LivePreviewService::on_model_changed(uint8_t tier_mask)
{
    if (!is_enabled() || tier_mask == 0)
        return;
    schedule_tiers(tier_mask);
}

void LivePreviewService::on_selection_changed()
{
    if (!is_enabled())
        return;
    // Refresh when selection changes (affects infill Z range and >max_objects restriction).
    schedule_tiers(to_tier_mask(LivePreviewTier::All));
}

void LivePreviewService::clear_overlays(GLCanvas3D *canvas)
{
    cancel_active_scratch();
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_debouncer.cancel_all();
        m_queued_snapshot.reset();
        m_pending_result.reset();
    }
    m_regenerating.store(false);
    m_stale.store(false);

    m_support_base_vol.reset();
    m_support_iface_vol.reset();
    m_support_buttress_vol.reset();
    m_support_custom_painted_vol.reset();
    m_support_overridden_tint_vol.reset();
    m_support_selected_highlight_vol.reset();
    m_brim_vol.reset();
    m_raft_vol.reset();
    m_infill_plane_vol.reset();
    m_infill_lines_model.reset();
    m_has_infill_lines = false;
    m_supports_populated = false;
    m_islands_flat.clear();
    m_ctrl_selected_islands.clear();
    unregister_island_raycasters(canvas ? canvas : m_raycaster_canvas);
}

void LivePreviewService::shutdown()
{
    clear_overlays(m_raycaster_canvas);
    stop_worker();
}

void LivePreviewService::ensure_worker_started()
{
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_worker_started)
        return;
    m_stop_worker    = false;
    m_worker_started = true;
    m_worker         = std::thread([this]() { worker_loop(); });
}

void LivePreviewService::stop_worker()
{
    cancel_active_scratch();
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (!m_worker_started)
            return;
        m_stop_worker = true;
        m_debouncer.cancel_all();
        m_queued_snapshot.reset();
    }
    m_cv.notify_all();
    if (m_worker.joinable())
        m_worker.join();
    std::lock_guard<std::mutex> lk(m_mutex);
    m_worker_started = false;
}

void LivePreviewService::cancel_active_scratch()
{
    std::lock_guard<std::mutex> lk(m_scratch_mutex);
    if (m_active_scratch_print != nullptr)
        m_active_scratch_print->cancel();
}

uint64_t LivePreviewService::compute_config_hash(const DynamicPrintConfig &cfg, float infill_z_ratio, size_t obj_count)
{
    uint64_t h = 14695981039346656037ULL;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(static_cast<uint64_t>(obj_count));
    mix(static_cast<uint64_t>(std::llround(infill_z_ratio * 10000.0f)));
    for (const std::string &k : cfg.keys()) {
        if (const ConfigOption *opt = cfg.option(k)) {
            const std::string s = opt->serialize();
            mix(std::hash<std::string>{}(k));
            mix(std::hash<std::string>{}(s));
        }
    }
    return h;
}

void LivePreviewService::schedule_tiers(uint8_t tier_mask)
{
    if (!is_enabled())
        return;
    if (wxGetApp().preset_bundle == nullptr || m_plater.printer_technology() != ptFFF)
        return;

    uint8_t active_mask = 0;
    if ((tier_mask & to_tier_mask(LivePreviewTier::Supports)) && is_tier_enabled(LivePreviewTier::Supports))
        active_mask |= to_tier_mask(LivePreviewTier::Supports);
    if ((tier_mask & to_tier_mask(LivePreviewTier::BrimRaft)) && is_tier_enabled(LivePreviewTier::BrimRaft))
        active_mask |= to_tier_mask(LivePreviewTier::BrimRaft);
    if ((tier_mask & to_tier_mask(LivePreviewTier::Infill)) && is_tier_enabled(LivePreviewTier::Infill))
        active_mask |= to_tier_mask(LivePreviewTier::Infill);

    if (active_mask == 0)
        return;

    ensure_worker_started();

    const DynamicPrintConfig full_cfg = wxGetApp().preset_bundle->full_config();
    const uint64_t           cfg_hash = compute_config_hash(full_cfg, m_infill_z_ratio, m_plater.model().objects.size());

    bool     need_cancel = false;
    uint64_t gen         = 0;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        need_cancel = m_debouncer.schedule(active_mask, cfg_hash);
        gen         = m_debouncer.current_generation();
        if (!m_debouncer.has_pending())
            return;
    }

    auto snap = capture_snapshot_on_main_thread(active_mask, gen, cfg_hash);
    if (!snap || snap->model_copy.objects.empty()) {
        clear_overlays(m_plater.canvas3D());
        return;
    }

    m_latest_generation.store(gen);
    m_stale.store(true);
    m_regenerating.store(true);

    if (need_cancel)
        cancel_active_scratch();

    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_queued_snapshot)
            snap->tier_mask |= m_queued_snapshot->tier_mask;
        m_queued_snapshot = std::move(snap);
    }
    m_cv.notify_one();

    if (GLCanvas3D *canvas = m_plater.canvas3D())
        canvas->set_as_dirty();
}

std::unique_ptr<LivePreviewService::JobSnapshot> LivePreviewService::capture_snapshot_on_main_thread(
    uint8_t tier_mask, uint64_t generation, uint64_t config_hash)
{
    auto snap         = std::make_unique<JobSnapshot>();
    snap->generation  = generation;
    snap->config_hash = config_hash;
    snap->tier_mask   = tier_mask;
    snap->config_copy = wxGetApp().preset_bundle->full_config();

    const Model &model = m_plater.model();
    if (model.objects.empty())
        return snap;

    snap->support_preset_snapshots = collect_support_preset_snapshots(
        *wxGetApp().preset_bundle, model, snap->config_copy);

    const PartPlate *curr_plate = m_plater.get_partplate_list().get_curr_plate();
    std::set<int>    plate_obj_idxs;
    if (curr_plate) {
        for (int oi = 0; oi < static_cast<int>(model.objects.size()); ++oi) {
            const ModelObject *mo = model.objects[oi];
            if (!mo)
                continue;
            for (int ii = 0; ii < static_cast<int>(mo->instances.size()); ++ii) {
                if (curr_plate->contain_instance_totally(oi, ii)) {
                    plate_obj_idxs.insert(oi);
                    break;
                }
            }
        }
    }
    if (plate_obj_idxs.empty()) {
        for (int oi = 0; oi < static_cast<int>(model.objects.size()); ++oi)
            plate_obj_idxs.insert(oi);
    }

    const int max_objects = read_app_config_int("live_preview_max_objects", 3, 1, 64);
    std::set<int> target_obj_idxs = plate_obj_idxs;
    m_restricted_to_selection = false;

    if (static_cast<int>(plate_obj_idxs.size()) > max_objects) {
        const Selection &sel = m_plater.get_selection();
        std::set<int> sel_idxs;
        for (const auto &[idx, insts] : sel.get_content()) {
            (void)insts;
            if (plate_obj_idxs.count(idx))
                sel_idxs.insert(idx);
        }
        if (!sel_idxs.empty()) {
            target_obj_idxs           = sel_idxs;
            m_restricted_to_selection = true;
        } else {
            // Keep first `max_objects` objects on plate when nothing is selected.
            target_obj_idxs.clear();
            for (int idx : plate_obj_idxs) {
                if (static_cast<int>(target_obj_idxs.size()) >= max_objects)
                    break;
                target_obj_idxs.insert(idx);
            }
            m_restricted_to_selection = true;
        }
    }

    // Compute Z range for Tier 3 infill cutaway slider.
    double z_min = std::numeric_limits<double>::max();
    double z_max = -std::numeric_limits<double>::max();

    for (int oi : target_obj_idxs) {
        if (oi < 0 || oi >= static_cast<int>(model.objects.size()))
            continue;
        const ModelObject *mo = model.objects[oi];
        if (!mo)
            continue;
        ModelObject *copy = snap->model_copy.add_object(*mo);
        if (copy) {
            snap->orig_object_ids.push_back(mo->id());
            const BoundingBoxf3 bb = mo->bounding_box_exact();
            if (bb.defined) {
                z_min = std::min(z_min, std::max(0.0, bb.min.z()));
                z_max = std::max(z_max, bb.max.z());
            }
        }
    }

    // Store real original ObjectIDs in a map? Better: build_live_preview_supports records
    // `model.objects[i]->id()`, so let's copy the real ObjectID? No, ObjectID is immutable.
    // Instead, we remap `model_object_id` from snapshot index -> real ModelObject::id() on upload!
    if (z_max > z_min + 0.1) {
        m_active_obj_z_min = z_min;
        m_active_obj_z_max = z_max;
    } else {
        m_active_obj_z_min = 0.0;
        m_active_obj_z_max = 20.0;
    }
    snap->infill_z_mm  = m_active_obj_z_min + (m_active_obj_z_max - m_active_obj_z_min) * double(m_infill_z_ratio);
    m_last_infill_z_mm = snap->infill_z_mm;

    return snap;
}

void LivePreviewService::worker_loop()
{
    while (true) {
        std::unique_ptr<JobSnapshot> job_snap;
        LivePreviewDebouncer::PendingJob job;

        {
            std::unique_lock<std::mutex> lk(m_mutex);
            while (!m_stop_worker) {
                auto ready = m_debouncer.poll_ready();
                if (ready.has_value() && m_queued_snapshot) {
                    job      = *ready;
                    job_snap = std::move(m_queued_snapshot);
                    break;
                }
                const int64_t wait_ms = m_debouncer.ms_until_ready();
                if (wait_ms < 0)
                    m_cv.wait(lk);
                else
                    m_cv.wait_for(lk, std::chrono::milliseconds(std::max<int64_t>(1, wait_ms)));
            }
            if (m_stop_worker)
                return;
        }

        const uint64_t gen = job.generation;
        auto is_cancelled = [this, gen]() -> bool {
            return m_stop_worker || m_latest_generation.load() != gen;
        };

        auto res           = std::make_unique<LivePreviewResult>();
        res->config_hash   = job.config_hash;
        res->generation    = gen;
        res->updated_tiers = 0;

        auto run_tier = [&](LivePreviewTier tier, const std::function<void()> &fn) {
            if (!(job.tier_mask & to_tier_mask(tier)) || is_cancelled())
                return;
            const int64_t t0 = steady_now_ms();
            fn();
            const int64_t dt = steady_now_ms() - t0;
            if (!is_cancelled()) {
                bool just_paused = false;
                {
                    std::lock_guard<std::mutex> lk(m_mutex);
                    just_paused = m_debouncer.record_tier_timing(gen, tier, dt);
                }
                if (just_paused) {
                    BOOST_LOG_TRIVIAL(warning) << "LivePreview tier " << int(tier)
                                               << " exceeded 2x soft budget twice (" << dt << " ms); auto-pausing tier.";
                    notify_auto_paused_on_main_thread(tier);
                }
            }
        };

        run_tier(LivePreviewTier::Supports, [&]() {
            auto r = build_live_preview_supports(job_snap->model_copy, job_snap->config_copy,
                                                 is_cancelled, &m_active_scratch_print, &m_scratch_mutex,
                                                 &job_snap->support_preset_snapshots);
            if (!r.cancelled && !is_cancelled()) {
                // Remap scratch copy ObjectIDs back to Plater's real ModelObject::id()s for S9/S10.
                std::unordered_map<size_t, ObjectID> copy_to_real;
                for (size_t i = 0; i < job_snap->model_copy.objects.size() && i < job_snap->orig_object_ids.size(); ++i)
                    copy_to_real[job_snap->model_copy.objects[i]->id().id] = job_snap->orig_object_ids[i];
                for (LivePreviewObjectSupports &obj : r.objects) {
                    auto it = copy_to_real.find(obj.model_object_id.id);
                    if (it != copy_to_real.end()) {
                        obj.model_object_id = it->second;
                        for (SupportIslandInfo &isl : obj.islands)
                            isl.model_object_id = it->second;
                    }
                }
                res->supports       = std::move(r);
                res->updated_tiers |= to_tier_mask(LivePreviewTier::Supports);
            }
        });

        run_tier(LivePreviewTier::BrimRaft, [&]() {
            auto r = build_live_preview_brim_raft(job_snap->model_copy, job_snap->config_copy,
                                                  is_cancelled, &m_active_scratch_print, &m_scratch_mutex);
            if (!r.cancelled && !is_cancelled()) {
                res->brim_raft      = std::move(r);
                res->updated_tiers |= to_tier_mask(LivePreviewTier::BrimRaft);
            }
        });

        run_tier(LivePreviewTier::Infill, [&]() {
            auto r = build_live_preview_infill_slice(job_snap->model_copy, job_snap->config_copy,
                                                     job_snap->infill_z_mm, is_cancelled);
            if (!r.cancelled && !is_cancelled()) {
                res->infill         = std::move(r);
                res->updated_tiers |= to_tier_mask(LivePreviewTier::Infill);
            }
        });

        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_debouncer.mark_job_finished(gen);
            if (!is_cancelled() && res->updated_tiers != 0) {
                if (m_pending_result) {
                    if (res->supports.has_value())
                        m_pending_result->supports = std::move(res->supports);
                    if (res->brim_raft.has_value())
                        m_pending_result->brim_raft = std::move(res->brim_raft);
                    if (res->infill.has_value())
                        m_pending_result->infill = std::move(res->infill);
                    m_pending_result->updated_tiers |= res->updated_tiers;
                    m_pending_result->generation     = res->generation;
                    m_pending_result->config_hash    = res->config_hash;
                } else {
                    m_pending_result = std::move(res);
                }
            }
            if (!m_debouncer.has_pending() && !m_debouncer.has_in_flight()) {
                m_regenerating.store(false);
                if (!is_cancelled())
                    m_stale.store(false);
            }
        }

        if (!m_stop_worker) {
            wxGetApp().CallAfter([this]() {
                if (GLCanvas3D *canvas = m_plater.canvas3D()) {
                    canvas->set_as_dirty();
                    canvas->schedule_extra_frame(0);
                }
            });
        }
    }
}

void LivePreviewService::notify_auto_paused_on_main_thread(LivePreviewTier tier)
{
    wxGetApp().CallAfter([this, tier]() {
        NotificationManager *nm = m_plater.get_notification_manager();
        if (!nm)
            return;
        wxString tier_name;
        switch (tier) {
        case LivePreviewTier::Supports: tier_name = _L("Supports"); break;
        case LivePreviewTier::BrimRaft: tier_name = _L("Brim & Raft"); break;
        case LivePreviewTier::Infill:   tier_name = _L("Infill slice"); break;
        default:                        tier_name = _L("Live preview"); break;
        }
        const std::string msg = GUI::format(
            _L("Live preview (%1%) was auto-paused because generation exceeded the time budget. Resume it from the Live Preview toolbar menu."),
            tier_name);
        nm->push_notification(msg);
    });
}

void LivePreviewService::unregister_island_raycasters(GLCanvas3D *canvas)
{
    if (canvas)
        canvas->remove_raycasters_for_picking(SceneRaycaster::EType::LivePreviewSupport);
    m_island_pick_entries.clear();
    m_raycaster_canvas = nullptr;
}

void LivePreviewService::sync_pending_result_to_gl(GLCanvas3D &canvas)
{
    std::unique_ptr<LivePreviewResult> ready;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        ready = std::move(m_pending_result);
    }
    if (!ready)
        return;

    if (ready->supports.has_value())
        upload_supports_to_gl(*ready->supports, canvas);
    if (ready->brim_raft.has_value())
        upload_brim_raft_to_gl(*ready->brim_raft);
    if (ready->infill.has_value())
        upload_infill_to_gl(*ready->infill);
}

void LivePreviewService::upload_supports_to_gl(const LivePreviewSupportsResult &res, GLCanvas3D &canvas)
{
    unregister_island_raycasters(&canvas);
    m_islands_flat.clear();

    indexed_triangle_set base_its;
    indexed_triangle_set iface_its;
    indexed_triangle_set buttress_its;
    indexed_triangle_set custom_painted_its;

    int next_raycaster_id = 0;
    m_raycaster_canvas    = &canvas;

    for (const LivePreviewObjectSupports &obj : res.objects) {
        for (const Vec2d &shift : obj.instance_shifts_mm) {
            for (const LivePreviewLayerPolygons &lp : obj.layers) {
                extrude_polygons_to_its(lp.base_polygons, lp.bottom_z, lp.print_z, shift, base_its);
                extrude_polygons_to_its(lp.interface_polygons, lp.bottom_z, lp.print_z, shift, iface_its);
                extrude_polygons_to_its(lp.buttress_polygons, lp.bottom_z, lp.print_z, shift, buttress_its);
                extrude_polygons_to_its(lp.custom_painted_polygons, lp.bottom_z, lp.print_z, shift, custom_painted_its);
            }
        }

        // Build per-island raycasters for S9/S10 picking (one per island * instance).
        const double default_lh = (!obj.layers.empty() && obj.layers.front().height > 0.01) ? obj.layers.front().height : 0.2;
        for (const SupportIslandInfo &island : obj.islands) {
            m_islands_flat.push_back(island);
            for (const Vec2d &shift : obj.instance_shifts_mm) {
                indexed_triangle_set island_its;
                for (const auto &[z_top, polys] : island.polygons_by_layer)
                    extrude_polygons_to_its(polys, std::max(0.0, z_top - default_lh), z_top, shift, island_its);
                if (island_its.indices.empty())
                    continue;

                IslandPickEntry entry;
                entry.raycaster_id      = next_raycaster_id++;
                entry.info              = island;
                entry.instance_shift_mm = shift;
                entry.layer_height_mm   = default_lh;
                entry.raycaster         = std::make_unique<MeshRaycaster>(std::make_shared<const TriangleMesh>(std::move(island_its)));
                entry.item              = canvas.add_raycaster_for_picking(
                    SceneRaycaster::EType::LivePreviewSupport, entry.raycaster_id, *entry.raycaster, Transform3d::Identity());
                m_island_pick_entries.emplace_back(std::move(entry));
            }
        }
    }

    m_support_base_vol     = make_overlay_volume(base_its,     ColorRGBA(0.15f, 0.75f, 0.35f, 0.52f));
    m_support_iface_vol    = make_overlay_volume(iface_its,    ColorRGBA(0.95f, 0.72f, 0.15f, 0.65f));
    m_support_buttress_vol       = make_overlay_volume(buttress_its,       ColorRGBA(0.20f, 0.72f, 0.95f, 0.60f));
    m_support_custom_painted_vol = make_overlay_volume(custom_painted_its, ColorRGBA(0.23f, 0.51f, 0.96f, 0.65f));
    m_supports_populated   = true;
    refresh_island_highlights_and_orphans();
}

void LivePreviewService::upload_brim_raft_to_gl(const LivePreviewBrimRaftResult &res)
{
    indexed_triangle_set brim_its;
    for (const LivePreviewFlatLayer &fl : res.brim_layers)
        extrude_polygons_to_its(fl.polygons, fl.z_bottom + 0.02, fl.z_top + 0.02, Vec2d::Zero(), brim_its);

    indexed_triangle_set raft_its;
    for (const LivePreviewFlatLayer &fl : res.raft_layers)
        extrude_polygons_to_its(fl.polygons, fl.z_bottom + 0.01, fl.z_top + 0.01, Vec2d::Zero(), raft_its);

    m_brim_vol = make_overlay_volume(brim_its, ColorRGBA(0.60f, 0.45f, 0.95f, 0.50f));
    m_raft_vol = make_overlay_volume(raft_its, ColorRGBA(0.92f, 0.48f, 0.32f, 0.50f));
}

void LivePreviewService::upload_infill_to_gl(const LivePreviewInfillResult &res)
{
    m_infill_plane_vol.reset();
    m_infill_lines_model.reset();
    m_has_infill_lines = false;

    if (res.slice_contours.empty())
        return;

    // Translucent cutaway plane slightly thinner than 1 layer around `slice_z`.
    indexed_triangle_set plane_its;
    extrude_polygons_to_its(to_polygons(res.slice_contours),
                            std::max(0.0, res.slice_z - 0.04),
                            res.slice_z + 0.04,
                            Vec2d::Zero(),
                            plane_its);
    m_infill_plane_vol = make_overlay_volume(plane_its, ColorRGBA(0.15f, 0.85f, 0.95f, 0.20f));

    if (res.infill_polylines.empty())
        return;

    GLModel::Geometry line_geom;
    line_geom.format = { GLModel::Geometry::EPrimitiveType::Lines, GLModel::Geometry::EVertexLayout::P3 };
    line_geom.color  = ColorRGBA(0.25f, 0.96f, 1.0f, 0.95f);

    const float z_line = static_cast<float>(res.slice_z + 0.06);
    uint32_t    v_idx  = 0;
    for (const Polyline &pl : res.infill_polylines) {
        if (pl.points.size() < 2)
            continue;
        for (size_t i = 0; i + 1 < pl.points.size(); ++i) {
            const Point &a = pl.points[i];
            const Point &b = pl.points[i + 1];
            line_geom.add_vertex(Vec3f(static_cast<float>(unscale<double>(a.x())), static_cast<float>(unscale<double>(a.y())), z_line));
            line_geom.add_vertex(Vec3f(static_cast<float>(unscale<double>(b.x())), static_cast<float>(unscale<double>(b.y())), z_line));
            line_geom.add_line(v_idx, v_idx + 1);
            v_idx += 2;
        }
    }

    if (v_idx > 0) {
        m_infill_lines_model.init_from(std::move(line_geom));
        m_has_infill_lines = true;
    }
}

void LivePreviewService::render_overlays(GLCanvas3D &canvas)
{
    if (!is_enabled())
        return;

    sync_pending_result_to_gl(canvas);

    GLShaderProgram *shader = wxGetApp().get_current_shader();
    if (!shader)
        return;

    const Camera      &camera      = m_plater.get_camera();
    const Transform3d &view_matrix = camera.get_view_matrix();
    const bool         stale       = m_stale.load();

    shader->set_uniform("projection_matrix", camera.get_projection_matrix());
    shader->set_uniform("print_volume.type", -1);
    shader->set_uniform("slope.actived", false);

    glsafe(::glEnable(GL_BLEND));
    glsafe(::glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
    glsafe(::glDepthMask(GL_FALSE));

    if (is_tier_enabled(LivePreviewTier::BrimRaft)) {
        render_overlay_gl_volume(m_raft_vol.get(), shader, view_matrix, stale);
        render_overlay_gl_volume(m_brim_vol.get(), shader, view_matrix, stale);
    }
    if (is_tier_enabled(LivePreviewTier::Supports)) {
        render_overlay_gl_volume(m_support_base_vol.get(), shader, view_matrix, stale);
        render_overlay_gl_volume(m_support_iface_vol.get(), shader, view_matrix, stale);
        render_overlay_gl_volume(m_support_buttress_vol.get(), shader, view_matrix, stale);
        render_overlay_gl_volume(m_support_custom_painted_vol.get(), shader, view_matrix, stale);
        render_overlay_gl_volume(m_support_overridden_tint_vol.get(), shader, view_matrix, stale);
        render_overlay_gl_volume(m_support_selected_highlight_vol.get(), shader, view_matrix, stale);
    }
    if (is_tier_enabled(LivePreviewTier::Infill)) {
        render_overlay_gl_volume(m_infill_plane_vol.get(), shader, view_matrix, stale);
    }

    // Draw glowing 3D infill lines on top of the cutaway plane using flat shader.
    if (is_tier_enabled(LivePreviewTier::Infill) && m_has_infill_lines) {
        shader->stop_using();
        if (GLShaderProgram *flat = wxGetApp().get_shader("flat")) {
            flat->start_using();
            flat->set_uniform("projection_matrix", camera.get_projection_matrix());
            flat->set_uniform("view_model_matrix", view_matrix);
            ColorRGBA lc(0.25f, 0.96f, 1.0f, stale ? 0.25f : 0.95f);
            m_infill_lines_model.set_color(lc);
            glsafe(::glLineWidth(2.0f));
            m_infill_lines_model.render();
            glsafe(::glLineWidth(1.0f));
            flat->stop_using();
        }
        shader->start_using();
    }

    glsafe(::glDepthMask(GL_TRUE));
}

void LivePreviewService::render_toolbar_dropdown(GLCanvas3D &canvas, float /*left*/, float /*right*/, float /*bottom*/, float top)
{
    ImGuiWrapper *imgui = wxGetApp().imgui();
    if (!imgui)
        return;

    const auto canvas_w = float(canvas.get_canvas_size().get_width());
    const auto canvas_h = float(canvas.get_canvas_size().get_height());
#if BBS_TOOLBAR_ON_TOP
    const GLToolbarItem *tb_item = canvas.get_main_toolbar().get_item("livepreview");
    const float          x       = tb_item ? ((1.0f + tb_item->render_left_pos) * canvas_w * 0.5f) : (canvas_w * 0.5f);
    imgui->set_next_window_pos(x, canvas.get_main_toolbar().get_height(), ImGuiCond_Always, 0.0f, 0.0f);
#else
    const float x = canvas_w - canvas.get_main_toolbar().get_width();
    const float y = 0.5f * canvas_h - top * float(m_plater.get_camera().get_zoom());
    imgui->set_next_window_pos(x, y, ImGuiCond_Always, 1.0f, 0.0f);
#endif

    ImGuiWrapper::push_toolbar_style(canvas.get_scale());
    imgui->begin(_L("Live preview (rough — not sliced)"),
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    imgui->text(_L("Live preview (rough — not sliced)"));
    ImGui::Separator();

    bool enabled = is_enabled();
    if (imgui->checkbox(_L("Enable Live Preview"), enabled))
        set_enabled(enabled);

    imgui->disabled_begin(!enabled);

    auto draw_tier_row = [&](const wxString &label, LivePreviewTier tier) {
        bool t_en = is_tier_enabled(tier);
        if (imgui->checkbox(label, t_en))
            set_tier_enabled(tier, t_en);
        if (is_tier_auto_paused(tier)) {
            ImGui::SameLine();
            if (imgui->button(_L("Resume")))
                resume_tier(tier);
        }
    };

    draw_tier_row(_L("Supports (base / interface / buttress)"), LivePreviewTier::Supports);
    draw_tier_row(_L("Brim & Raft"), LivePreviewTier::BrimRaft);
    draw_tier_row(_L("Infill slice (rough)"), LivePreviewTier::Infill);

    if (is_tier_enabled(LivePreviewTier::Infill)) {
        ImGui::Separator();
        float pct = m_infill_z_ratio * 100.0f;
        imgui->text(GUI::format(_L("Infill cutaway Z: %1$.1f mm (%2$.0f%%)"), m_last_infill_z_mm, pct));
        ImGui::PushItemWidth(imgui->scaled(18.0f));
        if (ImGui::SliderFloat("##live_preview_z_pct", &pct, 1.0f, 99.0f, "%.0f%%"))
            set_infill_z_ratio(pct * 0.01f);
        ImGui::PopItemWidth();
    }

    if (m_restricted_to_selection) {
        ImGui::Separator();
        imgui->text(_L("Large plate: previewing selected object(s) only."));
    }

    imgui->disabled_end();

    imgui->end();
    ImGuiWrapper::pop_toolbar_style();
}

void LivePreviewService::render_hud(GLCanvas3D &canvas)
{
    if (!is_enabled())
        return;

    ImGuiWrapper *imgui = wxGetApp().imgui();
    if (!imgui)
        return;

    const float margin = imgui->scaled(1.2f);
    const float canvas_h = float(canvas.get_canvas_size().get_height());
    imgui->set_next_window_pos(margin, canvas_h - margin, ImGuiCond_Always, 0.0f, 1.0f);

    ImGuiWrapper::push_toolbar_style(canvas.get_scale());
    imgui->begin(std::string("##live_preview_hud"),
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    if (m_regenerating.load())
        imgui->text(_L("Live preview (rough — not sliced) · Updating..."));
    else
        imgui->text(_L("Live preview (rough — not sliced)"));

    if (is_tier_enabled(LivePreviewTier::Infill)) {
        float pct = m_infill_z_ratio * 100.0f;
        ImGui::PushItemWidth(imgui->scaled(14.0f));
        if (ImGui::SliderFloat("##live_preview_hud_z", &pct, 1.0f, 99.0f, "Z %.0f%%"))
            set_infill_z_ratio(pct * 0.01f);
        ImGui::PopItemWidth();
        ImGui::SameLine();
        imgui->text(GUI::format(_L("%1$.1f mm"), m_last_infill_z_mm));
    }

    imgui->end();
    ImGuiWrapper::pop_toolbar_style();
}

const SupportIslandInfo *LivePreviewService::find_island_by_raycaster_id(int raycaster_id) const
{
    for (const IslandPickEntry &e : m_island_pick_entries) {
        if (e.raycaster_id == raycaster_id)
            return &e.info;
    }
    return nullptr;
}

const SupportIslandInfo *LivePreviewService::find_island(ObjectID model_object_id, uint32_t deterministic_id) const
{
    for (const SupportIslandInfo &info : m_islands_flat) {
        if (info.model_object_id == model_object_id && info.deterministic_id == deterministic_id)
            return &info;
    }
    return nullptr;
}

SupportIslandSeed LivePreviewService::make_seed_from_island_info(const SupportIslandInfo &info)
{
    SupportIslandSeed seed;
    seed.seed_point_obj        = info.seed_point_obj;
    seed.seed_normal_obj       = info.seed_normal_obj;
    seed.z_min                 = info.z_min;
    seed.z_max                 = info.z_max;
    seed.bbox_xy               = info.bbox_xy;
    seed.overhang_footprint_xy = info.overhang_footprint_xy;
    return seed;
}

uint32_t LivePreviewService::match_island_info_to_override(const SupportIslandInfo &info, const ModelObject &mo)
{
    if (mo.support_island_overrides.empty())
        return 0;

    SupportIslandComponent comp;
    comp.component_id = info.deterministic_id;
    comp.z_min        = info.z_min;
    comp.z_max        = info.z_max;
    comp.bbox_xy      = info.bbox_xy;

    BoundingBox raw_bb;
    for (size_t li = 0; li < info.polygons_by_layer.size(); ++li) {
        const Polygons &polys = info.polygons_by_layer[li].second;
        if (polys.empty())
            continue;
        raw_bb.merge(get_extents(polys));
        comp.polygons_by_layer.emplace_back(li, polys);
    }

    Vec2d center_offset_mm = Vec2d::Zero();
    if (raw_bb.defined && info.bbox_xy.defined) {
        center_offset_mm.x() = info.bbox_xy.min.x() - unscale<double>(raw_bb.min.x());
        center_offset_mm.y() = info.bbox_xy.min.y() - unscale<double>(raw_bb.min.y());
    }

    return match_support_island_to_override(comp, center_offset_mm, mo.support_island_overrides);
}

bool LivePreviewService::toggle_ctrl_selected_island_by_raycaster_id(int raycaster_id)
{
    const SupportIslandInfo *info = find_island_by_raycaster_id(raycaster_id);
    if (!info)
        return false;

    auto it = std::find_if(m_ctrl_selected_islands.begin(), m_ctrl_selected_islands.end(),
        [info](const SupportIslandInfo &s) {
            return s.model_object_id == info->model_object_id && s.deterministic_id == info->deterministic_id;
        });
    if (it != m_ctrl_selected_islands.end()) {
        m_ctrl_selected_islands.erase(it);
    } else {
        // Restrict Ctrl multi-select to islands of the same ModelObject (matching S9 spec).
        if (!m_ctrl_selected_islands.empty() && m_ctrl_selected_islands.front().model_object_id != info->model_object_id)
            m_ctrl_selected_islands.clear();
        m_ctrl_selected_islands.push_back(*info);
    }

    refresh_island_highlights_and_orphans();
    if (GLCanvas3D *canvas = m_plater.canvas3D())
        canvas->set_as_dirty();
    return true;
}

void LivePreviewService::clear_ctrl_selected_islands()
{
    if (m_ctrl_selected_islands.empty())
        return;
    m_ctrl_selected_islands.clear();
    refresh_island_highlights_and_orphans();
    if (GLCanvas3D *canvas = m_plater.canvas3D())
        canvas->set_as_dirty();
}

void LivePreviewService::set_active_override_highlight(ObjectID model_object_id, uint32_t override_id)
{
    if (m_active_override_obj_id == model_object_id && m_active_override_id == override_id)
        return;
    m_active_override_obj_id = model_object_id;
    m_active_override_id     = override_id;
    refresh_island_highlights_and_orphans();
    if (GLCanvas3D *canvas = m_plater.canvas3D())
        canvas->set_as_dirty();
}

void LivePreviewService::refresh_island_highlights_and_orphans()
{
    const Model &model = m_plater.model();

    // Track matched override IDs per ModelObject so orphan flags stay accurate without silently deleting overrides.
    std::map<ObjectID, std::set<uint32_t>> matched_per_obj;
    std::set<ObjectID>                     objects_with_islands;

    indexed_triangle_set overridden_its;
    indexed_triangle_set selected_its;

    auto is_ctrl_selected = [this](const SupportIslandInfo &info) -> bool {
        return std::any_of(m_ctrl_selected_islands.begin(), m_ctrl_selected_islands.end(),
            [&info](const SupportIslandInfo &s) {
                return s.model_object_id == info.model_object_id && s.deterministic_id == info.deterministic_id;
            });
    };

    for (const IslandPickEntry &entry : m_island_pick_entries) {
        objects_with_islands.insert(entry.info.model_object_id);
        const ModelObject *mo = nullptr;
        for (const ModelObject *cand : model.objects) {
            if (cand && cand->id() == entry.info.model_object_id) {
                mo = cand;
                break;
            }
        }

        const uint32_t matched_id = mo ? match_island_info_to_override(entry.info, *mo) : 0;
        if (matched_id != 0)
            matched_per_obj[entry.info.model_object_id].insert(matched_id);

        const bool is_selected = is_ctrl_selected(entry.info) ||
            (m_active_override_id != 0 && entry.info.model_object_id == m_active_override_obj_id && matched_id == m_active_override_id);

        if (is_selected || matched_id != 0) {
            indexed_triangle_set &dst = is_selected ? selected_its : overridden_its;
            for (const auto &[pz, polys] : entry.info.polygons_by_layer)
                extrude_polygons_to_its(polys, std::max(0.0, pz - entry.layer_height_mm), pz, entry.instance_shift_mm, dst);
        }
    }

    m_support_overridden_tint_vol    = make_overlay_volume(overridden_its, ColorRGBA(0.95f, 0.52f, 0.10f, 0.45f));
    m_support_selected_highlight_vol = make_overlay_volume(selected_its,   ColorRGBA(0.10f, 0.90f, 1.00f, 0.72f));

    // Only update orphan flags when Tier 1 supports are active & populated (avoid flagging everything orphaned when preview is off).
    if (m_supports_populated && is_tier_enabled(LivePreviewTier::Supports)) {
        ObjectList *obj_list = wxGetApp().obj_list();
        for (size_t oi = 0; oi < model.objects.size(); ++oi) {
            ModelObject *mo = model.objects[oi];
            if (!mo || mo->support_island_overrides.empty())
                continue;
            const auto &matched_ids = matched_per_obj[mo->id()];
            bool any_changed = false;
            for (SupportIslandOverride &ov : mo->support_island_overrides) {
                const bool now_orphaned = matched_ids.find(ov.id) == matched_ids.end();
                if (ov.orphaned != now_orphaned) {
                    ov.orphaned = now_orphaned;
                    any_changed = true;
                }
            }
            if (any_changed && obj_list)
                obj_list->sync_support_islands_for_object(oi);
        }
    }
}

indexed_triangle_set LivePreviewService::build_support_preview_mesh_for_object(
    const ModelObject        &mo,
    const DynamicPrintConfig &config,
    std::function<bool()>     is_cancelled,
    Print                   **active_scratch_print_out,
    std::mutex               *scratch_mutex)
{
    indexed_triangle_set out_its;
    Model single_model;
    single_model.add_object(mo);

    std::map<std::string, DynamicPrintConfig> snapshots;
    if (wxGetApp().preset_bundle)
        snapshots = collect_support_preset_snapshots(*wxGetApp().preset_bundle, single_model, config);

    LivePreviewSupportsResult res = build_live_preview_supports(
        single_model, config, std::move(is_cancelled), active_scratch_print_out, scratch_mutex, &snapshots);
    if (res.cancelled || res.objects.empty())
        return out_its;

    const LivePreviewObjectSupports &obj = res.objects.front();
    const Vec2d shift = !obj.instance_shifts_mm.empty() ? obj.instance_shifts_mm.front() : Vec2d::Zero();
    for (const LivePreviewLayerPolygons &lp : obj.layers) {
        Polygons all;
        polygons_append(all, lp.base_polygons);
        polygons_append(all, lp.interface_polygons);
        polygons_append(all, lp.buttress_polygons);
        polygons_append(all, lp.custom_painted_polygons);
        extrude_polygons_to_its(all, lp.bottom_z, lp.print_z, shift, out_its);
    }
    return out_its;
}

} // namespace Slic3r::GUI
