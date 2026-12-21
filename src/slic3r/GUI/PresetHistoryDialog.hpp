#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include "libslic3r/Preset.hpp"
#include <atomic>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>

class wxWindow;

namespace Slic3r { namespace GUI {

class Plater;

// Visual Preset Diff, Auto-Snapshots & Per-Key Rollback Studio:
// Compares any Process, Filament, or Printer preset (including live unsaved edits)
// against its saved disk state, any past auto/manual snapshot, its parent system preset,
// or another preset, with 1-click per-key Revert, batch Revert, and undo-safe Full Rollback.
class PresetHistoryDialog : public WebViewHostDialog
{
public:
    PresetHistoryDialog(wxWindow *parent, Plater *plater);
    ~PresetHistoryDialog() override;

    static void open_studio(wxWindow *parent, Plater *plater);
    void        refresh_state();

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    Plater                            *m_plater { nullptr };
    Preset::Type                       m_active_type { Preset::TYPE_PRINT };
    std::string                        m_compare_mode { "snapshot" }; // "snapshot" | "parent" | "saved" | "preset"
    std::string                        m_selected_snapshot_id;
    std::string                        m_other_preset_name;
    std::shared_ptr<std::atomic<bool>> m_alive { std::make_shared<std::atomic<bool>>(true) };

    nlohmann::json build_state_payload(const std::string &banner = std::string());
    bool           resolve_reference_config(const PresetCollection &col,
                                            const DynamicPrintConfig *parent_cfg,
                                            DynamicPrintConfig &out_ref_cfg,
                                            std::string &out_ref_label);
    void           handle_create_checkpoint(const nlohmann::json &payload);
    void           handle_revert_keys(const nlohmann::json &payload);
    void           handle_full_rollback(const nlohmann::json &payload);
    void           handle_save_current_preset();
};

}} // namespace Slic3r::GUI
