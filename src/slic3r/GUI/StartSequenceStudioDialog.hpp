#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <nlohmann/json.hpp>

#include <string>

class wxWindow;

namespace Slic3r { namespace GUI {

struct StartSequencePrinterMeta {
    std::string model;
    double      bed_x  = 256.0;
    double      bed_y  = 256.0;
    double      max_z  = 256.0;
    bool        is_a1  = false;
};

struct StartSequenceEvalResult {
    std::string resolved_gcode;
    std::string error;
};

// Pure helper: evaluates OrcaSlicer G-code placeholders/macros against a DynamicPrintConfig
// snapshot using Slic3r::PlaceholderParser::process(), catching PlaceholderParserError cleanly.
StartSequenceEvalResult evaluate_start_sequence_gcode(
    const std::string        &raw_gcode,
    const DynamicPrintConfig &config_snapshot);

// Helper: extracts printer metadata (model, bed dimensions, max print height, A1 detection)
// from an active printer DynamicPrintConfig.
StartSequencePrinterMeta extract_start_sequence_printer_meta(const DynamicPrintConfig &config_snapshot);

// Interactive GUI Start Sequence Editor + Full 3D Hardware-Aware Bambu Lab A1 Simulator + Safety Linter.
class StartSequenceStudioDialog : public WebViewHostDialog
{
public:
    StartSequenceStudioDialog(wxWindow                       *parent,
                              std::string                     initial_gcode,
                              DynamicPrintConfig              config_snapshot,
                              const StartSequencePrinterMeta &printer_meta);
    ~StartSequenceStudioDialog() override = default;

    const std::string &get_edited_gcode() const { return m_edited_gcode; }

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    nlohmann::json build_init_payload() const;

    std::string              m_edited_gcode;
    DynamicPrintConfig       m_config_snapshot;
    StartSequencePrinterMeta m_printer_meta;
};

}} // namespace Slic3r::GUI
