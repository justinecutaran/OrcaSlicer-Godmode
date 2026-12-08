#pragma once

#include "BoundingBox.hpp"
#include "Model.hpp"
#include "PrintConfig.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace Slic3r {

inline bool is_cross_object_copyable_volume_type(ModelVolumeType type)
{
    return type == ModelVolumeType::PARAMETER_MODIFIER ||
           type == ModelVolumeType::NEGATIVE_VOLUME ||
           type == ModelVolumeType::SUPPORT_BLOCKER ||
           type == ModelVolumeType::SUPPORT_ENFORCER;
}

// Remap volume offsets when copying/pasting volumes from another object into dst_object,
// preserving relative positions across multi-volume copies and placing them adjacent to
// dst_object's instance bounding box (matching Selection::paste_volumes_from_clipboard()).
inline void remap_pasted_volumes_offset(
    const ModelObject&     dst_object,
    int                    dst_inst_idx,
    const ModelVolumePtrs& src_volumes,
    const ModelVolumePtrs& dst_volumes)
{
    if (src_volumes.empty() || src_volumes.size() != dst_volumes.size())
        return;
    if (dst_inst_idx < 0 || dst_inst_idx >= static_cast<int>(dst_object.instances.size()))
        return;

    const ModelInstance* dst_instance    = dst_object.instances[dst_inst_idx];
    const BoundingBoxf3  dst_instance_bb = dst_object.instance_bounding_box(dst_inst_idx);
    const Transform3d    dst_matrix      = dst_instance->get_transformation().get_matrix_no_offset();

    BoundingBoxf3 total_bb;
    for (size_t i = 0; i < src_volumes.size(); ++i)
        total_bb.merge(dst_volumes[i]->mesh().bounding_box().transformed(src_volumes[i]->get_matrix()));

    if (!total_bb.defined || !dst_instance_bb.defined)
        return;

    const Vec3d anchor = dst_matrix.inverse() * (
        Vec3d(dst_instance_bb.max(0), dst_instance_bb.min(1), dst_instance_bb.min(2)) +
        0.5 * total_bb.size() -
        dst_instance->get_transformation().get_offset());

    for (ModelVolume* v : dst_volumes)
        v->set_offset((v->get_offset() - total_bb.center()) + anchor);
}

// Clone a modifier/negative/support volume from src_object into dst_object without mutating
// src_object. Preserves config, mesh, type, emboss/SVG metadata, and appends " - copy" only
// if a volume with the same name already exists under dst_object.
inline ModelVolume* copy_volume_to_object(
    const ModelObject& src_object,
    size_t             src_vol_idx,
    ModelObject&       dst_object,
    int                dst_inst_idx = 0)
{
    if (src_vol_idx >= src_object.volumes.size())
        return nullptr;

    const ModelVolume* src_volume = src_object.volumes[src_vol_idx];
    if (src_volume == nullptr || !is_cross_object_copyable_volume_type(src_volume->type()))
        return nullptr;

    const bool has_name_collision = std::any_of(
        dst_object.volumes.begin(), dst_object.volumes.end(),
        [&src_volume](const ModelVolume* existing) {
            return existing != nullptr && existing->name == src_volume->name;
        });

    ModelVolume* dst_volume = dst_object.add_volume(*src_volume);
    dst_volume->set_new_unique_id();
    if (has_name_collision)
        dst_volume->name += " - copy";

    const ModelVolumePtrs src_list = { const_cast<ModelVolume*>(src_volume) };
    const ModelVolumePtrs dst_list = { dst_volume };
    remap_pasted_volumes_offset(dst_object, dst_inst_idx, src_list, dst_list);
    return dst_volume;
}

inline const std::unordered_set<std::string>& print_region_config_key_set()
{
    static const std::unordered_set<std::string> keys = []() {
        const t_config_option_keys k = PrintRegionConfig().keys();
        return std::unordered_set<std::string>(k.begin(), k.end());
    }();
    return keys;
}

// Bake object-level PrintRegionConfig overrides (plus "extruder") onto a MODEL_PART volume
// without overwriting keys already set on the volume (volume wins over object).
inline void bake_object_region_overrides_into_volume(ModelVolume& vol, const ModelConfig& object_cfg)
{
    if (!vol.is_model_part())
        return;

    const auto& region_keys = print_region_config_key_set();
    for (const std::string& key : object_cfg.keys()) {
        if (key != "extruder" && region_keys.find(key) == region_keys.end())
            continue;
        if (vol.config.has(key))
            continue;
        if (const ConfigOption* opt = object_cfg.option(key); opt != nullptr)
            vol.config.set_key_value(key, opt->clone());
    }
}

struct AssembleConfigMergeResult
{
    std::vector<std::string> conflicting_object_keys;
    std::vector<std::string> conflicting_layer_ranges;
};

// Merge non-region (object-level) config keys from src_object_cfg into assembly_cfg.
// PrintRegionConfig keys and "extruder" are skipped because they are baked per-volume.
// Prefers non-default values relative to default_cfg; when two sources disagree on the same
// PrintObject key, first selected object wins (unless existing matches default and incoming
// is non-default) and the key is recorded in result.conflicting_object_keys.
inline void merge_assemble_object_config(
    ModelConfig&               assembly_cfg,
    const ModelConfig&         src_object_cfg,
    const DynamicPrintConfig*  default_cfg,
    AssembleConfigMergeResult& result)
{
    const auto& region_keys = print_region_config_key_set();
    auto record_conflict = [](std::vector<std::string>& list, const std::string& key) {
        if (std::find(list.begin(), list.end(), key) == list.end())
            list.push_back(key);
    };

    for (const std::string& opt_key : src_object_cfg.keys()) {
        if (opt_key == "extruder" || region_keys.find(opt_key) != region_keys.end())
            continue;

        const ConfigOption* incoming = src_object_cfg.option(opt_key);
        std::unique_ptr<ConfigOption> fallback_opt;
        if (!incoming) {
            if (auto def_cfg = DynamicPrintConfig::new_from_defaults_keys({ opt_key }); def_cfg) {
                if (const ConfigOption* def_opt = def_cfg->option(opt_key)) {
                    fallback_opt.reset(def_opt->clone());
                    incoming = fallback_opt.get();
                }
            }
        }
        if (!incoming)
            continue;

        const ConfigOption* existing = assembly_cfg.option(opt_key);
        if (!existing) {
            assembly_cfg.set_key_value(opt_key, incoming->clone());
            continue;
        }
        if (*existing == *incoming)
            continue;

        const ConfigOption* base_opt = default_cfg ? default_cfg->option(opt_key) : nullptr;
        const bool existing_is_default = (base_opt != nullptr && *existing == *base_opt);
        const bool incoming_is_default = (base_opt != nullptr && *incoming == *base_opt);
        if (existing_is_default && !incoming_is_default)
            assembly_cfg.set_key_value(opt_key, incoming->clone());
        record_conflict(result.conflicting_object_keys, opt_key);
    }
}

// Merge layer_config_ranges from src_ranges into dst_ranges without dropping unique ranges.
// On identical [zmin, zmax] keys, merge non-conflicting options; on conflict, first wins and
// the conflict is recorded in result.conflicting_layer_ranges.
inline void merge_assemble_layer_ranges(
    t_layer_config_ranges&       dst_ranges,
    const t_layer_config_ranges& src_ranges,
    AssembleConfigMergeResult&   result)
{
    for (const auto& [range, src_cfg] : src_ranges) {
        auto it = dst_ranges.find(range);
        if (it == dst_ranges.end()) {
            dst_ranges.emplace(range, src_cfg);
            continue;
        }
        ModelConfig& dst_cfg = it->second;
        for (const std::string& key : src_cfg.keys()) {
            const ConfigOption* incoming = src_cfg.option(key);
            if (!incoming)
                continue;
            const ConfigOption* existing = dst_cfg.option(key);
            if (!existing) {
                dst_cfg.set_key_value(key, incoming->clone());
            } else if (*existing != *incoming) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "[%.2f-%.2f mm] %s", range.first, range.second, key.c_str());
                std::string label(buf);
                if (std::find(result.conflicting_layer_ranges.begin(), result.conflicting_layer_ranges.end(), label) == result.conflicting_layer_ranges.end())
                    result.conflicting_layer_ranges.push_back(std::move(label));
            }
        }
    }
}

} // namespace Slic3r
