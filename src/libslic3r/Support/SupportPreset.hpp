#pragma once

#include "../PrintConfig.hpp"

#include <string>
#include <vector>

namespace Slic3r {

// Returns the list of option keys copied by `apply_support_preset_to_config()` for `scope`.
// Exposed for GUI per-object override synchronization and unit testing.
std::vector<std::string> support_preset_keys_for_scope(const DynamicPrintConfig &src_preset, SupportPresetScope scope);

// Applies support speeds/dynamics (or full support settings) from `src_preset` into `dst`
// WITHOUT modifying any model-printing parameters (e.g. default_acceleration, outer_wall_speed,
// default_jerk, wall_loops, layer_height, etc.).
// Key mapping trick: when `src_preset.support_acceleration` is 0, `src_preset.default_acceleration`
// is copied into `dst.support_acceleration` (and similarly for `support_jerk` <- `default_jerk`).
void apply_support_preset_to_config(DynamicPrintConfig       &dst,
                                    const DynamicPrintConfig &src_preset,
                                    SupportPresetScope        scope,
                                    const std::string        &preset_name = {});

// Clears `support_process_preset` and resets decoupled support dynamics/bypass overrides on `dst`
// back to their inert defaults (0 / false).
void reset_support_preset_on_config(DynamicPrintConfig &dst);

} // namespace Slic3r
