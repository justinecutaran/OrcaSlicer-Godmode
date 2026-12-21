#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/PresetHistory.hpp"
#include <boost/filesystem.hpp>
#include <chrono>
#include <thread>

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {

struct ScopedTempHistoryDir
{
    fs::path path;
    ScopedTempHistoryDir()
    {
        path = fs::temp_directory_path() / ("orca_preset_hist_test_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path);
    }
    ~ScopedTempHistoryDir()
    {
        boost::system::error_code ec;
        fs::remove_all(path, ec);
    }
};

} // namespace

TEST_CASE("PresetHistory records deduplicated snapshots, resolves parent overlays, diffs, and rolls back keys", "[PresetHistory]")
{
    ScopedTempHistoryDir tmp;
    const std::string root = tmp.path.string();

    DynamicPrintConfig parent_cfg;
    parent_cfg.set_key_value("wall_loops", new ConfigOptionInt(2));
    parent_cfg.set_key_value("sparse_infill_density", new ConfigOptionPercent(15.0));
    parent_cfg.set_key_value("outer_wall_speed", new ConfigOptionFloats{ 200.0 });
    parent_cfg.set_key_value("xy_hole_compensation", new ConfigOptionFloat(0.0));

    Preset user_preset(Preset::TYPE_PRINT, "PET-CF Structural");
    user_preset.config = parent_cfg;
    user_preset.config.set_key_value("inherits", new ConfigOptionString("0.20mm Standard @BBL A1"));
    user_preset.config.set_key_value("wall_loops", new ConfigOptionInt(4));
    user_preset.config.set_key_value("xy_hole_compensation", new ConfigOptionFloat(0.08));

    std::string snap1_id;
    REQUIRE(record_live_preset_snapshot(user_preset, &parent_cfg, "First calibration", false, root, &snap1_id));
    REQUIRE_FALSE(snap1_id.empty());

    // Identical non-forced save should deduplicate cleanly
    std::string dup_id;
    REQUIRE(record_live_preset_snapshot(user_preset, &parent_cfg, "Duplicate save", false, root, &dup_id));
    CHECK(dup_id == snap1_id);
    CHECK(list_preset_snapshots(Preset::TYPE_PRINT, "PET-CF Structural", root).size() == 1);

    // Second edit modifies outer_wall_speed and xy_hole_compensation
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    user_preset.config.set_key_value("outer_wall_speed", new ConfigOptionFloats{ 95.0 });
    user_preset.config.set_key_value("xy_hole_compensation", new ConfigOptionFloat(0.14));
    std::string snap2_id;
    REQUIRE(record_live_preset_snapshot(user_preset, &parent_cfg, "Faster bore test", false, root, &snap2_id));
    CHECK(snap2_id != snap1_id);

    const auto snaps = list_preset_snapshots(Preset::TYPE_PRINT, "PET-CF Structural", root);
    REQUIRE(snaps.size() == 2);
    CHECK(snaps[0].snapshot_id == snap2_id);
    CHECK(snaps[1].snapshot_id == snap1_id);

    // Load snap1 on top of parent_cfg and verify diff against current user_preset
    DynamicPrintConfig snap1_cfg;
    REQUIRE(load_preset_snapshot_config(snaps[1].preset_json_path, &parent_cfg, snap1_cfg));
    CHECK(snap1_cfg.opt_int("wall_loops") == 4);
    CHECK_THAT(snap1_cfg.opt_float("xy_hole_compensation"), Catch::Matchers::WithinAbs(0.08, 1e-6));
    CHECK_THAT(snap1_cfg.opt_float("outer_wall_speed", 0), Catch::Matchers::WithinAbs(200.0, 1e-6));

    const auto diffs = compute_preset_config_diff(user_preset.config, snap1_cfg, &parent_cfg);
    REQUIRE(diffs.size() == 2);

    // Cherry-pick revert ONLY xy_hole_compensation while keeping outer_wall_speed = 95!
    CHECK(revert_preset_keys(user_preset.config, snap1_cfg, { "xy_hole_compensation" }) == 1);
    CHECK_THAT(user_preset.config.opt_float("xy_hole_compensation"), Catch::Matchers::WithinAbs(0.08, 1e-6));
    CHECK_THAT(user_preset.config.opt_float("outer_wall_speed", 0), Catch::Matchers::WithinAbs(95.0, 1e-6));

    // Full rollback restores all remaining keys back to snap1_cfg
    CHECK(rollback_preset_to_config(user_preset.config, snap1_cfg) == 1);
    CHECK(compute_preset_config_diff(user_preset.config, snap1_cfg, &parent_cfg).empty());
}
