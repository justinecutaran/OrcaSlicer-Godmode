#include "StartSequenceStudioDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MainFrame.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Exception.hpp"
#include "libslic3r/PlaceholderParser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <limits>
#include <string>

#include <wx/gdicmn.h>
#include <wx/window.h>

namespace Slic3r { namespace GUI {

namespace {

std::string to_lower_copy(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

double first_float_or(const DynamicPrintConfig &cfg, const char *key, double fallback)
{
    const ConfigOption *opt = cfg.option(key);
    if (!opt)
        return fallback;
    if (const auto *f = dynamic_cast<const ConfigOptionFloat*>(opt))
        return f->value;
    if (const auto *i = dynamic_cast<const ConfigOptionInt*>(opt))
        return static_cast<double>(i->value);
    if (const auto *fs = dynamic_cast<const ConfigOptionFloats*>(opt))
        return fs->values.empty() ? fallback : fs->values.front();
    if (const auto *is = dynamic_cast<const ConfigOptionInts*>(opt))
        return is->values.empty() ? fallback : static_cast<double>(is->values.front());
    return fallback;
}

} // namespace

StartSequenceEvalResult evaluate_start_sequence_gcode(
    const std::string        &raw_gcode,
    const DynamicPrintConfig &config_snapshot)
{
    StartSequenceEvalResult res;
    if (raw_gcode.empty())
        return res;

    try {
        PlaceholderParser parser;
        parser.apply_config(config_snapshot);
        PlaceholderParser::ContextData ctx;

        // Populate common start-gcode runtime placeholders so Bambu A1 templates resolve cleanly.
        if (!parser.option("initial_extruder"))
            parser.set("initial_extruder", 0);
        if (!parser.option("initial_no_support_extruder"))
            parser.set("initial_no_support_extruder", 0);
        if (!parser.option("initial_tool"))
            parser.set("initial_tool", 0);
        if (!parser.option("total_layer_count"))
            parser.set("total_layer_count", 100);
        if (!parser.option("layer_num"))
            parser.set("layer_num", 0);
        if (!parser.option("bed_temperature_initial_layer_single")) {
            const double bed_t = first_float_or(config_snapshot, "textured_plate_temp_initial_layer",
                                 first_float_or(config_snapshot, "hot_plate_temp_initial_layer",
                                 first_float_or(config_snapshot, "bed_temperature_initial_layer", 65.0)));
            parser.set("bed_temperature_initial_layer_single", static_cast<int>(std::llround(bed_t)));
        }

        res.resolved_gcode = parser.process(raw_gcode, 0, nullptr, &ctx);
    } catch (const Slic3r::PlaceholderParserError &ex) {
        res.resolved_gcode = raw_gcode;
        res.error          = ex.what();
    } catch (const std::exception &ex) {
        res.resolved_gcode = raw_gcode;
        res.error          = ex.what();
    }
    return res;
}

StartSequencePrinterMeta extract_start_sequence_printer_meta(const DynamicPrintConfig &config_snapshot)
{
    StartSequencePrinterMeta meta;

    if (const auto *model_opt = config_snapshot.option<ConfigOptionString>("printer_model"))
        meta.model = model_opt->value;
    if (meta.model.empty()) {
        if (const auto *name_opt = config_snapshot.option<ConfigOptionString>("printer_settings_id"))
            meta.model = name_opt->value;
    }
    if (meta.model.empty())
        meta.model = "Bambu Lab A1";

    if (const auto *bed_opt = config_snapshot.option<ConfigOptionPoints>("printable_area")) {
        if (!bed_opt->values.empty()) {
            double min_x = std::numeric_limits<double>::max();
            double max_x = std::numeric_limits<double>::lowest();
            double min_y = std::numeric_limits<double>::max();
            double max_y = std::numeric_limits<double>::lowest();
            for (const Vec2d &pt : bed_opt->values) {
                min_x = std::min(min_x, pt.x());
                max_x = std::max(max_x, pt.x());
                min_y = std::min(min_y, pt.y());
                max_y = std::max(max_y, pt.y());
            }
            if (max_x > min_x && max_y > min_y) {
                meta.bed_x = max_x - min_x;
                meta.bed_y = max_y - min_y;
            }
        }
    }

    const double max_z = first_float_or(config_snapshot, "printable_height", 256.0);
    if (max_z > 10.0)
        meta.max_z = max_z;

    const std::string low = to_lower_copy(meta.model);
    meta.is_a1 = (low.find("a1") != std::string::npos);

    return meta;
}

StartSequenceStudioDialog::StartSequenceStudioDialog(
    wxWindow                       *parent,
    std::string                     initial_gcode,
    DynamicPrintConfig              config_snapshot,
    const StartSequencePrinterMeta &printer_meta)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Start Sequence Studio & 3D Simulator"))
    , m_edited_gcode(std::move(initial_gcode))
    , m_config_snapshot(std::move(config_snapshot))
    , m_printer_meta(printer_meta)
{
    create_webview("web/dialog/StartSequenceStudio/index.html",
                   _L("Start Sequence Studio & 3D Simulator"),
                   wxSize(1360, 860),
                   wxSize(1024, 680));
}

nlohmann::json StartSequenceStudioDialog::localized_strings() const
{
    return {
        {"studio_title", _u8L("Start Sequence Studio & 3D Simulator")},
        {"apply_btn", _u8L("Apply to Printer Profile")},
        {"cancel_btn", _u8L("Cancel")}
    };
}

nlohmann::json StartSequenceStudioDialog::build_init_payload() const
{
    const StartSequenceEvalResult eval = evaluate_start_sequence_gcode(m_edited_gcode, m_config_snapshot);
    const double nozzle_init = first_float_or(m_config_snapshot, "nozzle_temperature_initial_layer", 220.0);
    const double nozzle_other = first_float_or(m_config_snapshot, "nozzle_temperature", nozzle_init);
    const double bed_init = first_float_or(m_config_snapshot, "textured_plate_temp_initial_layer",
                            first_float_or(m_config_snapshot, "hot_plate_temp_initial_layer",
                            first_float_or(m_config_snapshot, "bed_temperature_initial_layer_single", 65.0)));
    const double chamber = first_float_or(m_config_snapshot, "chamber_temperature", 0.0);

    return {
        {"cmd", "init"},
        {"raw_gcode", m_edited_gcode},
        {"resolved_gcode", eval.resolved_gcode},
        {"placeholder_error", eval.error},
        {"printer", {
            {"model", m_printer_meta.model},
            {"bed_x", m_printer_meta.bed_x},
            {"bed_y", m_printer_meta.bed_y},
            {"max_z", m_printer_meta.max_z},
            {"is_a1", m_printer_meta.is_a1}
        }},
        {"temps", {
            {"nozzle_init", nozzle_init},
            {"nozzle_other", nozzle_other},
            {"bed_init", bed_init},
            {"chamber", chamber}
        }}
    };
}

void StartSequenceStudioDialog::on_script_message(const nlohmann::json &payload)
{
    if (handle_common_script_command(payload, wxID_CANCEL))
        return;

    const std::string cmd = payload.value("cmd", "");
    if (cmd == "ready") {
        call_web_handler(build_init_payload(), wxT("HandleStudio"));
    } else if (cmd == "evaluate_gcode") {
        const std::string raw = payload.value("raw_gcode", "");
        const StartSequenceEvalResult eval = evaluate_start_sequence_gcode(raw, m_config_snapshot);
        call_web_handler({
            {"cmd", "evaluated"},
            {"resolved_gcode", eval.resolved_gcode},
            {"error", eval.error}
        }, wxT("HandleStudio"));
    } else if (cmd == "apply_gcode") {
        m_edited_gcode = payload.value("raw_gcode", m_edited_gcode);
        // Never end a modal dialog synchronously on the WebView script-message callback stack.
        wxGetApp().CallAfter([this] {
            if (IsModal())
                EndModal(wxID_OK);
            else
                Close();
        });
    } else if (cmd == "close") {
        wxGetApp().CallAfter([this] {
            if (IsModal())
                EndModal(wxID_CANCEL);
            else
                Close();
        });
    }
}

}} // namespace Slic3r::GUI
