#include "KinematicCooling.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace Slic3r {

double estimate_trapezoidal_segment_time_sec(
    double       length_mm,
    double       feedrate_mm_s,
    double       accel_mm_s2,
    double       jerk_mm_s,
    const Vec2d &prev_dir_xy,
    bool         has_prev_dir_xy,
    const Vec2d &curr_dir_xy,
    bool         has_curr_dir_xy,
    double       prev_feedrate_mm_s)
{
    if (length_mm <= 1e-7 || feedrate_mm_s <= 1e-5)
        return 0.0;

    const double nominal_t = length_mm / feedrate_mm_s;
    if (accel_mm_s2 <= 10.0 || !std::isfinite(accel_mm_s2))
        return nominal_t;

    const double safe_jerk = std::max(1.0, std::isfinite(jerk_mm_s) && jerk_mm_s > 0.0 ? jerk_mm_s : 9.0);
    double v_entry = std::min(feedrate_mm_s, safe_jerk);

    if (has_prev_dir_xy && has_curr_dir_xy && prev_feedrate_mm_s > 1e-4) {
        const double cos_theta = std::clamp(prev_dir_xy.dot(curr_dir_xy), -1.0, 1.0);
        const double sin_half  = std::sqrt(std::max(0.0, 0.5 * (1.0 - cos_theta)));
        const double v_cap     = std::min(prev_feedrate_mm_s, feedrate_mm_s);
        if (sin_half <= 1e-3) {
            v_entry = v_cap;
        } else {
            const double v_junc = (0.5 * safe_jerk) / sin_half;
            v_entry = std::clamp(v_junc, 0.0, v_cap);
        }
    }

    // Symmetric entry/exit ramp estimate for segment of length_mm at acceleration accel_mm_s2
    const double d_ramp = std::max(0.0, (feedrate_mm_s * feedrate_mm_s - v_entry * v_entry) / accel_mm_s2);
    double kin_t = nominal_t;
    if (d_ramp <= length_mm) {
        kin_t = 2.0 * (feedrate_mm_s - v_entry) / accel_mm_s2 + (length_mm - d_ramp) / feedrate_mm_s;
    } else {
        const double v_peak = std::sqrt(v_entry * v_entry + accel_mm_s2 * length_mm);
        kin_t = 2.0 * (v_peak - v_entry) / accel_mm_s2;
    }
    return std::max(nominal_t, kin_t);
}

std::string build_off_part_cooling_dwell_gcode(
    double total_deficit_sec,
    double end_x_mm,
    double end_y_mm,
    double part_min_x,
    double part_max_x,
    double part_min_y,
    double part_max_y,
    double bed_min_x,
    double bed_max_x,
    double bed_min_y,
    double bed_max_y,
    bool   use_relative_e,
    double current_abs_e,
    bool   already_retracted,
    double retract_len_mm,
    double retract_speed_mm_s,
    double travel_speed_mm_s,
    int    restore_feedrate_mm_min)
{
    if (total_deficit_sec < 0.15)
        return {};

    // Choose a safe off-part park point >= 12mm clear of the layer's extruded footprint inside bed bounds
    const double margin = 12.0;
    const double mid_y  = std::clamp(0.5 * (part_min_y + part_max_y), bed_min_y + 4.0, bed_max_y - 4.0);
    double park_x = end_x_mm;
    double park_y = mid_y;
    if (part_max_x + margin <= bed_max_x - 3.0) {
        park_x = part_max_x + margin;
    } else if (part_min_x - margin >= bed_min_x + 3.0) {
        park_x = part_min_x - margin;
    } else if (part_max_y + margin <= bed_max_y - 3.0) {
        park_x = std::clamp(0.5 * (part_min_x + part_max_x), bed_min_x + 4.0, bed_max_x - 4.0);
        park_y = part_max_y + margin;
    } else if (part_min_y - margin >= bed_min_y + 3.0) {
        park_x = std::clamp(0.5 * (part_min_x + part_max_x), bed_min_x + 4.0, bed_max_x - 4.0);
        park_y = part_min_y - margin;
    } else {
        park_x = bed_min_x + 4.0;
        park_y = bed_min_y + 4.0;
    }

    const double trv_spd   = std::max(50.0, travel_speed_mm_s);
    const double ret_spd   = std::max(10.0, retract_speed_mm_s);
    const double ret_len   = (!already_retracted && retract_len_mm > 0.05) ? retract_len_mm : 0.0;
    const double dist_away = std::hypot(park_x - end_x_mm, park_y - end_y_mm);
    const double move_overhead_sec = (2.0 * dist_away) / trv_spd + (ret_len > 0.0 ? (2.0 * ret_len) / ret_spd : 0.0);
    const double wait_sec  = std::max(0.05, total_deficit_sec - move_overhead_sec);
    const int    wait_ms   = std::max(50, static_cast<int>(std::lround(wait_sec * 1000.0)));
    const int    trv_f     = static_cast<int>(std::lround(trv_spd * 60.0));
    const int    ret_f     = static_cast<int>(std::lround(ret_spd * 60.0));

    std::ostringstream oss;
    oss.setf(std::ios::fixed);
    oss.precision(3);
    oss << "; FEATURE: Off-part cooling dwell\n";
    if (ret_len > 0.0) {
        if (use_relative_e)
            oss << "G1 E-" << ret_len << " F" << ret_f << "\n";
        else
            oss << "G1 E" << (current_abs_e - ret_len) << " F" << ret_f << "\n";
    }
    oss << "G0 X" << park_x << " Y" << park_y << " F" << trv_f << "\n";
    oss << "G4 P" << wait_ms << "\n";
    oss << "G0 X" << end_x_mm << " Y" << end_y_mm << " F" << trv_f << "\n";
    if (ret_len > 0.0) {
        if (use_relative_e)
            oss << "G1 E" << ret_len << " F" << ret_f << "\n";
        else
            oss << "G1 E" << current_abs_e << " F" << ret_f << "\n";
    }
    if (restore_feedrate_mm_min > 0)
        oss << "G1 F" << restore_feedrate_mm_min << "\n";

    return oss.str();
}

} // namespace Slic3r
