#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include "libslic3r/GCode/MidPrintRecovery.hpp"

#include <atomic>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>

class wxWindow;

namespace Slic3r { namespace GUI {

class Plater;

// Native Mid-Print Recovery Studio: loads either the active sliced plate's G-code or any .gcode file,
// lets the user select a resume layer (or caliper-measured Z height) and intra-layer step, previews
// the collision-free bare-bed Z-homing point + reconstructed modal state, and exports a safe resume_L<N>.gcode.
class MidPrintRecoveryDialog : public WebViewHostDialog
{
public:
    MidPrintRecoveryDialog(wxWindow *parent, Plater *plater);
    ~MidPrintRecoveryDialog() override;

    static void open_studio(wxWindow *parent, Plater *plater);
    void        try_autoload_active_plate();

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    Plater                            *m_plater { nullptr };
    std::shared_ptr<std::atomic<bool>> m_alive { std::make_shared<std::atomic<bool>>(true) };
    std::string                        m_loaded_path;
    std::string                        m_loaded_gcode;
    RecoveryGCodeAnalysis              m_analysis;

    bool           load_gcode_file_internal(const std::string &path, std::string *err_out = nullptr);
    nlohmann::json build_analysis_payload() const;
    RecoveryOptions parse_options_from_json(const nlohmann::json &payload) const;

    void handle_load_active_plate();
    void handle_browse_gcode();
    void handle_snap_z(const nlohmann::json &payload);
    void handle_preview_recovery(const nlohmann::json &payload);
    void handle_export_recovery(const nlohmann::json &payload);
};

}} // namespace Slic3r::GUI
