#include "MidPrintRecoveryDialog.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "PartPlate.hpp"
#include "Plater.hpp"
#include "format.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>

#include <wx/filedlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Slic3r { namespace GUI {

namespace {

MidPrintRecoveryDialog *s_recovery_dlg = nullptr;

double round_to(double v, int digits)
{
    const double p = std::pow(10.0, digits);
    return std::round(v * p) / p;
}

} // namespace

void MidPrintRecoveryDialog::open_studio(wxWindow *parent, Plater *plater)
{
    if (!s_recovery_dlg) {
        s_recovery_dlg = new MidPrintRecoveryDialog(parent, plater);
        s_recovery_dlg->Bind(wxEVT_CLOSE_WINDOW, [](wxCloseEvent &evt) {
            if (evt.CanVeto() && s_recovery_dlg) {
                s_recovery_dlg->Hide();
                evt.Veto();
            } else {
                s_recovery_dlg = nullptr;
                evt.Skip();
            }
        });
    }
    s_recovery_dlg->Show();
    s_recovery_dlg->Raise();
    s_recovery_dlg->try_autoload_active_plate();
}

MidPrintRecoveryDialog::MidPrintRecoveryDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Mid-Print Recovery Generator (Resume From Layer / Z)"))
    , m_plater(plater)
{
    create_webview("web/dialog/MidPrintRecovery/index.html",
                   _L("Mid-Print Recovery Generator"),
                   wxSize(1360, 880),
                   wxSize(980, 660));
}

MidPrintRecoveryDialog::~MidPrintRecoveryDialog()
{
    if (m_alive)
        m_alive->store(false);
    if (s_recovery_dlg == this)
        s_recovery_dlg = nullptr;
}

nlohmann::json MidPrintRecoveryDialog::localized_strings() const
{
    return {
        {"title", _u8L("Mid-Print Recovery Generator")}
    };
}

bool MidPrintRecoveryDialog::load_gcode_file_internal(const std::string &path, std::string *err_out)
{
    try {
        if (path.empty() || !boost::filesystem::exists(path)) {
            if (err_out) *err_out = "G-code file does not exist: " + path;
            return false;
        }
        boost::nowide::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) {
            if (err_out) *err_out = "Failed to open G-code file: " + path;
            return false;
        }
        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        RecoveryGCodeAnalysis analysis = analyze_gcode_for_recovery(content);
        if (!analysis.valid) {
            if (err_out) *err_out = analysis.error;
            return false;
        }
        m_loaded_path  = path;
        m_loaded_gcode = std::move(content);
        m_analysis     = std::move(analysis);
        return true;
    } catch (const std::exception &ex) {
        if (err_out) *err_out = ex.what();
        return false;
    }
}

void MidPrintRecoveryDialog::try_autoload_active_plate()
{
    if (!m_loaded_gcode.empty() || !m_plater)
        return;
    PartPlate *plate = m_plater->get_partplate_list().get_curr_plate();
    if (!plate || !plate->is_slice_result_valid())
        return;
    const std::string tmp_gcode = plate->get_tmp_gcode_path();
    if (!tmp_gcode.empty() && boost::filesystem::exists(tmp_gcode)) {
        if (load_gcode_file_internal(tmp_gcode, nullptr))
            call_web_handler(build_analysis_payload(), wxT("HandleMidPrintRecovery"));
    }
}

nlohmann::json MidPrintRecoveryDialog::build_analysis_payload() const
{
    nlohmann::json layers_arr = nlohmann::json::array();
    for (const RecoveryLayerInfo &li : m_analysis.layers) {
        layers_arr.push_back({
            {"layer",    li.layer_num},
            {"z",        round_to(li.z_mm, 3)},
            {"steps",    li.extrude_step_count},
            {"firstX",   round_to(li.first_x, 3)},
            {"firstY",   round_to(li.first_y, 3)},
            {"hasBounds",li.has_bounds},
            {"minX",     round_to(li.cum_min_x, 2)},
            {"maxX",     round_to(li.cum_max_x, 2)},
            {"minY",     round_to(li.cum_min_y, 2)},
            {"maxY",     round_to(li.cum_max_y, 2)}
        });
    }

    const boost::filesystem::path p(m_loaded_path);
    return {
        {"cmd",             "analysis"},
        {"darkMode",        wxGetApp().dark_mode()},
        {"hasFile",         m_analysis.valid},
        {"fileName",        p.filename().string()},
        {"filePath",        m_loaded_path},
        {"detectedProfile", static_cast<int>(m_analysis.detected_profile)},
        {"bedWidth",        round_to(m_analysis.bed_width_mm, 1)},
        {"bedDepth",        round_to(m_analysis.bed_depth_mm, 1)},
        {"maxHeight",       round_to(m_analysis.printable_height_mm, 1)},
        {"printerModel",    m_analysis.printer_model},
        {"filamentType",    m_analysis.filament_type},
        {"layers",          std::move(layers_arr)}
    };
}

RecoveryOptions MidPrintRecoveryDialog::parse_options_from_json(const nlohmann::json &payload) const
{
    RecoveryOptions opts;
    opts.target_layer_num       = payload.value("layerNum", 1);
    opts.target_step_offset     = payload.value("stepOffset", 0);
    opts.profile                = static_cast<RecoveryFirmwareProfile>(std::clamp(payload.value("profile", 0), 0, 2));
    opts.z_mode                 = static_cast<RecoveryZMode>(std::clamp(payload.value("zMode", 0), 0, 1));
    opts.bed_width_mm           = m_analysis.bed_width_mm;
    opts.bed_depth_mm           = m_analysis.bed_depth_mm;
    opts.printable_height_mm    = m_analysis.printable_height_mm;
    opts.z_clearance_lift_mm    = std::clamp(payload.value("zClearance", 12.0), 5.0, 100.0);
    opts.z_micro_nudge_mm       = std::clamp(payload.value("zNudge", 0.0), -2.0, 2.0);
    opts.override_nozzle_temp_c = payload.value("overrideNozzleTemp", -1.0);
    opts.override_bed_temp_c    = payload.value("overrideBedTemp", -1.0);
    opts.override_fan_pwm       = payload.value("overrideFanPwm", -1);
    opts.include_prime_line     = payload.value("includePrime", true);
    return opts;
}

void MidPrintRecoveryDialog::handle_load_active_plate()
{
    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive]() {
        if (!alive || !alive->load() || !m_plater)
            return;
        PartPlate *plate = m_plater->get_partplate_list().get_curr_plate();
        if (!plate || !plate->is_slice_result_valid()) {
            call_web_handler({
                {"cmd", "error"},
                {"message", "Current plate is not sliced yet. Slice the plate in Preview first, or click Browse .gcode File."}
            }, wxT("HandleMidPrintRecovery"));
            return;
        }
        std::string err;
        if (!load_gcode_file_internal(plate->get_tmp_gcode_path(), &err)) {
            call_web_handler({ {"cmd", "error"}, {"message", err} }, wxT("HandleMidPrintRecovery"));
            return;
        }
        call_web_handler(build_analysis_payload(), wxT("HandleMidPrintRecovery"));
    });
}

void MidPrintRecoveryDialog::handle_browse_gcode()
{
    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive]() {
        if (!alive || !alive->load())
            return;
        wxFileDialog dlg(this, _L("Select Sliced G-code File to Recover"), wxEmptyString, wxEmptyString,
                         "G-code files (*.gcode;*.gco;*.g)|*.gcode;*.gco;*.g|All files (*.*)|*.*",
                         wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dlg.ShowModal() != wxID_OK)
            return;
        const std::string chosen = into_u8(dlg.GetPath());
        std::string err;
        if (!load_gcode_file_internal(chosen, &err)) {
            call_web_handler({ {"cmd", "error"}, {"message", err} }, wxT("HandleMidPrintRecovery"));
            return;
        }
        call_web_handler(build_analysis_payload(), wxT("HandleMidPrintRecovery"));
    });
}

void MidPrintRecoveryDialog::handle_snap_z(const nlohmann::json &payload)
{
    if (!m_analysis.valid)
        return;
    const double z_val = payload.value("caliperZ", 0.2);
    const int snapped  = snap_caliper_z_to_layer(m_analysis, z_val);
    call_web_handler({
        {"cmd", "snapped_layer"},
        {"layerNum", snapped}
    }, wxT("HandleMidPrintRecovery"));
}

void MidPrintRecoveryDialog::handle_preview_recovery(const nlohmann::json &payload)
{
    if (!m_analysis.valid || m_loaded_gcode.empty())
        return;

    const RecoveryOptions opts        = parse_options_from_json(payload);
    const RecoveryGenerationResult gr = generate_recovery_gcode(m_loaded_gcode, m_analysis, opts);
    if (!gr.ok) {
        call_web_handler({ {"cmd", "error"}, {"message", gr.error} }, wxT("HandleMidPrintRecovery"));
        return;
    }

    call_web_handler({
        {"cmd",             "preview"},
        {"preamble",        gr.preamble_preview},
        {"warnings",        gr.warnings},
        {"safeLiftZ",       round_to(gr.safe_lift_z_mm, 2)},
        {"bareHomeFound",   gr.bare_bed_home.found},
        {"bareHomeX",       round_to(gr.bare_bed_home.x_mm, 1)},
        {"bareHomeY",       round_to(gr.bare_bed_home.y_mm, 1)},
        {"bareHomeLabel",   gr.bare_bed_home.zone_label},
        {"state", {
            {"tool",       gr.state.active_tool},
            {"nozzleTemp", round_to(gr.state.nozzle_temp_c, 0)},
            {"bedTemp",    round_to(gr.state.bed_temp_c, 0)},
            {"fanPwm",     gr.state.part_fan_pwm},
            {"entryX",     round_to(gr.state.entry_x, 3)},
            {"entryY",     round_to(gr.state.entry_y, 3)},
            {"entryZ",     round_to(gr.state.entry_z, 3)},
            {"feedrate",   round_to(gr.state.feedrate_mm_min / 60.0, 1)},
            {"paCmd",      gr.state.pa_command},
            {"zOffsetCmd", gr.state.z_offset_command}
        }}
    }, wxT("HandleMidPrintRecovery"));
}

void MidPrintRecoveryDialog::handle_export_recovery(const nlohmann::json &payload)
{
    if (!m_analysis.valid || m_loaded_gcode.empty())
        return;

    const RecoveryOptions opts = parse_options_from_json(payload);
    const auto alive           = m_alive;

    wxGetApp().CallAfter([this, alive, opts]() {
        if (!alive || !alive->load())
            return;
        const RecoveryGenerationResult gr = generate_recovery_gcode(m_loaded_gcode, m_analysis, opts);
        if (!gr.ok) {
            call_web_handler({ {"cmd", "error"}, {"message", gr.error} }, wxT("HandleMidPrintRecovery"));
            return;
        }

        char def_name[128];
        if (opts.target_step_offset > 0)
            std::snprintf(def_name, sizeof(def_name), "resume_L%d_step%d.gcode", opts.target_layer_num, opts.target_step_offset);
        else
            std::snprintf(def_name, sizeof(def_name), "resume_L%d.gcode", opts.target_layer_num);

        const boost::filesystem::path src_p(m_loaded_path);
        const wxString def_dir = src_p.has_parent_path() ? from_u8(src_p.parent_path().string()) : wxString();

        wxFileDialog save_dlg(this, _L("Save Safe Mid-Print Recovery G-code"), def_dir, from_u8(def_name),
                              "G-code files (*.gcode)|*.gcode", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (save_dlg.ShowModal() != wxID_OK)
            return;

        const std::string out_path = into_u8(save_dlg.GetPath());
        boost::nowide::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            call_web_handler({ {"cmd", "error"}, {"message", "Could not write file: " + out_path} }, wxT("HandleMidPrintRecovery"));
            return;
        }
        ofs.write(gr.full_gcode.data(), static_cast<std::streamsize>(gr.full_gcode.size()));
        ofs.close();

        call_web_handler({
            {"cmd", "exported"},
            {"message", "Exported safe recovery G-code -> " + out_path}
        }, wxT("HandleMidPrintRecovery"));
    });
}

void MidPrintRecoveryDialog::on_script_message(const nlohmann::json &payload)
{
    if (handle_common_script_command(payload, wxID_CANCEL))
        return;

    std::string cmd = payload.value("command", "");
    if (cmd.empty())
        cmd = payload.value("cmd", "");

    if (cmd == "ready") {
        try_autoload_active_plate();
        call_web_handler(build_analysis_payload(), wxT("HandleMidPrintRecovery"));
    } else if (cmd == "load_active_plate") {
        handle_load_active_plate();
    } else if (cmd == "browse_gcode") {
        handle_browse_gcode();
    } else if (cmd == "snap_z") {
        handle_snap_z(payload);
    } else if (cmd == "preview_recovery") {
        handle_preview_recovery(payload);
    } else if (cmd == "export_recovery") {
        handle_export_recovery(payload);
    } else if (cmd == "close") {
        const auto alive = m_alive;
        wxGetApp().CallAfter([this, alive]() {
            if (!alive || !alive->load())
                return;
            Hide();
        });
    }
}

}} // namespace Slic3r::GUI
