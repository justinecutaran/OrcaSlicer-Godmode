#pragma once

#include "BoundingBox.hpp"
#include "Config.hpp"
#include "Model.hpp"
#include "Point.hpp"
#include "PrintConfig.hpp"
#include "TriangleMesh.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <cereal/access.hpp>
#include <cereal/types/string.hpp>
#include <cereal/types/vector.hpp>

namespace Slic3r {

// Plate-scoped host for plate-level settings overrides, modifier/negative/support
// volumes, and height-range modifiers.
//
// Coordinates:
//   Plate volumes are stored in plate-local coordinates relative to the plate's
//   origin (PartPlate::get_origin()). When plates shift on the virtual bed, plate
//   volumes move with their plate automatically.
//
// Layering precedence during slicing (Print::apply):
//   Print defaults
//     -> Plate host PrintObject / PrintRegion overrides (PlateModifierHost::config())
//       -> Plate hardware/sequence overrides (PartPlate::m_config)
//         -> ModelObject config
//           -> ModelVolume config
//             -> Layer range config (object layer range wins over plate layer range)
//
// When empty (the default), is_empty() is O(1) and stock slicing/3MF paths run
// without any extra allocations or mutations.
class PlateModifierHost
{
public:
    PlateModifierHost() = default;

    PlateModifierHost(const PlateModifierHost &other) { copy_from(other); }
    PlateModifierHost &operator=(const PlateModifierHost &other)
    {
        if (this != &other)
            copy_from(other);
        return *this;
    }

    PlateModifierHost(PlateModifierHost &&) noexcept            = default;
    PlateModifierHost &operator=(PlateModifierHost &&) noexcept = default;
    ~PlateModifierHost()                                        = default;

    ModelObject *host_object()
    {
        return m_model.objects.empty() ? nullptr : m_model.objects.front();
    }

    const ModelObject *host_object() const
    {
        return m_model.objects.empty() ? nullptr : m_model.objects.front();
    }

    ModelObject *ensure_host()
    {
        if (m_model.objects.empty()) {
            ModelObject *obj = m_model.add_object();
            obj->name        = "PlateHost";
            obj->add_instance();
        }
        return m_model.objects.front();
    }

    bool is_empty() const
    {
        const ModelObject *obj = host_object();
        if (obj == nullptr)
            return true;
        return obj->config.empty() && obj->volumes.empty() && obj->layer_config_ranges.empty();
    }

    bool has_geometry_or_layers() const
    {
        const ModelObject *obj = host_object();
        if (obj == nullptr)
            return false;
        return !obj->volumes.empty() || !obj->layer_config_ranges.empty();
    }

    ModelConfig &config() { return ensure_host()->config; }

    const ModelConfig &config() const
    {
        if (const ModelObject *obj = host_object(); obj != nullptr)
            return obj->config;
        static const ModelConfig empty_cfg;
        return empty_cfg;
    }

    ModelVolumePtrs &volumes() { return ensure_host()->volumes; }

    const ModelVolumePtrs &volumes() const
    {
        if (const ModelObject *obj = host_object(); obj != nullptr)
            return obj->volumes;
        static const ModelVolumePtrs empty_vols;
        return empty_vols;
    }

    t_layer_config_ranges &layer_config_ranges() { return ensure_host()->layer_config_ranges; }

    const t_layer_config_ranges &layer_config_ranges() const
    {
        if (const ModelObject *obj = host_object(); obj != nullptr)
            return obj->layer_config_ranges;
        static const t_layer_config_ranges empty_ranges;
        return empty_ranges;
    }

    ModelVolume *add_volume(TriangleMesh &&mesh, ModelVolumeType type, const std::string &name)
    {
        ModelObject *obj = ensure_host();
        ModelVolume *vol = obj->add_volume(std::move(mesh), type);
        vol->name        = name;
        vol->set_new_unique_id();
        return vol;
    }

    ModelVolume *add_volume(const ModelVolume &other)
    {
        ModelObject *obj = ensure_host();
        ModelVolume *vol = obj->add_volume(other);
        vol->set_new_unique_id();
        return vol;
    }

    void delete_volume(size_t idx)
    {
        ModelObject *obj = host_object();
        if (obj == nullptr || idx >= obj->volumes.size())
            return;
        obj->delete_volume(idx);
    }

    void clear() { m_model.clear_objects(); }

    // Clear only config overrides (keeps volumes and height ranges intact).
    void clear_config()
    {
        if (ModelObject *obj = host_object(); obj != nullptr)
            obj->config.reset();
    }

    // Compose plate-host PrintObject/PrintRegion overrides and authoritative plate hardware/mode
    // config onto `dst`. Stale plate-sync keys mirrored in host config never override global values
    // when absent from `plate_config`, and when `spiral_mode` is active it wins over conflicting
    // wall/infill/top/support overrides deterministically.
    void apply_to_config(DynamicPrintConfig &dst, const DynamicPrintConfig &plate_config) const
    {
        if (!config().empty()) {
            DynamicPrintConfig host_cfg = config().get();
            static const char *kPlateSyncKeys[] = {
                "curr_bed_type", "skirt_start_angle", "first_layer_print_sequence",
                "first_layer_sequence_choice", "other_layers_print_sequence",
                "other_layers_sequence_choice", "print_sequence", "spiral_mode",
                "plate_bed_temp_initial_layer", "plate_bed_temp_initial_layers",
                "plate_bed_temp", "plate_z_offset"
            };
            for (const char *pk : kPlateSyncKeys)
                host_cfg.erase(pk);
            if (!host_cfg.empty()) {
                dst.apply(host_cfg, true);
                if (host_cfg.has("xy_contour_compensation")) {
                    dst.set_key_value("filament_xy_contour_compensation", new ConfigOptionFloatsNullable{ ConfigOptionFloatsNullable::nil_value() });
                    dst.set_key_value("filament_annealed_xy_contour_compensation", new ConfigOptionFloatsNullable{ ConfigOptionFloatsNullable::nil_value() });
                }
                if (host_cfg.has("xy_hole_compensation")) {
                    dst.set_key_value("filament_xy_hole_compensation", new ConfigOptionFloatsNullable{ ConfigOptionFloatsNullable::nil_value() });
                    dst.set_key_value("filament_annealed_xy_hole_compensation", new ConfigOptionFloatsNullable{ ConfigOptionFloatsNullable::nil_value() });
                }
                if (host_cfg.has("small_hole_compensation_boost")) {
                    dst.set_key_value("filament_small_hole_boost", new ConfigOptionFloatsNullable{ ConfigOptionFloatsNullable::nil_value() });
                    dst.set_key_value("filament_annealed_small_hole_boost", new ConfigOptionFloatsNullable{ ConfigOptionFloatsNullable::nil_value() });
                }
            }
        }
        dst.apply(plate_config, true);
        if (dst.has("spiral_mode") && dst.opt_bool("spiral_mode"))
            ensure_spiral_vase_compatible(dst, /*include_gui_keys=*/false);
    }

    static bool is_supported_plate_volume_type(ModelVolumeType type)
    {
        return type == ModelVolumeType::PARAMETER_MODIFIER ||
               type == ModelVolumeType::NEGATIVE_VOLUME ||
               type == ModelVolumeType::SUPPORT_BLOCKER ||
               type == ModelVolumeType::SUPPORT_ENFORCER;
    }

    // Build a deterministic fingerprint of volumes + transforms for GL cache invalidation.
    std::string volumes_fingerprint(const Vec3d &plate_origin, int selected_vol_idx) const
    {
        const ModelObject *obj = host_object();
        if (obj == nullptr || obj->volumes.empty())
            return {};
        std::string key = std::to_string(plate_origin.x()) + "," + std::to_string(plate_origin.y()) + "," +
                          std::to_string(selected_vol_idx) + ";";
        for (const ModelVolume *vol : obj->volumes) {
            if (vol == nullptr)
                continue;
            key += std::to_string(vol->id().id) + ":" + std::to_string(static_cast<int>(vol->type())) + ":";
            const Transform3d &m = vol->get_matrix();
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                    key += std::to_string(m(r, c)) + ",";
            key += std::to_string(vol->mesh().facets_count()) + ";";
        }
        return key;
    }

private:
    friend class cereal::access;

    template<class Archive> void save(Archive &ar) const
    {
        const bool has_host = !is_empty();
        ar(has_host);
        if (!has_host)
            return;

        const ModelObject *obj = host_object();
        ar(obj->config.get());

        // Height-range modifiers
        const size_t range_cnt = obj->layer_config_ranges.size();
        ar(range_cnt);
        for (const auto &[z_range, r_cfg] : obj->layer_config_ranges) {
            ar(z_range.first, z_range.second, r_cfg.get());
        }

        // Plate modifier / negative / support volumes
        const size_t vol_cnt = obj->volumes.size();
        ar(vol_cnt);
        for (const ModelVolume *vol : obj->volumes) {
            const std::string vname = vol ? vol->name : std::string();
            const int vtype = vol ? static_cast<int>(vol->type()) : static_cast<int>(ModelVolumeType::INVALID);
            ar(vname, vtype);
            if (!vol)
                continue;
            const Eigen::Matrix4d m = vol->get_matrix().matrix();
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    ar(m(r, c));
            ar(vol->config.get());
            const auto &its = vol->mesh().its;
            const size_t v_sz = its.vertices.size();
            const size_t i_sz = its.indices.size();
            ar(v_sz, i_sz);
            for (const auto &v : its.vertices)
                ar(v.x(), v.y(), v.z());
            for (const auto &tri : its.indices)
                ar(tri(0), tri(1), tri(2));
        }
    }

    template<class Archive> void load(Archive &ar)
    {
        m_model.clear_objects();
        bool has_host = false;
        ar(has_host);
        if (!has_host)
            return;

        ModelObject *obj = ensure_host();
        DynamicPrintConfig loaded_cfg;
        ar(loaded_cfg);
        if (!loaded_cfg.empty())
            obj->config.apply(loaded_cfg);

        size_t range_cnt = 0;
        ar(range_cnt);
        for (size_t i = 0; i < range_cnt; ++i) {
            coordf_t min_z = 0.0, max_z = 0.0;
            DynamicPrintConfig r_dyn;
            ar(min_z, max_z, r_dyn);
            ModelConfig r_cfg;
            r_cfg.apply(r_dyn);
            obj->layer_config_ranges.emplace(t_layer_height_range(min_z, max_z), std::move(r_cfg));
        }

        size_t vol_cnt = 0;
        ar(vol_cnt);
        for (size_t i = 0; i < vol_cnt; ++i) {
            std::string vname;
            int vtype_int = 0;
            ar(vname, vtype_int);
            const auto vtype = static_cast<ModelVolumeType>(vtype_int);
            if (vtype == ModelVolumeType::INVALID)
                continue;
            Eigen::Matrix4d m = Eigen::Matrix4d::Identity();
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    ar(m(r, c));
            DynamicPrintConfig v_dyn;
            ar(v_dyn);
            size_t v_sz = 0, i_sz = 0;
            ar(v_sz, i_sz);
            indexed_triangle_set its;
            its.vertices.resize(v_sz);
            its.indices.resize(i_sz);
            for (size_t k = 0; k < v_sz; ++k) {
                float x = 0.f, y = 0.f, z = 0.f;
                ar(x, y, z);
                its.vertices[k] = Vec3f(x, y, z);
            }
            for (size_t k = 0; k < i_sz; ++k) {
                int a = 0, b = 0, c = 0;
                ar(a, b, c);
                its.indices[k] = stl_triangle_vertex_indices(a, b, c);
            }
            ModelVolume *vol = add_volume(TriangleMesh(std::move(its)), vtype, vname);
            vol->set_transformation(Transform3d(m));
            if (!v_dyn.empty())
                vol->config.apply(v_dyn);
        }
    }

    void copy_from(const PlateModifierHost &other)
    {
        m_model.clear_objects();
        if (!other.is_empty())
            m_model = other.m_model;
    }

    Model m_model;
};

// Merge plate-level height-range modifiers with object-level height-range modifiers.
// Precedence: on any overlapping Z interval, keys set by the object range override
// keys set by the plate range; non-overlapping keys from both apply.
inline t_layer_config_ranges merge_plate_and_object_layer_ranges(
    const t_layer_config_ranges &plate_ranges,
    const t_layer_config_ranges &object_ranges)
{
    if (plate_ranges.empty())
        return object_ranges;
    if (object_ranges.empty())
        return plate_ranges;

    std::vector<coordf_t> z_points;
    z_points.reserve((plate_ranges.size() + object_ranges.size()) * 2);
    for (const auto &[range, _] : plate_ranges) {
        z_points.push_back(range.first);
        z_points.push_back(range.second);
    }
    for (const auto &[range, _] : object_ranges) {
        z_points.push_back(range.first);
        z_points.push_back(range.second);
    }
    std::sort(z_points.begin(), z_points.end());
    z_points.erase(std::unique(z_points.begin(), z_points.end(),
                               [](coordf_t a, coordf_t b) { return std::abs(a - b) <= 1e-6; }),
                   z_points.end());

    auto find_covering = [](const t_layer_config_ranges &ranges, coordf_t mid_z) -> const ModelConfig * {
        for (const auto &[range, cfg] : ranges) {
            if (mid_z >= range.first - 1e-6 && mid_z <= range.second + 1e-6)
                return &cfg;
        }
        return nullptr;
    };

    t_layer_config_ranges merged;
    for (size_t i = 0; i + 1 < z_points.size(); ++i) {
        const coordf_t z0 = z_points[i];
        const coordf_t z1 = z_points[i + 1];
        if (z1 - z0 <= 1e-6)
            continue;
        const coordf_t     mid_z = 0.5 * (z0 + z1);
        const ModelConfig *p_cfg = find_covering(plate_ranges, mid_z);
        const ModelConfig *o_cfg = find_covering(object_ranges, mid_z);
        if (p_cfg == nullptr && o_cfg == nullptr)
            continue;

        ModelConfig combined;
        if (p_cfg != nullptr)
            combined.apply(*p_cfg);
        if (o_cfg != nullptr)
            combined.apply(*o_cfg); // object overrides plate on overlap

        // Coalesce with immediately preceding interval if configs are identical.
        if (!merged.empty()) {
            auto last = std::prev(merged.end());
            if (std::abs(last->first.second - z0) <= 1e-6 && last->second.get() == combined.get()) {
                const coordf_t prev_z0 = last->first.first;
                ModelConfig    prev_cfg;
                prev_cfg.assign_config(last->second);
                merged.erase(last);
                merged.emplace(t_layer_height_range(prev_z0, z1), std::move(prev_cfg));
                continue;
            }
        }
        merged.emplace(t_layer_height_range(z0, z1), std::move(combined));
    }
    return merged;
}

// Compute the world-space bounding box of a single ModelObject instance's printable parts.
inline BoundingBoxf3 compute_instance_parts_world_bbox(const ModelObject &obj, const ModelInstance &inst)
{
    BoundingBoxf3     bbox;
    const Transform3d inst_mat = inst.get_matrix();
    for (const ModelVolume *vol : obj.volumes) {
        if (vol == nullptr || !vol->is_model_part())
            continue;
        bbox.merge(vol->mesh().transformed_bounding_box(inst_mat * vol->get_matrix()));
    }
    return bbox;
}

// Inject plate-level modifier/negative/support volumes into `dst_object` for a specific
// `inst` of `src_object`, transforming each overlapping plate volume from plate-local
// world space into `inst`'s object-local space.
//
// `preserve_volume_ids` keeps `plate_vol->id()` on the copied volume (for 1-instance objects)
// so Print::apply() keeps stable IDs across unchanged frames.
inline size_t collect_plate_modifier_volumes_for_object(
    const PlateModifierHost &host,
    const Vec3d             &plate_origin,
    const ModelObject       &src_object,
    const ModelInstance     &inst,
    ModelObject             &dst_object,
    bool                     preserve_volume_ids = true)
{
    const ModelVolumePtrs &plate_vols = host.volumes();
    if (plate_vols.empty())
        return 0;

    const BoundingBoxf3 obj_world_bbox = compute_instance_parts_world_bbox(src_object, inst);
    if (!obj_world_bbox.defined)
        return 0;

    const Transform3d inst_inv        = inst.get_matrix().inverse();
    const Transform3d plate_translate = Transform3d(Eigen::Translation3d(plate_origin));

    size_t injected = 0;
    for (const ModelVolume *plate_vol : plate_vols) {
        if (plate_vol == nullptr || !PlateModifierHost::is_supported_plate_volume_type(plate_vol->type()))
            continue;

        const Transform3d   vol_world_mat  = plate_translate * plate_vol->get_matrix();
        const BoundingBoxf3 vol_world_bbox = plate_vol->mesh().transformed_bounding_box(vol_world_mat);
        if (!vol_world_bbox.defined)
            continue;

        // Overlap culling in world space (support enforcers/blockers may sit below overhangs in Z,
        // so check XY overlap for them; check 3D overlap with small tolerance for modifiers/negatives).
        constexpr double kMargin = 1.0;
        const bool xy_overlap =
            (vol_world_bbox.max.x() + kMargin >= obj_world_bbox.min.x()) &&
            (vol_world_bbox.min.x() - kMargin <= obj_world_bbox.max.x()) &&
            (vol_world_bbox.max.y() + kMargin >= obj_world_bbox.min.y()) &&
            (vol_world_bbox.min.y() - kMargin <= obj_world_bbox.max.y());
        if (!xy_overlap)
            continue;

        if (plate_vol->type() != ModelVolumeType::SUPPORT_ENFORCER &&
            plate_vol->type() != ModelVolumeType::SUPPORT_BLOCKER) {
            const bool z_overlap =
                (vol_world_bbox.max.z() + kMargin >= obj_world_bbox.min.z()) &&
                (vol_world_bbox.min.z() - kMargin <= obj_world_bbox.max.z());
            if (!z_overlap)
                continue;
        }

        // ModelObject::add_volume(const ModelVolume&) preserves other's ObjectID via copy_id().
        ModelVolume *dst_vol = dst_object.add_volume(*plate_vol);
        dst_vol->set_transformation(inst_inv * vol_world_mat);
        if (!preserve_volume_ids)
            dst_vol->set_new_unique_id();
        ++injected;
    }
    return injected;
}

// Build a temporary Model for Print::apply() that injects plate-level modifier/negative/
// support volumes and height-range modifiers ONLY onto objects belonging to the given plate,
// without mutating `src_model`.
//
// Returns nullptr when `host` has no volumes and no height ranges (caller passes `src_model`
// directly with zero overhead).
inline std::unique_ptr<Model> build_plate_augmented_model(
    const Model                         &src_model,
    const PlateModifierHost             &host,
    const Vec3d                         &plate_origin,
    const std::set<std::pair<int, int>> &plate_obj_instances)
{
    if (!host.has_geometry_or_layers())
        return nullptr;

    // Model copy constructor preserves all ObjectIDs (Model, ModelObject, ModelVolume, ModelInstance).
    auto dst = std::make_unique<Model>(src_model);

    const bool has_plate_vols   = !host.volumes().empty();
    const bool has_plate_layers = !host.layer_config_ranges().empty();

    std::vector<ModelObject *> extra_split_objects;
    std::vector<size_t>        indices_to_erase;

    for (size_t obj_idx = 0; obj_idx < src_model.objects.size(); ++obj_idx) {
        const ModelObject *src_obj = src_model.objects[obj_idx];
        ModelObject       *dst_obj = dst->objects[obj_idx];
        if (src_obj == nullptr || dst_obj == nullptr)
            continue;

        // Collect printable instance indices of this object that live on this plate.
        std::vector<size_t> on_plate_insts;
        for (size_t inst_idx = 0; inst_idx < src_obj->instances.size(); ++inst_idx) {
            if (plate_obj_instances.count(std::make_pair(static_cast<int>(obj_idx), static_cast<int>(inst_idx))) > 0 &&
                src_obj->instances[inst_idx] != nullptr && src_obj->instances[inst_idx]->printable) {
                on_plate_insts.push_back(inst_idx);
            }
        }

        if (on_plate_insts.empty())
            continue; // Not on this plate: leave untouched.

        if (!has_plate_vols || on_plate_insts.size() == 1) {
            if (has_plate_layers)
                dst_obj->layer_config_ranges =
                    merge_plate_and_object_layer_ranges(host.layer_config_ranges(), dst_obj->layer_config_ranges);

            if (has_plate_vols) {
                const ModelInstance *inst = src_obj->instances[on_plate_insts.front()];
                collect_plate_modifier_volumes_for_object(host, plate_origin, *src_obj, *inst, *dst_obj, true);
            }
            dst_obj->invalidate_bounding_box();
        } else {
            // Multiple printable instances of the same ModelObject on this plate with spatial
            // plate modifiers: split into per-instance temporary ModelObjects so each instance
            // receives its exact world-space modifier transform.
            indices_to_erase.push_back(obj_idx);
            for (size_t inst_idx : on_plate_insts) {
                ModelObject *split = dst->add_object(*src_obj);
                split->clear_instances();
                split->add_instance(*src_obj->instances[inst_idx]);

                if (has_plate_layers)
                    split->layer_config_ranges =
                        merge_plate_and_object_layer_ranges(host.layer_config_ranges(), split->layer_config_ranges);

                collect_plate_modifier_volumes_for_object(
                    host, plate_origin, *src_obj, *src_obj->instances[inst_idx], *split, false);
                split->invalidate_bounding_box();
                extra_split_objects.push_back(split);
            }
        }
    }

    // Remove replaced multi-instance originals (iterate in reverse so indices stay valid).
    for (auto it = indices_to_erase.rbegin(); it != indices_to_erase.rend(); ++it)
        dst->delete_object(*it);

    return dst;
}

// Named physical build-plate hardware & thermal profile (FEAT-2).
struct PlateHardwarePreset
{
    std::string name;
    BedType     bed_type                = btDefault; // btDefault = do not change curr_bed_type
    int         bed_temp_initial_layer  = 0;         // 0 = inherit filament
    int         bed_temp_initial_layers = 1;         // 1 = standard first layer only
    int         bed_temp                = 0;         // 0 = inherit filament
    double      z_offset                = 0.0;       // mm (+ raises nozzle, - lowers)
    bool        is_builtin              = false;

    static std::vector<PlateHardwarePreset> builtin_presets()
    {
        return {
            { "Default (Filament / Machine)", btDefault, 0,  1, 0,  0.0,   true },
            { "Textured PEI",                 btPTE,     65, 2, 60, -0.02, true },
            { "Smooth PEI / High Temp",       btPEI,     60, 2, 55,  0.00, true },
            { "CryoGrip / Cool Plate",        btPC,      45, 2, 35,  0.00, true },
            { "Smooth PEO / Carbon",          btPEI,     65, 3, 60, -0.01, true },
        };
    }

    // Compact locale-independent serialization for AppConfig persistence:
    // "<bed_type_int>|<initial_temp>|<initial_layers>|<normal_temp>|<z_offset>"
    std::string serialize_fields() const
    {
        std::ostringstream oss;
        oss.imbue(std::locale::classic());
        oss << static_cast<int>(bed_type) << '|'
            << bed_temp_initial_layer << '|'
            << bed_temp_initial_layers << '|'
            << bed_temp << '|'
            << std::fixed << std::setprecision(4) << z_offset;
        return oss.str();
    }

    static std::optional<PlateHardwarePreset> deserialize_fields(const std::string &preset_name, const std::string &raw)
    {
        std::vector<std::string> parts;
        std::istringstream iss(raw);
        std::string tok;
        while (std::getline(iss, tok, '|'))
            parts.push_back(tok);
        if (parts.size() != 5)
            return std::nullopt;
        try {
            PlateHardwarePreset p;
            p.name                    = preset_name;
            const int bt              = std::stoi(parts[0]);
            p.bed_type                = (bt >= static_cast<int>(btDefault) && bt < static_cast<int>(btCount))
                                            ? static_cast<BedType>(bt)
                                            : btDefault;
            p.bed_temp_initial_layer  = std::clamp(std::stoi(parts[1]), 0, 150);
            p.bed_temp_initial_layers = std::clamp(std::stoi(parts[2]), 1, 50);
            p.bed_temp                = std::clamp(std::stoi(parts[3]), 0, 150);
            std::istringstream zss(parts[4]);
            zss.imbue(std::locale::classic());
            double z = 0.0;
            if (!(zss >> z))
                return std::nullopt;
            p.z_offset   = std::clamp(z, -2.0, 2.0);
            p.is_builtin = false;
            return p;
        } catch (...) {
            return std::nullopt;
        }
    }
};

// Parse the last active `G29.1 Z<value>` command from processed start G-code
// (ignoring comments after `;`). Returns 0.0 when no `G29.1 Z...` command is present.
inline double parse_last_g29_1_z_offset(const std::string &gcode)
{
    double last_z = 0.0;
    std::istringstream iss(gcode);
    std::string line;
    while (std::getline(iss, line)) {
        const size_t comment_pos = line.find(';');
        if (comment_pos != std::string::npos)
            line.resize(comment_pos);

        size_t pos = 0;
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos])))
            ++pos;
        if (pos + 5 > line.size())
            continue;
        if ((line[pos] != 'G' && line[pos] != 'g') || line.compare(pos + 1, 4, "29.1") != 0)
            continue;
        const size_t after_cmd = pos + 5;
        if (after_cmd < line.size() && !std::isspace(static_cast<unsigned char>(line[after_cmd])))
            continue;

        // Locate Z parameter on the G29.1 line.
        for (size_t i = after_cmd; i < line.size(); ++i) {
            if (line[i] == 'Z' || line[i] == 'z') {
                const char *start = line.c_str() + i + 1;
                char       *end   = nullptr;
                const double val  = std::strtod(start, &end);
                if (end != start && std::isfinite(val))
                    last_z = val;
                break;
            }
        }
    }
    return last_z;
}

// Persistent per-(printer, BedType) hardware & Z-offset profile (FEAT-4).
// Stored in AppConfig under section "bed_type_profiles", keyed by
//   "<printer_key>::bt::<int(BedType)>"       for built-in bed types
//   "<printer_key>::custom::<custom_name>"    for user-defined aftermarket plates
//   "<printer_key>::active_custom"            for currently selected custom plate name
enum class BedTypeZOffsetMode : uint8_t
{
    Additive = 0, // Adds to any G29.1 Z in machine_start_gcode
    Override = 1, // Replaces machine_start_gcode G29.1 Z with exact z_offset_mm
};

inline std::string bed_type_display_label(BedType bt)
{
    if (bt == btDefault)
        return "Default";
    const ConfigOptionDef *def = print_config_def.get("curr_bed_type");
    const int idx = static_cast<int>(bt) - 1;
    if (def && idx >= 0 && static_cast<size_t>(idx) < def->enum_labels.size())
        return def->enum_labels[idx];
    return "Bed Type " + std::to_string(static_cast<int>(bt));
}

struct BedTypeHardwareProfile
{
    std::string        name;                     // Custom plate name (or empty for built-in BedType)
    BedType            base_bed_type           = btDefault;
    double             z_offset_mm             = 0.0;
    BedTypeZOffsetMode z_offset_mode           = BedTypeZOffsetMode::Additive;
    int                bed_temp_initial_layer  = 0; // 0 = inherit filament (or apply delta)
    int                bed_temp_initial_layers = 1; // 1 = standard first layer only
    int                bed_temp                = 0; // 0 = inherit filament (or apply delta)
    int                bed_temp_delta          = 0; // -50..+50 C relative adjustment when explicit temp == 0
    bool               is_custom               = false;

    static constexpr const char *kAppConfigSection = "bed_type_profiles";

    bool is_default() const
    {
        return std::abs(z_offset_mm) <= EPSILON &&
               z_offset_mode == BedTypeZOffsetMode::Additive &&
               bed_temp_initial_layer == 0 &&
               bed_temp_initial_layers <= 1 &&
               bed_temp == 0 &&
               bed_temp_delta == 0;
    }

    std::string display_name() const
    {
        if (is_custom && !name.empty())
            return name;
        return bed_type_display_label(base_bed_type);
    }

    static std::string canonical_printer_key(const DynamicPrintConfig &cfg)
    {
        if (const auto *opt = cfg.opt<ConfigOptionString>("printer_model"); opt && !opt->value.empty())
            return opt->value;
        if (const auto *opt = cfg.opt<ConfigOptionString>("printer_settings_id"); opt && !opt->value.empty())
            return opt->value;
        return "default";
    }

    static std::string builtin_storage_key(const std::string &printer_key, BedType bt)
    {
        return printer_key + "::bt::" + std::to_string(static_cast<int>(bt));
    }

    static std::string custom_storage_key(const std::string &printer_key, const std::string &plate_name)
    {
        return printer_key + "::custom::" + plate_name;
    }

    static std::string active_custom_storage_key(const std::string &printer_key)
    {
        return printer_key + "::active_custom";
    }

    // Locale-independent serialization:
    // "<base_bed_type>|<z_offset_mm>|<z_mode_int>|<t_init>|<t_hold_layers>|<t_other>|<t_delta>"
    std::string serialize_fields() const
    {
        std::ostringstream oss;
        oss.imbue(std::locale::classic());
        oss << static_cast<int>(base_bed_type) << '|'
            << std::fixed << std::setprecision(4) << z_offset_mm << '|'
            << static_cast<int>(z_offset_mode) << '|'
            << bed_temp_initial_layer << '|'
            << bed_temp_initial_layers << '|'
            << bed_temp << '|'
            << bed_temp_delta;
        return oss.str();
    }

    static std::optional<BedTypeHardwareProfile> deserialize_fields(const std::string &profile_name, bool custom, const std::string &raw)
    {
        std::vector<std::string> parts;
        std::istringstream iss(raw);
        std::string tok;
        while (std::getline(iss, tok, '|'))
            parts.push_back(tok);
        if (parts.size() != 7)
            return std::nullopt;
        try {
            BedTypeHardwareProfile p;
            p.name      = profile_name;
            p.is_custom = custom;
            const int bt = std::stoi(parts[0]);
            p.base_bed_type = (bt >= static_cast<int>(btDefault) && bt < static_cast<int>(btCount))
                                  ? static_cast<BedType>(bt)
                                  : btPEI;
            std::istringstream zss(parts[1]);
            zss.imbue(std::locale::classic());
            double z = 0.0;
            if (!(zss >> z) || !std::isfinite(z))
                return std::nullopt;
            p.z_offset_mm = std::clamp(z, -2.0, 2.0);
            const int mode_int = std::stoi(parts[2]);
            p.z_offset_mode = (mode_int == static_cast<int>(BedTypeZOffsetMode::Override))
                                  ? BedTypeZOffsetMode::Override
                                  : BedTypeZOffsetMode::Additive;
            p.bed_temp_initial_layer  = std::clamp(std::stoi(parts[3]), 0, 150);
            p.bed_temp_initial_layers = std::clamp(std::stoi(parts[4]), 1, 50);
            p.bed_temp                = std::clamp(std::stoi(parts[5]), 0, 150);
            p.bed_temp_delta          = std::clamp(std::stoi(parts[6]), -50, 50);
            return p;
        } catch (...) {
            return std::nullopt;
        }
    }
};

inline std::vector<BedTypeHardwareProfile> list_custom_bed_type_profiles(
    const std::map<std::string, std::string> &section,
    const std::string                        &printer_key)
{
    std::vector<BedTypeHardwareProfile> out;
    const std::string prefix = printer_key + "::custom::";
    for (const auto &[k, v] : section) {
        if (k.size() > prefix.size() && k.compare(0, prefix.size(), prefix) == 0) {
            const std::string cname = k.substr(prefix.size());
            if (auto p = BedTypeHardwareProfile::deserialize_fields(cname, true, v))
                out.push_back(std::move(*p));
        }
    }
    return out;
}

inline std::optional<BedTypeHardwareProfile> lookup_active_bed_type_profile(
    const std::map<std::string, std::string> &section,
    const std::string                        &printer_key,
    BedType                                   active_bed_type,
    bool                                      plate_has_explicit_bed_type)
{
    if (!plate_has_explicit_bed_type) {
        if (auto it = section.find(BedTypeHardwareProfile::active_custom_storage_key(printer_key));
            it != section.end() && !it->second.empty()) {
            const std::string ckey = BedTypeHardwareProfile::custom_storage_key(printer_key, it->second);
            if (auto cit = section.find(ckey); cit != section.end()) {
                if (auto p = BedTypeHardwareProfile::deserialize_fields(it->second, true, cit->second)) {
                    if (p->base_bed_type == active_bed_type || active_bed_type == btDefault)
                        return p;
                }
            }
        }
    }
    if (active_bed_type > btDefault && active_bed_type < btCount) {
        const std::string bkey = BedTypeHardwareProfile::builtin_storage_key(printer_key, active_bed_type);
        if (auto it = section.find(bkey); it != section.end()) {
            if (auto p = BedTypeHardwareProfile::deserialize_fields(bed_type_display_label(active_bed_type), false, it->second)) {
                p->base_bed_type = active_bed_type;
                return p;
            }
        }
    }
    return std::nullopt;
}

// Resolved Z-offset metadata passed to GCode export so Bambu Lab G29.1 Z emission
// supports both Additive and Override modes and writes a transparent provenance comment.
struct PlateZOffsetContext
{
    bool               active              = false;
    bool               from_plate_override = false;
    BedTypeZOffsetMode z_mode              = BedTypeZOffsetMode::Additive;
    double             z_offset_mm         = 0.0;
    std::string        source_label;

    bool operator==(const PlateZOffsetContext &rhs) const
    {
        return active == rhs.active &&
               from_plate_override == rhs.from_plate_override &&
               z_mode == rhs.z_mode &&
               std::abs(z_offset_mm - rhs.z_offset_mm) <= 1e-6 &&
               source_label == rhs.source_label;
    }
    bool operator!=(const PlateZOffsetContext &rhs) const { return !(*this == rhs); }
};

struct ResolvedBblG29Z
{
    bool        should_emit = false;
    double      total_z     = 0.0;
    std::string comment;
};

inline ResolvedBblG29Z resolve_bbl_g29_1_z(
    double                     base_g29_z,
    const PlateZOffsetContext &ctx,
    double                     fallback_plate_z_offset)
{
    ResolvedBblG29Z out;
    char buf[256];
    if (ctx.active) {
        const std::string label = ctx.source_label.empty() ? "Plate Z" : ctx.source_label;
        if (ctx.z_mode == BedTypeZOffsetMode::Override) {
            out.should_emit = true;
            out.total_z     = ctx.z_offset_mm;
            std::snprintf(buf, sizeof(buf),
                          "Z compensation: %s override %+.3f mm (replaces start G-code %+.3f mm)",
                          label.c_str(), ctx.z_offset_mm, base_g29_z);
            out.comment = buf;
            return out;
        }
        if (std::abs(ctx.z_offset_mm) > EPSILON) {
            out.should_emit = true;
            out.total_z     = base_g29_z + ctx.z_offset_mm;
            std::snprintf(buf, sizeof(buf),
                          "Z compensation: base %+.3f + %s %+.3f mm",
                          base_g29_z, label.c_str(), ctx.z_offset_mm);
            out.comment = buf;
            return out;
        }
        return out;
    }
    if (std::abs(fallback_plate_z_offset) > EPSILON) {
        out.should_emit = true;
        out.total_z     = base_g29_z + fallback_plate_z_offset;
        std::snprintf(buf, sizeof(buf), "plate Z compensation (%+.3f mm)", fallback_plate_z_offset);
        out.comment = buf;
    }
    return out;
}

// Resolve effective plate hardware settings with strict 3-tier precedence:
//   Plate N override (plate_config) > Persistent BedType profile (bed_profile) > Filament / Start G-code default.
inline void resolve_plate_hardware_config(
    DynamicPrintConfig           &dst,
    const DynamicPrintConfig     &plate_config,
    const BedTypeHardwareProfile *bed_profile,
    PlateZOffsetContext          *z_ctx_out = nullptr)
{
    PlateZOffsetContext ctx;

    // 1. Z-offset resolution
    const bool plate_has_z = plate_config.has("plate_z_offset") &&
                             std::abs(plate_config.opt_float("plate_z_offset")) > EPSILON;
    if (plate_has_z) {
        const double z = plate_config.opt_float("plate_z_offset");
        dst.set_key_value("plate_z_offset", new ConfigOptionFloat(z));
        ctx.active              = true;
        ctx.from_plate_override = true;
        ctx.z_mode              = BedTypeZOffsetMode::Additive;
        ctx.z_offset_mm         = z;
        ctx.source_label        = "Plate override";
    } else if (bed_profile != nullptr &&
               (std::abs(bed_profile->z_offset_mm) > EPSILON ||
                bed_profile->z_offset_mode == BedTypeZOffsetMode::Override)) {
        dst.set_key_value("plate_z_offset", new ConfigOptionFloat(bed_profile->z_offset_mm));
        ctx.active              = true;
        ctx.from_plate_override = false;
        ctx.z_mode              = bed_profile->z_offset_mode;
        ctx.z_offset_mm         = bed_profile->z_offset_mm;
        ctx.source_label        = bed_profile->display_name();
    } else {
        dst.set_key_value("plate_z_offset", new ConfigOptionFloat(0.0));
    }

    // 2. Bed temperature schedule resolution
    const bool plate_has_t0 = plate_config.has("plate_bed_temp_initial_layer") &&
                              plate_config.opt_int("plate_bed_temp_initial_layer") > 0;
    const bool plate_has_nl = plate_config.has("plate_bed_temp_initial_layers") &&
                              plate_config.opt_int("plate_bed_temp_initial_layers") > 1;
    const bool plate_has_tn = plate_config.has("plate_bed_temp") &&
                              plate_config.opt_int("plate_bed_temp") > 0;

    if (!plate_has_nl && bed_profile != nullptr && bed_profile->bed_temp_initial_layers > 1)
        dst.set_key_value("plate_bed_temp_initial_layers", new ConfigOptionInt(bed_profile->bed_temp_initial_layers));

    const BedType active_bt = dst.has("curr_bed_type") ? dst.opt_enum<BedType>("curr_bed_type") : btPEI;

    if (!plate_has_t0 && bed_profile != nullptr) {
        if (bed_profile->bed_temp_initial_layer > 0) {
            dst.set_key_value("plate_bed_temp_initial_layer", new ConfigOptionInt(bed_profile->bed_temp_initial_layer));
        } else if (bed_profile->bed_temp_delta != 0) {
            const std::string key = get_bed_temp_1st_layer_key(active_bt);
            if (const auto *opt = dst.opt<ConfigOptionInts>(key); opt && !opt->values.empty() && opt->values.front() > 0) {
                const int adjusted = std::clamp(opt->values.front() + bed_profile->bed_temp_delta, 0, 150);
                if (adjusted > 0)
                    dst.set_key_value("plate_bed_temp_initial_layer", new ConfigOptionInt(adjusted));
            }
        }
    }

    if (!plate_has_tn && bed_profile != nullptr) {
        if (bed_profile->bed_temp > 0) {
            dst.set_key_value("plate_bed_temp", new ConfigOptionInt(bed_profile->bed_temp));
        } else if (bed_profile->bed_temp_delta != 0) {
            const std::string key = get_bed_temp_key(active_bt);
            if (const auto *opt = dst.opt<ConfigOptionInts>(key); opt && !opt->values.empty() && opt->values.front() > 0) {
                const int adjusted = std::clamp(opt->values.front() + bed_profile->bed_temp_delta, 0, 150);
                if (adjusted > 0)
                    dst.set_key_value("plate_bed_temp", new ConfigOptionInt(adjusted));
            }
        }
    }

    if (z_ctx_out != nullptr)
        *z_ctx_out = std::move(ctx);
}

} // namespace Slic3r
