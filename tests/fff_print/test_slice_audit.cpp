#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/PlateModifierHost.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/ShrinkageAudit.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <algorithm>

using namespace Slic3r;

TEST_CASE("Effective slice audit composes X/Y/Z scales, Z-offset stack, and flags double-stacked post_process", "[SliceAudit]")
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "printer_shrinkage_compensation_x",          99.8 },
        { "printer_shrinkage_compensation_y",          99.9 },
        { "printer_xy_skew_deg",                      -0.10 },
        { "filament_shrink",                          100.0 },
        { "filament_shrinkage_compensation_x",         99.5 },
        { "filament_shrinkage_compensation_y",         99.6 },
        { "filament_shrinkage_compensation_z",        100.2 },
        { "filament_annealed_shrinkage_compensation_x",98.8 },
        { "filament_annealed_shrinkage_compensation_y",99.0 },
        { "filament_annealed_shrinkage_compensation_z",100.5 },
        { "xy_contour_compensation",                   0.03 },
        { "xy_hole_compensation",                     -0.03 },
        { "z_offset",                                 -0.01 }
    });
    cfg.set_key_value("post_process", new ConfigOptionStrings{
        "python -c exec('import~sys,math@sx,sy,sk,p=float(sys.argv[1])@;LAYER_CHANGE') 1.00200 1.00100 -0.05;"
    });

    BedTypeHardwareProfile bed_prof;
    bed_prof.base_bed_type = btPEI;
    bed_prof.z_offset_mm   = -0.03;
    bed_prof.z_offset_mode = BedTypeZOffsetMode::Additive;

    Model model;
    ModelObject *mo = model.add_object();
    mo->name = "Bracket";
    mo->add_volume(make_cube(20.0, 20.0, 10.0));
    mo->add_instance()->set_offset(Vec3d(100.0, 100.0, 0.0));
    mo->config.set_key_value("use_annealed_shrinkage", new ConfigOptionBool(true));

    const EffectiveSliceAuditReport rep = compute_effective_slice_audit(
        cfg, nullptr, nullptr, &bed_prof, /*evaluated_start_g29_1_z=*/-0.02, &model);

    // Combined standard X scale = (100/99.8) * (100/99.5) * 1.00200
    const double exp_sx_std = (100.0 / 99.8) * (100.0 / 99.5) * 1.00200;
    const double exp_sx_ann = (100.0 / 99.8) * (100.0 / 98.8) * 1.00200;
    CHECK_THAT(rep.effective_scale_x_std, Catch::Matchers::WithinAbs(exp_sx_std, 1e-6));
    CHECK_THAT(rep.effective_scale_x_ann, Catch::Matchers::WithinAbs(exp_sx_ann, 1e-6));
    CHECK_THAT(rep.effective_total_skew_deg, Catch::Matchers::WithinAbs(-0.15, 1e-4));

    // Total Z-offset = printer (-0.01) + start G29.1 (-0.02) + additive bed profile (-0.03) = -0.06 mm
    CHECK_THAT(rep.total_effective_z_offset_mm, Catch::Matchers::WithinAbs(-0.06, 1e-6));

    REQUIRE(rep.objects.size() == 1);
    CHECK(rep.objects.front().use_annealed);
    CHECK_THAT(rep.objects.front().scale_x, Catch::Matchers::WithinAbs(exp_sx_ann, 1e-6));

    // Must flag DOUBLE_STACK_POST_PROCESS (critical) and STACKED_PRINTER_AND_BED_Z_OFFSET (warning)
    const bool has_double_pp = std::any_of(rep.warnings.begin(), rep.warnings.end(),
        [](const SliceAuditWarning &w) { return w.code == "DOUBLE_STACK_POST_PROCESS" && w.severity == SliceAuditSeverity::Critical; });
    const bool has_stacked_z = std::any_of(rep.warnings.begin(), rep.warnings.end(),
        [](const SliceAuditWarning &w) { return w.code == "STACKED_PRINTER_AND_BED_Z_OFFSET"; });
    CHECK(has_double_pp);
    CHECK(has_stacked_z);
}
