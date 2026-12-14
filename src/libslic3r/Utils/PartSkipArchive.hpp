#pragma once

#include "libslic3r/miniz_extension.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>

namespace Slic3r::PartSkipArchive {

namespace detail {

inline std::string to_lower_ascii(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

inline bool ends_with_ci(const std::string &str, const std::string &suffix)
{
    if (suffix.size() > str.size())
        return false;
    const size_t off = str.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(str[off + i])) != std::tolower(static_cast<unsigned char>(suffix[i])))
            return false;
    }
    return true;
}

inline std::string basename_any_slash(const std::string &path)
{
    const size_t pos = path.find_last_of("/\\");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

inline std::string trim_whitespace(std::string s)
{
    const auto not_space = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
    return s;
}

inline uint64_t fnv1a_64(const std::string &s)
{
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : s) {
        hash ^= static_cast<uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

} // namespace detail

// Parses a 1-based plate index from Bambu gcode paths such as
// "/data/Metadata/plate_2.gcode", "plate_1.gcode", or "Metadata/plate_3.gcode.3mf".
// Returns -1 if no valid positive plate index is present.
inline int parse_plate_index_from_gcode_file(const std::string &gcode_file)
{
    if (gcode_file.empty())
        return -1;
    const std::string base = detail::to_lower_ascii(detail::basename_any_slash(gcode_file));
    const std::string prefix = "plate_";
    size_t pos = base.rfind(prefix);
    if (pos == std::string::npos)
        return -1;
    pos += prefix.size();
    if (pos >= base.size() || !std::isdigit(static_cast<unsigned char>(base[pos])))
        return -1;
    int value = 0;
    while (pos < base.size() && std::isdigit(static_cast<unsigned char>(base[pos]))) {
        const int digit = base[pos] - '0';
        if (value > 100000)
            return -1;
        value = value * 10 + digit;
        ++pos;
    }
    // Must end at string boundary or extension dot (e.g. "plate_2.gcode")
    if (pos < base.size() && base[pos] != '.')
        return -1;
    return value > 0 ? value : -1;
}

// Normalizes a project/subtask/filename into a lowercase stem without .gcode.3mf / .3mf / .gcode suffixes.
inline std::string normalize_job_stem(const std::string &name)
{
    std::string s = detail::trim_whitespace(detail::basename_any_slash(name));
    if (detail::ends_with_ci(s, ".gcode.3mf"))
        s.resize(s.size() - 10);
    else if (detail::ends_with_ci(s, ".3mf"))
        s.resize(s.size() - 4);
    else if (detail::ends_with_ci(s, ".gcode"))
        s.resize(s.size() - 6);
    return detail::to_lower_ascii(detail::trim_whitespace(s));
}

// Builds an ordered, deduplicated list of remote FTPS paths to probe on a Bambu Lab SD card
// (e.g. A1 / A1 Mini LAN mode over FTPS port 990).
inline std::vector<std::string> build_ftps_3mf_candidate_paths(const std::string &subtask_name,
                                                               const std::string &gcode_file)
{
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    auto push_unique = [&](std::string path) {
        if (path.empty())
            return;
        // Normalize backslashes and ensure single leading '/'
        std::replace(path.begin(), path.end(), '\\', '/');
        while (!path.empty() && path.front() == '/')
            path.erase(path.begin());
        if (path.empty())
            return;
        std::string full = "/" + path;
        if (seen.insert(full).second)
            out.push_back(std::move(full));
    };

    const std::string clean_gcode = detail::trim_whitespace(gcode_file);
    if (!clean_gcode.empty() && detail::ends_with_ci(clean_gcode, ".3mf")) {
        push_unique(clean_gcode);
        const std::string base = detail::basename_any_slash(clean_gcode);
        push_unique("cache/" + base);
        push_unique(base);
    }

    const std::string clean_subtask = detail::trim_whitespace(subtask_name);
    if (!clean_subtask.empty()) {
        const std::string base = detail::basename_any_slash(clean_subtask);
        if (detail::ends_with_ci(base, ".3mf")) {
            push_unique("cache/" + base);
            push_unique(base);
            push_unique("model/" + base);
        } else {
            push_unique("cache/" + base + ".gcode.3mf");
            push_unique(base + ".gcode.3mf");
            push_unique("cache/" + base + ".3mf");
            push_unique(base + ".3mf");
            push_unique("model/" + base + ".gcode.3mf");
            push_unique("model/" + base + ".3mf");
        }
    }

    return out;
}

// Percent-encodes path segments while preserving '/' separators for curl FTPS URLs.
inline std::string encode_ftps_url(const std::string &dev_ip, const std::string &remote_path, int port = 990)
{
    std::ostringstream oss;
    oss << "ftps://" << dev_ip << ":" << port;
    if (remote_path.empty() || remote_path.front() != '/')
        oss << '/';
    for (unsigned char c : remote_path) {
        const bool unreserved =
            (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
        if (unreserved) {
            oss << static_cast<char>(c);
        } else {
            oss << '%' << std::uppercase << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(c)
                << std::nouppercase << std::dec;
        }
    }
    return oss.str();
}

// Builds a filesystem-safe, collision-free temp subdirectory key for a print task.
// Safe even when dev_id is short or when LAN mode reports job_id == "0" across consecutive prints.
inline std::string sanitize_cache_key(const std::string &dev_id,
                                      const std::string &job_id,
                                      const std::string &subtask_name,
                                      const std::string &gcode_file,
                                      int                plate_idx)
{
    std::string prefix = dev_id.size() >= 3 ? dev_id.substr(0, 3) : (dev_id.empty() ? "dev" : dev_id);
    std::string suffix = dev_id.size() >= 3 ? dev_id.substr(dev_id.size() - 3) : prefix;
    auto sanitize = [](std::string s) {
        for (char &c : s) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-')
                c = '_';
        }
        return s;
    };
    const std::string sig = dev_id + "|" + job_id + "|" + subtask_name + "|" + gcode_file + "|" + std::to_string(plate_idx);
    std::ostringstream oss;
    oss << sanitize(prefix) << "_" << sanitize(suffix) << "_" << sanitize(job_id.empty() ? "0" : job_id)
        << "_p" << (plate_idx > 0 ? plate_idx : 1) << "_" << std::hex << std::setw(16) << std::setfill('0')
        << detail::fnv1a_64(sig);
    return oss.str();
}

// Extracts Metadata/pick_<plate>.png, Metadata/slice_info.config, and Metadata/model_settings.config
// from a .3mf / .gcode.3mf archive into <dest_dir_utf8>/Metadata/.
// If Metadata/pick_<requested_plate_idx>.png is missing and the archive contains exactly one
// Metadata/pick_<k>.png entry, automatically adopts k and writes it to *resolved_plate_idx.
inline bool extract_partskip_metadata_from_3mf(const std::string &archive_path_utf8,
                                               int                requested_plate_idx,
                                               const std::string &dest_dir_utf8,
                                               int               *resolved_plate_idx = nullptr)
{
    if (archive_path_utf8.empty() || dest_dir_utf8.empty())
        return false;

    const int plate_idx = requested_plate_idx > 0 ? requested_plate_idx : 1;

    mz_zip_archive zip{};
    if (!Slic3r::open_zip_reader(&zip, archive_path_utf8))
        return false;

    struct ZipGuard {
        mz_zip_archive *z;
        ~ZipGuard() { Slic3r::close_zip_reader(z); }
    } guard{&zip};

    const mz_uint num_files = mz_zip_reader_get_num_files(&zip);
    int slice_info_idx = -1;
    int model_settings_idx = -1;
    int exact_pick_idx = -1;
    std::vector<std::pair<int, int>> found_picks; // (plate_number, zip_index)

    const std::string exact_pick_name = "metadata/pick_" + std::to_string(plate_idx) + ".png";

    for (mz_uint i = 0; i < num_files; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_directory)
            continue;
        std::string entry = Slic3r::decode_archive_entry_path(&zip, stat);
        std::replace(entry.begin(), entry.end(), '\\', '/');
        while (!entry.empty() && entry.front() == '/')
            entry.erase(entry.begin());
        const std::string lower = detail::to_lower_ascii(entry);

        if (lower == "metadata/slice_info.config") {
            slice_info_idx = static_cast<int>(i);
        } else if (lower == "metadata/model_settings.config") {
            model_settings_idx = static_cast<int>(i);
        } else if (lower == exact_pick_name) {
            exact_pick_idx = static_cast<int>(i);
        } else if (lower.rfind("metadata/pick_", 0) == 0 && detail::ends_with_ci(lower, ".png")) {
            const std::string num_str = lower.substr(14, lower.size() - 18);
            if (!num_str.empty() && std::all_of(num_str.begin(), num_str.end(), [](unsigned char c) { return std::isdigit(c); })) {
                try {
                    const int k = std::stoi(num_str);
                    if (k > 0)
                        found_picks.emplace_back(k, static_cast<int>(i));
                } catch (...) {}
            }
        }
    }

    int chosen_plate = plate_idx;
    int chosen_pick_idx = exact_pick_idx;
    if (chosen_pick_idx < 0 && found_picks.size() == 1) {
        chosen_plate = found_picks[0].first;
        chosen_pick_idx = found_picks[0].second;
    }

    if (slice_info_idx < 0 || chosen_pick_idx < 0)
        return false;

    const boost::filesystem::path meta_dir = boost::filesystem::path(dest_dir_utf8) / "Metadata";
    boost::system::error_code ec;
    boost::filesystem::create_directories(meta_dir, ec);
    if (ec)
        return false;

    const boost::filesystem::path pick_dst  = meta_dir / ("pick_" + std::to_string(chosen_plate) + ".png");
    const boost::filesystem::path slice_dst = meta_dir / "slice_info.config";
    const boost::filesystem::path model_dst = meta_dir / "model_settings.config";

    if (!Slic3r::extract_zip_entry_to_file(&zip, static_cast<mz_uint>(chosen_pick_idx), pick_dst))
        return false;
    if (!Slic3r::extract_zip_entry_to_file(&zip, static_cast<mz_uint>(slice_info_idx), slice_dst))
        return false;

    if (model_settings_idx >= 0) {
        Slic3r::extract_zip_entry_to_file(&zip, static_cast<mz_uint>(model_settings_idx), model_dst);
    } else {
        // model_settings.config is not required by PartSkipDialog::InitDialogUI() but keeps
        // local-file-existence checks uniform with PrinterFileSystem.
        boost::nowide::ofstream stub(model_dst.string(), std::ios::binary | std::ios::trunc);
    }

    if (boost::filesystem::file_size(pick_dst, ec) == 0 || ec)
        return false;
    if (boost::filesystem::file_size(slice_dst, ec) == 0 || ec)
        return false;

    if (resolved_plate_idx)
        *resolved_plate_idx = chosen_plate;
    return true;
}

struct LocalSentJobEntry {
    std::string dev_id;
    std::string project_name;
    int         plate_idx{1};
    std::string local_3mf_path;
};

namespace detail {
inline std::mutex &sent_cache_mutex()
{
    static std::mutex m;
    return m;
}
inline std::unordered_map<std::string, LocalSentJobEntry> &sent_cache_map()
{
    static std::unordered_map<std::string, LocalSentJobEntry> map;
    return map;
}
} // namespace detail

inline void record_local_sent_3mf(const std::string &dev_id,
                                  const std::string &project_name,
                                  int                plate_idx,
                                  const std::string &local_3mf_path)
{
    if (dev_id.empty() || local_3mf_path.empty())
        return;
    std::lock_guard<std::mutex> lock(detail::sent_cache_mutex());
    detail::sent_cache_map()[dev_id] = LocalSentJobEntry{dev_id, project_name, plate_idx > 0 ? plate_idx : 1, local_3mf_path};
}

inline void clear_local_sent_3mf_cache()
{
    std::lock_guard<std::mutex> lock(detail::sent_cache_mutex());
    detail::sent_cache_map().clear();
}

// Finds a verified local .3mf archive matching the currently printing job on `dev_id`.
// Rejects mismatched project names so a different open project in Plater can never be
// mistaken for the job currently running on the printer.
inline std::string find_matching_local_3mf(const std::string &dev_id,
                                           const std::string &subtask_name,
                                           const std::string &gcode_file,
                                           const std::string &plater_project_name = {},
                                           const std::string &plater_3mf_path = {})
{
    const std::string wanted_stem = normalize_job_stem(!subtask_name.empty() ? subtask_name : gcode_file);

    auto file_exists = [](const std::string &p) -> bool {
        if (p.empty())
            return false;
        boost::system::error_code ec;
        return boost::filesystem::is_regular_file(boost::filesystem::path(p), ec) && !ec;
    };

    // 1. Check the exact .3mf most recently sent to this printer during this session.
    {
        std::lock_guard<std::mutex> lock(detail::sent_cache_mutex());
        auto it = detail::sent_cache_map().find(dev_id);
        if (it != detail::sent_cache_map().end() && file_exists(it->second.local_3mf_path)) {
            const std::string sent_stem = normalize_job_stem(it->second.project_name);
            if (wanted_stem.empty() || sent_stem.empty() || wanted_stem == sent_stem)
                return it->second.local_3mf_path;
        }
    }

    // 2. Check the active Plater's sliced .3mf only if its project name matches the printer's subtask.
    if (!wanted_stem.empty() && !plater_project_name.empty() && file_exists(plater_3mf_path)) {
        if (wanted_stem == normalize_job_stem(plater_project_name))
            return plater_3mf_path;
    }

    return {};
}

} // namespace Slic3r::PartSkipArchive
