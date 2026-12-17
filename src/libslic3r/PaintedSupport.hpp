#pragma once

#include "BoundingBox.hpp"
#include "Geometry/SupportPaintSelector.hpp"
#include "Point.hpp"
#include "Polygon.hpp"
#include "TriangleMesh.hpp"
#include "libslic3r.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {

enum class PaintedSupportKind : uint8_t {
    Normal        = 0,
    Tree          = 1,
    SolidLineWall = 2,
    TriangularFin = 3,
    WallGusset    = 4,
};

enum class FaceProjectionMode : uint8_t {
    Perimeter              = 0,
    Centerline             = 1,
    PerimeterAndCenterline = 2,
};

enum class FacePerimeterMergeMode : uint8_t {
    MergeSharedSeam    = 0,
    OuterPerimeterOnly = 1,
};

enum class TriangularLongitudinalMode : uint8_t {
    Continuous = 0,
    Finned     = 1,
};

// Object-local 3D sample along a painted edge/curve/face boundary/wall span.
struct PaintedSupportSample {
    Vec3f pos_obj    { Vec3f::Zero() };
    Vec3f normal_obj { 0.f, 0.f, -1.f };

    bool operator==(const PaintedSupportSample &rhs) const
    {
        return (pos_obj - rhs.pos_obj).norm() < float(EPSILON) &&
               (normal_obj - rhs.normal_obj).norm() < float(EPSILON);
    }
    bool operator!=(const PaintedSupportSample &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(pos_obj, normal_obj);
    }
};

struct PaintedSupportPolyline {
    std::vector<PaintedSupportSample> samples;
    bool                              closed { false };

    bool operator==(const PaintedSupportPolyline &rhs) const
    {
        return closed == rhs.closed && samples == rhs.samples;
    }
    bool operator!=(const PaintedSupportPolyline &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(samples, closed);
    }
};

struct SolidLineWallParams {
    float                  top_z_distance_mm         { 0.20f };
    float                  bottom_z_distance_mm      { 0.20f };
    int                    line_count                { 1 };
    float                  line_width_mm             { 0.0f };  // 0 = inherit support_line_width
    float                  edge_xy_offset_mm         { 0.0f };
    float                  xy_clearance_mm           { 0.35f };
    bool                   conformal_top             { true };
    bool                   exact_top_z               { true };
    bool                   build_plate_only          { true };
    bool                   alternate_layer_direction { true };
    float                  end_return_length_mm      { 0.0f };
    float                  base_foot_width_mm        { 1.5f };
    int                    base_foot_layers          { 2 };
    float                  stiffener_rib_spacing_mm  { 0.0f };  // 0 = off
    float                  stiffener_rib_length_mm   { 1.5f };
    float                  wave_amplitude_mm         { 0.0f };  // 0 = off
    float                  wave_wavelength_mm        { 6.0f };
    float                  wave_taper_top_mm         { 1.5f };
    FaceProjectionMode     face_projection_mode      { FaceProjectionMode::Perimeter };
    FacePerimeterMergeMode face_perimeter_merge_mode { FacePerimeterMergeMode::MergeSharedSeam };

    bool operator==(const SolidLineWallParams &rhs) const;
    bool operator!=(const SolidLineWallParams &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(top_z_distance_mm, bottom_z_distance_mm, line_count, line_width_mm,
           edge_xy_offset_mm, xy_clearance_mm, conformal_top, exact_top_z,
           build_plate_only, alternate_layer_direction, end_return_length_mm,
           base_foot_width_mm, base_foot_layers, stiffener_rib_spacing_mm,
           stiffener_rib_length_mm, wave_amplitude_mm, wave_wavelength_mm,
           wave_taper_top_mm, face_projection_mode, face_perimeter_merge_mode);
    }
};

struct TriangularFinParams {
    int                        leg_count                 { 3 };
    bool                       include_center_leg        { false };
    float                      leg_angle_deg             { 25.0f };
    TriangularLongitudinalMode longitudinal_mode         { TriangularLongitudinalMode::Finned };
    float                      fin_length_mm             { 6.0f };
    float                      fin_tip_length_mm         { 0.0f };
    float                      fin_spacing_mm            { 10.0f };
    int                        leg_line_count            { 1 };
    float                      line_width_mm             { 0.0f };  // 0 = inherit support_line_width
    float                      top_z_distance_mm         { 0.20f };
    float                      bottom_z_distance_mm      { 0.20f };
    float                      xy_clearance_mm           { 0.35f };
    float                      tie_bar_interval_mm       { 0.0f };  // 0 = off
    float                      base_foot_width_mm        { 1.0f };
    int                        base_foot_layers          { 2 };
    bool                       exact_top_z               { true };
    bool                       build_plate_only          { true };
    bool                       alternate_layer_direction { true };

    bool operator==(const TriangularFinParams &rhs) const;
    bool operator!=(const TriangularFinParams &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(leg_count, include_center_leg, leg_angle_deg, longitudinal_mode,
           fin_length_mm, fin_tip_length_mm, fin_spacing_mm, leg_line_count,
           line_width_mm, top_z_distance_mm, bottom_z_distance_mm, xy_clearance_mm,
           tie_bar_interval_mm, base_foot_width_mm, base_foot_layers,
           exact_top_z, build_plate_only, alternate_layer_direction);
    }
};

struct WallGussetParams {
    float gusset_spacing_mm         { 15.0f };
    float edge_margin_mm            { 3.0f };
    float length_from_face_mm       { 6.0f };  // 0 = auto-detect from overhanging lip width
    float gusset_angle_deg          { 45.0f };
    float max_height_mm             { 0.0f };  // 0 = derive from length / tan(angle)
    int   gusset_line_count         { 2 };
    float line_width_mm             { 0.0f };  // 0 = inherit support_line_width
    float top_z_distance_mm         { 0.20f };
    bool  exact_top_z               { true };
    float top_lip_flat_mm           { 0.8f };
    float wall_xy_gap_mm            { 0.25f };
    float wall_anchor_height_mm     { 3.0f };
    float wall_anchor_gap_mm        { 0.0f };
    float wall_tack_tab_interval_mm { 10.0f }; // 0 = off
    float wall_tack_tab_height_mm   { 1.0f };
    float top_contact_pad_length_mm { 0.0f };
    bool  alternate_layer_direction { true };

    bool operator==(const WallGussetParams &rhs) const;
    bool operator!=(const WallGussetParams &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(gusset_spacing_mm, edge_margin_mm, length_from_face_mm, gusset_angle_deg,
           max_height_mm, gusset_line_count, line_width_mm, top_z_distance_mm,
           exact_top_z, top_lip_flat_mm, wall_xy_gap_mm, wall_anchor_height_mm,
           wall_anchor_gap_mm, wall_tack_tab_interval_mm, wall_tack_tab_height_mm,
           top_contact_pad_length_mm, alternate_layer_direction);
    }
};

struct TypedZoneSupportParams {
    // Normal styles: "default" | "grid" | "snug"
    // Tree styles:   "default" | "tree_organic" | "tree_slim" | "tree_strong" | "tree_hybrid"
    std::string style                     { "default" };
    float       top_z_distance_mm         { -1.0f }; // < 0 = inherit object
    int         interface_top_layers      { -1 };    // < 0 = inherit object
    float       tree_branch_angle_deg     { -1.0f }; // < 0 = inherit object
    int         build_plate_only_override { -1 };    // -1 = inherit, 0 = false, 1 = true

    bool operator==(const TypedZoneSupportParams &rhs) const;
    bool operator!=(const TypedZoneSupportParams &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(style, top_z_distance_mm, interface_top_layers,
           tree_branch_angle_deg, build_plate_only_override);
    }
};

struct PaintedSupportEntity {
    uint32_t                            id   { 0 };
    std::string                         name;
    PaintedSupportKind                  kind { PaintedSupportKind::SolidLineWall };
    std::vector<PaintedSupportPolyline> polylines;
    // Used by Normal / Tree painted zones and WallGusset face metadata (all in object-local 3D space).
    std::vector<Vec3f>                  region_points_obj;
    BoundingBoxf3                       region_bbox_obj;
    Polygons                            overhang_footprint_xy;
    // For WallGusset: available wall bottom Z in object-local space & auto-detected lip reach (mm).
    float                               wall_bottom_z_obj   { 0.0f };
    float                               auto_lip_reach_mm   { 0.0f };
    int                                 volume_index        { -1 };
    std::vector<int>                    selected_facets;

    SolidLineWallParams                 solid_wall;
    TriangularFinParams                 tri_fin;
    WallGussetParams                    wall_gusset;
    TypedZoneSupportParams              zone_params;

    void transform(const Transform3d &trsf);
    void translate(const Vec3d &delta);
    void scale(const Vec3d &versor);
    void rotate(double angle, Axis axis);
    void rotate(double angle, const Vec3d &axis);
    void mirror(Axis axis);

    bool operator==(const PaintedSupportEntity &rhs) const;
    bool operator!=(const PaintedSupportEntity &rhs) const { return !(*this == rhs); }

    template<class Archive>
    void serialize(Archive &ar)
    {
        ar(id, name, kind, polylines, region_points_obj, region_bbox_obj,
           overhang_footprint_xy, wall_bottom_z_obj, auto_lip_reach_mm,
           volume_index, selected_facets, solid_wall, tri_fin, wall_gusset, zone_params);
    }
};

using PaintedSupportEntities = std::vector<PaintedSupportEntity>;

struct TriangularFinOverlapCheck {
    bool   warns             { false };
    double lateral_step_mm   { 0.0 };
    double effective_width_mm{ 0.0 };
    double max_safe_step_mm  { 0.0 };
};

// Evaluates inter-layer overlap safety for slanted TriangularFin legs:
// warns whenever h * tan(theta) > 0.65 * (leg_line_count * line_width_mm).
TriangularFinOverlapCheck check_triangular_fin_overlap_warning(
    double layer_height_mm,
    double leg_angle_deg,
    int    leg_line_count,
    double line_width_mm);

// Extracts 3D polylines in object-local space from one or more selected face groups (each group
// is a vector of facet indices belonging to a clicked face patch).
// - Perimeter mode with MergeSharedSeam keeps shared edges between neighboring selected face groups
//   as one single deduplicated boundary edge (never emitting 2x walls along the shared seam).
// - Perimeter mode with OuterPerimeterOnly dissolves internal shared seams between neighboring groups.
// - Centerline mode computes a smooth XY medial-axis spine across the unioned selected faces via
//   Geometry::MedialAxis (with corner-spur pruning) and lifts every sample back onto the 3D face patch.
std::vector<PaintedSupportPolyline> extract_face_patch_polylines(
    const indexed_triangle_set         &its,
    const std::vector<std::vector<int>>&face_groups,
    const Transform3d                  &vol_to_obj,
    const Transform3d                  &obj_to_world_rot,
    FaceProjectionMode                  proj_mode,
    FacePerimeterMergeMode              merge_mode,
    double                              line_width_mm = 0.42);

// Extracts the top wall span curve, outward wall normals, available wall bottom Z, and
// auto-detected overhanging lip reach from a selected vertical wall face patch (for WallGusset).
struct WallGussetFaceExtract {
    bool                                valid { false };
    std::vector<PaintedSupportPolyline> top_spans;
    float                               wall_bottom_z_obj { 0.0f };
    float                               auto_lip_reach_mm { 0.0f };
    Vec3f                               avg_wall_normal_obj { 1.f, 0.f, 0.f };
};

WallGussetFaceExtract extract_wall_gusset_span_from_face(
    const indexed_triangle_set &its,
    const std::vector<int>     &wall_facets,
    const Transform3d          &vol_to_obj,
    const Transform3d          &obj_to_world_rot);

// JSON serialization helpers used by 3MF persistence (Metadata/painted_supports.config).
std::string painted_supports_entities_to_json(const PaintedSupportEntities &entities);
PaintedSupportEntities painted_supports_entities_from_json(const std::string &json_str);

const char* painted_support_kind_to_string(PaintedSupportKind kind);
PaintedSupportKind painted_support_kind_from_string(const std::string &s);

} // namespace Slic3r
