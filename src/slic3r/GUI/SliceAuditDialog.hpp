#pragma once

#include "Widgets/WebViewHostDialog.hpp"
#include <atomic>
#include <memory>
#include <nlohmann/json.hpp>

class wxWindow;

namespace Slic3r { namespace GUI {

class Plater;

// 1-Click Effective Slice Audit & Stacked-Compensation Inspector popup:
// Displays effective combined X/Y/Z scale factors, XY skew, contour/hole/small-hole wall offsets,
// full Z-offset stack (Printer z_offset + parsed Start G-code G29.1 Z + Persistent Bed-Type profile + Plate Z-offset),
// active Plate & Per-Object overrides, and automatic conflict / double-stacking warnings.
class SliceAuditDialog : public WebViewHostDialog
{
public:
    SliceAuditDialog(wxWindow *parent, Plater *plater);
    ~SliceAuditDialog() override;

    static void open_inspector(wxWindow *parent, Plater *plater);
    void        refresh_audit();

protected:
    void           on_script_message(const nlohmann::json &payload) override;
    nlohmann::json localized_strings() const override;

private:
    Plater                            *m_plater { nullptr };
    std::shared_ptr<std::atomic<bool>> m_alive { std::make_shared<std::atomic<bool>>(true) };

    nlohmann::json build_audit_payload() const;
    void           handle_remove_legacy_post_process();
};

}} // namespace Slic3r::GUI
