#pragma once

#include "BoundingBox.hpp"
#include "Model.hpp"

#include <algorithm>
#include <string>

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

} // namespace Slic3r
