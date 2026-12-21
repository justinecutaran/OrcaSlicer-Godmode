#include "PresetHistory.hpp"

#include "Config.hpp"
#include "FileParserError.hpp"
#include "Utils.hpp"

#include <algorithm>
#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>

namespace fs = boost::filesystem;

namespace Slic3r {

namespace {

bool is_internal_preset_meta_key(const std::string &key)
{
    return key == "compatible_printers" ||
           key == "compatible_prints" ||
           key == "inherits" ||
           key == "print_settings_id" ||
           key == "filament_settings_id" ||
           key == "printer_settings_id" ||
           key == "sla_print_settings_id" ||
           key == "sla_material_settings_id";
}

std::string bare_preset_name(const std::string &canonical_name)
{
    const auto pos = canonical_name.find_last_of('/');
    return pos == std::string::npos ? canonical_name : canonical_name.substr(pos + 1);
}

std::string read_whole_file_utf8(const fs::path &p)
{
    boost::nowide::ifstream ifs(p.string(), std::ios::in | std::ios::binary);
    if (!ifs.is_open())
        return {};
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

bool write_whole_file_utf8(const fs::path &p, const std::string &content)
{
    boost::system::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    boost::nowide::ofstream ofs(p.string(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

int count_json_override_keys(const std::string &json_str)
{
    try {
        const auto j = nlohmann::json::parse(json_str, nullptr, false);
        if (!j.is_object())
            return 0;
        int count = 0;
        for (auto it = j.begin(); it != j.end(); ++it) {
            const std::string &k = it.key();
            if (k == "name" || k == "from" || k == "version" || k == "is_custom_defined" || is_internal_preset_meta_key(k))
                continue;
            ++count;
        }
        return count;
    } catch (...) {
        return 0;
    }
}

void make_timestamp_tokens(std::string &out_id, std::string &out_iso)
{
    using namespace std::chrono;
    const auto now     = system_clock::now();
    const auto ms_part = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    const std::time_t tt = system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    char id_buf[40];
    std::snprintf(id_buf, sizeof(id_buf), "%04d%02d%02d_%02d%02d%02d_%03d",
        tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
        tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, static_cast<int>(ms_part));
    out_id = id_buf;

    char iso_buf[32];
    std::snprintf(iso_buf, sizeof(iso_buf), "%04d-%02d-%02d %02d:%02d:%02d",
        tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
        tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    out_iso = iso_buf;
}

} // namespace

std::string preset_type_history_slug(Preset::Type type)
{
    switch (type) {
    case Preset::TYPE_PRINT:        return "process";
    case Preset::TYPE_FILAMENT:     return "filament";
    case Preset::TYPE_PRINTER:      return "printer";
    case Preset::TYPE_SLA_PRINT:    return "sla_print";
    case Preset::TYPE_SLA_MATERIAL: return "sla_material";
    default:                        return "other";
    }
}

std::string sanitize_preset_history_dirname(const std::string &preset_name)
{
    const std::string bare = bare_preset_name(preset_name);
    std::string out;
    out.reserve(bare.size());
    for (unsigned char c : bare) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == ' ' || c == '@') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
        out.pop_back();
    if (out.empty())
        out = "unnamed_preset";
    return out;
}

std::string preset_history_directory(Preset::Type type, const std::string &preset_name, const std::string &root_dir)
{
    const std::string base = root_dir.empty() ? data_dir() : root_dir;
    if (base.empty())
        return {};
    fs::path dir = fs::path(base) / "preset_history" / preset_type_history_slug(type) / sanitize_preset_history_dirname(preset_name);
    return dir.string();
}

std::vector<PresetSnapshotMeta> list_preset_snapshots(
    Preset::Type       type,
    const std::string &preset_name,
    const std::string &root_dir)
{
    std::vector<PresetSnapshotMeta> out;
    const std::string dir_str = preset_history_directory(type, preset_name, root_dir);
    if (dir_str.empty())
        return out;

    boost::system::error_code ec;
    const fs::path dir(dir_str);
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
        return out;

    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const std::string fname = p.filename().string();
        if (fname.size() <= 10 || fname.substr(fname.size() - 10) != ".meta.json")
            continue;
        const std::string raw = read_whole_file_utf8(p);
        if (raw.empty())
            continue;
        const auto j = nlohmann::json::parse(raw, nullptr, false);
        if (!j.is_object())
            continue;

        PresetSnapshotMeta meta;
        meta.snapshot_id        = j.value("snapshot_id", fname.substr(0, fname.size() - 10));
        meta.timestamp_iso      = j.value("timestamp_iso", meta.snapshot_id);
        meta.preset_name        = j.value("preset_name", preset_name);
        meta.preset_type        = j.value("preset_type", preset_type_history_slug(type));
        meta.inherits           = j.value("inherits", std::string());
        meta.note               = j.value("note", std::string("Auto-snapshot"));
        meta.override_key_count = j.value("override_key_count", 0);
        const fs::path preset_p = dir / (meta.snapshot_id + ".preset.json");
        if (!fs::exists(preset_p, ec))
            continue;
        meta.preset_json_path = preset_p.string();
        out.push_back(std::move(meta));
    }

    std::sort(out.begin(), out.end(), [](const PresetSnapshotMeta &a, const PresetSnapshotMeta &b) {
        return a.snapshot_id > b.snapshot_id;
    });
    return out;
}

bool record_preset_snapshot_from_json(
    Preset::Type       type,
    const std::string &preset_name,
    const std::string &inherits_name,
    const std::string &preset_json_content,
    const std::string &note,
    bool               force,
    const std::string &root_dir,
    std::string       *out_id)
{
    if (preset_name.empty() || preset_json_content.empty())
        return false;
    const std::string dir_str = preset_history_directory(type, preset_name, root_dir);
    if (dir_str.empty())
        return false;

    std::vector<PresetSnapshotMeta> existing = list_preset_snapshots(type, preset_name, root_dir);
    if (!force && !existing.empty()) {
        const std::string prev_json = read_whole_file_utf8(fs::path(existing.front().preset_json_path));
        if (prev_json == preset_json_content) {
            if (out_id)
                *out_id = existing.front().snapshot_id;
            return true;
        }
    }

    std::string snap_id, ts_iso;
    make_timestamp_tokens(snap_id, ts_iso);
    const fs::path dir(dir_str);
    boost::system::error_code ec;
    int suffix = 1;
    std::string base_id = snap_id;
    while (fs::exists(dir / (snap_id + ".meta.json"), ec)) {
        snap_id = base_id + "_" + std::to_string(suffix++);
    }

    const fs::path preset_path = dir / (snap_id + ".preset.json");
    const fs::path meta_path   = dir / (snap_id + ".meta.json");
    if (!write_whole_file_utf8(preset_path, preset_json_content))
        return false;

    nlohmann::json meta_j = {
        {"snapshot_id",        snap_id},
        {"timestamp_iso",      ts_iso},
        {"preset_name",        bare_preset_name(preset_name)},
        {"preset_type",        preset_type_history_slug(type)},
        {"inherits",           inherits_name},
        {"note",               note},
        {"override_key_count", count_json_override_keys(preset_json_content)}
    };
    if (!write_whole_file_utf8(meta_path, meta_j.dump(2)))
        return false;

    // Prune oldest snapshots beyond kMaxPresetSnapshotsPerPreset
    if (existing.size() + 1 > kMaxPresetSnapshotsPerPreset) {
        for (size_t i = kMaxPresetSnapshotsPerPreset - 1; i < existing.size(); ++i) {
            fs::remove(fs::path(existing[i].preset_json_path), ec);
            fs::remove(dir / (existing[i].snapshot_id + ".meta.json"), ec);
        }
    }

    if (out_id)
        *out_id = snap_id;
    return true;
}

bool record_live_preset_snapshot(
    const Preset             &preset,
    const DynamicPrintConfig *parent_cfg,
    const std::string        &note,
    bool                      force,
    const std::string        &root_dir,
    std::string              *out_id)
{
    DynamicPrintConfig temp_cfg;
    const DynamicPrintConfig *to_save = &preset.config;
    if (parent_cfg) {
        const std::vector<std::string> dirty = preset.config.diff(*parent_cfg);
        for (const std::string &opt_key : dirty) {
            if (const ConfigOption *opt = preset.config.option(opt_key))
                temp_cfg.set_key_value(opt_key, opt->clone());
        }
        if (const ConfigOption *inh = preset.config.option("inherits"))
            temp_cfg.set_key_value("inherits", inh->clone());
        to_save = &temp_cfg;
    }

    std::ostringstream json;
    to_save->save_to_json(json, bare_preset_name(preset.name), "User", preset.version.to_string());
    return record_preset_snapshot_from_json(
        preset.type, preset.name, preset.inherits(), json.str(), note, force, root_dir, out_id);
}

bool load_preset_snapshot_config(
    const std::string        &preset_json_path,
    const DynamicPrintConfig *parent_cfg,
    DynamicPrintConfig       &out_cfg)
{
    boost::system::error_code ec;
    if (preset_json_path.empty() || !fs::exists(fs::path(preset_json_path), ec))
        return false;

    DynamicPrintConfig delta;
    std::map<std::string, std::string> key_values;
    std::string reason;
    try {
        delta.load_from_json(preset_json_path, ForwardCompatibilitySubstitutionRule::EnableSilent, key_values, reason);
    } catch (...) {
        return false;
    }

    if (parent_cfg) {
        out_cfg = *parent_cfg;
        out_cfg.apply(std::move(delta));
    } else {
        out_cfg = std::move(delta);
    }
    return true;
}

std::vector<PresetDiffEntry> compute_preset_config_diff(
    const DynamicPrintConfig &left_cfg,
    const DynamicPrintConfig &right_cfg,
    const DynamicPrintConfig *parent_cfg)
{
    std::vector<PresetDiffEntry> entries;
    const std::vector<std::string> raw_diff = left_cfg.diff(right_cfg);
    entries.reserve(raw_diff.size());

    for (const std::string &key : raw_diff) {
        if (is_internal_preset_meta_key(key))
            continue;
        const ConfigOption *l_opt = left_cfg.option(key);
        const ConfigOption *r_opt = right_cfg.option(key);
        if (!l_opt && !r_opt)
            continue;

        PresetDiffEntry e;
        e.key         = key;
        e.left_value  = l_opt ? l_opt->serialize() : std::string("(unset)");
        e.right_value = r_opt ? r_opt->serialize() : std::string("(unset)");
        if (e.left_value == e.right_value)
            continue;

        if (const ConfigOptionDef *def = print_config_def.get(key)) {
            e.label    = !def->full_label.empty() ? def->full_label : (!def->label.empty() ? def->label : key);
            e.category = def->category.empty() ? "General" : def->category;
        } else {
            e.label    = key;
            e.category = "Custom";
        }

        if (parent_cfg) {
            if (const ConfigOption *p_opt = parent_cfg->option(key)) {
                e.parent_value              = p_opt->serialize();
                e.left_differs_from_parent  = l_opt && (*l_opt != *p_opt);
                e.right_differs_from_parent = r_opt && (*r_opt != *p_opt);
            }
        }
        entries.push_back(std::move(e));
    }

    std::sort(entries.begin(), entries.end(), [](const PresetDiffEntry &a, const PresetDiffEntry &b) {
        if (a.category != b.category)
            return a.category < b.category;
        return a.label < b.label;
    });
    return entries;
}

size_t revert_preset_keys(
    DynamicPrintConfig             &target_cfg,
    const DynamicPrintConfig       &source_cfg,
    const std::vector<std::string> &keys)
{
    size_t reverted = 0;
    for (const std::string &key : keys) {
        if (is_internal_preset_meta_key(key))
            continue;
        if (const ConfigOption *src_opt = source_cfg.option(key)) {
            target_cfg.set_key_value(key, src_opt->clone());
            ++reverted;
        } else if (target_cfg.has(key)) {
            target_cfg.erase(key);
            ++reverted;
        }
    }
    return reverted;
}

size_t rollback_preset_to_config(
    DynamicPrintConfig       &target_cfg,
    const DynamicPrintConfig &source_cfg)
{
    const std::vector<std::string> diff_keys = target_cfg.diff(source_cfg);
    return revert_preset_keys(target_cfg, source_cfg, diff_keys);
}

} // namespace Slic3r
