#include <catch2/catch_all.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PaintedSupport.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Support/CustomPaintedSupport.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Slic3r;

namespace {

// Build an inverted L-bridge overhang:
//   Vertical post: x in [0, 8],  y in [0, 20], z in [0, 20]
//   Overhang deck: x in [8, 28], y in [0, 20], z in [14, 20] (underside ceiling at z = 14 mm)
Model make_overhang_bracket_model()
{
    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "overhang_bracket";

    TriangleMesh post = make_cube(8.0, 20.0, 20.0);
    TriangleMesh deck = make_cube(20.0, 20.0, 6.0);
    deck.translate(8.0f, 0.0f, 14.0f);
    post.merge(deck);

    ModelVolume *vol = mo->add_volume(post);
    vol->name = "bracket";
    vol->set_type(ModelVolumeType::MODEL_PART);
    ModelInstance *inst = mo->add_instance();
    inst->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->invalidate_bounding_box();
    return model;
}

DynamicPrintConfig make_base_config(bool enable_support = false)
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("enable_support", new ConfigOptionBool(enable_support));
    cfg.set_key_value("raft_layers", new ConfigOptionInt(0));
    cfg.set_key_value("support_type", new ConfigOptionEnum<SupportType>(stNormalAuto));
    cfg.set_key_value("support_object_xy_distance", new ConfigOptionFloat(0.35));
    cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btNoBrim));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));
    return cfg;
}

void collect_paths(const ExtrusionEntity *ee, std::vector<const ExtrusionPath *> &out)
{
    if (!ee)
        return;
    if (ee->is_collection()) {
        if (const auto *col = dynamic_cast<const ExtrusionEntityCollection *>(ee))
            for (const ExtrusionEntity *c : col->entities)
                collect_paths(c, out);
        return;
    }
    if (const auto *p = dynamic_cast<const ExtrusionPath *>(ee))
        out.push_back(p);
}

void slice_print(Print &print, Model &model, const DynamicPrintConfig &cfg)
{
    print.apply(model, cfg);
    print.process();
}

} // namespace

TEST_CASE("CustomPaintedSupports: SolidLineWall single-pass, alternating direction, exact_top_z, zero auto spill", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    ModelObject *mo = model.objects.front();

    // Paint a 1-line SolidLineWall along x = 22 (under the overhang deck at z = 14 mm, y in [2, 18]).
    PaintedSupportEntity sw;
    sw.id = mo->next_painted_support_id();
    sw.kind = PaintedSupportKind::SolidLineWall;
    sw.solid_wall.line_count = 1;
    sw.solid_wall.top_z_distance_mm = 0.25f;
    sw.solid_wall.exact_top_z = true;
    sw.solid_wall.alternate_layer_direction = true;
    sw.solid_wall.base_foot_width_mm = 0.0f;
    sw.solid_wall.end_return_length_mm = 0.0f;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(22.0f,  2.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    pl.samples.push_back({ Vec3f(22.0f, 18.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    sw.polylines.push_back(std::move(pl));
    mo->painted_supports.push_back(std::move(sw));

    // Global enable_support = false: ONLY the custom painted wall should appear!
    DynamicPrintConfig cfg = make_base_config(/*enable_support=*/false);
    Print print;
    slice_print(print, model, cfg);

    REQUIRE(print.objects().size() == 1);
    const PrintObject *po = print.objects().front();
    REQUIRE(po->has_support_material());
    REQUIRE(!po->support_layers().empty());

    // Check top support layer Z honors exact_top_z (14.0 - 0.25 = 13.75 mm).
    double max_sup_z = 0.0;
    int single_pass_layers = 0;
    int direction_flips = 0;
    int prev_dir_sign = 0;

    for (const SupportLayer *sl : po->support_layers()) {
        std::vector<const ExtrusionPath *> paths;
        collect_paths(&sl->support_fills, paths);
        if (paths.empty())
            continue;
        max_sup_z = std::max(max_sup_z, sl->print_z);
        // Strictly 1 single continuous extrusion path per layer (NOT a doubled closed loop!).
        REQUIRE(paths.size() == 1);
        ++single_pass_layers;

        const Polyline3 &poly = paths.front()->polyline;
        REQUIRE(poly.points.size() >= 2);
        const int dir_sign = (poly.points.back().y() > poly.points.front().y()) ? 1 : -1;
        if (prev_dir_sign != 0 && dir_sign != prev_dir_sign)
            ++direction_flips;
        prev_dir_sign = dir_sign;
    }

    REQUIRE(single_pass_layers >= 50);
    REQUIRE(direction_flips >= 40);
    REQUIRE(max_sup_z == Catch::Approx(13.75).margin(0.06));
}

TEST_CASE("CustomPaintedSupports: Shared-seam deduplication across neighboring SolidLineWall strokes", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    ModelObject *mo = model.objects.front();

    // Two adjacent SolidLineWall entities sharing the exact same seam segment (x=18, y in [2,18]).
    auto make_wall = [&](float x0, float y0, float x1, float y1) {
        PaintedSupportEntity sw;
        sw.id = mo->next_painted_support_id();
        sw.kind = PaintedSupportKind::SolidLineWall;
        sw.solid_wall.line_count = 1;
        sw.solid_wall.base_foot_width_mm = 0.0f;
        sw.solid_wall.end_return_length_mm = 0.0f;
        PaintedSupportPolyline pl;
        pl.samples.push_back({ Vec3f(x0, y0, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
        pl.samples.push_back({ Vec3f(x1, y1, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
        sw.polylines.push_back(std::move(pl));
        mo->painted_supports.push_back(std::move(sw));
    };
    make_wall(18.0f, 2.0f, 18.0f, 18.0f);
    make_wall(18.0f, 18.0f, 18.0f, 2.0f); // identical reversed seam

    DynamicPrintConfig cfg = make_base_config(false);
    Print print;
    slice_print(print, model, cfg);

    const PrintObject *po = print.objects().front();
    REQUIRE(!po->support_layers().empty());
    for (const SupportLayer *sl : po->support_layers()) {
        std::vector<const ExtrusionPath *> paths;
        collect_paths(&sl->support_fills, paths);
        if (paths.empty())
            continue;
        // Overlapping identical seam must be deduplicated down to 1 single path!
        REQUIRE(paths.size() == 1);
    }
}

TEST_CASE("CustomPaintedSupports: Wave stabilization oscillates on lower layers and tapers to zero at top", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    ModelObject *mo = model.objects.front();

    PaintedSupportEntity sw;
    sw.id = mo->next_painted_support_id();
    sw.kind = PaintedSupportKind::SolidLineWall;
    sw.solid_wall.line_count = 1;
    sw.solid_wall.base_foot_width_mm = 0.0f;
    sw.solid_wall.end_return_length_mm = 0.0f;
    sw.solid_wall.wave_amplitude_mm = 1.2f;
    sw.solid_wall.wave_wavelength_mm = 8.0f;
    sw.solid_wall.wave_taper_top_mm = 3.0f;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(20.0f,  1.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    pl.samples.push_back({ Vec3f(20.0f, 19.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    sw.polylines.push_back(std::move(pl));
    mo->painted_supports.push_back(std::move(sw));

    DynamicPrintConfig cfg = make_base_config(false);
    Print print;
    slice_print(print, model, cfg);

    const PrintObject *po = print.objects().front();
    double low_x_span = 0.0;
    double top_x_span = 0.0;
    double top_z = 0.0;

    for (const SupportLayer *sl : po->support_layers()) {
        std::vector<const ExtrusionPath *> paths;
        collect_paths(&sl->support_fills, paths);
        if (paths.empty())
            continue;
        double xmin = 1e9, xmax = -1e9;
        for (const ExtrusionPath *p : paths)
            for (const auto &pt : p->polyline.points) {
                const double xm = unscale<double>(pt.x());
                xmin = std::min(xmin, xm);
                xmax = std::max(xmax, xm);
            }
        if (sl->print_z > 2.0 && sl->print_z < 5.0)
            low_x_span = std::max(low_x_span, xmax - xmin);
        if (sl->print_z > top_z) {
            top_z = sl->print_z;
            top_x_span = xmax - xmin;
        }
    }

    // Lower wave amplitude ~ 2 * 1.2 = 2.4 mm; top tapered crest ~ 0 mm!
    REQUIRE(low_x_span > 1.8);
    REQUIRE(top_x_span < 0.25);
}

TEST_CASE("CustomPaintedSupports: TriangularFin supports 1..6 legs in Finned and Continuous modes", "[CustomPaintedSupports]")
{
    for (int legs : { 1, 2, 4, 6 }) {
        for (TriangularLongitudinalMode mode : { TriangularLongitudinalMode::Finned, TriangularLongitudinalMode::Continuous }) {
            Model model = make_overhang_bracket_model();
            ModelObject *mo = model.objects.front();

            PaintedSupportEntity tf;
            tf.id = mo->next_painted_support_id();
            tf.kind = PaintedSupportKind::TriangularFin;
            tf.tri_fin.leg_count = legs;
            tf.tri_fin.leg_angle_deg = 12.0f;
            tf.tri_fin.longitudinal_mode = mode;
            tf.tri_fin.fin_length_mm = 6.0f;
            tf.tri_fin.fin_tip_length_mm = 1.5f;
            tf.tri_fin.fin_spacing_mm = 10.0f;
            tf.tri_fin.base_foot_width_mm = 0.0f;
            PaintedSupportPolyline pl;
            pl.samples.push_back({ Vec3f(20.0f,  2.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
            pl.samples.push_back({ Vec3f(20.0f, 18.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
            tf.polylines.push_back(std::move(pl));
            mo->painted_supports.push_back(std::move(tf));

            DynamicPrintConfig cfg = make_base_config(false);
            Print print;
            slice_print(print, model, cfg);

            const PrintObject *po = print.objects().front();
            REQUIRE(!po->support_layers().empty());
            // Check base layer spans wider in X than top layer (splayed legs) when legs >= 2.
            double base_x_span = 0.0;
            double top_x_span  = 0.0;
            for (const SupportLayer *sl : po->support_layers()) {
                std::vector<const ExtrusionPath *> paths;
                collect_paths(&sl->support_fills, paths);
                if (paths.empty())
                    continue;
                double xmin = 1e9, xmax = -1e9;
                for (const ExtrusionPath *p : paths)
                    for (const auto &pt : p->polyline.points) {
                        const double xm = unscale<double>(pt.x());
                        xmin = std::min(xmin, xm);
                        xmax = std::max(xmax, xm);
                    }
                if (sl->print_z < 1.0)
                    base_x_span = std::max(base_x_span, xmax - xmin);
                if (sl->print_z > 13.0)
                    top_x_span = xmax - xmin;
            }
            if (legs >= 2)
                REQUIRE(base_x_span > top_x_span + 1.5);
        }
    }
}

TEST_CASE("CustomPaintedSupports: WallGusset stays above wall bottom, anchors at bottom, and uses breakaway gap mid-wall", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    ModelObject *mo = model.objects.front();

    // Place a WallGusset along the vertical post face x = 8 (normal +X), under the overhang at z = 14 mm,
    // starting at z_root = 6 mm (above bed — must NOT drop full-height towers to Z=0!).
    PaintedSupportEntity wg;
    wg.id = mo->next_painted_support_id();
    wg.kind = PaintedSupportKind::WallGusset;
    wg.wall_gusset.gusset_spacing_mm = 10.0f;
    wg.wall_gusset.length_from_face_mm = 8.0f;
    wg.wall_gusset.gusset_angle_deg = 45.0f;
    wg.wall_bottom_z_obj = 6.0f;
    wg.wall_gusset.wall_anchor_height_mm = 2.0f;
    wg.wall_gusset.wall_anchor_gap_mm = 0.05f;
    wg.wall_gusset.wall_xy_gap_mm = 0.45f;
    wg.wall_gusset.wall_tack_tab_interval_mm = 0.0f;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(8.0f,  2.0f, 14.0f), Vec3f(1.0f, 0.0f, 0.0f) });
    pl.samples.push_back({ Vec3f(8.0f, 18.0f, 14.0f), Vec3f(1.0f, 0.0f, 0.0f) });
    wg.polylines.push_back(std::move(pl));
    mo->painted_supports.push_back(std::move(wg));

    DynamicPrintConfig cfg = make_base_config(false);
    Print print;
    slice_print(print, model, cfg);

    const PrintObject *po = print.objects().front();
    REQUIRE(!po->support_layers().empty());

    double min_sup_z = 1e9;
    double anchor_min_x = 1e9;
    double midwall_min_x = 1e9;
    for (const SupportLayer *sl : po->support_layers()) {
        std::vector<const ExtrusionPath *> paths;
        collect_paths(&sl->support_fills, paths);
        if (paths.empty())
            continue;
        min_sup_z = std::min(min_sup_z, sl->print_z);
        for (const ExtrusionPath *p : paths)
            for (const auto &pt : p->polyline.points) {
                const double xm = unscale<double>(pt.x());
                if (sl->print_z >= 6.0 && sl->print_z <= 7.8)
                    anchor_min_x = std::min(anchor_min_x, xm);
                if (sl->print_z >= 10.0 && sl->print_z <= 12.5)
                    midwall_min_x = std::min(midwall_min_x, xm);
            }
    }

    // Must NOT drop towers down to the build plate below z_root = 6 mm!
    REQUIRE(min_sup_z >= 5.5);
    // Mid-wall breakaway gap must be noticeably farther from the wall than the bottom anchor zone!
    REQUIRE(midwall_min_x > anchor_min_x + 0.25);
}

TEST_CASE("CustomPaintedSupports: Mixed typed Normal + Tree + SolidLineWall coexist on one object", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    ModelObject *mo = model.objects.front();

    // 1. SolidLineWall at x = 25
    PaintedSupportEntity sw;
    sw.id = mo->next_painted_support_id();
    sw.kind = PaintedSupportKind::SolidLineWall;
    sw.solid_wall.line_count = 1;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(25.0f,  2.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    pl.samples.push_back({ Vec3f(25.0f, 18.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    sw.polylines.push_back(std::move(pl));
    mo->painted_supports.push_back(std::move(sw));

    // 2. Typed Normal zone on y in [1, 8], x in [10, 18]
    PaintedSupportEntity nz;
    nz.id = mo->next_painted_support_id();
    nz.kind = PaintedSupportKind::Normal;
    nz.zone_params.style = "snug";
    nz.region_points_obj = { Vec3f(10.0f, 1.0f, 14.0f), Vec3f(18.0f, 8.0f, 14.0f) };
    nz.region_bbox_obj.merge(Vec3d(10.0, 1.0, 14.0));
    nz.region_bbox_obj.merge(Vec3d(18.0, 8.0, 14.0));
    mo->painted_supports.push_back(std::move(nz));

    // 3. Typed Tree zone on y in [12, 19], x in [10, 18]
    PaintedSupportEntity tz;
    tz.id = mo->next_painted_support_id();
    tz.kind = PaintedSupportKind::Tree;
    tz.zone_params.style = "tree_organic";
    tz.region_points_obj = { Vec3f(10.0f, 12.0f, 14.0f), Vec3f(18.0f, 19.0f, 14.0f) };
    tz.region_bbox_obj.merge(Vec3d(10.0, 12.0, 14.0));
    tz.region_bbox_obj.merge(Vec3d(18.0, 19.0, 14.0));
    mo->painted_supports.push_back(std::move(tz));

    DynamicPrintConfig cfg = make_base_config(false);
    Print print;
    slice_print(print, model, cfg);

    const PrintObject *po = print.objects().front();
    REQUIRE(po->has_support_material());
    REQUIRE(po->support_layers().size() >= 40);
}

TEST_CASE("CustomPaintedSupports: Rotated instance transforms support placement accurately", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    ModelObject *mo = model.objects.front();
    // Rotate instance 90 deg around Z!
    mo->instances.front()->set_rotation(Vec3d(0.0, 0.0, M_PI * 0.5));
    mo->invalidate_bounding_box();

    PaintedSupportEntity sw;
    sw.id = mo->next_painted_support_id();
    sw.kind = PaintedSupportKind::SolidLineWall;
    sw.solid_wall.line_count = 1;
    sw.solid_wall.base_foot_width_mm = 0.0f;
    sw.solid_wall.end_return_length_mm = 0.0f;
    PaintedSupportPolyline pl;
    pl.samples.push_back({ Vec3f(22.0f,  2.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    pl.samples.push_back({ Vec3f(22.0f, 18.0f, 14.0f), Vec3f(0.0f, 0.0f, -1.0f) });
    sw.polylines.push_back(std::move(pl));
    mo->painted_supports.push_back(std::move(sw));

    DynamicPrintConfig cfg = make_base_config(false);
    Print print;
    slice_print(print, model, cfg);

    const PrintObject *po = print.objects().front();
    REQUIRE(!po->support_layers().empty());
    // Original stroke ran along Y (length 16 mm); after 90 deg Z rotation it must run along X (span ~16 mm, Y span ~0)!
    bool checked = false;
    for (const SupportLayer *sl : po->support_layers()) {
        std::vector<const ExtrusionPath *> paths;
        collect_paths(&sl->support_fills, paths);
        if (paths.empty())
            continue;
        double xmin = 1e9, xmax = -1e9, ymin = 1e9, ymax = -1e9;
        for (const ExtrusionPath *p : paths)
            for (const auto &pt : p->polyline.points) {
                xmin = std::min(xmin, unscale<double>(pt.x()));
                xmax = std::max(xmax, unscale<double>(pt.x()));
                ymin = std::min(ymin, unscale<double>(pt.y()));
                ymax = std::max(ymax, unscale<double>(pt.y()));
            }
        REQUIRE((xmax - xmin) > 14.0);
        REQUIRE((ymax - ymin) < 0.5);
        checked = true;
        break;
    }
    REQUIRE(checked);
}

TEST_CASE("CustomPaintedSupports: Zero regression when painted_supports is empty", "[CustomPaintedSupports]")
{
    Model model = make_overhang_bracket_model();
    DynamicPrintConfig cfg = make_base_config(/*enable_support=*/true);
    Print print;
    slice_print(print, model, cfg);

    const PrintObject *po = print.objects().front();
    REQUIRE(po->has_support_material());
    REQUIRE(!po->support_layers().empty());
}
