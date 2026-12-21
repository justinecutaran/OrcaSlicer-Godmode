#pragma once

#include <string>
#include <vector>

namespace Slic3r {

struct LegacyXYPostProcessInfo
{
    bool        detected { false };
    int         script_index { -1 };
    std::string raw_entry;
    double      sx { 1.0 };
    double      sy { 1.0 };
    double      skew_deg { 0.0 };
    double      equiv_shrink_x_pct { 100.0 };
    double      equiv_shrink_y_pct { 100.0 };
};

// Scans a Process preset's post_process script list for legacy Python XY scaling / skew scripts
// (both the Dimensional Shrinkage Studio's inline python -c one-liner and external scale_xy.py scripts).
LegacyXYPostProcessInfo detect_legacy_xy_post_process(const std::vector<std::string> &post_process_scripts);

// Returns a copy of post_process_scripts with all detected legacy XY scaling / skew entries removed.
std::vector<std::string> remove_legacy_xy_post_process_entries(const std::vector<std::string> &post_process_scripts, int *removed_count = nullptr);

} // namespace Slic3r
