#include "TopSurfaceOptimizerDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "libslic3r/BayesianOptimizer.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/ConfigParamBridge.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numeric>
#include <string>
#include <unordered_set>
#include <vector>

namespace Slic3r { namespace GUI {

namespace {

boost::filesystem::path session_file_path()
{
    return boost::filesystem::path(Slic3r::data_dir()) / "top_surface_optimizer_session.json";
}

boost::filesystem::path filament_sets_sidecar_path()
{
    return boost::filesystem::path(Slic3r::data_dir()) / "bayesian_filament_sets.json";
}

nlohmann::json read_sidecar_map()
{
    try {
        const boost::filesystem::path path = filament_sets_sidecar_path();
        if (!boost::filesystem::exists(path))
            return nlohmann::json::object();
        boost::nowide::ifstream ifs(path.string(), std::ios::binary);
        if (!ifs.is_open())
            return nlohmann::json::object();
        nlohmann::json j = nlohmann::json::parse(ifs);
        return j.is_object() ? j : nlohmann::json::object();
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "TopSurfaceOptimizerDialog: could not read sidecar value sets: " << ex.what();
        return nlohmann::json::object();
    }
}

void write_sidecar_map(const nlohmann::json &map_obj)
{
    try {
        const boost::filesystem::path path = filament_sets_sidecar_path();
        boost::filesystem::create_directories(path.parent_path());
        boost::nowide::ofstream ofs(path.string(), std::ios::binary | std::ios::trunc);
        if (ofs.is_open())
            ofs << map_obj.dump(2);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "TopSurfaceOptimizerDialog: could not write sidecar value sets: " << ex.what();
    }
}

nlohmann::json parse_value_sets_from_config(const DynamicPrintConfig &cfg)
{
    if (const auto *opt = cfg.opt<ConfigOptionStrings>("filament_bayesian_sets");
        opt && !opt->values.empty() && !opt->values.front().empty()) {
        try {
            nlohmann::json parsed = nlohmann::json::parse(opt->values.front());
            if (parsed.is_array())
                return parsed;
        } catch (const std::exception &ex) {
            BOOST_LOG_TRIVIAL(warning) << "TopSurfaceOptimizerDialog: could not parse filament_bayesian_sets: " << ex.what();
        }
    }
    return nlohmann::json::array();
}

nlohmann::json read_filament_value_sets(const Preset &sel, const Preset &edited)
{
    nlohmann::json baked = parse_value_sets_from_config(edited.config);
    if (baked.empty())
        baked = parse_value_sets_from_config(sel.config);
    if (!baked.empty() || sel.is_user())
        return baked;

    // System / default filament presets are read-only on disk; fall back to sidecar keyed by filament name.
    const nlohmann::json sidecar = read_sidecar_map();
    if (sidecar.contains(sel.name) && sidecar[sel.name].is_array())
        return sidecar[sel.name];
    return nlohmann::json::array();
}

bool write_filament_value_sets(PresetBundle *pb, const nlohmann::json &sets_arr, std::string &storage_note)
{
    if (!pb || pb->filaments.size() == 0)
        return false;

    Preset &sel    = pb->filaments.get_selected_preset();
    Preset &edited = pb->filaments.get_edited_preset();
    const std::string serialized = sets_arr.empty() ? std::string() : sets_arr.dump();

    // Always mirror onto edited.config so saving a System preset as a User preset carries the sets automatically.
    edited.config.set_key_value("filament_bayesian_sets", new ConfigOptionStrings{ serialized });

    if (sel.is_user()) {
        sel.config.set_key_value("filament_bayesian_sets", new ConfigOptionStrings{ serialized });
        const Preset *parent = pb->filaments.get_selected_preset_parent();
        DynamicPrintConfig *parent_cfg = parent ? const_cast<DynamicPrintConfig *>(&parent->config) : nullptr;
        sel.save(parent_cfg);
        storage_note = "Baked into user filament preset \"" + sel.name + "\".";
        return true;
    }

    nlohmann::json sidecar = read_sidecar_map();
    if (sets_arr.empty())
        sidecar.erase(sel.name);
    else
        sidecar[sel.name] = sets_arr;
    write_sidecar_map(sidecar);
    storage_note = "Saved for system filament \"" + sel.name + "\" (also staged on preset — save as User Filament to bake permanently).";
    return true;
}

std::vector<BoHardBounds> compute_hard_bounds_for_specs(const std::vector<BoParamSpec> &specs, double nozzle_d)
{
    std::vector<BoHardBounds> out;
    out.reserve(specs.size());

    const auto contains_ci = [](const std::string &haystack, const char *needle) {
        return haystack.find(needle) != std::string::npos;
    };

    for (const auto &s : specs) {
        BoHardBounds hb;
        if (s.type == BoParamType::Categorical || s.is_context) {
            hb.min_val = s.min_val;
            hb.max_val = s.max_val;
            out.push_back(hb);
            continue;
        }

        if (const ConfigOptionDef *def = print_config_def.get(s.key)) {
            if (def->min > -FLT_MAX * 0.5f)
                hb.min_val = std::max(hb.min_val, static_cast<double>(def->min));
            if (def->max < FLT_MAX * 0.5f)
                hb.max_val = std::min(hb.max_val, static_cast<double>(def->max));
        }

        // Physical domain caps so automatic bound expansion stays within safe slicer/printer physics.
        const std::string &k = s.key;
        if (contains_ci(k, "fan_speed") || contains_ci(k, "seam_gap") || contains_ci(k, "infill_wall_overlap")) {
            hb.min_val = std::max(hb.min_val, 0.0);
            hb.max_val = std::min(hb.max_val, 100.0);
        } else if (contains_ci(k, "bridge_density")) {
            hb.min_val = std::max(hb.min_val, 70.0);
            hb.max_val = std::min(hb.max_val, 135.0);
        } else if (contains_ci(k, "flow_ratio") || k == "bridge_flow") {
            hb.min_val = std::max(hb.min_val, 0.55);
            hb.max_val = std::min(hb.max_val, 1.35);
        } else if (contains_ci(k, "line_width")) {
            const double lo = std::max(0.15, nozzle_d * 0.55);
            const double hi = std::max(1.20, nozzle_d * 2.50);
            hb.min_val = std::max(hb.min_val, lo);
            hb.max_val = std::min(hb.max_val, hi);
        } else if (contains_ci(k, "speed")) {
            hb.min_val = std::max(hb.min_val, 10.0);
            hb.max_val = std::min(hb.max_val, 400.0);
        } else if (contains_ci(k, "temperature")) {
            hb.min_val = std::max(hb.min_val, 150.0);
            hb.max_val = std::min(hb.max_val, 350.0);
        } else if (contains_ci(k, "pressure_advance")) {
            hb.min_val = std::max(hb.min_val, 0.0);
            hb.max_val = std::min(hb.max_val, 0.50);
        } else if (contains_ci(k, "retraction_length")) {
            hb.min_val = std::max(hb.min_val, 0.0);
            hb.max_val = std::min(hb.max_val, 12.0);
        } else if (contains_ci(k, "acceleration")) {
            hb.min_val = std::max(hb.min_val, 100.0);
            hb.max_val = std::min(hb.max_val, 30000.0);
        } else if (contains_ci(k, "angle")) {
            hb.min_val = std::max(hb.min_val, 0.0);
            hb.max_val = std::min(hb.max_val, 360.0);
        } else {
            // Generic finite fallback: allow up to 3x the initial span in either direction.
            const double span = std::max(1e-6, s.max_val - s.min_val);
            hb.min_val = std::max(hb.min_val, s.min_val - 3.0 * span);
            hb.max_val = std::min(hb.max_val, s.max_val + 3.0 * span);
        }

        // Never shrink the user's explicit initial bounds.
        hb.min_val = std::min(hb.min_val, s.min_val);
        hb.max_val = std::max(hb.max_val, s.max_val);
        out.push_back(hb);
    }
    return out;
}

std::vector<BoParamSpec> parse_param_specs(const nlohmann::json &j_params)
{
    std::vector<BoParamSpec> specs;
    if (!j_params.is_array())
        return specs;

    specs.reserve(j_params.size());
    for (const auto &jp : j_params) {
        BoParamSpec s;
        s.key        = jp.value("key", "");
        s.label      = jp.value("label", s.key);
        s.min_val    = jp.value("min", 0.0);
        s.max_val    = jp.value("max", 1.0);
        s.step       = jp.value("step", 0.0);
        s.is_context = jp.value("isContext", false);

        const std::string t = jp.value("type", "continuous");
        if (t == "integer")
            s.type = BoParamType::Integer;
        else if (t == "categorical")
            s.type = BoParamType::Categorical;
        else
            s.type = BoParamType::Continuous;

        if (jp.contains("categories") && jp["categories"].is_array()) {
            for (const auto &c : jp["categories"]) {
                if (c.is_string())
                    s.categories.push_back(c.get<std::string>());
            }
            if (s.type == BoParamType::Categorical && !s.categories.empty()) {
                s.min_val = 0.0;
                s.max_val = static_cast<double>(s.categories.size() - 1);
            }
        }
        specs.push_back(std::move(s));
    }
    return specs;
}

std::vector<BoObservation> parse_observations(const nlohmann::json &j_obs, size_t dim)
{
    std::vector<BoObservation> obs;
    if (!j_obs.is_array())
        return obs;

    obs.reserve(j_obs.size());
    for (const auto &jo : j_obs) {
        if (!jo.contains("x") || !jo["x"].is_array() || !jo.contains("y") || !jo["y"].is_number())
            continue;
        std::vector<double> x;
        x.reserve(dim);
        for (const auto &v : jo["x"]) {
            if (v.is_number())
                x.push_back(v.get<double>());
        }
        if (x.size() == dim)
            obs.push_back(BoObservation{ std::move(x), jo["y"].get<double>() });
    }
    return obs;
}

std::vector<std::vector<double>> parse_contexts(const nlohmann::json &j_ctx)
{
    std::vector<std::vector<double>> ctxs;
    if (!j_ctx.is_array())
        return ctxs;
    for (const auto &jc : j_ctx) {
        if (jc.is_array()) {
            std::vector<double> row;
            for (const auto &v : jc)
                if (v.is_number())
                    row.push_back(v.get<double>());
            if (!row.empty())
                ctxs.push_back(std::move(row));
        } else if (jc.is_number()) {
            ctxs.push_back({ jc.get<double>() });
        }
    }
    return ctxs;
}

nlohmann::json vec_to_named_json(const std::vector<BoParamSpec> &specs, const std::vector<double> &x)
{
    nlohmann::json obj = nlohmann::json::object();
    for (size_t d = 0; d < specs.size() && d < x.size(); ++d) {
        if (specs[d].type == BoParamType::Categorical && !specs[d].categories.empty()) {
            const int idx = std::clamp(static_cast<int>(std::llround(x[d])), 0, static_cast<int>(specs[d].categories.size()) - 1);
            obj[specs[d].key] = specs[d].categories[static_cast<size_t>(idx)];
        } else {
            obj[specs[d].key] = x[d];
        }
    }
    return obj;
}

} // namespace

TopSurfaceOptimizerDialog::TopSurfaceOptimizerDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Bayesian Parameter Studio"))
    , m_plater(plater)
{
    create_webview("web/dialog/TopSurfaceOptimizer/index.html",
                   _L("Bayesian Parameter Studio"),
                   wxSize(1320, 860),
                   wxSize(1000, 680));

    // Auto-sync active filament / process / layer height whenever user returns from OrcaSlicer.
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent &evt) {
        evt.Skip();
        if (evt.GetActive())
            sync_active_context();
    });
}

nlohmann::json TopSurfaceOptimizerDialog::localized_strings() const
{
    return {
        {"title", _u8L("Bayesian Parameter Studio")}
    };
}

void TopSurfaceOptimizerDialog::sync_active_context()
{
    if (!m_web_ready)
        return;
    call_web_handler(build_active_context_payload(), wxT("HandleTopSurface"));
}

nlohmann::json TopSurfaceOptimizerDialog::build_active_context_payload() const
{
    double      nozzle_d        = 0.4;
    double      layer_h         = 0.2;
    std::string filament_name;
    bool        filament_is_usr = false;
    std::string process_name;
    nlohmann::json value_sets   = nlohmann::json::array();

    if (PresetBundle *pb = wxGetApp().preset_bundle) {
        const DynamicPrintConfig &printer_cfg = pb->printers.get_edited_preset().config;
        if (const auto *opt = printer_cfg.opt<ConfigOptionFloats>("nozzle_diameter"); opt && !opt->values.empty() && opt->values.front() > 0.05)
            nozzle_d = opt->values.front();

        if (pb->prints.size() > 0) {
            process_name = pb->prints.get_selected_preset().name;
            const double lh = pb->prints.get_edited_preset().config.opt_float("layer_height");
            if (lh > 0.01)
                layer_h = lh;
        }

        if (pb->filaments.size() > 0) {
            const Preset &sel    = pb->filaments.get_selected_preset();
            const Preset &edited = pb->filaments.get_edited_preset();
            filament_name        = sel.name;
            filament_is_usr      = sel.is_user();
            value_sets           = read_filament_value_sets(sel, edited);
        }
    }

    const bool has_models = (m_plater && !m_plater->model().objects.empty());

    return {
        {"cmd", "active_context"},
        {"filamentName", filament_name},
        {"filamentIsUser", filament_is_usr},
        {"processName", process_name},
        {"layerHeight", layer_h},
        {"nozzleDiameter", nozzle_d},
        {"hasPlateModels", has_models},
        {"valueSets", value_sets}
    };
}

void TopSurfaceOptimizerDialog::handle_save_value_set(const nlohmann::json &payload)
{
    if (!payload.contains("valueSet") || !payload["valueSet"].is_object())
        return;

    nlohmann::json entry = payload["valueSet"];
    wxGetApp().CallAfter([this, entry = std::move(entry)]() mutable {
        PresetBundle *pb = wxGetApp().preset_bundle;
        if (!pb || pb->filaments.size() == 0) {
            call_web_handler({
                {"cmd", "notify"},
                {"message", "No active filament preset selected in OrcaSlicer."}
            }, wxT("HandleTopSurface"));
            return;
        }

        const Preset &sel    = pb->filaments.get_selected_preset();
        const Preset &edited = pb->filaments.get_edited_preset();
        nlohmann::json sets  = read_filament_value_sets(sel, edited);
        if (!sets.is_array())
            sets = nlohmann::json::array();

        // Stamp authoritative OrcaSlicer active context onto the saved value set if missing.
        entry["filamentName"] = sel.name;
        if (!entry.contains("processName") || !entry["processName"].is_string() || entry["processName"].get<std::string>().empty())
            entry["processName"] = (pb->prints.size() > 0) ? pb->prints.get_selected_preset().name : std::string();
        if (!entry.contains("layerHeight") || !entry["layerHeight"].is_number()) {
            double lh = 0.2;
            if (pb->prints.size() > 0) {
                const double cur_lh = pb->prints.get_edited_preset().config.opt_float("layer_height");
                if (cur_lh > 0.01)
                    lh = cur_lh;
            }
            entry["layerHeight"] = lh;
        }
        if (!entry.contains("nozzleDiameter") || !entry["nozzleDiameter"].is_number()) {
            double nd = 0.4;
            if (const auto *opt = pb->printers.get_edited_preset().config.opt<ConfigOptionFloats>("nozzle_diameter");
                opt && !opt->values.empty() && opt->values.front() > 0.05)
                nd = opt->values.front();
            entry["nozzleDiameter"] = nd;
        }

        const std::string target_id   = entry.value("id", "");
        const std::string target_name = entry.value("name", "");
        const std::string target_proc = entry.value("processName", "");
        const double      target_lh   = entry.value("layerHeight", 0.2);

        bool replaced = false;
        for (auto &existing : sets) {
            if (!existing.is_object())
                continue;
            const bool id_match = !target_id.empty() && existing.value("id", "") == target_id;
            const bool name_proc_match = !target_name.empty()
                && existing.value("name", "") == target_name
                && existing.value("processName", "") == target_proc
                && std::abs(existing.value("layerHeight", -1.0) - target_lh) < 0.002;
            if (id_match || name_proc_match) {
                if (target_id.empty() && existing.contains("id"))
                    entry["id"] = existing["id"];
                existing = entry;
                replaced = true;
                break;
            }
        }
        if (!replaced)
            sets.push_back(entry);

        std::string storage_note;
        if (write_filament_value_sets(pb, sets, storage_note)) {
            call_web_handler(build_active_context_payload(), wxT("HandleTopSurface"));
            call_web_handler({
                {"cmd", "notify"},
                {"message", (replaced ? "Updated value set \"" : "Saved value set \"") + target_name + "\". " + storage_note}
            }, wxT("HandleTopSurface"));
        }
    });
}

void TopSurfaceOptimizerDialog::handle_delete_value_set(const nlohmann::json &payload)
{
    const std::string target_id = payload.value("id", "");
    if (target_id.empty())
        return;

    wxGetApp().CallAfter([this, target_id]() {
        PresetBundle *pb = wxGetApp().preset_bundle;
        if (!pb || pb->filaments.size() == 0)
            return;

        const Preset &sel    = pb->filaments.get_selected_preset();
        const Preset &edited = pb->filaments.get_edited_preset();
        nlohmann::json sets  = read_filament_value_sets(sel, edited);
        if (!sets.is_array())
            return;

        nlohmann::json filtered = nlohmann::json::array();
        std::string    removed_name;
        for (const auto &item : sets) {
            if (item.is_object() && item.value("id", "") == target_id) {
                removed_name = item.value("name", target_id);
                continue;
            }
            filtered.push_back(item);
        }

        if (filtered.size() == sets.size())
            return;

        std::string storage_note;
        if (write_filament_value_sets(pb, filtered, storage_note)) {
            call_web_handler(build_active_context_payload(), wxT("HandleTopSurface"));
            call_web_handler({
                {"cmd", "notify"},
                {"message", "Deleted value set \"" + removed_name + "\". " + storage_note}
            }, wxT("HandleTopSurface"));
        }
    });
}

nlohmann::json TopSurfaceOptimizerDialog::load_saved_session() const
{
    try {
        const boost::filesystem::path path = session_file_path();
        if (!boost::filesystem::exists(path))
            return nullptr;
        boost::nowide::ifstream ifs(path.string(), std::ios::binary);
        if (!ifs.is_open())
            return nullptr;
        return nlohmann::json::parse(ifs);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "TopSurfaceOptimizerDialog: could not read saved session: " << ex.what();
        return nullptr;
    }
}

void TopSurfaceOptimizerDialog::save_session_to_disk(const nlohmann::json &session) const
{
    try {
        const boost::filesystem::path path = session_file_path();
        boost::filesystem::create_directories(path.parent_path());
        boost::nowide::ofstream ofs(path.string(), std::ios::binary | std::ios::trunc);
        if (ofs.is_open())
            ofs << session.dump(2);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "TopSurfaceOptimizerDialog: could not save session: " << ex.what();
    }
}

nlohmann::json TopSurfaceOptimizerDialog::build_init_payload() const
{
    double nozzle_d = 0.4;
    DynamicPrintConfig merged_cfg;
    if (wxGetApp().preset_bundle) {
        const DynamicPrintConfig &printer_cfg = wxGetApp().preset_bundle->printers.get_edited_preset().config;
        if (const auto *opt = printer_cfg.opt<ConfigOptionFloats>("nozzle_diameter"); opt && !opt->values.empty() && opt->values.front() > 0.05)
            nozzle_d = opt->values.front();
        merged_cfg.apply(wxGetApp().preset_bundle->prints.get_edited_preset().config, true);
        if (wxGetApp().preset_bundle->filaments.size() > 0)
            merged_cfg.apply(wxGetApp().preset_bundle->filaments.get_edited_preset().config, true);
    }

    const bool has_models = (m_plater && !m_plater->model().objects.empty());

    return {
        {"cmd", "init"},
        {"darkMode", wxGetApp().dark_mode()},
        {"nozzleDiameter", nozzle_d},
        {"hasPlateModels", has_models},
        {"activeContext", build_active_context_payload()},
        {"tunableKeys", list_tunable_print_config_keys(&merged_cfg)},
        {"session", load_saved_session()}
    };
}

void TopSurfaceOptimizerDialog::handle_generate_plate(const nlohmann::json &payload)
{
    if (!m_plater)
        return;

    const double tile_size   = std::clamp(payload.value("tileSize", 24.0), 14.0, 50.0);
    const double tile_height = std::clamp(payload.value("tileHeight", 2.0), 1.2, 5.0);
    const bool   clear_plate = payload.value("clearPlate", true);

    std::vector<TopSurfaceTileSpec> tiles;
    if (payload.contains("tiles") && payload["tiles"].is_array()) {
        for (const auto &t : payload["tiles"]) {
            TopSurfaceTileSpec spec;
            spec.id         = t.value("id", static_cast<int>(tiles.size() + 1));
            spec.batch      = t.value("batch", 1);
            spec.line_width = std::clamp(t.value("lineWidth", 0.40), 0.10, 2.00);
            spec.flow_ratio = std::clamp(t.value("flowRatio", 0.98), 0.50, 1.50);
            spec.speed      = std::clamp(t.value("speed", 80.0), 5.0, 600.0);
            tiles.push_back(spec);
        }
    }

    if (tiles.empty())
        return;

    Plater *plater = m_plater;
    wxGetApp().CallAfter([this, plater, tiles = std::move(tiles), tile_size, tile_height, clear_plate]() {
        if (!plater)
            return;
        plater->calib_top_surface_tiles(tiles, tile_size, tile_height, clear_plate);
        call_web_handler({
            {"cmd", "notify"},
            {"message", "Placed " + std::to_string(tiles.size()) + " calibration tiles on the build plate. Slice and print!"}
        }, wxT("HandleTopSurface"));
    });
}

void TopSurfaceOptimizerDialog::handle_apply_settings(const nlohmann::json &payload)
{
    const double lw    = std::clamp(payload.value("lineWidth", 0.40), 0.10, 2.00);
    const double flow  = std::clamp(payload.value("flowRatio", 0.98), 0.50, 1.50);
    const double speed = std::clamp(payload.value("speed", 80.0), 5.0, 600.0);

    wxGetApp().CallAfter([this, lw, flow, speed]() {
        Tab *print_tab = wxGetApp().get_tab(Preset::TYPE_PRINT);
        if (!print_tab || !wxGetApp().preset_bundle)
            return;

        DynamicPrintConfig &cfg = wxGetApp().preset_bundle->prints.get_edited_preset().config;
        apply_bo_value_to_config(cfg, "top_surface_line_width", lw);
        apply_bo_value_to_config(cfg, "top_solid_infill_flow_ratio", flow);
        apply_bo_value_to_config(cfg, "top_surface_speed", speed);

        print_tab->update_dirty();
        print_tab->reload_config();
        print_tab->update_changed_ui();

        call_web_handler({
            {"cmd", "notify"},
            {"message", "Applied winning Top Surface settings to the active Process preset!"}
        }, wxT("HandleTopSurface"));
    });
}

void TopSurfaceOptimizerDialog::handle_bo_init_doe(const nlohmann::json &payload)
{
    const auto     specs     = parse_param_specs(payload.value("params", nlohmann::json::array()));
    const size_t   n_points  = std::clamp<size_t>(payload.value("nPoints", 13), 1, 64);
    const uint64_t seed      = payload.value("seed", 42ULL);
    const int      req_id    = payload.value("requestId", 0);

    const auto pts = BayesianOptimizer::generate_initial_design(specs, n_points, seed);

    call_web_handler({
        {"cmd", "bo_doe_result"},
        {"requestId", req_id},
        {"points", pts}
    }, wxT("HandleTopSurface"));
}

void TopSurfaceOptimizerDialog::handle_bo_fit_and_suggest(const nlohmann::json &payload)
{
    auto           specs      = parse_param_specs(payload.value("params", nlohmann::json::array()));
    const auto     obs        = parse_observations(payload.value("observations", nlohmann::json::array()), specs.size());
    const size_t   batch_size = std::clamp<size_t>(payload.value("batchSize", 4), 0, 16);
    const double   expl       = std::clamp(payload.value("exploration", 0.15), 0.0, 1.0);
    const uint64_t seed       = payload.value("seed", 42ULL);
    const int      req_id     = payload.value("requestId", 0);
    const auto     contexts   = parse_contexts(payload.value("fixedContexts", nlohmann::json::array()));
    const std::string acq_str = payload.value("acquisition", "ei");
    const BoAcquisition acq   = (acq_str == "ucb") ? BoAcquisition::UCB : BoAcquisition::ExpectedImprovement;
    const double beta_or_xi   = (acq == BoAcquisition::UCB) ? (0.5 + 3.0 * expl) : (0.01 + 0.5 * expl);
    const bool   auto_expand  = payload.value("autoExpandBounds", true);

    double nozzle_d = 0.4;
    if (wxGetApp().preset_bundle) {
        const DynamicPrintConfig &printer_cfg = wxGetApp().preset_bundle->printers.get_edited_preset().config;
        if (const auto *opt = printer_cfg.opt<ConfigOptionFloats>("nozzle_diameter"); opt && !opt->values.empty() && opt->values.front() > 0.05)
            nozzle_d = opt->values.front();
    }

    // Automatic bound adaptation when high-scoring designs or the GP optimum press against bounds.
    nlohmann::json j_expansions = nlohmann::json::array();
    if (auto_expand && batch_size > 0 && obs.size() >= 3 && !specs.empty()) {
        const auto hard_bounds = compute_hard_bounds_for_specs(specs, nozzle_d);
        const auto expansions  = BayesianOptimizer::adapt_bounds(specs, obs, hard_bounds, contexts, seed + 13);
        for (const auto &e : expansions) {
            j_expansions.push_back({
                {"paramIndex", e.param_index},
                {"key", e.key},
                {"oldMin", e.old_min},
                {"oldMax", e.old_max},
                {"newMin", e.new_min},
                {"newMax", e.new_max},
                {"expandedLow", e.new_min < e.old_min - 1e-12},
                {"expandedHigh", e.new_max > e.old_max + 1e-12},
                {"reason", e.reason}
            });
        }
    }

    nlohmann::json j_adapted_params = nlohmann::json::array();
    for (const auto &s : specs) {
        j_adapted_params.push_back({
            {"key", s.key},
            {"min", s.min_val},
            {"max", s.max_val}
        });
    }

    BayesianOptimizer bo(specs);
    bo.fit(obs);

    nlohmann::json j_suggestions = nlohmann::json::array();
    if (batch_size > 0 && bo.is_fitted()) {
        const auto suggs = bo.suggest_batch(batch_size, acq, beta_or_xi, contexts, seed);
        for (const auto &s : suggs) {
            j_suggestions.push_back({
                {"x", s.x},
                {"mean", s.prediction.mean},
                {"std", s.prediction.std},
                {"ei", s.prediction.ei},
                {"ucb", s.prediction.ucb}
            });
        }
    }

    nlohmann::json j_query_preds = nlohmann::json::array();
    if (bo.is_fitted() && payload.contains("queryPoints") && payload["queryPoints"].is_array()) {
        for (const auto &qx : payload["queryPoints"]) {
            std::vector<double> pt;
            if (qx.is_array()) {
                for (const auto &v : qx)
                    if (v.is_number())
                        pt.push_back(v.get<double>());
            }
            if (pt.size() == specs.size()) {
                const BoPrediction p = bo.predict(pt);
                j_query_preds.push_back({ {"mean", p.mean}, {"std", p.std} });
            } else {
                j_query_preds.push_back(nullptr);
            }
        }
    }

    nlohmann::json j_opt = nullptr;
    if (bo.is_fitted()) {
        std::vector<double> ctx_mid;
        if (!contexts.empty())
            ctx_mid = contexts[contexts.size() / 2];
        const auto opt_x = bo.optimize_for_context(ctx_mid, seed + 17);
        const BoPrediction opt_p = bo.predict(opt_x);
        j_opt = {
            {"x", opt_x},
            {"values", vec_to_named_json(specs, opt_x)},
            {"mean", opt_p.mean},
            {"std", opt_p.std}
        };
    }

    call_web_handler({
        {"cmd", "bo_suggest_result"},
        {"requestId", req_id},
        {"fitted", bo.is_fitted()},
        {"lengthscales", bo.fitted_lengthscales()},
        {"signalStd", bo.fitted_signal_std()},
        {"noiseStd", bo.fitted_noise_std()},
        {"bestObservedY", bo.best_observed_y()},
        {"adaptedParams", j_adapted_params},
        {"boundExpansions", j_expansions},
        {"predictedOptimum", j_opt},
        {"queryPredictions", j_query_preds},
        {"suggestions", j_suggestions}
    }, wxT("HandleTopSurface"));
}

void TopSurfaceOptimizerDialog::handle_bo_predict_grid(const nlohmann::json &payload)
{
    const auto   specs     = parse_param_specs(payload.value("params", nlohmann::json::array()));
    const auto   obs       = parse_observations(payload.value("observations", nlohmann::json::array()), specs.size());
    const size_t x_axis    = payload.value("xAxis", 0u);
    const size_t y_axis    = payload.value("yAxis", 1u);
    const size_t res       = std::clamp<size_t>(payload.value("resolution", 22u), 8u, 40u);
    const int    req_id    = payload.value("requestId", 0);
    const std::string cid  = payload.value("canvasId", "");

    std::vector<double> anchor(specs.size(), 0.0);
    for (size_t d = 0; d < specs.size(); ++d)
        anchor[d] = 0.5 * (specs[d].min_val + specs[d].max_val);
    if (payload.contains("anchor") && payload["anchor"].is_array()) {
        for (size_t d = 0; d < specs.size() && d < payload["anchor"].size(); ++d)
            if (payload["anchor"][d].is_number())
                anchor[d] = payload["anchor"][d].get<double>();
    }

    BayesianOptimizer bo(specs);
    bo.fit(obs);

    nlohmann::json grid = nlohmann::json::array();
    if (bo.is_fitted() && x_axis < specs.size() && y_axis < specs.size()) {
        for (size_t r = 0; r < res; ++r) {
            // Row 0 = top (y_max), row res-1 = bottom (y_min)
            const double uy = 1.0 - static_cast<double>(r) / static_cast<double>(res - 1);
            const double yv = specs[y_axis].min_val + uy * (specs[y_axis].max_val - specs[y_axis].min_val);
            nlohmann::json row = nlohmann::json::array();
            for (size_t c = 0; c < res; ++c) {
                const double ux = static_cast<double>(c) / static_cast<double>(res - 1);
                const double xv = specs[x_axis].min_val + ux * (specs[x_axis].max_val - specs[x_axis].min_val);
                std::vector<double> pt = anchor;
                pt[x_axis] = xv;
                pt[y_axis] = yv;
                row.push_back(bo.predict(pt).mean);
            }
            grid.push_back(std::move(row));
        }
    }

    call_web_handler({
        {"cmd", "bo_grid_result"},
        {"requestId", req_id},
        {"canvasId", cid},
        {"grid", grid}
    }, wxT("HandleTopSurface"));
}

void TopSurfaceOptimizerDialog::handle_bo_derive_bridge_tiers(const nlohmann::json &payload)
{
    const auto   specs   = parse_param_specs(payload.value("params", nlohmann::json::array()));
    const auto   obs     = parse_observations(payload.value("observations", nlohmann::json::array()), specs.size());
    const double s_span  = payload.value("shortSpan", 4.0);
    const double m_span  = payload.value("mediumSpan", 12.0);
    const double l_span  = payload.value("longSpan", 35.0);
    const int    req_id  = payload.value("requestId", 0);

    // Widen derivation bounds to the union of current bounds and ALL historical observed
    // values so tightening bounds for a later span (e.g. zooming onto 50 mm) never clips
    // out proven winners for earlier finalized spans (e.g. 5 / 15 / 30 mm).
    std::vector<BoParamSpec> derive_specs = specs;
    for (size_t d = 0; d < derive_specs.size(); ++d) {
        if (derive_specs[d].is_context || derive_specs[d].type == BoParamType::Categorical)
            continue;
        for (const BoObservation &o : obs) {
            if (d < o.x.size() && std::isfinite(o.x[d])) {
                derive_specs[d].min_val = std::min(derive_specs[d].min_val, o.x[d]);
                derive_specs[d].max_val = std::max(derive_specs[d].max_val, o.x[d]);
            }
        }
        // If step quantization would skip historically tested values (e.g. min=85 step=10
        // skipping 90/100), refine integer step to the GCD of step and observed offsets.
        if (derive_specs[d].step > 0.0 && derive_specs[d].type == BoParamType::Integer) {
            long long g = std::max(1LL, static_cast<long long>(std::llround(derive_specs[d].step)));
            const double base = derive_specs[d].min_val;
            for (const BoObservation &o : obs) {
                if (d < o.x.size() && std::isfinite(o.x[d])) {
                    const long long diff = std::llabs(static_cast<long long>(std::llround(o.x[d] - base)));
                    if (diff > 0)
                        g = std::gcd(g, diff);
                }
            }
            derive_specs[d].step = static_cast<double>(std::max(1LL, g));
        }
    }

    BayesianOptimizer bo(derive_specs);
    bo.fit(obs);

    if (!bo.is_fitted()) {
        call_web_handler({
            {"cmd", "notify"},
            {"message", "Score at least 2 multi-span bridge coupons before deriving length tiers."}
        }, wxT("HandleTopSurface"));
        return;
    }

    const auto x_short  = bo.optimize_for_context({ s_span }, 101);
    const auto x_medium = bo.optimize_for_context({ m_span }, 102);
    const auto x_long   = bo.optimize_for_context({ l_span }, 103);

    const BoPrediction p_short  = bo.predict(x_short);
    const BoPrediction p_medium = bo.predict(x_medium);
    const BoPrediction p_long   = bo.predict(x_long);

    // Derive continuous multi-knot span curve across the requested calibrated spans + midpoints.
    std::vector<double> curve_spans;
    if (payload.contains("curveSpans") && payload["curveSpans"].is_array()) {
        for (const auto &v : payload["curveSpans"]) {
            if (v.is_number()) {
                const double sp = v.get<double>();
                if (std::isfinite(sp) && sp > 0.0)
                    curve_spans.push_back(sp);
            }
        }
    }
    if (curve_spans.empty())
        curve_spans = { s_span, m_span, l_span };
    std::sort(curve_spans.begin(), curve_spans.end());
    curve_spans.erase(std::unique(curve_spans.begin(), curve_spans.end(),
                                  [](double a, double b) { return std::abs(a - b) < 1e-3; }),
                      curve_spans.end());

    nlohmann::json j_curve = nlohmann::json::array();
    for (size_t i = 0; i < curve_spans.size(); ++i) {
        const double sp = curve_spans[i];
        const auto x_k  = bo.optimize_for_context({ sp }, 200ULL + static_cast<uint64_t>(i) * 17ULL);
        const BoPrediction pk = bo.predict(x_k);
        j_curve.push_back({
            {"span", sp},
            {"x", x_k},
            {"values", vec_to_named_json(specs, x_k)},
            {"mean", pk.mean},
            {"std", pk.std}
        });
    }

    call_web_handler({
        {"cmd", "bo_bridge_tiers_result"},
        {"requestId", req_id},
        {"shortTier",  { {"span", s_span}, {"x", x_short},  {"values", vec_to_named_json(specs, x_short)},  {"mean", p_short.mean},  {"std", p_short.std}  }},
        {"mediumTier", { {"span", m_span}, {"x", x_medium}, {"values", vec_to_named_json(specs, x_medium)}, {"mean", p_medium.mean}, {"std", p_medium.std} }},
        {"longTier",   { {"span", l_span}, {"x", x_long},   {"values", vec_to_named_json(specs, x_long)},   {"mean", p_long.mean},   {"std", p_long.std}   }},
        {"curveKnots", j_curve}
    }, wxT("HandleTopSurface"));
}

void TopSurfaceOptimizerDialog::handle_bo_apply_winner(const nlohmann::json &payload)
{
    if (!payload.contains("overrides") || !payload["overrides"].is_array())
        return;

    struct OverrideItem {
        std::string key;
        double      num_val = 0.0;
        std::string str_val;
    };
    std::vector<OverrideItem> items;
    for (const auto &it : payload["overrides"]) {
        OverrideItem o;
        o.key     = it.value("key", "");
        o.num_val = it.value("numValue", 0.0);
        o.str_val = it.value("strValue", "");
        if (!o.key.empty())
            items.push_back(std::move(o));
    }
    if (items.empty())
        return;

    wxGetApp().CallAfter([this, items = std::move(items)]() {
        if (!wxGetApp().preset_bundle)
            return;

        static const std::unordered_set<std::string> filament_keys(
            Preset::filament_options().begin(), Preset::filament_options().end());

        DynamicPrintConfig &print_cfg    = wxGetApp().preset_bundle->prints.get_edited_preset().config;
        DynamicPrintConfig *filament_cfg = wxGetApp().preset_bundle->filaments.size() > 0
            ? &wxGetApp().preset_bundle->filaments.get_edited_preset().config
            : nullptr;

        size_t applied_print    = 0;
        size_t applied_filament = 0;

        for (const auto &o : items) {
            const std::string resolved = (o.key == "bridge_fan_speed") ? "overhang_fan_speed" : o.key;
            if (filament_cfg && filament_keys.count(resolved)) {
                if (apply_bo_value_to_config(*filament_cfg, resolved, o.num_val, o.str_val))
                    ++applied_filament;
            } else {
                if (apply_bo_value_to_config(print_cfg, resolved, o.num_val, o.str_val))
                    ++applied_print;
            }
        }

        if (applied_print > 0) {
            if (Tab *print_tab = wxGetApp().get_tab(Preset::TYPE_PRINT)) {
                print_tab->update_dirty();
                print_tab->reload_config();
                print_tab->update_changed_ui();
            }
        }
        if (applied_filament > 0) {
            if (Tab *fil_tab = wxGetApp().get_tab(Preset::TYPE_FILAMENT)) {
                fil_tab->update_dirty();
                fil_tab->reload_config();
                fil_tab->update_changed_ui();
            }
        }

        call_web_handler({
            {"cmd", "notify"},
            {"message", "Applied " + std::to_string(applied_print + applied_filament) + " winning parameter(s) to the active preset(s)!"}
        }, wxT("HandleTopSurface"));
    });
}

void TopSurfaceOptimizerDialog::handle_bo_apply_bridge_tiers(const nlohmann::json &payload)
{
    const double short_max  = std::clamp(payload.value("shortMaxLen", 5.0), 0.5, 100.0);
    const double medium_max = std::clamp(payload.value("mediumMaxLen", 20.0), short_max + 0.5, 300.0);

    const nlohmann::json s_vals      = payload.value("shortValues", nlohmann::json::object());
    const nlohmann::json m_vals      = payload.value("mediumValues", nlohmann::json::object());
    const nlohmann::json l_vals      = payload.value("longValues", nlohmann::json::object());
    const nlohmann::json curve_knots = payload.value("curveKnots", nlohmann::json::array());
    const bool           interpolate = payload.value("interpolate", !curve_knots.empty());

    std::string curve_json;
    if (curve_knots.is_array() && !curve_knots.empty()) {
        nlohmann::json compact = nlohmann::json::array();
        for (const auto &k : curve_knots) {
            if (!k.is_object() || !k.contains("span") || !k["span"].is_number())
                continue;
            const nlohmann::json vals = k.contains("values") && k["values"].is_object() ? k["values"] : k;
            nlohmann::json entry = { {"span", k["span"].get<double>()} };
            if (vals.contains("bridge_speed") && vals["bridge_speed"].is_number())
                entry["speed"] = vals["bridge_speed"].get<double>();
            if (vals.contains("bridge_flow") && vals["bridge_flow"].is_number())
                entry["flow"] = vals["bridge_flow"].get<double>();
            if (vals.contains("bridge_density") && vals["bridge_density"].is_number())
                entry["density"] = vals["bridge_density"].get<double>();
            if (vals.contains("bridge_fan_speed") && vals["bridge_fan_speed"].is_number())
                entry["fan"] = vals["bridge_fan_speed"].get<double>();
            else if (vals.contains("overhang_fan_speed") && vals["overhang_fan_speed"].is_number())
                entry["fan"] = vals["overhang_fan_speed"].get<double>();
            compact.push_back(std::move(entry));
        }
        if (!compact.empty())
            curve_json = compact.dump();
    }

    wxGetApp().CallAfter([this, short_max, medium_max, s_vals, m_vals, l_vals, curve_json, interpolate]() {
        Tab *print_tab = wxGetApp().get_tab(Preset::TYPE_PRINT);
        if (!print_tab || !wxGetApp().preset_bundle)
            return;

        DynamicPrintConfig &cfg = wxGetApp().preset_bundle->prints.get_edited_preset().config;
        apply_bo_value_to_config(cfg, "enable_length_tiered_bridges", 1.0);
        apply_bo_value_to_config(cfg, "bridge_tier_interpolate", interpolate ? 1.0 : 0.0);
        apply_bo_value_to_config(cfg, "bridge_length_curve", 0.0, curve_json);
        apply_bo_value_to_config(cfg, "bridge_tier_short_max_len", short_max);
        apply_bo_value_to_config(cfg, "bridge_tier_medium_max_len", medium_max);

        auto apply_tier = [&](const std::string &prefix, const nlohmann::json &vals) {
            if (!vals.is_object())
                return;
            if (vals.contains("bridge_speed") && vals["bridge_speed"].is_number())
                apply_bo_value_to_config(cfg, "bridge_" + prefix + "_speed", vals["bridge_speed"].get<double>());
            if (vals.contains("bridge_flow") && vals["bridge_flow"].is_number())
                apply_bo_value_to_config(cfg, "bridge_" + prefix + "_flow", vals["bridge_flow"].get<double>());
            if (vals.contains("bridge_density") && vals["bridge_density"].is_number())
                apply_bo_value_to_config(cfg, "bridge_" + prefix + "_density", vals["bridge_density"].get<double>());
            if (vals.contains("bridge_fan_speed") && vals["bridge_fan_speed"].is_number())
                apply_bo_value_to_config(cfg, "bridge_" + prefix + "_fan_speed", vals["bridge_fan_speed"].get<double>());
            else if (vals.contains("overhang_fan_speed") && vals["overhang_fan_speed"].is_number())
                apply_bo_value_to_config(cfg, "bridge_" + prefix + "_fan_speed", vals["overhang_fan_speed"].get<double>());
        };

        apply_tier("short", s_vals);
        apply_tier("medium", m_vals);
        apply_tier("long", l_vals);

        print_tab->update_dirty();
        print_tab->reload_config();
        print_tab->update_changed_ui();

        call_web_handler({
            {"cmd", "notify"},
            {"message", interpolate
                ? "Enabled Continuous Length-Interpolated Bridges and applied smooth GP span curve to active Process preset!"
                : "Enabled Length-Tiered Bridges and applied derived Short / Medium / Long tier profiles to active Process preset!"}
        }, wxT("HandleTopSurface"));
    });
}

void TopSurfaceOptimizerDialog::handle_bo_generate_plate(const nlohmann::json &payload)
{
    if (!m_plater)
        return;

    BoBatchPlateRequest req;
    const std::string stype = payload.value("specimenType", "flat_tile");
    if (stype == "multi_span_bridge")
        req.specimen_type = BoSpecimenType::MultiSpanBridgeCoupon;
    else if (stype == "clone_selected")
        req.specimen_type = BoSpecimenType::CloneSelectedModel;
    else
        req.specimen_type = BoSpecimenType::FlatTile;

    req.template_id   = payload.value("templateId", "top_surface");
    req.tile_size     = std::clamp(payload.value("tileSize", 24.0), 14.0, 50.0);
    req.tile_height   = std::clamp(payload.value("tileHeight", 2.0), 1.2, 6.0);
    req.bridge_width  = std::clamp(payload.value("bridgeWidth", 6.0), 3.0, 20.0);
    req.pillar_height = std::clamp(payload.value("pillarHeight", 6.0), 3.0, 20.0);
    req.new_project   = payload.value("clearPlate", true);

    if (payload.contains("bridgeSpans") && payload["bridgeSpans"].is_array() && !payload["bridgeSpans"].empty()) {
        req.bridge_spans.clear();
        for (const auto &sv : payload["bridgeSpans"]) {
            if (sv.is_number())
                req.bridge_spans.push_back(std::clamp(sv.get<double>(), 2.0, 120.0));
        }
    }

    if (payload.contains("specimens") && payload["specimens"].is_array()) {
        for (const auto &js : payload["specimens"]) {
            BoBatchSpecimen sp;
            sp.id    = js.value("id", static_cast<int>(req.specimens.size() + 1));
            sp.batch = js.value("batch", 1);
            sp.label = js.value("label", "");
            if (js.contains("overrides") && js["overrides"].is_array()) {
                for (const auto &ov : js["overrides"]) {
                    const std::string k = ov.value("key", "");
                    if (!k.empty())
                        sp.overrides.push_back({ k, { ov.value("numValue", 0.0), ov.value("strValue", "") } });
                }
            }
            req.specimens.push_back(std::move(sp));
        }
    }

    if (req.specimens.empty())
        return;

    Plater *plater = m_plater;
    wxGetApp().CallAfter([this, plater, req = std::move(req)]() {
        if (!plater)
            return;
        std::string err;
        const bool ok = plater->calib_bayesian_batch(req, &err);
        call_web_handler({
            {"cmd", "notify"},
            {"message", ok
                ? ("Placed " + std::to_string(req.specimens.size()) + " labeled calibration specimen(s) on the build plate. Slice and print!")
                : ("Could not place specimens: " + err)}
        }, wxT("HandleTopSurface"));
    });
}

void TopSurfaceOptimizerDialog::on_script_message(const nlohmann::json &payload)
{
    if (handle_common_script_command(payload, wxID_CANCEL))
        return;

    std::string cmd = payload.value("command", "");
    if (cmd.empty())
        cmd = payload.value("cmd", "");

    if (cmd == "ready") {
        m_web_ready = true;
        call_web_handler(build_init_payload(), wxT("HandleTopSurface"));
    } else if (cmd == "get_active_context") {
        sync_active_context();
    } else if (cmd == "save_value_set") {
        handle_save_value_set(payload);
    } else if (cmd == "delete_value_set") {
        handle_delete_value_set(payload);
    } else if (cmd == "save_session") {
        if (payload.contains("session"))
            save_session_to_disk(payload["session"]);
    } else if (cmd == "generate_plate") {
        handle_generate_plate(payload);
    } else if (cmd == "apply_settings") {
        handle_apply_settings(payload);
    } else if (cmd == "bo_init_doe") {
        handle_bo_init_doe(payload);
    } else if (cmd == "bo_fit_and_suggest") {
        handle_bo_fit_and_suggest(payload);
    } else if (cmd == "bo_predict_grid") {
        handle_bo_predict_grid(payload);
    } else if (cmd == "bo_derive_bridge_tiers") {
        handle_bo_derive_bridge_tiers(payload);
    } else if (cmd == "bo_apply_winner") {
        handle_bo_apply_winner(payload);
    } else if (cmd == "bo_apply_bridge_tiers") {
        handle_bo_apply_bridge_tiers(payload);
    } else if (cmd == "bo_generate_plate") {
        handle_bo_generate_plate(payload);
    } else if (cmd == "close") {
        wxGetApp().CallAfter([this]() {
            if (IsModal())
                EndModal(wxID_CANCEL);
            else
                Close();
        });
    }
}

}} // namespace Slic3r::GUI
