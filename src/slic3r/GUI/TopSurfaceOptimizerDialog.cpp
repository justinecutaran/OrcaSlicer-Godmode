#include "TopSurfaceOptimizerDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

namespace {

boost::filesystem::path session_file_path()
{
    return boost::filesystem::path(Slic3r::data_dir()) / "top_surface_optimizer_session.json";
}

} // namespace

TopSurfaceOptimizerDialog::TopSurfaceOptimizerDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Top Surface Optimizer (Box-Behnken + Bayesian)"))
    , m_plater(plater)
{
    create_webview("dialog/TopSurfaceOptimizer/index.html",
                   _L("Top Surface Optimizer (Box-Behnken + Bayesian)"),
                   wxSize(1240, 820),
                   wxSize(960, 660));
}

nlohmann::json TopSurfaceOptimizerDialog::localized_strings() const
{
    return {
        {"title", _u8L("Top Surface Optimizer (Box-Behnken + Bayesian)")}
    };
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
    if (wxGetApp().preset_bundle) {
        const DynamicPrintConfig &printer_cfg = wxGetApp().preset_bundle->printers.get_edited_preset().config;
        if (const auto *opt = printer_cfg.opt<ConfigOptionFloats>("nozzle_diameter"); opt && !opt->values.empty() && opt->values.front() > 0.05)
            nozzle_d = opt->values.front();
    }

    return {
        {"cmd", "init"},
        {"darkMode", wxGetApp().dark_mode()},
        {"nozzleDiameter", nozzle_d},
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
        cfg.set_key_value("top_surface_line_width", new ConfigOptionFloatOrPercent(lw, false));

        if (auto *flow_opt = cfg.opt<ConfigOptionFloatsNullable>("top_solid_infill_flow_ratio")) {
            std::vector<double> vals(std::max<size_t>(1, flow_opt->size()), flow);
            cfg.set_key_value("top_solid_infill_flow_ratio", new ConfigOptionFloatsNullable(vals));
        } else {
            cfg.set_key_value("top_solid_infill_flow_ratio", new ConfigOptionFloatsNullable(1, flow));
        }

        if (auto *spd_opt = cfg.opt<ConfigOptionFloatsNullable>("top_surface_speed")) {
            std::vector<double> vals(std::max<size_t>(1, spd_opt->size()), speed);
            cfg.set_key_value("top_surface_speed", new ConfigOptionFloatsNullable(vals));
        } else {
            cfg.set_key_value("top_surface_speed", new ConfigOptionFloatsNullable(1, speed));
        }

        print_tab->update_dirty();
        print_tab->reload_config();
        print_tab->update_changed_ui();

        call_web_handler({
            {"cmd", "notify"},
            {"message", "Applied winning Top Surface settings to the active Process preset!"}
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
        call_web_handler(build_init_payload(), wxT("HandleTopSurface"));
    } else if (cmd == "save_session") {
        if (payload.contains("session"))
            save_session_to_disk(payload["session"]);
    } else if (cmd == "generate_plate") {
        handle_generate_plate(payload);
    } else if (cmd == "apply_settings") {
        handle_apply_settings(payload);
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
