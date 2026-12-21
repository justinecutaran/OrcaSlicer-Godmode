#include "MidPrintRecovery.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string_view>

namespace Slic3r {

namespace {

std::vector<std::string_view> split_lines_view(const std::string &text)
{
    std::vector<std::string_view> lines;
    lines.reserve(text.size() / 28 + 16);
    size_t start = 0;
    const size_t n = text.size();
    for (size_t i = 0; i < n; ++i) {
        if (text[i] == '\n') {
            size_t len = i - start;
            if (len > 0 && text[start + len - 1] == '\r')
                --len;
            lines.emplace_back(text.data() + start, len);
            start = i + 1;
        }
    }
    if (start < n) {
        size_t len = n - start;
        if (len > 0 && text[start + len - 1] == '\r')
            --len;
        lines.emplace_back(text.data() + start, len);
    }
    return lines;
}

std::string_view trim_sv(std::string_view sv)
{
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t'))
        sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r'))
        sv.remove_suffix(1);
    return sv;
}

bool starts_with_sv(std::string_view sv, std::string_view prefix)
{
    return sv.size() >= prefix.size() && sv.substr(0, prefix.size()) == prefix;
}

bool parse_word_param(std::string_view code, char letter, double &out_val)
{
    const size_t n = code.size();
    size_t i = 0;
    // Skip command token
    while (i < n && code[i] != ' ' && code[i] != '\t')
        ++i;
    while (i < n) {
        while (i < n && (code[i] == ' ' || code[i] == '\t'))
            ++i;
        if (i >= n || code[i] == ';')
            break;
        if (code[i] == letter && i + 1 < n) {
            char buf[64];
            size_t k = 0;
            size_t j = i + 1;
            while (j < n && code[j] != ' ' && code[j] != '\t' && code[j] != ';' && k + 1 < sizeof(buf))
                buf[k++] = code[j++];
            buf[k] = '\0';
            char *endp = nullptr;
            const double v = std::strtod(buf, &endp);
            if (endp != buf && std::isfinite(v)) {
                out_val = v;
                return true;
            }
        }
        while (i < n && code[i] != ' ' && code[i] != '\t')
            ++i;
    }
    return false;
}

bool is_move_cmd(std::string_view code, int &g_num)
{
    if (code.size() < 2 || code[0] != 'G')
        return false;
    if (starts_with_sv(code, "G0 ") || starts_with_sv(code, "G0\t") || starts_with_sv(code, "G00 ")) { g_num = 0; return true; }
    if (starts_with_sv(code, "G1 ") || starts_with_sv(code, "G1\t") || starts_with_sv(code, "G01 ")) { g_num = 1; return true; }
    if (starts_with_sv(code, "G2 ") || starts_with_sv(code, "G2\t")) { g_num = 2; return true; }
    if (starts_with_sv(code, "G3 ") || starts_with_sv(code, "G3\t")) { g_num = 3; return true; }
    return false;
}

void parse_printable_area_bounds(std::string_view val, double &out_w, double &out_d)
{
    // Format: "0x0,256x0,256x256,0x256"
    double max_x = 0.0, max_y = 0.0;
    size_t pos = 0;
    while (pos < val.size()) {
        const size_t comma = val.find(',', pos);
        const std::string_view tok = trim_sv(comma == std::string_view::npos ? val.substr(pos) : val.substr(pos, comma - pos));
        const size_t x_sep = tok.find('x');
        if (x_sep != std::string_view::npos) {
            std::string sx(tok.substr(0, x_sep));
            std::string sy(tok.substr(x_sep + 1));
            const double px = std::strtod(sx.c_str(), nullptr);
            const double py = std::strtod(sy.c_str(), nullptr);
            if (std::isfinite(px)) max_x = std::max(max_x, px);
            if (std::isfinite(py)) max_y = std::max(max_y, py);
        }
        if (comma == std::string_view::npos)
            break;
        pos = comma + 1;
    }
    if (max_x >= 50.0) out_w = max_x;
    if (max_y >= 50.0) out_d = max_y;
}

} // namespace

RecoveryGCodeAnalysis analyze_gcode_for_recovery(const std::string &gcode_text)
{
    RecoveryGCodeAnalysis res;
    if (gcode_text.empty()) {
        res.error = "G-code is empty.";
        return res;
    }

    const std::vector<std::string_view> lines = split_lines_view(gcode_text);
    res.total_lines = lines.size();

    bool in_layers   = false;
    bool abs_xyz     = true;
    bool rel_e       = true;
    double cur_x     = 0.0, cur_y = 0.0, cur_z = 0.0, cur_e = 0.0;
    bool has_cum_bb  = false;
    double cum_min_x = 1e9, cum_max_x = -1e9, cum_min_y = 1e9, cum_max_y = -1e9;
    int current_layer_idx = -1; // index into res.layers
    bool saw_bbl_marker = false;
    bool saw_klipper    = false;

    auto start_new_layer = [&](size_t line_idx, double z_hint) {
        in_layers = true;
        RecoveryLayerInfo li;
        li.layer_num          = static_cast<int>(res.layers.size()) + 1;
        li.z_mm               = z_hint > 0.0 ? z_hint : cur_z;
        li.line_index_start   = line_idx;
        li.first_extrude_line = line_idx;
        res.layers.push_back(li);
        current_layer_idx = static_cast<int>(res.layers.size()) - 1;
    };

    for (size_t idx = 0; idx < lines.size(); ++idx) {
        const std::string_view raw = trim_sv(lines[idx]);
        if (raw.empty())
            continue;

        if (raw.front() == ';') {
            if (starts_with_sv(raw, "; CHANGE_LAYER") || starts_with_sv(raw, ";LAYER_CHANGE")) {
                start_new_layer(idx, cur_z);
                continue;
            }
            if (in_layers && (starts_with_sv(raw, "; Z_HEIGHT:") || starts_with_sv(raw, ";Z:"))) {
                const size_t colon = raw.find(':');
                if (colon != std::string_view::npos && current_layer_idx >= 0) {
                    std::string zs(trim_sv(raw.substr(colon + 1)));
                    const double zv = std::strtod(zs.c_str(), nullptr);
                    if (zv > 0.0 && std::isfinite(zv))
                        res.layers[current_layer_idx].z_mm = zv;
                }
                continue;
            }
            if (in_layers && (starts_with_sv(raw, "; EXECUTABLE_BLOCK_END") ||
                              starts_with_sv(raw, "; filament end gcode") ||
                              starts_with_sv(raw, "; machine_end_gcode"))) {
                in_layers = false;
                continue;
            }
            // Config metadata extraction
            if (starts_with_sv(raw, "; gcode_flavor =")) {
                const std::string v(trim_sv(raw.substr(16)));
                if (v.find("klipper") != std::string::npos) saw_klipper = true;
                else if (v.find("marlin") != std::string::npos && !saw_bbl_marker)
                    res.detected_profile = RecoveryFirmwareProfile::Marlin;
            } else if (starts_with_sv(raw, "; printer_model =")) {
                res.printer_model = std::string(trim_sv(raw.substr(17)));
                if (res.printer_model.find("Bambu") != std::string::npos || res.printer_model.find("A1") != std::string::npos)
                    saw_bbl_marker = true;
            } else if (starts_with_sv(raw, "; printable_area =")) {
                parse_printable_area_bounds(raw.substr(18), res.bed_width_mm, res.bed_depth_mm);
            } else if (starts_with_sv(raw, "; printable_height =")) {
                std::string hs(trim_sv(raw.substr(20)));
                const double hv = std::strtod(hs.c_str(), nullptr);
                if (hv >= 50.0 && std::isfinite(hv)) res.printable_height_mm = hv;
            } else if (starts_with_sv(raw, "; filament_type =")) {
                std::string ft(trim_sv(raw.substr(17)));
                const size_t semi = ft.find(';');
                if (semi != std::string::npos) ft.resize(semi);
                if (!ft.empty()) res.filament_type = ft;
            }
            continue;
        }

        const size_t semi = raw.find(';');
        const std::string_view code = trim_sv(semi == std::string_view::npos ? raw : raw.substr(0, semi));
        if (code.empty())
            continue;

        if (starts_with_sv(code, "M1002 ") || starts_with_sv(code, "G29.1 ") || starts_with_sv(code, "G392 "))
            saw_bbl_marker = true;
        if (starts_with_sv(code, "SET_PRESSURE_ADVANCE") || starts_with_sv(code, "BED_MESH_PROFILE"))
            saw_klipper = true;

        if (code == "G90") { abs_xyz = true; continue; }
        if (code == "G91") { abs_xyz = false; continue; }
        if (code == "M83") { rel_e = true; continue; }
        if (code == "M82") { rel_e = false; continue; }
        if (starts_with_sv(code, "G92 ")) {
            double v = 0.0;
            if (parse_word_param(code, 'E', v)) cur_e = v;
            if (parse_word_param(code, 'Z', v)) cur_z = v;
            continue;
        }

        int g_num = -1;
        if (is_move_cmd(code, g_num)) {
            double nx = cur_x, ny = cur_y, nz = cur_z;
            double vx = 0.0, vy = 0.0, vz = 0.0, ve = 0.0;
            const bool has_x = parse_word_param(code, 'X', vx);
            const bool has_y = parse_word_param(code, 'Y', vy);
            const bool has_z = parse_word_param(code, 'Z', vz);
            const bool has_e = parse_word_param(code, 'E', ve);

            if (has_x) nx = abs_xyz ? vx : (cur_x + vx);
            if (has_y) ny = abs_xyz ? vy : (cur_y + vy);
            if (has_z) nz = abs_xyz ? vz : (cur_z + vz);
            const double de = has_e ? (rel_e ? ve : (ve - cur_e)) : 0.0;
            if (has_e) cur_e = rel_e ? 0.0 : ve;

            if (in_layers && g_num >= 1 && de > 1e-5 && (has_x || has_y) &&
                nx >= 0.5 && nx <= res.bed_width_mm + 2.0 && ny >= 0.5 && ny <= res.bed_depth_mm + 2.0) {
                RecoveryLayerInfo &li = res.layers[current_layer_idx];
                if (li.extrude_step_count == 0) {
                    li.first_extrude_line = idx;
                    li.first_x            = cur_x;
                    li.first_y            = cur_y;
                    if (nz > 0.0)
                        li.z_mm = nz;
                }
                ++li.extrude_step_count;

                has_cum_bb = true;
                cum_min_x = std::min({ cum_min_x, cur_x, nx });
                cum_max_x = std::max({ cum_max_x, cur_x, nx });
                cum_min_y = std::min({ cum_min_y, cur_y, ny });
                cum_max_y = std::max({ cum_max_y, cur_y, ny });
                li.has_bounds = true;
                li.cum_min_x  = cum_min_x;
                li.cum_max_x  = cum_max_x;
                li.cum_min_y  = cum_min_y;
                li.cum_max_y  = cum_max_y;
            } else if (in_layers && current_layer_idx >= 0 && has_cum_bb && !res.layers[current_layer_idx].has_bounds) {
                RecoveryLayerInfo &li = res.layers[current_layer_idx];
                li.has_bounds = true;
                li.cum_min_x  = cum_min_x;
                li.cum_max_x  = cum_max_x;
                li.cum_min_y  = cum_min_y;
                li.cum_max_y  = cum_max_y;
            }

            cur_x = nx;
            cur_y = ny;
            cur_z = nz;
        }
    }

    // Remove empty pseudo-layers (e.g. start G-code pre-layer marker with 0 extrusions if followed by layer 1)
    while (!res.layers.empty() && res.layers.front().extrude_step_count == 0)
        res.layers.erase(res.layers.begin());
    for (size_t i = 0; i < res.layers.size(); ++i)
        res.layers[i].layer_num = static_cast<int>(i) + 1;

    if (saw_bbl_marker)
        res.detected_profile = RecoveryFirmwareProfile::BambuA1;
    else if (saw_klipper)
        res.detected_profile = RecoveryFirmwareProfile::Klipper;

    if (res.layers.empty()) {
        res.error = "No printable extrusion layers (; CHANGE_LAYER / ;LAYER_CHANGE) were found in this G-code.";
        return res;
    }

    res.valid = true;
    return res;
}

int snap_caliper_z_to_layer(const RecoveryGCodeAnalysis &analysis, double caliper_z_mm)
{
    if (analysis.layers.empty())
        return 1;
    int best_layer   = analysis.layers.front().layer_num;
    double best_diff = std::abs(analysis.layers.front().z_mm - caliper_z_mm);
    for (const RecoveryLayerInfo &li : analysis.layers) {
        const double d = std::abs(li.z_mm - caliper_z_mm);
        if (d < best_diff) {
            best_diff  = d;
            best_layer = li.layer_num;
        }
    }
    return best_layer;
}

SafeBareBedPoint find_safe_bare_bed_home_point(
    double part_min_x, double part_max_x,
    double part_min_y, double part_max_y,
    double bed_width_mm, double bed_depth_mm,
    double clearance_mm)
{
    const double cx = 0.5 * bed_width_mm;
    const double margin = std::max(15.0, clearance_mm);

    auto is_clear = [&](double px, double py) -> bool {
        if (px < 18.0 || px > bed_width_mm - 18.0 || py < 18.0 || py > bed_depth_mm - 18.0)
            return false;
        const double dx = std::max({ 0.0, part_min_x - px, px - part_max_x });
        const double dy = std::max({ 0.0, part_min_y - py, py - part_max_y });
        return (dx >= margin) || (dy >= margin);
    };

    struct Candidate { double x; double y; const char *label; };
    const Candidate candidates[] = {
        { cx,               bed_depth_mm - 26.0, "Rear Center Bare PEI" },
        { cx,               22.0,                "Front Center Bare PEI" },
        { 26.0,             24.0,                "Front-Left Corner" },
        { bed_width_mm - 26.0, 24.0,             "Front-Right Corner" },
        { 26.0,             bed_depth_mm - 26.0, "Rear-Left Corner" },
        { bed_width_mm - 26.0, bed_depth_mm - 26.0, "Rear-Right Corner" }
    };

    for (const Candidate &c : candidates) {
        if (is_clear(c.x, c.y))
            return { true, c.x, c.y, c.label };
    }
    return { false, cx, bed_depth_mm - 26.0, "No Clear Bare-Bed Spot (Use Top-of-Part G92 Z)" };
}

RecoveryGenerationResult generate_recovery_gcode(
    const std::string           &gcode_text,
    const RecoveryGCodeAnalysis &analysis,
    const RecoveryOptions       &options)
{
    RecoveryGenerationResult out;
    if (!analysis.valid || analysis.layers.empty()) {
        out.error = analysis.error.empty() ? "Invalid G-code analysis." : analysis.error;
        return out;
    }

    const int layer_idx = std::clamp(options.target_layer_num, 1, static_cast<int>(analysis.layers.size())) - 1;
    const RecoveryLayerInfo &target_layer = analysis.layers[layer_idx];
    const int target_step = std::clamp(options.target_step_offset, 0, std::max(0, target_layer.extrude_step_count - 1));

    const std::vector<std::string_view> lines = split_lines_view(gcode_text);

    // Replay modal state from line 0 up to the exact target extrusion line!
    RecoveryModalState st;
    st.filament_type = analysis.filament_type;
    bool abs_xyz     = true;
    double cur_x = 0.0, cur_y = 0.0, cur_z = target_layer.z_mm;
    int seen_steps_in_target = 0;
    size_t target_line_idx   = target_layer.first_extrude_line;

    // Also preserve HEADER_BLOCK + CONFIG_BLOCK comments at top of file so slicers / Bambu printers still read metadata!
    size_t header_end_line = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view raw = trim_sv(lines[i]);
        if (starts_with_sv(raw, "; CONFIG_BLOCK_END")) {
            header_end_line = i + 1;
            break;
        }
        if (starts_with_sv(raw, "; EXECUTABLE_BLOCK_START")) {
            header_end_line = i;
            break;
        }
    }

    for (size_t idx = 0; idx < lines.size(); ++idx) {
        const std::string_view raw = trim_sv(lines[idx]);
        if (raw.empty() || raw.front() == ';')
            continue;

        const size_t semi = raw.find(';');
        const std::string_view code = trim_sv(semi == std::string_view::npos ? raw : raw.substr(0, semi));
        if (code.empty())
            continue;

        // Check if we reached our exact resume move inside target_layer
        if (idx >= target_layer.line_index_start) {
            int g_check = -1;
            if (is_move_cmd(code, g_check) && g_check >= 1) {
                double ve = 0.0, vx = 0.0, vy = 0.0;
                const bool has_e  = parse_word_param(code, 'E', ve);
                const bool has_xy = parse_word_param(code, 'X', vx) || parse_word_param(code, 'Y', vy);
                const double de   = has_e ? (st.relative_e ? ve : (ve - st.current_e)) : 0.0;
                if (de > 1e-5 && has_xy) {
                    if (seen_steps_in_target == target_step) {
                        target_line_idx = idx;
                        double f_inline = 0.0;
                        if (parse_word_param(code, 'F', f_inline) && f_inline > 1.0)
                            st.feedrate_mm_min = f_inline;
                        break;
                    }
                    ++seen_steps_in_target;
                }
            }
        }

        if (code == "G90") { abs_xyz = true; continue; }
        if (code == "G91") { abs_xyz = false; continue; }
        if (code == "M83") { st.relative_e = true; continue; }
        if (code == "M82") { st.relative_e = false; continue; }
        if (starts_with_sv(code, "G92 ")) {
            double v = 0.0;
            if (parse_word_param(code, 'E', v)) st.current_e = v;
            if (parse_word_param(code, 'Z', v)) cur_z = v;
            continue;
        }
        if (code.size() >= 2 && code[0] == 'T' && std::isdigit(static_cast<unsigned char>(code[1]))) {
            const int t_id = std::atoi(std::string(code.substr(1)).c_str());
            if (t_id >= 0 && t_id < 32)
                st.active_tool = t_id;
            continue;
        }
        if (starts_with_sv(code, "M104 ") || starts_with_sv(code, "M109 ")) {
            double s = 0.0;
            if (parse_word_param(code, 'S', s) && s >= 175.0)
                st.nozzle_temp_c = s;
            continue;
        }
        if (starts_with_sv(code, "M140 ") || starts_with_sv(code, "M190 ")) {
            double s = 0.0;
            if (parse_word_param(code, 'S', s) && s >= 20.0)
                st.bed_temp_c = s;
            continue;
        }
        if (starts_with_sv(code, "M106 ")) {
            double p = 1.0, s = 0.0;
            const bool has_p = parse_word_param(code, 'P', p);
            if (parse_word_param(code, 'S', s)) {
                const int pwm = std::clamp(static_cast<int>(std::lround(s)), 0, 255);
                if (!has_p || int(p) == 1 || int(p) == 0) st.part_fan_pwm = pwm;
                else if (int(p) == 2) st.aux_fan_pwm = pwm;
                else if (int(p) == 3) st.chamber_fan_pwm = pwm;
            }
            continue;
        }
        if (code == "M107") { st.part_fan_pwm = 0; continue; }
        if (starts_with_sv(code, "M900 K") || starts_with_sv(code, "SET_PRESSURE_ADVANCE")) {
            st.pa_command = std::string(code);
            continue;
        }
        if (starts_with_sv(code, "G29.1 ") || starts_with_sv(code, "SET_GCODE_OFFSET")) {
            st.z_offset_command = std::string(code);
            continue;
        }
        if (starts_with_sv(code, "M204 ")) {
            st.accel_command = std::string(code);
            continue;
        }
        if (starts_with_sv(code, "M73 ")) {
            st.m73_command = std::string(code);
            continue;
        }
        if (starts_with_sv(code, "M624 ")) {
            st.bbl_object_command = std::string(code);
            continue;
        }

        int g_num = -1;
        if (is_move_cmd(code, g_num)) {
            double vx = 0.0, vy = 0.0, vz = 0.0, ve = 0.0, vf = 0.0;
            if (parse_word_param(code, 'X', vx)) cur_x = abs_xyz ? vx : (cur_x + vx);
            if (parse_word_param(code, 'Y', vy)) cur_y = abs_xyz ? vy : (cur_y + vy);
            if (parse_word_param(code, 'Z', vz)) cur_z = abs_xyz ? vz : (cur_z + vz);
            if (parse_word_param(code, 'E', ve)) st.current_e = st.relative_e ? 0.0 : ve;
            if (parse_word_param(code, 'F', vf) && vf > 1.0) st.feedrate_mm_min = vf;
        }
    }

    st.entry_x           = cur_x;
    st.entry_y           = cur_y;
    st.entry_z           = (cur_z > 0.05 ? cur_z : target_layer.z_mm) + options.z_micro_nudge_mm;
    st.resume_line_index = target_line_idx;

    if (options.override_nozzle_temp_c > 0.0) st.nozzle_temp_c = options.override_nozzle_temp_c;
    if (options.override_bed_temp_c >= 0.0)   st.bed_temp_c    = options.override_bed_temp_c;
    if (options.override_fan_pwm >= 0)        st.part_fan_pwm  = std::clamp(options.override_fan_pwm, 0, 255);

    const double bed_w = options.bed_width_mm > 50.0 ? options.bed_width_mm : analysis.bed_width_mm;
    const double bed_d = options.bed_depth_mm > 50.0 ? options.bed_depth_mm : analysis.bed_depth_mm;
    const double max_h = options.printable_height_mm > 50.0 ? options.printable_height_mm : analysis.printable_height_mm;

    const double p_min_x = target_layer.has_bounds ? target_layer.cum_min_x : st.entry_x - 10.0;
    const double p_max_x = target_layer.has_bounds ? target_layer.cum_max_x : st.entry_x + 10.0;
    const double p_min_y = target_layer.has_bounds ? target_layer.cum_min_y : st.entry_y - 10.0;
    const double p_max_y = target_layer.has_bounds ? target_layer.cum_max_y : st.entry_y + 10.0;

    out.bare_bed_home = find_safe_bare_bed_home_point(
        p_min_x, p_max_x, p_min_y, p_max_y, bed_w, bed_d, options.toolhead_clearance_mm);

    RecoveryZMode eff_z_mode = options.z_mode;
    if (eff_z_mode == RecoveryZMode::BareBedHome && !out.bare_bed_home.found) {
        eff_z_mode = RecoveryZMode::TopOfPartG92;
        out.warnings.push_back(
            "Printed footprint covers too much of the plate for bare-bed Z-homing: automatically switched to Top-of-Part G92 Z mode. Jog the nozzle to lightly touch the top of the part before starting!");
    }
    if (st.entry_z > 38.0 && eff_z_mode == RecoveryZMode::BareBedHome) {
        out.warnings.push_back(
            "Resume Z is above 38 mm: verify your X-gantry rod clears the existing part before bare-bed Z-homing, or select Top-of-Part G92 Z mode!");
    }

    const double safe_lift_z = std::min(max_h - 1.0, std::max(st.entry_z + std::max(5.0, options.z_clearance_lift_mm), 15.0));
    out.safe_lift_z_mm = safe_lift_z;
    out.state          = st;

    std::ostringstream hdr;
    hdr.setf(std::ios::fixed);
    hdr.precision(4);

    hdr << "; EXECUTABLE_BLOCK_START\n";
    hdr << ";===== ORCASLICER GODMODE MID-PRINT RECOVERY =====\n";
    hdr << "; Resume Layer: " << target_layer.layer_num << " / " << analysis.layers.size()
        << " | Step: " << target_step
        << " | Target Z: " << st.entry_z << " mm"
        << " | Entry XY: (" << st.entry_x << ", " << st.entry_y << ")\n";
    hdr << "; Part Footprint XY: [" << p_min_x << ".." << p_max_x << ", " << p_min_y << ".." << p_max_y << "]\n";
    if (!st.m73_command.empty())
        hdr << st.m73_command << "\n";

    const int noz_t = static_cast<int>(std::lround(st.nozzle_temp_c));
    const int bed_t = static_cast<int>(std::lround(st.bed_temp_c));

    if (options.profile == RecoveryFirmwareProfile::BambuA1) {
        hdr << "G392 S0\n";
        hdr << "M9833.2\n";
        hdr << "M140 S" << bed_t << " ; restore bed temperature immediately so part never detaches\n";
        hdr << "M104 S140 ; warm nozzle to safe non-ooze temp\n";
        if (eff_z_mode == RecoveryZMode::TopOfPartG92) {
            hdr << "; --- TOP-OF-PART TOUCH MODE (Nozzle pre-positioned touching top of print at Z=" << st.entry_z << ") ---\n";
            hdr << "G92 Z" << st.entry_z << "\n";
            hdr << "G90\n";
            hdr << "G1 Z" << safe_lift_z << " F1200 ; lift safely above existing print\n";
            hdr << "G28 X\n";
            hdr << "G28 Y\n";
            hdr << "G29.2 S1 ; re-enable saved bed leveling mesh\n";
        } else {
            hdr << "; --- BARE-BED Z-HOME MODE (" << out.bare_bed_home.zone_label << ") ---\n";
            hdr << "G91\n";
            hdr << "G380 S2 Z25 F1200 ; lift Z +25mm before any XY motion\n";
            hdr << "G90\n";
            hdr << "G28 X\n";
            hdr << "G28 Y\n";
            hdr << "M190 S" << bed_t << "\n";
            hdr << "M109 S140\n";
            hdr << "G0 X" << out.bare_bed_home.x_mm << " Y" << out.bare_bed_home.y_mm << " F18000\n";
            hdr << "G29.2 S1 ; enable saved bed leveling mesh (never re-probe over printed part)\n";
            hdr << "G28 Z P0 T140 ; safe Z-home on bare PEI\n";
            hdr << "G90\n";
            hdr << "G1 Z" << safe_lift_z << " F1200 ; lift well above printed part\n";
        }
        hdr << "; --- PURGE & WIPE AT LEFT POOP CHUTE ---\n";
        hdr << "M211 X0 Y0 Z0\n";
        hdr << "G1 X-28.5 F18000\n";
        hdr << "G1 X-48.2 F3000\n";
        hdr << "T" << st.active_tool << "\n";
        hdr << "M109 S" << noz_t << "\n";
        hdr << "M83\n";
        hdr << "G92 E0\n";
        hdr << "G1 E18 F240 ; prime hotend cleanly at purge wiper\n";
        hdr << "G1 E-0.8 F1800\n";
        hdr << "M106 P1 S178\n";
        hdr << "M400 S2\n";
        hdr << "G1 X-28.5 F18000\n";
        hdr << "G1 X-48.2 F3000\n";
        hdr << "G1 X-28.5 F18000\n";
        hdr << "G1 X-48.2 F3000\n";
        hdr << "M106 P1 S0\n";
        hdr << "M211 R\n";
        if (options.include_prime_line && p_min_y > 14.0) {
            hdr << "; --- OFF-PART FRONT PRIME LINE ---\n";
            hdr << "G1 Z" << safe_lift_z << " F1200\n";
            hdr << "G0 X60.0 Y3.0 F18000\n";
            hdr << "G1 Z0.30 F1200\n";
            hdr << "G1 X110.0 E4.0 F1500\n";
            hdr << "G1 E-0.6 F1800\n";
            hdr << "G1 Z" << safe_lift_z << " F1200\n";
        }
        hdr << "M975 S1\n";
        hdr << "M1007 S1\n";
    } else if (options.profile == RecoveryFirmwareProfile::Klipper) {
        hdr << "M140 S" << bed_t << "\n";
        hdr << "M104 S150\n";
        if (eff_z_mode == RecoveryZMode::TopOfPartG92) {
            hdr << "SET_KINEMATIC_POSITION Z=" << st.entry_z << "\n";
            hdr << "G90\n";
            hdr << "G1 Z" << safe_lift_z << " F900\n";
            hdr << "G28 X Y\n";
        } else {
            hdr << "G91\n";
            hdr << "G1 Z10 F600\n";
            hdr << "G90\n";
            hdr << "G28 X Y\n";
            hdr << "G0 X" << out.bare_bed_home.x_mm << " Y" << out.bare_bed_home.y_mm << " F12000\n";
            hdr << "G28 Z\n";
            hdr << "G1 Z" << safe_lift_z << " F900\n";
        }
        hdr << "BED_MESH_PROFILE LOAD=default\n";
        hdr << "T" << st.active_tool << "\n";
        hdr << "M190 S" << bed_t << "\n";
        hdr << "M109 S" << noz_t << "\n";
        if (options.include_prime_line && p_min_y > 14.0) {
            hdr << "M83\n";
            hdr << "G0 X20.0 Y3.0 F12000\n";
            hdr << "G1 Z0.30 F900\n";
            hdr << "G1 X70.0 E4.5 F1500\n";
            hdr << "G1 E-0.6 F1800\n";
            hdr << "G1 Z" << safe_lift_z << " F900\n";
        }
    } else {
        // Marlin / RepRap / Generic
        hdr << "M140 S" << bed_t << "\n";
        hdr << "M104 S150\n";
        if (eff_z_mode == RecoveryZMode::TopOfPartG92) {
            hdr << "G92 Z" << st.entry_z << "\n";
            hdr << "G90\n";
            hdr << "G1 Z" << safe_lift_z << " F600\n";
            hdr << "G28 X Y\n";
        } else {
            hdr << "G91\n";
            hdr << "G1 Z10 F600\n";
            hdr << "G90\n";
            hdr << "G28 X Y\n";
            hdr << "G0 X" << out.bare_bed_home.x_mm << " Y" << out.bare_bed_home.y_mm << " F9000\n";
            hdr << "G28 Z\n";
            hdr << "G1 Z" << safe_lift_z << " F600\n";
        }
        hdr << "M420 S1 ; restore saved bed leveling mesh\n";
        hdr << "T" << st.active_tool << "\n";
        hdr << "M190 S" << bed_t << "\n";
        hdr << "M109 S" << noz_t << "\n";
        if (options.include_prime_line && p_min_y > 14.0) {
            hdr << "M83\n";
            hdr << "G0 X20.0 Y3.0 F9000\n";
            hdr << "G1 Z0.30 F600\n";
            hdr << "G1 X70.0 E4.5 F1500\n";
            hdr << "G1 E-0.6 F1800\n";
            hdr << "G1 Z" << safe_lift_z << " F600\n";
        }
    }

    // Restore exact modal printing state (Z-offset, PA, fans, object label, E mode, safe overhead travel -> descend -> unretract -> feedrate)
    if (!st.z_offset_command.empty())
        hdr << st.z_offset_command << "\n";
    if (!st.pa_command.empty())
        hdr << st.pa_command << "\n";
    if (!st.bbl_object_command.empty())
        hdr << st.bbl_object_command << "\n";
    hdr << "M106 S" << st.part_fan_pwm << "\n";
    if (st.aux_fan_pwm > 0)
        hdr << "M106 P2 S" << st.aux_fan_pwm << "\n";
    if (st.chamber_fan_pwm > 0)
        hdr << "M106 P3 S" << st.chamber_fan_pwm << "\n";

    hdr << "G90\n";
    hdr << "G21\n";
    hdr << "M83\n";
    hdr << "G1 E-0.5 F1800 ; retract slightly before overhead travel\n";
    hdr << "G1 Z" << safe_lift_z << " F1200 ; guarantee clearance above existing part\n";
    hdr << "G0 X" << st.entry_x << " Y" << st.entry_y << " F18000 ; travel overhead to exact resume XY\n";
    hdr << "G1 Z" << (st.entry_z + 0.4) << " F1200\n";
    hdr << "G1 Z" << st.entry_z << " F600 ; descend gently onto resume layer\n";
    hdr << "G1 E0.5 F1800 ; unretract right at resume point\n";

    if (st.relative_e) {
        hdr << "M83\n";
        hdr << "G92 E0\n";
    } else {
        hdr << "M82\n";
        hdr << "G92 E" << st.current_e << "\n";
    }
    if (!st.accel_command.empty())
        hdr << st.accel_command << "\n";
    hdr << "G1 F" << st.feedrate_mm_min << " ; restore active feedrate\n";
    hdr << ";===== ORIGINAL SLICED G-CODE RESUMES BELOW =====\n";

    out.preamble_preview = hdr.str();

    // Assemble final G-code: original metadata header + recovery preamble + original lines from target_line_idx..EOF
    std::string final_gcode;
    final_gcode.reserve(out.preamble_preview.size() + (gcode_text.size() / 2));
    for (size_t i = 0; i < header_end_line && i < target_line_idx; ++i) {
        final_gcode.append(lines[i].data(), lines[i].size());
        final_gcode.push_back('\n');
    }
    if (header_end_line > 0)
        final_gcode.push_back('\n');
    final_gcode += out.preamble_preview;

    const bool apply_z_nudge = std::abs(options.z_micro_nudge_mm) > 1e-5;
    for (size_t i = target_line_idx; i < lines.size(); ++i) {
        const std::string_view ln = lines[i];
        if (!apply_z_nudge) {
            final_gcode.append(ln.data(), ln.size());
            final_gcode.push_back('\n');
        } else {
            // Shift explicit absolute Z coordinates in subsequent layer moves when fine z_micro_nudge_mm != 0
            const std::string_view trimmed = trim_sv(ln);
            int g_n = -1;
            double zv = 0.0;
            if (!trimmed.empty() && trimmed.front() != ';' && is_move_cmd(trimmed, g_n) && parse_word_param(trimmed, 'Z', zv)) {
                std::string s(ln);
                const size_t zpos = s.find('Z');
                if (zpos != std::string::npos) {
                    size_t endz = zpos + 1;
                    while (endz < s.size() && s[endz] != ' ' && s[endz] != '\t' && s[endz] != ';')
                        ++endz;
                    char zbuf[32];
                    std::snprintf(zbuf, sizeof(zbuf), "Z%.4f", zv + options.z_micro_nudge_mm);
                    s.replace(zpos, endz - zpos, zbuf);
                }
                final_gcode += s;
                final_gcode.push_back('\n');
            } else {
                final_gcode.append(ln.data(), ln.size());
                final_gcode.push_back('\n');
            }
        }
    }

    out.full_gcode = std::move(final_gcode);
    out.ok         = true;
    return out;
}

} // namespace Slic3r
