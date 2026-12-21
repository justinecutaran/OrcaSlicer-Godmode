#include "ShrinkageAudit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <regex>
#include <string>
#include <vector>

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>

namespace Slic3r {

namespace {

std::string to_lower_ascii(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim_copy(const std::string &s)
{
    size_t b = 0;
    while (b < s.size() && (std::isspace(static_cast<unsigned char>(s[b])) || s[b] == ';'))
        ++b;
    size_t e = s.size();
    while (e > b && (std::isspace(static_cast<unsigned char>(s[e - 1])) || s[e - 1] == ';'))
        --e;
    return s.substr(b, e - b);
}

bool is_plausible_scale_factor(double v)
{
    return std::isfinite(v) && v >= 0.80 && v <= 1.25;
}

bool is_plausible_skew_deg(double v)
{
    return std::isfinite(v) && v >= -15.0 && v <= 15.0;
}

bool try_parse_trailing_args(const std::string &entry, double &out_sx, double &out_sy, double &out_skew)
{
    // Match trailing 2 or 3 numeric arguments at the end of a command line: <sx> <sy> [<skew>][;]
    static const std::regex re3(
        R"((?:^|\s)([+-]?\d+(?:\.\d+)?)\s+([+-]?\d+(?:\.\d+)?)\s+([+-]?\d+(?:\.\d+)?)\s*;?\s*$)");
    static const std::regex re2(
        R"((?:^|\s)([+-]?\d+(?:\.\d+)?)\s+([+-]?\d+(?:\.\d+)?)\s*;?\s*$)");

    std::smatch m;
    if (std::regex_search(entry, m, re3)) {
        const double a = std::strtod(m[1].str().c_str(), nullptr);
        const double b = std::strtod(m[2].str().c_str(), nullptr);
        const double c = std::strtod(m[3].str().c_str(), nullptr);
        if (is_plausible_scale_factor(a) && is_plausible_scale_factor(b) && is_plausible_skew_deg(c)) {
            out_sx   = a;
            out_sy   = b;
            out_skew = c;
            return true;
        }
    }
    if (std::regex_search(entry, m, re2)) {
        const double a = std::strtod(m[1].str().c_str(), nullptr);
        const double b = std::strtod(m[2].str().c_str(), nullptr);
        if (is_plausible_scale_factor(a) && is_plausible_scale_factor(b)) {
            out_sx   = a;
            out_sy   = b;
            out_skew = 0.0;
            return true;
        }
    }
    return false;
}

bool try_parse_script_file_constants(const std::string &entry, double &out_sx, double &out_sy, double &out_skew)
{
    // Extract quoted or unquoted *.py path if present and inspect SCALE_X / SCALE_Y / SKEW constants if it exists locally.
    static const std::regex py_path_re(R"re((?:"([^"]+\.py)"|'([^']+\.py)'|([^\s;"]+\.py)))re", std::regex::icase);
    std::smatch pm;
    if (!std::regex_search(entry, pm, py_path_re))
        return false;

    const std::string py_file = pm[1].matched ? pm[1].str() : (pm[2].matched ? pm[2].str() : pm[3].str());
    try {
        const boost::filesystem::path p(py_file);
        if (!boost::filesystem::exists(p) || !boost::filesystem::is_regular_file(p))
            return false;
        boost::nowide::ifstream ifs(p.string());
        if (!ifs.is_open())
            return false;

        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        static const std::regex sx_re(R"(SCALE_X\s*=\s*([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex sy_re(R"(SCALE_Y\s*=\s*([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex sk_re(R"(SKEW(?:_DEG)?\s*=\s*([+-]?\d+(?:\.\d+)?))", std::regex::icase);

        std::smatch mx, my, mk;
        const bool has_x = std::regex_search(content, mx, sx_re);
        const bool has_y = std::regex_search(content, my, sy_re);
        if (!has_x && !has_y)
            return false;

        const double sx = has_x ? std::strtod(mx[1].str().c_str(), nullptr) : 1.0;
        const double sy = has_y ? std::strtod(my[1].str().c_str(), nullptr) : 1.0;
        const double sk = std::regex_search(content, mk, sk_re) ? std::strtod(mk[1].str().c_str(), nullptr) : 0.0;
        if (is_plausible_scale_factor(sx) && is_plausible_scale_factor(sy) && is_plausible_skew_deg(sk)) {
            out_sx   = sx;
            out_sy   = sy;
            out_skew = sk;
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool parse_single_legacy_xy_entry(const std::string &raw, LegacyXYPostProcessInfo &info)
{
    const std::string trimmed = trim_copy(raw);
    if (trimmed.empty())
        return false;

    const std::string low = to_lower_ascii(trimmed);
    const bool is_inline_studio =
        (low.find("python") != std::string::npos) &&
        (low.find("sys.argv[1]") != std::string::npos) &&
        (low.find("layer_change") != std::string::npos || low.find("change_layer") != std::string::npos);

    const bool is_scale_xy_script =
        (low.find("scale_xy") != std::string::npos) ||
        (low.find("xy_skew") != std::string::npos) ||
        (low.find("califlower") != std::string::npos);

    if (!is_inline_studio && !is_scale_xy_script)
        return false;

    double sx = 1.0, sy = 1.0, skew = 0.0;
    if (!try_parse_trailing_args(trimmed, sx, sy, skew)) {
        // Check flag form (--sx 1.002 --sy 1.001 --skew -0.1)
        static const std::regex flag_sx_re(R"(--sx[=\s]+([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex flag_sy_re(R"(--sy[=\s]+([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        static const std::regex flag_sk_re(R"(--skew[=\s]+([+-]?\d+(?:\.\d+)?))", std::regex::icase);
        std::smatch mx, my, mk;
        const bool fx = std::regex_search(trimmed, mx, flag_sx_re);
        const bool fy = std::regex_search(trimmed, my, flag_sy_re);
        const bool fk = std::regex_search(trimmed, mk, flag_sk_re);
        if (fx || fy || fk) {
            if (fx) sx = std::strtod(mx[1].str().c_str(), nullptr);
            if (fy) sy = std::strtod(my[1].str().c_str(), nullptr);
            if (fk) skew = std::strtod(mk[1].str().c_str(), nullptr);
        } else {
            try_parse_script_file_constants(trimmed, sx, sy, skew);
        }
    }

    if (!is_plausible_scale_factor(sx)) sx = 1.0;
    if (!is_plausible_scale_factor(sy)) sy = 1.0;
    if (!is_plausible_skew_deg(skew))   skew = 0.0;

    info.detected           = true;
    info.raw_entry          = raw;
    info.sx                 = sx;
    info.sy                 = sy;
    info.skew_deg           = skew;
    info.equiv_shrink_x_pct = 100.0 / sx;
    info.equiv_shrink_y_pct = 100.0 / sy;
    return true;
}

std::vector<std::string> split_post_process_commands(const std::string &script)
{
    std::vector<std::string> parts;
    std::string cur;
    bool in_single = false;
    bool in_double = false;
    for (size_t i = 0; i < script.size(); ++i) {
        const char ch = script[i];
        if (ch == '\'' && !in_double && (i == 0 || script[i - 1] != '\\')) {
            in_single = !in_single;
            cur.push_back(ch);
        } else if (ch == '"' && !in_single && (i == 0 || script[i - 1] != '\\')) {
            in_double = !in_double;
            cur.push_back(ch);
        } else if ((ch == ';' || ch == '\n') && !in_single && !in_double) {
            const std::string t = trim_copy(cur);
            if (!t.empty())
                parts.push_back(t);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    const std::string t = trim_copy(cur);
    if (!t.empty())
        parts.push_back(t);
    return parts;
}

} // namespace

LegacyXYPostProcessInfo detect_legacy_xy_post_process(const std::vector<std::string> &post_process_scripts)
{
    double combined_sx   = 1.0;
    double combined_sy   = 1.0;
    double combined_skew = 0.0;
    int    first_idx     = -1;
    std::string first_raw;

    for (size_t i = 0; i < post_process_scripts.size(); ++i) {
        for (const std::string &part : split_post_process_commands(post_process_scripts[i])) {
            LegacyXYPostProcessInfo sub;
            if (parse_single_legacy_xy_entry(part, sub)) {
                if (first_idx < 0) {
                    first_idx = static_cast<int>(i);
                    first_raw = part;
                }
                combined_sx   *= sub.sx;
                combined_sy   *= sub.sy;
                combined_skew += sub.skew_deg;
            }
        }
    }

    LegacyXYPostProcessInfo out;
    if (first_idx >= 0) {
        out.detected           = true;
        out.script_index       = first_idx;
        out.raw_entry          = first_raw;
        out.sx                 = combined_sx;
        out.sy                 = combined_sy;
        out.skew_deg           = combined_skew;
        out.equiv_shrink_x_pct = 100.0 / combined_sx;
        out.equiv_shrink_y_pct = 100.0 / combined_sy;
    }
    return out;
}

std::vector<std::string> remove_legacy_xy_post_process_entries(const std::vector<std::string> &post_process_scripts, int *removed_count)
{
    int removed = 0;
    std::vector<std::string> cleaned;
    cleaned.reserve(post_process_scripts.size());

    for (const std::string &script : post_process_scripts) {
        std::vector<std::string> kept_parts;
        for (const std::string &part : split_post_process_commands(script)) {
            LegacyXYPostProcessInfo sub;
            if (parse_single_legacy_xy_entry(part, sub))
                ++removed;
            else
                kept_parts.push_back(part);
        }

        if (!kept_parts.empty()) {
            std::string joined;
            for (size_t k = 0; k < kept_parts.size(); ++k) {
                if (k > 0)
                    joined += "; ";
                joined += kept_parts[k];
            }
            cleaned.push_back(std::move(joined));
        }
    }

    if (removed_count)
        *removed_count = removed;
    return cleaned;
}

} // namespace Slic3r
