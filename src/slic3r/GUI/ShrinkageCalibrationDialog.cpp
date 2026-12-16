#include "ShrinkageCalibrationDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace Slic3r { namespace GUI {

namespace {

boost::filesystem::path session_file_path()
{
    return boost::filesystem::path(Slic3r::data_dir()) / "shrinkage_calibration_session.json";
}

double round_to(double v, int digits)
{
    const double p = std::pow(10.0, digits);
    return std::round(v * p) / p;
}

double clamp_shrink_pct(double v)
{
    if (!std::isfinite(v))
        return 100.0;
    return std::clamp(round_to(v, 3), 50.0, 150.0);
}

double read_filament_pct(const DynamicPrintConfig &cfg, const char *key, double fallback = 100.0)
{
    if (const auto *opt = cfg.opt<ConfigOptionPercents>(key); opt && !opt->values.empty() && std::isfinite(opt->values.front()))
        return opt->values.front();
    return fallback;
}

double read_printer_pct(const DynamicPrintConfig &cfg, const char *key, double fallback = 100.0)
{
    if (const auto *opt = cfg.opt<ConfigOptionPercent>(key); opt && std::isfinite(opt->value))
        return opt->value;
    return fallback;
}

} // namespace

ShrinkageCalibrationDialog::ShrinkageCalibrationDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Dimensional Shrinkage Calibration Studio"))
    , m_plater(plater)
{
    create_webview("web/dialog/ShrinkageCalibration/index.html",
                   _L("Dimensional Shrinkage Calibration Studio"),
                   wxSize(1380, 900),
                   wxSize(1020, 700));
}

nlohmann::json ShrinkageCalibrationDialog::localized_strings() const
{
    return {
        {"title", _u8L("Dimensional Shrinkage Calibration Studio")}
    };
}

nlohmann::json ShrinkageCalibrationDialog::load_saved_session() const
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
        BOOST_LOG_TRIVIAL(warning) << "ShrinkageCalibrationDialog: could not read saved session: " << ex.what();
        return nullptr;
    }
}

void ShrinkageCalibrationDialog::save_session_to_disk(const nlohmann::json &session) const
{
    try {
        const boost::filesystem::path path = session_file_path();
        boost::filesystem::create_directories(path.parent_path());
        boost::nowide::ofstream ofs(path.string(), std::ios::binary | std::ios::trunc);
        if (ofs.is_open())
            ofs << session.dump(2);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning) << "ShrinkageCalibrationDialog: could not save session: " << ex.what();
    }
}

nlohmann::json ShrinkageCalibrationDialog::build_preset_snapshot() const
{
    std::string filament_name = "Active Filament";
    std::string printer_name  = "Active Printer";
    std::string process_name  = "Active Process";

    double std_xy = 100.0, std_x = 100.0, std_y = 100.0, std_z = 100.0;
    double ann_x = 100.0, ann_y = 100.0, ann_z = 100.0;
    double prn_x = 100.0, prn_y = 100.0;
    double contour_comp = 0.0, hole_comp = 0.0;
    double bed_cx = 128.0, bed_cy = 128.0;
    bool   use_annealed = false;

    if (PresetBundle *pb = wxGetApp().preset_bundle) {
        if (pb->filaments.size() > 0) {
            const Preset &fp = pb->filaments.get_edited_preset();
            filament_name = fp.name;
            std_xy = read_filament_pct(fp.config, "filament_shrink");
            std_x  = read_filament_pct(fp.config, "filament_shrinkage_compensation_x");
            std_y  = read_filament_pct(fp.config, "filament_shrinkage_compensation_y");
            std_z  = read_filament_pct(fp.config, "filament_shrinkage_compensation_z");
            ann_x  = read_filament_pct(fp.config, "filament_annealed_shrinkage_compensation_x");
            ann_y  = read_filament_pct(fp.config, "filament_annealed_shrinkage_compensation_y");
            ann_z  = read_filament_pct(fp.config, "filament_annealed_shrinkage_compensation_z");
        }
        {
            const Preset &pp = pb->printers.get_edited_preset();
            printer_name = pp.name;
            prn_x = read_printer_pct(pp.config, "printer_shrinkage_compensation_x");
            prn_y = read_printer_pct(pp.config, "printer_shrinkage_compensation_y");
            if (const auto *bed_opt = pp.config.opt<ConfigOptionPoints>("printable_area"); bed_opt && !bed_opt->values.empty()) {
                double min_x = bed_opt->values.front().x(), max_x = min_x;
                double min_y = bed_opt->values.front().y(), max_y = min_y;
                for (const Vec2d &pt : bed_opt->values) {
                    min_x = std::min(min_x, pt.x()); max_x = std::max(max_x, pt.x());
                    min_y = std::min(min_y, pt.y()); max_y = std::max(max_y, pt.y());
                }
                bed_cx = round_to(0.5 * (min_x + max_x), 1);
                bed_cy = round_to(0.5 * (min_y + max_y), 1);
            }
        }
        {
            const Preset &prp = pb->prints.get_edited_preset();
            process_name = prp.name;
            if (const auto *opt = prp.config.opt<ConfigOptionFloat>("xy_contour_compensation"))
                contour_comp = opt->value;
            if (const auto *opt = prp.config.opt<ConfigOptionFloat>("xy_hole_compensation"))
                hole_comp = opt->value;
        }
        if (const auto *opt = pb->prints.get_edited_preset().config.opt<ConfigOptionBool>("use_annealed_shrinkage"))
            use_annealed = opt->value;
    }

    // Combined effective standard X/Y shrinkage (matching Print::update_shrinkage_compensation)
    const double eff_std_x = round_to((std_xy * std_x) / 100.0, 4);
    const double eff_std_y = round_to((std_xy * std_y) / 100.0, 4);

    return {
        {"filamentName", filament_name},
        {"printerName",  printer_name},
        {"processName",  process_name},
        {"stdX", eff_std_x},
        {"stdY", eff_std_y},
        {"stdZ", round_to(std_z, 4)},
        {"annX", round_to(ann_x, 4)},
        {"annY", round_to(ann_y, 4)},
        {"annZ", round_to(ann_z, 4)},
        {"printerX", round_to(prn_x, 4)},
        {"printerY", round_to(prn_y, 4)},
        {"contourComp", round_to(contour_comp, 4)},
        {"holeComp",    round_to(hole_comp, 4)},
        {"bedCenterX",  bed_cx},
        {"bedCenterY",  bed_cy},
        {"useAnnealed", use_annealed}
    };
}

nlohmann::json ShrinkageCalibrationDialog::build_init_payload() const
{
    return {
        {"cmd", "init"},
        {"darkMode", wxGetApp().dark_mode()},
        {"presets", build_preset_snapshot()},
        {"session", load_saved_session()}
    };
}

void ShrinkageCalibrationDialog::handle_generate_plate(const nlohmann::json &payload)
{
    if (!m_plater)
        return;

    const double scale_pct    = std::clamp(payload.value("scalePct", 100.0), 50.0, 200.0);
    const bool   include_z    = payload.value("includeZTowers", true);
    const bool   add_brim     = payload.value("addTowerBrim", true);
    const bool   reset_to_100 = payload.value("resetShrinkage", false);
    const bool   clear_plate  = payload.value("clearPlate", true);

    Plater *plater = m_plater;
    wxGetApp().CallAfter([this, plater, scale_pct, include_z, add_brim, reset_to_100, clear_plate]() {
        if (!plater)
            return;
        std::string err;
        const bool ok = plater->calib_shrinkage_plate(scale_pct, include_z, add_brim, reset_to_100, clear_plate, &err);
        call_web_handler({
            {"cmd", "plate_result"},
            {"ok", ok},
            {"presets", build_preset_snapshot()},
            {"message", ok
                ? (include_z
                    ? "Placed CaliFlower + 100mm & 50mm Z-Towers on build plate. Slice and print!"
                    : "Placed CaliFlower on build plate. Slice and print!")
                : ("Could not generate calibration plate: " + err)}
        }, wxT("HandleShrinkageCalib"));
    });
}

void ShrinkageCalibrationDialog::handle_apply_filament_shrinkage(const nlohmann::json &payload, bool annealed)
{
    PresetBundle *pb = wxGetApp().preset_bundle;
    if (!pb || pb->filaments.size() == 0)
        return;

    const double sx = clamp_shrink_pct(payload.value("x", 100.0));
    const double sy = clamp_shrink_pct(payload.value("y", 100.0));
    const double sz = clamp_shrink_pct(payload.value("z", 100.0));

    wxGetApp().CallAfter([this, annealed, sx, sy, sz]() {
        PresetBundle *bundle = wxGetApp().preset_bundle;
        if (!bundle || bundle->filaments.size() == 0)
            return;
        DynamicPrintConfig &cfg = bundle->filaments.get_edited_preset().config;
        if (annealed) {
            cfg.set_key_value("filament_annealed_shrinkage_compensation_x", new ConfigOptionPercents{ sx });
            cfg.set_key_value("filament_annealed_shrinkage_compensation_y", new ConfigOptionPercents{ sy });
            cfg.set_key_value("filament_annealed_shrinkage_compensation_z", new ConfigOptionPercents{ sz });
        } else {
            // Keep isotropic Shrinkage (XY) at 100% so X and Y carry the exact per-axis values without double scaling.
            cfg.set_key_value("filament_shrink", new ConfigOptionPercents{ 100.0 });
            cfg.set_key_value("filament_shrinkage_compensation_x", new ConfigOptionPercents{ sx });
            cfg.set_key_value("filament_shrinkage_compensation_y", new ConfigOptionPercents{ sy });
            cfg.set_key_value("filament_shrinkage_compensation_z", new ConfigOptionPercents{ sz });
        }
        if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_FILAMENT)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        char msg[192];
        std::snprintf(msg, sizeof(msg),
            annealed
                ? "Applied Annealed Filament Shrinkage -> X %.3f%%, Y %.3f%%, Z %.3f%%. Remember to save your Filament preset!"
                : "Applied Standard Filament Shrinkage -> X %.3f%%, Y %.3f%%, Z %.3f%% (Shrinkage XY reset to 100%%). Remember to save your Filament preset!",
            sx, sy, sz);
        call_web_handler({
            {"cmd", "notify"},
            {"presets", build_preset_snapshot()},
            {"message", std::string(msg)}
        }, wxT("HandleShrinkageCalib"));
    });
}

void ShrinkageCalibrationDialog::handle_apply_printer_shrinkage(const nlohmann::json &payload)
{
    if (!wxGetApp().preset_bundle)
        return;

    const double px = clamp_shrink_pct(payload.value("x", 100.0));
    const double py = clamp_shrink_pct(payload.value("y", 100.0));

    wxGetApp().CallAfter([this, px, py]() {
        PresetBundle *bundle = wxGetApp().preset_bundle;
        if (!bundle)
            return;
        DynamicPrintConfig &cfg = bundle->printers.get_edited_preset().config;
        cfg.set_key_value("printer_shrinkage_compensation_x", new ConfigOptionPercent(px));
        cfg.set_key_value("printer_shrinkage_compensation_y", new ConfigOptionPercent(py));
        if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_PRINTER)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        char msg[160];
        std::snprintf(msg, sizeof(msg),
            "Applied Printer Mechanical Shrinkage -> X %.3f%%, Y %.3f%%. Remember to save your Printer preset!",
            px, py);
        call_web_handler({
            {"cmd", "notify"},
            {"presets", build_preset_snapshot()},
            {"message", std::string(msg)}
        }, wxT("HandleShrinkageCalib"));
    });
}

void ShrinkageCalibrationDialog::handle_apply_wall_compensation(const nlohmann::json &payload)
{
    if (!wxGetApp().preset_bundle)
        return;

    const double contour = std::clamp(round_to(payload.value("contour", 0.0), 3), -2.0, 2.0);
    const double hole    = std::clamp(round_to(payload.value("hole", 0.0), 3), -2.0, 2.0);

    wxGetApp().CallAfter([this, contour, hole]() {
        PresetBundle *bundle = wxGetApp().preset_bundle;
        if (!bundle)
            return;
        DynamicPrintConfig &cfg = bundle->prints.get_edited_preset().config;
        cfg.set_key_value("xy_contour_compensation", new ConfigOptionFloat(contour));
        cfg.set_key_value("xy_hole_compensation", new ConfigOptionFloat(hole));
        if (Tab *tab = wxGetApp().get_tab(Preset::TYPE_PRINT)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        char msg[160];
        std::snprintf(msg, sizeof(msg),
            "Applied Process Wall Compensation -> Contour %+.3f mm, Hole %+.3f mm.",
            contour, hole);
        call_web_handler({
            {"cmd", "notify"},
            {"presets", build_preset_snapshot()},
            {"message", std::string(msg)}
        }, wxT("HandleShrinkageCalib"));
    });
}

void ShrinkageCalibrationDialog::on_script_message(const nlohmann::json &payload)
{
    if (handle_common_script_command(payload, wxID_CANCEL))
        return;

    std::string cmd = payload.value("command", "");
    if (cmd.empty())
        cmd = payload.value("cmd", "");

    if (cmd == "ready") {
        call_web_handler(build_init_payload(), wxT("HandleShrinkageCalib"));
    } else if (cmd == "refresh_presets") {
        call_web_handler({
            {"cmd", "presets"},
            {"presets", build_preset_snapshot()}
        }, wxT("HandleShrinkageCalib"));
    } else if (cmd == "save_session") {
        if (payload.contains("session"))
            save_session_to_disk(payload["session"]);
    } else if (cmd == "generate_plate") {
        handle_generate_plate(payload);
    } else if (cmd == "apply_standard_shrinkage") {
        handle_apply_filament_shrinkage(payload, false);
    } else if (cmd == "apply_annealed_shrinkage") {
        handle_apply_filament_shrinkage(payload, true);
    } else if (cmd == "apply_printer_shrinkage") {
        handle_apply_printer_shrinkage(payload);
    } else if (cmd == "apply_wall_compensation") {
        handle_apply_wall_compensation(payload);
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
