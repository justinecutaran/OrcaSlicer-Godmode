#include "ConfigParamBridge.hpp"

#include "Config.hpp"
#include "Preset.hpp"
#include "PrintConfig.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <memory>
#include <unordered_set>
#include <vector>

namespace Slic3r {

namespace {

std::string resolve_bo_config_key(const std::string &key)
{
    if (print_config_def.get(key) != nullptr)
        return key;
    if (key == "bridge_fan_speed" && print_config_def.get("overhang_fan_speed") != nullptr)
        return "overhang_fan_speed";
    return key;
}

double clamp_to_def_bounds(const ConfigOptionDef &def, double val)
{
    if (def.min > -FLT_MAX * 0.5f)
        val = std::max<double>(val, static_cast<double>(def.min));
    if (def.max < FLT_MAX * 0.5f)
        val = std::min<double>(val, static_cast<double>(def.max));
    return val;
}

size_t existing_vector_size(const DynamicPrintConfig &cfg, const std::string &key)
{
    if (const ConfigOption *opt = cfg.option(key)) {
        if (const auto *vec = dynamic_cast<const ConfigOptionVectorBase *>(opt))
            return std::max<size_t>(1, vec->size());
    }
    return 1;
}

bool read_current_numeric_or_str(const DynamicPrintConfig *cfg,
                                 const std::string        &key,
                                 const ConfigOptionDef    &def,
                                 nlohmann::json           &out_val)
{
    const ConfigOption *opt = (cfg && cfg->has(key)) ? cfg->option(key) : def.default_value.get();
    if (!opt)
        return false;

    switch (def.type) {
    case coFloat:
        out_val = static_cast<const ConfigOptionFloat *>(opt)->value;
        return true;
    case coPercent:
        out_val = static_cast<const ConfigOptionPercent *>(opt)->value;
        return true;
    case coFloatOrPercent:
        out_val = static_cast<const ConfigOptionFloatOrPercent *>(opt)->value;
        return true;
    case coFloats: {
        const auto *v = static_cast<const ConfigOptionFloats *>(opt);
        out_val = v->empty() ? 0.0 : v->get_at(0);
        return true;
    }
    case coFloatsOrPercents: {
        const auto *v = static_cast<const ConfigOptionFloatsOrPercents *>(opt);
        out_val = v->empty() ? 0.0 : v->get_at(0).value;
        return true;
    }
    case coInt:
        out_val = static_cast<const ConfigOptionInt *>(opt)->value;
        return true;
    case coInts: {
        const auto *v = static_cast<const ConfigOptionInts *>(opt);
        out_val = v->empty() ? 0 : v->get_at(0);
        return true;
    }
    case coBool:
        out_val = static_cast<const ConfigOptionBool *>(opt)->value ? 1 : 0;
        return true;
    case coBools: {
        const auto *v = static_cast<const ConfigOptionBools *>(opt);
        out_val = (!v->empty() && v->get_at(0)) ? 1 : 0;
        return true;
    }
    case coEnum:
        out_val = opt->serialize();
        return true;
    default:
        return false;
    }
}

} // namespace

bool apply_bo_value_to_config(DynamicPrintConfig &cfg,
                              const std::string  &key,
                              double              num_val,
                              const std::string  &str_val)
{
    if (key.empty() || !std::isfinite(num_val))
        return false;

    const std::string resolved_key = resolve_bo_config_key(key);
    const ConfigOptionDef *def = print_config_def.get(resolved_key);
    if (!def)
        return false;

    const double clamped = clamp_to_def_bounds(*def, num_val);
    const bool   is_pct  = !str_val.empty() && str_val.back() == '%';

    try {
        switch (def->type) {
        case coFloat:
            cfg.set_key_value(resolved_key, new ConfigOptionFloat(clamped));
            return true;

        case coPercent:
            cfg.set_key_value(resolved_key, new ConfigOptionPercent(clamped));
            return true;

        case coFloatOrPercent:
            cfg.set_key_value(resolved_key, new ConfigOptionFloatOrPercent(clamped, is_pct));
            return true;

        case coFloats: {
            const size_t n = existing_vector_size(cfg, resolved_key);
            if (def->nullable)
                cfg.set_key_value(resolved_key, new ConfigOptionFloatsNullable(n, clamped));
            else
                cfg.set_key_value(resolved_key, new ConfigOptionFloats(n, clamped));
            return true;
        }

        case coFloatsOrPercents: {
            const size_t n = existing_vector_size(cfg, resolved_key);
            if (def->nullable)
                cfg.set_key_value(resolved_key, new ConfigOptionFloatsOrPercentsNullable(n, FloatOrPercent(clamped, is_pct)));
            else
                cfg.set_key_value(resolved_key, new ConfigOptionFloatsOrPercents(n, FloatOrPercent(clamped, is_pct)));
            return true;
        }

        case coInt:
            cfg.set_key_value(resolved_key, new ConfigOptionInt(static_cast<int>(std::llround(clamped))));
            return true;

        case coInts: {
            const size_t n = existing_vector_size(cfg, resolved_key);
            const int iv = static_cast<int>(std::llround(clamped));
            if (def->nullable)
                cfg.set_key_value(resolved_key, new ConfigOptionIntsNullable(n, iv));
            else
                cfg.set_key_value(resolved_key, new ConfigOptionInts(n, iv));
            return true;
        }

        case coBool:
            cfg.set_key_value(resolved_key, new ConfigOptionBool(num_val >= 0.5));
            return true;

        case coString:
            cfg.set_key_value(resolved_key, new ConfigOptionString(str_val));
            return true;

        case coBools: {
            const size_t n = existing_vector_size(cfg, resolved_key);
            const unsigned char bv = (num_val >= 0.5) ? 1 : 0;
            if (def->nullable)
                cfg.set_key_value(resolved_key, new ConfigOptionBoolsNullable(n, bv));
            else
                cfg.set_key_value(resolved_key, new ConfigOptionBools(n, bv));
            return true;
        }

        case coEnum: {
            std::unique_ptr<ConfigOption> opt(def->default_value
                                                  ? def->default_value->clone()
                                                  : new ConfigOptionEnumGeneric());
            if (!str_val.empty()) {
                if (!opt->deserialize(str_val)) {
                    if (def->enum_keys_map) {
                        auto it = def->enum_keys_map->find(str_val);
                        if (it == def->enum_keys_map->end())
                            return false;
                        opt->setInt(it->second);
                    } else {
                        return false;
                    }
                }
            } else {
                const int idx = static_cast<int>(std::llround(num_val));
                if (idx >= 0 && static_cast<size_t>(idx) < def->enum_values.size()) {
                    const std::string &enum_name = def->enum_values[static_cast<size_t>(idx)];
                    if (!opt->deserialize(enum_name)) {
                        if (def->enum_keys_map) {
                            auto it = def->enum_keys_map->find(enum_name);
                            if (it != def->enum_keys_map->end())
                                opt->setInt(it->second);
                            else
                                opt->setInt(idx);
                        } else {
                            opt->setInt(idx);
                        }
                    }
                } else {
                    opt->setInt(idx);
                }
            }
            cfg.set_key_value(resolved_key, opt.release());
            return true;
        }

        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}

nlohmann::json list_tunable_print_config_keys(const DynamicPrintConfig *current_cfg)
{
    static const PrintRegionConfig region_proto;
    static const PrintObjectConfig object_proto;

    std::unordered_set<std::string> object_keys;
    for (const auto &k : region_proto.keys()) object_keys.insert(k);
    for (const auto &k : object_proto.keys()) object_keys.insert(k);

    std::unordered_set<std::string> process_keys;
    for (const auto &k : Preset::print_options()) process_keys.insert(k);

    std::unordered_set<std::string> filament_keys;
    for (const auto &k : Preset::filament_options()) filament_keys.insert(k);

    struct Entry {
        std::string    category;
        std::string    label;
        nlohmann::json json;
    };
    std::vector<Entry> entries;
    entries.reserve(256);

    for (const auto &[key, def] : print_config_def.options) {
        if (def.readonly)
            continue;

        std::string scope;
        if (object_keys.count(key))
            scope = "object";
        else if (process_keys.count(key))
            scope = "process";
        else if (filament_keys.count(key))
            scope = "filament";
        else
            continue;

        std::string bo_type;
        switch (def.type) {
        case coFloat:
        case coPercent:
        case coFloatOrPercent:
        case coFloats:
        case coFloatsOrPercents:
            bo_type = "continuous";
            break;
        case coInt:
        case coInts:
            bo_type = "integer";
            break;
        case coBool:
        case coBools:
            bo_type = "integer"; // 0 / 1
            break;
        case coEnum:
            if (def.enum_values.empty())
                continue;
            bo_type = "categorical";
            break;
        default:
            continue;
        }

        nlohmann::json cur_val = nullptr;
        read_current_numeric_or_str(current_cfg, key, def, cur_val);

        double min_v = (def.min > -FLT_MAX * 0.5f) ? static_cast<double>(def.min) : 0.0;
        double max_v = (def.max < FLT_MAX * 0.5f) ? static_cast<double>(def.max) : 100.0;
        if (def.type == coBool || def.type == coBools) {
            min_v = 0.0;
            max_v = 1.0;
        } else if (def.type == coEnum) {
            min_v = 0.0;
            max_v = static_cast<double>(def.enum_values.size() - 1);
        } else if (max_v <= min_v) {
            max_v = min_v + 10.0;
        }

        const std::string label = !def.full_label.empty() ? def.full_label : (!def.label.empty() ? def.label : key);
        const std::string cat   = !def.category.empty() ? def.category : (scope == "filament" ? "Filament" : "Process");

        nlohmann::json item = {
            { "key", key },
            { "label", label },
            { "category", cat },
            { "type", bo_type },
            { "min", min_v },
            { "max", max_v },
            { "unit", def.sidetext },
            { "current_value", cur_val },
            { "scope", scope }
        };
        if (def.type == coEnum)
            item["categories"] = def.enum_values;

        entries.push_back(Entry{ cat, label, std::move(item) });
    }

    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if (a.category != b.category)
            return a.category < b.category;
        return a.label < b.label;
    });

    nlohmann::json arr = nlohmann::json::array();
    for (auto &e : entries)
        arr.push_back(std::move(e.json));
    return arr;
}

} // namespace Slic3r
