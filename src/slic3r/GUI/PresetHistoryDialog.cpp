#include "PresetHistoryDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PresetHistory.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

namespace {

PresetHistoryDialog *s_preset_history_dlg = nullptr;

PresetCollection &collection_for_type(PresetBundle &pb, Preset::Type type)
{
    switch (type) {
    case Preset::TYPE_FILAMENT: return pb.filaments;
    case Preset::TYPE_PRINTER:  return pb.printers;
    default:                    return pb.prints;
    }
}

Preset::Type parse_type_slug(const std::string &slug)
{
    if (slug == "filament") return Preset::TYPE_FILAMENT;
    if (slug == "printer")  return Preset::TYPE_PRINTER;
    return Preset::TYPE_PRINT;
}

const DynamicPrintConfig *find_parent_config(const PresetCollection &col, const Preset &preset)
{
    const std::string &inh = preset.inherits();
    if (!inh.empty()) {
        if (const Preset *p = col.find_preset2(inh))
            return &p->config;
        if (const Preset *p = col.find_preset(inh, false))
            return &p->config;
    }
    return col.get_selected_preset_parent() ? &col.get_selected_preset_parent()->config : &col.default_preset_for(preset.config).config;
}

} // namespace

void PresetHistoryDialog::open_studio(wxWindow *parent, Plater *plater)
{
    if (!s_preset_history_dlg) {
        s_preset_history_dlg = new PresetHistoryDialog(parent, plater);
        s_preset_history_dlg->Bind(wxEVT_CLOSE_WINDOW, [](wxCloseEvent &evt) {
            if (evt.CanVeto() && s_preset_history_dlg) {
                s_preset_history_dlg->Hide();
                evt.Veto();
            } else {
                s_preset_history_dlg = nullptr;
                evt.Skip();
            }
        });
    }
    s_preset_history_dlg->Show();
    s_preset_history_dlg->Raise();
    s_preset_history_dlg->refresh_state();
}

PresetHistoryDialog::PresetHistoryDialog(wxWindow *parent, Plater *plater)
    : WebViewHostDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe),
                        wxID_ANY,
                        _L("Preset Diff, Auto-Snapshots & Per-Key Rollback"))
    , m_plater(plater)
{
    create_webview("web/dialog/PresetHistory/index.html",
                   _L("Preset Diff, Auto-Snapshots & Per-Key Rollback"),
                   wxSize(1280, 860),
                   wxSize(960, 640));
}

PresetHistoryDialog::~PresetHistoryDialog()
{
    if (m_alive)
        m_alive->store(false);
    if (s_preset_history_dlg == this)
        s_preset_history_dlg = nullptr;
}

nlohmann::json PresetHistoryDialog::localized_strings() const
{
    return {
        {"title", _u8L("Preset Diff, Auto-Snapshots & Per-Key Rollback")}
    };
}

void PresetHistoryDialog::refresh_state()
{
    call_web_handler(build_state_payload(), wxT("HandlePresetHistory"));
}

bool PresetHistoryDialog::resolve_reference_config(
    const PresetCollection   &col,
    const DynamicPrintConfig *parent_cfg,
    DynamicPrintConfig       &out_ref_cfg,
    std::string              &out_ref_label)
{
    const Preset &selected = col.get_selected_preset();
    const std::vector<PresetSnapshotMeta> snaps = list_preset_snapshots(m_active_type, selected.name);

    if (m_compare_mode == "saved") {
        out_ref_cfg   = selected.config;
        out_ref_label = selected.name + " (Saved on Disk)";
        return true;
    }
    if (m_compare_mode == "parent") {
        if (parent_cfg) {
            out_ref_cfg   = *parent_cfg;
            out_ref_label = selected.inherits().empty() ? "System Default" : ("Parent: " + selected.inherits());
            return true;
        }
    }
    if (m_compare_mode == "preset") {
        const Preset *other = !m_other_preset_name.empty() ? col.find_preset(m_other_preset_name, false) : nullptr;
        if (!other) {
            for (const Preset &p : col) {
                if (p.is_visible && p.name != selected.name) {
                    other = &p;
                    m_other_preset_name = p.name;
                    break;
                }
            }
        }
        if (other) {
            out_ref_cfg   = other->config;
            out_ref_label = "Preset: " + other->name;
            return true;
        }
    }

    // Default / "snapshot" mode: pick selected snapshot or newest prior snapshot if available, else parent
    if (!snaps.empty()) {
        const PresetSnapshotMeta *chosen = nullptr;
        for (const auto &s : snaps) {
            if (s.snapshot_id == m_selected_snapshot_id) {
                chosen = &s;
                break;
            }
        }
        if (!chosen) {
            chosen = (snaps.size() >= 2 && !col.current_is_dirty()) ? &snaps[1] : &snaps[0];
            m_selected_snapshot_id = chosen->snapshot_id;
        }
        if (load_preset_snapshot_config(chosen->preset_json_path, parent_cfg, out_ref_cfg)) {
            out_ref_label = "Snapshot " + chosen->timestamp_iso + " (" + chosen->note + ")";
            return true;
        }
    }

    if (parent_cfg) {
        out_ref_cfg   = *parent_cfg;
        out_ref_label = selected.inherits().empty() ? "System Default" : ("Parent: " + selected.inherits());
        return true;
    }
    out_ref_cfg   = selected.config;
    out_ref_label = selected.name;
    return true;
}

nlohmann::json PresetHistoryDialog::build_state_payload(const std::string &banner)
{
    PresetBundle *pb = wxGetApp().preset_bundle;
    if (!pb)
        return { {"cmd", "state"}, {"darkMode", wxGetApp().dark_mode()}, {"valid", false} };

    PresetCollection &col          = collection_for_type(*pb, m_active_type);
    const Preset     &selected     = col.get_selected_preset();
    const Preset     &edited       = col.get_edited_preset();
    const bool        is_dirty     = col.current_is_dirty();
    const DynamicPrintConfig *parent_cfg = find_parent_config(col, selected);

    const std::vector<PresetSnapshotMeta> snaps = list_preset_snapshots(m_active_type, selected.name);
    nlohmann::json snaps_j = nlohmann::json::array();
    for (const auto &s : snaps) {
        snaps_j.push_back({
            {"id",            s.snapshot_id},
            {"timestamp",     s.timestamp_iso},
            {"note",          s.note},
            {"inherits",      s.inherits},
            {"overrideCount", s.override_key_count}
        });
    }

    nlohmann::json presets_j = nlohmann::json::array();
    for (const Preset &p : col) {
        if (!p.is_visible && p.name != selected.name)
            continue;
        presets_j.push_back({
            {"name",   p.name},
            {"isUser", p.is_user()},
            {"parent", p.inherits()}
        });
    }

    DynamicPrintConfig ref_cfg;
    std::string        ref_label;
    resolve_reference_config(col, parent_cfg, ref_cfg, ref_label);

    const std::vector<PresetDiffEntry> diffs = compute_preset_config_diff(edited.config, ref_cfg, parent_cfg);
    nlohmann::json diffs_j = nlohmann::json::array();
    for (const auto &d : diffs) {
        diffs_j.push_back({
            {"key",              d.key},
            {"label",            d.label},
            {"category",         d.category},
            {"currentVal",       d.left_value},
            {"refVal",           d.right_value},
            {"parentVal",        d.parent_value},
            {"currentCustom",    d.left_differs_from_parent},
            {"refCustom",        d.right_differs_from_parent}
        });
    }

    return {
        {"cmd",                "state"},
        {"valid",              true},
        {"darkMode",           wxGetApp().dark_mode()},
        {"banner",             banner},
        {"activeType",         preset_type_history_slug(m_active_type)},
        {"selectedPreset",     selected.name},
        {"isUserPreset",       selected.is_user()},
        {"isDirty",            is_dirty},
        {"parentPreset",       selected.inherits()},
        {"compareMode",        m_compare_mode},
        {"selectedSnapshotId", m_selected_snapshot_id},
        {"otherPresetName",    m_other_preset_name},
        {"referenceLabel",     ref_label},
        {"snapshots",          snaps_j},
        {"presets",            presets_j},
        {"diffs",              diffs_j}
    };
}

void PresetHistoryDialog::handle_create_checkpoint(const nlohmann::json &payload)
{
    const std::string note = payload.value("note", std::string("Manual checkpoint"));
    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive, note]() {
        if (!alive || !alive->load())
            return;
        PresetBundle *pb = wxGetApp().preset_bundle;
        if (!pb)
            return;
        PresetCollection &col      = collection_for_type(*pb, m_active_type);
        const Preset     &selected = col.get_selected_preset();
        Preset            live_p   = col.get_edited_preset();
        live_p.name                = selected.name;
        live_p.type                = m_active_type;
        const DynamicPrintConfig *parent_cfg = find_parent_config(col, selected);
        std::string snap_id;
        const bool ok = record_live_preset_snapshot(live_p, parent_cfg, note.empty() ? "Manual checkpoint" : note, true, {}, &snap_id);
        if (ok)
            m_selected_snapshot_id = snap_id;
        call_web_handler(build_state_payload(ok ? ("Recorded snapshot checkpoint: " + snap_id) : "Failed to write snapshot checkpoint."), wxT("HandlePresetHistory"));
    });
}

void PresetHistoryDialog::handle_revert_keys(const nlohmann::json &payload)
{
    std::vector<std::string> keys;
    if (payload.contains("keys") && payload["keys"].is_array()) {
        for (const auto &k : payload["keys"])
            if (k.is_string())
                keys.push_back(k.get<std::string>());
    }
    if (keys.empty())
        return;

    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive, keys]() {
        if (!alive || !alive->load())
            return;
        PresetBundle *pb = wxGetApp().preset_bundle;
        if (!pb)
            return;
        PresetCollection &col = collection_for_type(*pb, m_active_type);
        const DynamicPrintConfig *parent_cfg = find_parent_config(col, col.get_selected_preset());
        DynamicPrintConfig ref_cfg;
        std::string        ref_label;
        resolve_reference_config(col, parent_cfg, ref_cfg, ref_label);

        const size_t n = revert_preset_keys(col.get_edited_preset().config, ref_cfg, keys);
        if (Tab *tab = wxGetApp().get_tab(m_active_type)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        call_web_handler(build_state_payload("Reverted " + std::to_string(n) + " key(s) to " + ref_label + ". Click 'Save Preset' to persist on disk."), wxT("HandlePresetHistory"));
    });
}

void PresetHistoryDialog::handle_full_rollback(const nlohmann::json &)
{
    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive]() {
        if (!alive || !alive->load())
            return;
        PresetBundle *pb = wxGetApp().preset_bundle;
        if (!pb)
            return;
        PresetCollection &col      = collection_for_type(*pb, m_active_type);
        const Preset     &selected = col.get_selected_preset();
        const DynamicPrintConfig *parent_cfg = find_parent_config(col, selected);

        // Save undo-safe pre-rollback backup snapshot first!
        Preset backup = col.get_edited_preset();
        backup.name   = selected.name;
        backup.type   = m_active_type;
        record_live_preset_snapshot(backup, parent_cfg, "Pre-rollback safety backup", true);

        DynamicPrintConfig ref_cfg;
        std::string        ref_label;
        resolve_reference_config(col, parent_cfg, ref_cfg, ref_label);

        const size_t n = rollback_preset_to_config(col.get_edited_preset().config, ref_cfg);
        if (Tab *tab = wxGetApp().get_tab(m_active_type)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        if (m_plater)
            m_plater->changed_objects({});

        call_web_handler(build_state_payload("Rolled back " + std::to_string(n) + " key(s) to " + ref_label + " (pre-rollback backup recorded). Click 'Save Preset' to persist."), wxT("HandlePresetHistory"));
    });
}

void PresetHistoryDialog::handle_save_current_preset()
{
    const auto alive = m_alive;
    wxGetApp().CallAfter([this, alive]() {
        if (!alive || !alive->load())
            return;
        PresetBundle *pb = wxGetApp().preset_bundle;
        if (!pb)
            return;
        PresetCollection &col      = collection_for_type(*pb, m_active_type);
        const Preset     &selected = col.get_selected_preset();
        if (!selected.is_user()) {
            if (Tab *tab = wxGetApp().get_tab(m_active_type))
                tab->save_preset();
            call_web_handler(build_state_payload("Opened Save Preset dialog for system preset."), wxT("HandlePresetHistory"));
            return;
        }
        pb->save_changes_for_preset(selected.name, m_active_type, {}, false);
        if (Tab *tab = wxGetApp().get_tab(m_active_type)) {
            tab->load_current_preset();
            tab->update_dirty();
        }
        call_web_handler(build_state_payload("Saved User preset '" + selected.name + "' and recorded auto-snapshot."), wxT("HandlePresetHistory"));
    });
}

void PresetHistoryDialog::on_script_message(const nlohmann::json &payload)
{
    const std::string action = payload.value("action", "");
    if (action == "ready" || action == "refresh") {
        refresh_state();
    } else if (action == "select_state") {
        if (payload.contains("type") && payload["type"].is_string()) {
            m_active_type = parse_type_slug(payload["type"].get<std::string>());
            m_selected_snapshot_id.clear();
            m_other_preset_name.clear();
        }
        if (payload.contains("presetName") && payload["presetName"].is_string()) {
            const std::string target_name = payload["presetName"].get<std::string>();
            if (Tab *tab = wxGetApp().get_tab(m_active_type))
                tab->select_preset(target_name);
            m_selected_snapshot_id.clear();
        }
        if (payload.contains("compareMode") && payload["compareMode"].is_string())
            m_compare_mode = payload["compareMode"].get<std::string>();
        if (payload.contains("snapshotId") && payload["snapshotId"].is_string())
            m_selected_snapshot_id = payload["snapshotId"].get<std::string>();
        if (payload.contains("otherPresetName") && payload["otherPresetName"].is_string())
            m_other_preset_name = payload["otherPresetName"].get<std::string>();
        refresh_state();
    } else if (action == "create_checkpoint") {
        handle_create_checkpoint(payload);
    } else if (action == "revert_keys") {
        handle_revert_keys(payload);
    } else if (action == "full_rollback") {
        handle_full_rollback(payload);
    } else if (action == "save_preset") {
        handle_save_current_preset();
    } else if (action == "close") {
        Hide();
    }
}

}} // namespace Slic3r::GUI
