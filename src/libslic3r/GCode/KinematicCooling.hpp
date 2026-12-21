#pragma once

#include "../Point.hpp"
#include <string>

namespace Slic3r {

// Computes trapezoidal / triangular acceleration-and-junction-limited segment duration in seconds.
// Guarantees return value >= length_mm / feedrate_mm_s when length_mm > 0 and feedrate_mm_s > 0.
double estimate_trapezoidal_segment_time_sec(
    double       length_mm,
    double       feedrate_mm_s,
    double       accel_mm_s2,
    double       jerk_mm_s,
    const Vec2d &prev_dir_xy,
    bool         has_prev_dir_xy,
    const Vec2d &curr_dir_xy,
    bool         has_curr_dir_xy,
    double       prev_feedrate_mm_s);

// Formats a self-contained, state-invariant (X, Y, E, F preserved) off-part cooling dwell G-code block.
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
    int    restore_feedrate_mm_min);

} // namespace Slic3r
