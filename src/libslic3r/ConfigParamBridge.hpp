#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace Slic3r {

class DynamicPrintConfig;

// Safely write a Bayesian Optimizer numeric or enum value into a DynamicPrintConfig
// driven by print_config_def.get(key). Supports coFloat, coPercent, coFloatOrPercent,
// coFloats (nullable & non-nullable), coFloatsOrPercents (nullable & non-nullable),
// coInt, coInts (nullable & non-nullable), coBool, coBools, and coEnum.
// Clamps numeric values to [min, max] from ConfigOptionDef.
// Returns false gracefully (without throwing) for unknown keys or unsupported option types.
bool apply_bo_value_to_config(DynamicPrintConfig &cfg,
                              const std::string  &key,
                              double              num_val,
                              const std::string  &str_val = {});

// Return searchable JSON metadata for tunable PrintConfig keys (object / process / filament):
// each entry contains { key, label, category, type, min, max, unit, current_value, scope, categories }.
nlohmann::json list_tunable_print_config_keys(const DynamicPrintConfig *current_cfg = nullptr);

} // namespace Slic3r
