#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/GCode.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PlateModifierHost.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "test_helpers.hpp"

#include <boost/filesystem.hpp>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

std::string export_gcode_for_cube(Print &print, Model &model, const DynamicPrintConfig &config, const PlateZOffsetContext &z_ctx, bool is_bbl)
{
    print.is_BBL_printer() = is_bbl;
    print.set_plate_z_offset_context(z_ctx);
    print.apply(model, config);
    print.process();

    const std::string out_path = (boost::filesystem::temp_directory_path() / "test_bed_type_z_offset_tmp.gcode").string();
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

TEST_CASE("BedTypeHardwareProfile serializes and deserializes round-trip with custom plates", "[BedTypeZOffset]")
{
    BedTypeHardwareProfile p;
    p.name                    = "CryoGrip Pro Glacier";
    p.is_custom               = true;
    p.base_bed_type           = btPC;
    p.z_offset_mm             = -0.045;
    p.z_offset_mode           = BedTypeZOffsetMode::Override;
    p.bed_temp_initial_layer  = 45;
    p.bed_temp_initial_layers = 3;
    p.bed_temp                = 35;
    p.bed_temp_delta          = -15;

    const std::string raw = p.serialize_fields();
    auto parsed = BedTypeHardwareProfile::deserialize_fields(p.name, true, raw);
    REQUIRE(parsed.has_value());
    CHECK(parsed->name == "CryoGrip Pro Glacier");
    CHECK(parsed->is_custom);
    CHECK(parsed->base_bed_type == btPC);
    CHECK_THAT(parsed->z_offset_mm, Catch::Matchers::WithinAbs(-0.045, 1e-4));
    CHECK(parsed->z_offset_mode == BedTypeZOffsetMode::Override);
    CHECK(parsed->bed_temp_initial_layer == 45);
    CHECK(parsed->bed_temp_initial_layers == 3);
    CHECK(parsed->bed_temp == 35);
    CHECK(parsed->bed_temp_delta == -15);
}

TEST_CASE("BedTypeHardwareProfile lookup resolves custom plate vs built-in bed type per printer", "[BedTypeZOffset]")
{
    std::map<std::string, std::string> section;
    const std::string printer = "Bambu Lab A1";

    BedTypeHardwareProfile smooth;
    smooth.base_bed_type = btPEI;
    smooth.z_offset_mm   = -0.05;
    section[BedTypeHardwareProfile::builtin_storage_key(printer, btPEI)] = smooth.serialize_fields();

    BedTypeHardwareProfile cryogrip;
    cryogrip.name           = "CryoGrip Pro Glacier";
    cryogrip.is_custom      = true;
    cryogrip.base_bed_type  = btPC;
    cryogrip.z_offset_mm    = -0.025;
    cryogrip.bed_temp_delta = -15;
    section[BedTypeHardwareProfile::custom_storage_key(printer, cryogrip.name)] = cryogrip.serialize_fields();
    section[BedTypeHardwareProfile::active_custom_storage_key(printer)]         = cryogrip.name;

    // Plate inheriting global Cool Plate picks up active custom CryoGrip profile
    auto active_custom = lookup_active_bed_type_profile(section, printer, btPC, /*plate_has_explicit_bed_type=*/false);
    REQUIRE(active_custom.has_value());
    CHECK(active_custom->is_custom);
    CHECK(active_custom->display_name() == "CryoGrip Pro Glacier");
    CHECK_THAT(active_custom->z_offset_mm, Catch::Matchers::WithinAbs(-0.025, 1e-4));

    // Plate explicitly overriding bed type to Smooth High Temp Plate uses built-in btPEI profile
    auto explicit_smooth = lookup_active_bed_type_profile(section, printer, btPEI, /*plate_has_explicit_bed_type=*/true);
    REQUIRE(explicit_smooth.has_value());
    CHECK_FALSE(explicit_smooth->is_custom);
    CHECK_THAT(explicit_smooth->z_offset_mm, Catch::Matchers::WithinAbs(-0.05, 1e-4));

    // Different printer model does not inherit A1's physical plates
    auto other_printer = lookup_active_bed_type_profile(section, "Bambu Lab X1C", btPEI, false);
    CHECK_FALSE(other_printer.has_value());
}

TEST_CASE("resolve_plate_hardware_config enforces Plate N > BedType > Filament precedence and temp delta", "[BedTypeZOffset]")
{
    DynamicPrintConfig base_cfg = DynamicPrintConfig::full_print_config();
    base_cfg.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btPC));
    base_cfg.set_key_value("cool_plate_temp_initial_layer", new ConfigOptionInts{ 60 });
    base_cfg.set_key_value("cool_plate_temp", new ConfigOptionInts{ 55 });

    BedTypeHardwareProfile bed_profile;
    bed_profile.name                    = "CryoGrip Pro Glacier";
    bed_profile.is_custom               = true;
    bed_profile.base_bed_type           = btPC;
    bed_profile.z_offset_mm             = -0.05;
    bed_profile.z_offset_mode           = BedTypeZOffsetMode::Override;
    bed_profile.bed_temp_initial_layers = 3;
    bed_profile.bed_temp_delta          = -15;

    // Case 1: Empty plate_config -> inherits BedType Z-offset, hold layers, and -15 C delta (60->45, 55->40)
    {
        DynamicPrintConfig dst = base_cfg;
        DynamicPrintConfig plate_cfg;
        PlateZOffsetContext ctx;
        resolve_plate_hardware_config(dst, plate_cfg, &bed_profile, &ctx);

        CHECK(ctx.active);
        CHECK_FALSE(ctx.from_plate_override);
        CHECK(ctx.z_mode == BedTypeZOffsetMode::Override);
        CHECK_THAT(ctx.z_offset_mm, Catch::Matchers::WithinAbs(-0.05, 1e-5));
        CHECK(ctx.source_label == "CryoGrip Pro Glacier");
        CHECK_THAT(dst.opt_float("plate_z_offset"), Catch::Matchers::WithinAbs(-0.05, 1e-5));
        CHECK(dst.opt_int("plate_bed_temp_initial_layers") == 3);
        CHECK(dst.opt_int("plate_bed_temp_initial_layer") == 45);
        CHECK(dst.opt_int("plate_bed_temp") == 40);
    }

    // Case 2: Explicit Plate N override wins over BedType profile
    {
        DynamicPrintConfig dst = base_cfg;
        DynamicPrintConfig plate_cfg;
        plate_cfg.set_key_value("plate_z_offset", new ConfigOptionFloat(-0.03));
        plate_cfg.set_key_value("plate_bed_temp_initial_layer", new ConfigOptionInt(70));
        dst.apply(plate_cfg, true);

        PlateZOffsetContext ctx;
        resolve_plate_hardware_config(dst, plate_cfg, &bed_profile, &ctx);

        CHECK(ctx.active);
        CHECK(ctx.from_plate_override);
        CHECK_THAT(ctx.z_offset_mm, Catch::Matchers::WithinAbs(-0.03, 1e-5));
        CHECK(ctx.source_label == "Plate override");
        CHECK(dst.opt_int("plate_bed_temp_initial_layer") == 70);
        CHECK(dst.opt_int("plate_bed_temp") == 40); // still inherits bed_profile delta where plate didn't override
    }
}

TEST_CASE("Bambu G29.1 Z export supports Additive, Override, Plate precedence, and zero-regression default", "[BedTypeZOffset]")
{
    Model model;
    ModelObject *mo = model.add_object();
    TriangleMesh cube = make_cube(10.0, 10.0, 2.0);
    cube.translate(Vec3f(100.f, 100.f, 0.f));
    mo->add_volume(cube);
    mo->add_instance()->set_offset(Vec3d::Zero());

    DynamicPrintConfig base_cfg = DynamicPrintConfig::full_print_config();
    base_cfg.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btPEI));
    base_cfg.set_key_value("machine_start_gcode", new ConfigOptionString("G28\nG29.1 Z-0.02\n"));
    base_cfg.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    base_cfg.set_key_value("initial_layer_print_height", new ConfigOptionFloat(0.2));

    // 1. Default (no BedType profile, no plate override): no extra G29.1 line emitted
    {
        Print print;
        DynamicPrintConfig cfg = base_cfg;
        PlateZOffsetContext ctx;
        resolve_plate_hardware_config(cfg, DynamicPrintConfig(), nullptr, &ctx);
        const std::string gcode = export_gcode_for_cube(print, model, cfg, ctx, true);
        CHECK(gcode.find("Z compensation:") == std::string::npos);
        CHECK(gcode.find("G29.1 Z-0.02") != std::string::npos);
    }

    // 2. Additive BedType profile: -0.02 + (-0.05) = -0.070
    {
        Print print;
        DynamicPrintConfig cfg = base_cfg;
        BedTypeHardwareProfile smooth;
        smooth.base_bed_type = btPEI;
        smooth.z_offset_mm   = -0.05;
        smooth.z_offset_mode = BedTypeZOffsetMode::Additive;

        PlateZOffsetContext ctx;
        resolve_plate_hardware_config(cfg, DynamicPrintConfig(), &smooth, &ctx);
        const std::string gcode = export_gcode_for_cube(print, model, cfg, ctx, true);
        CHECK(gcode.find("G29.1 Z-0.070 ; Z compensation: base -0.020 + ") != std::string::npos);
    }

    // 3. Override BedType profile: replaces start G-code -0.02 with exact -0.050
    {
        Print print;
        DynamicPrintConfig cfg = base_cfg;
        BedTypeHardwareProfile smooth;
        smooth.base_bed_type = btPEI;
        smooth.z_offset_mm   = -0.05;
        smooth.z_offset_mode = BedTypeZOffsetMode::Override;

        PlateZOffsetContext ctx;
        resolve_plate_hardware_config(cfg, DynamicPrintConfig(), &smooth, &ctx);
        const std::string gcode = export_gcode_for_cube(print, model, cfg, ctx, true);
        CHECK(gcode.find("G29.1 Z-0.050 ; Z compensation: ") != std::string::npos);
        CHECK(gcode.find("override -0.050 mm (replaces start G-code -0.020 mm)") != std::string::npos);
    }
}
