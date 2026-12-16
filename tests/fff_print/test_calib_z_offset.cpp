#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/GCode.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/calib.hpp"
#include "test_helpers.hpp"

#include <boost/filesystem.hpp>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

std::string slice_and_export_z_patches(
    const std::vector<double> &input_deltas,
    const DynamicPrintConfig  &config,
    const Calib_Params        &calib_params,
    bool                       is_bbl)
{
    Model model;
    for (size_t i = 0; i < input_deltas.size(); ++i) {
        TriangleMesh mesh = make_z_offset_patch_mesh(20.0, 0.2, 0.2, input_deltas[i], /*add_label_tab=*/true);
        ModelObject *mo   = model.add_object();
        mo->name          = format_z_offset_patch_name(i + 1, input_deltas[i]);
        mo->add_volume(std::move(mesh));
        mo->config.set_key_value("elefant_foot_compensation", new ConfigOptionFloat(0.0));
        mo->config.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btNoBrim));
        ModelInstance *inst = mo->add_instance();
        inst->set_offset(Vec3d(40.0 + i * 55.0, 100.0, 0.0));
    }

    Print print;
    print.is_BBL_printer() = is_bbl;
    print.set_calib_params(calib_params);
    print.apply(model, config);
    print.process();

    const std::string out_path = (boost::filesystem::temp_directory_path() / "test_calib_z_offset_tmp.gcode").string();
    std::remove(out_path.c_str());
    print.export_gcode(out_path, nullptr, nullptr);

    std::ifstream ifs(out_path);
    std::stringstream ss;
    ss << ifs.rdbuf();
    ifs.close();
    std::remove(out_path.c_str());
    return ss.str();
}

} // namespace

TEST_CASE("compute_z_offset_calib_steps returns descending order and name parser round-trips", "[CalibZOffset]")
{
    const auto steps = compute_z_offset_calib_steps(-0.06, 0.06, 0.02);
    REQUIRE(steps.size() == 7);
    CHECK_THAT(steps.front(), Catch::Matchers::WithinAbs(+0.06, 1e-5));
    CHECK_THAT(steps[3], Catch::Matchers::WithinAbs(0.0, 1e-5));
    CHECK_THAT(steps.back(), Catch::Matchers::WithinAbs(-0.06, 1e-5));
    for (size_t i = 1; i < steps.size(); ++i)
        CHECK(steps[i - 1] > steps[i]);

    for (size_t i = 0; i < steps.size(); ++i) {
        const std::string name = format_z_offset_patch_name(i + 1, steps[i]);
        auto parsed = parse_z_offset_patch_delta(name);
        REQUIRE(parsed.has_value());
        CHECK_THAT(*parsed, Catch::Matchers::WithinAbs(steps[i], 1e-5));
    }
}

TEST_CASE("Z-Offset calibration prints highest-to-lowest with exact Bambu G29.1 Z composition, safety clamp, and end restore", "[CalibZOffset]")
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByObject));
    cfg.set_key_value("machine_start_gcode", new ConfigOptionString("G28\nG29.1 Z-0.02\n"));
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));

    Calib_Params params;
    params.mode                       = CalibMode::Calib_Z_Offset;
    params.z_offset_safety_floor      = -0.20;
    params.z_offset_allow_below_floor = false;

    // Deliberately pass deltas OUT OF ORDER (-0.25, +0.04, -0.04) to verify GCode enforces descending order
    // and clamps -0.02 + (-0.25) = -0.27 -> -0.200 safety floor.
    const std::string gcode = slice_and_export_z_patches({ -0.25, +0.04, -0.04 }, cfg, params, /*is_bbl=*/true);

    const size_t pos_hi      = gcode.find("G29.1 Z0.020 ; Z-Offset Calib patch 1 (base -0.020, delta +0.040 mm)");
    const size_t pos_mid     = gcode.find("G29.1 Z-0.060 ; Z-Offset Calib patch 2 (base -0.020, delta -0.040 mm)");
    const size_t pos_clamped = gcode.find("G29.1 Z-0.200 ; Z-Offset Calib patch 3 (base -0.020, delta -0.250 mm, clamped to safety floor)");
    const size_t pos_restore = gcode.find("G29.1 Z-0.020 ; Z-Offset Calib restore baseline");

    REQUIRE(pos_hi != std::string::npos);
    REQUIRE(pos_mid != std::string::npos);
    REQUIRE(pos_clamped != std::string::npos);
    REQUIRE(pos_restore != std::string::npos);

    CHECK(pos_hi < pos_mid);
    CHECK(pos_mid < pos_clamped);
    CHECK(pos_clamped < pos_restore);
}

TEST_CASE("Z-Offset calibration emits Klipper SET_GCODE_OFFSET and end restore", "[CalibZOffset]")
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("gcode_flavor", new ConfigOptionEnum<GCodeFlavor>(gcfKlipper));
    cfg.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByObject));
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));

    Calib_Params params;
    params.mode = CalibMode::Calib_Z_Offset;

    const std::string gcode = slice_and_export_z_patches({ -0.04, +0.04 }, cfg, params, /*is_bbl=*/false);

    const size_t pos_hi      = gcode.find("SET_GCODE_OFFSET Z=0.040 MOVE=1 ; Z-Offset Calib patch 1");
    const size_t pos_lo      = gcode.find("SET_GCODE_OFFSET Z=-0.040 MOVE=1 ; Z-Offset Calib patch 2");
    const size_t pos_restore = gcode.find("SET_GCODE_OFFSET Z=0.000 MOVE=1 ; Z-Offset Calib restore");

    REQUIRE(pos_hi != std::string::npos);
    REQUIRE(pos_lo != std::string::npos);
    REQUIRE(pos_restore != std::string::npos);
    CHECK(pos_hi < pos_lo);
    CHECK(pos_lo < pos_restore);
}

TEST_CASE("Normal prints with Calib_None emit zero Z-Offset calibration commands", "[CalibZOffset]")
{
    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByObject));
    cfg.set_key_value("machine_start_gcode", new ConfigOptionString("G28\nG29.1 Z-0.02\n"));
    cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));
    cfg.set_key_value("skirt_loops", new ConfigOptionInt(0));

    Calib_Params params;
    params.mode = CalibMode::Calib_None;

    const std::string gcode = slice_and_export_z_patches({ +0.04, -0.04 }, cfg, params, /*is_bbl=*/true);
    CHECK(gcode.find("Z-Offset Calib") == std::string::npos);
}
