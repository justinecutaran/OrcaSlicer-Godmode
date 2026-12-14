#include <catch2/catch_all.hpp>

#include <catch2/catch_test_macros.hpp>
#include "libslic3r/Utils/PartSkipArchive.hpp"
#include "libslic3r/miniz_extension.hpp"
#include "slic3r/Utils/bambu_networking.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <algorithm>
#include <filesystem>

using namespace Slic3r;

TEST_CASE("extract_base_version", "[BambuNetworking]") {
    SECTION("version without suffix returns unchanged") {
        REQUIRE(extract_base_version("02.03.00.62") == "02.03.00.62");
        REQUIRE(extract_base_version("01.00.00.00") == "01.00.00.00");
    }

    SECTION("version with suffix returns base only") {
        REQUIRE(extract_base_version("02.03.00.62-mod") == "02.03.00.62");
        REQUIRE(extract_base_version("02.03.00.62-patched") == "02.03.00.62");
        REQUIRE(extract_base_version("02.03.00.62-test-build") == "02.03.00.62");
    }

    SECTION("empty string returns empty") {
        REQUIRE(extract_base_version("") == "");
    }

    SECTION("suffix only returns empty") {
        REQUIRE(extract_base_version("-mod") == "");
    }
}

TEST_CASE("extract_suffix", "[BambuNetworking]") {
    SECTION("version without suffix returns empty") {
        REQUIRE(extract_suffix("02.03.00.62") == "");
        REQUIRE(extract_suffix("01.00.00.00") == "");
    }

    SECTION("version with suffix returns suffix without dash") {
        REQUIRE(extract_suffix("02.03.00.62-mod") == "mod");
        REQUIRE(extract_suffix("02.03.00.62-patched") == "patched");
    }

    SECTION("version with multiple dashes returns everything after first dash") {
        REQUIRE(extract_suffix("02.03.00.62-test-build") == "test-build");
    }

    SECTION("empty string returns empty") {
        REQUIRE(extract_suffix("") == "");
    }

    SECTION("suffix only returns suffix without leading dash") {
        REQUIRE(extract_suffix("-mod") == "mod");
    }
}

TEST_CASE("NetworkLibraryVersionInfo::from_static", "[BambuNetworking]") {
    SECTION("converts static version info correctly") {
        NetworkLibraryVersion static_ver{"02.03.00.62", "02.03.00.62", nullptr, true, nullptr};
        auto info = NetworkLibraryVersionInfo::from_static(static_ver);

        REQUIRE(info.version == "02.03.00.62");
        REQUIRE(info.base_version == "02.03.00.62");
        REQUIRE(info.suffix == "");
        REQUIRE(info.display_name == "02.03.00.62");
        REQUIRE(info.url_override == "");
        // from_static no longer propagates the static is_latest flag; it is a placeholder
        // that get_all_available_versions() assigns once the list is sorted newest-first.
        REQUIRE(info.is_latest == false);
        REQUIRE(info.warning == "");
        REQUIRE(info.is_discovered == false);
    }

    SECTION("handles version with warning") {
        NetworkLibraryVersion static_ver{"02.00.02.50", "02.00.02.50", nullptr, false, "This is a warning"};
        auto info = NetworkLibraryVersionInfo::from_static(static_ver);

        REQUIRE(info.version == "02.00.02.50");
        REQUIRE(info.is_latest == false);
        REQUIRE(info.warning == "This is a warning");
        REQUIRE(info.is_discovered == false);
    }

    SECTION("handles version with url override") {
        NetworkLibraryVersion static_ver{"02.01.01.52", "02.01.01.52", "https://custom.url/plugin.zip", false, nullptr};
        auto info = NetworkLibraryVersionInfo::from_static(static_ver);

        REQUIRE(info.url_override == "https://custom.url/plugin.zip");
    }
}

TEST_CASE("NetworkLibraryVersionInfo::from_discovered", "[BambuNetworking]") {
    SECTION("creates discovered version info correctly") {
        auto info = NetworkLibraryVersionInfo::from_discovered("02.03.00.62-mod", "02.03.00.62", "mod");

        REQUIRE(info.version == "02.03.00.62-mod");
        REQUIRE(info.base_version == "02.03.00.62");
        REQUIRE(info.suffix == "mod");
        REQUIRE(info.display_name == "02.03.00.62-mod");
        REQUIRE(info.url_override == "");
        REQUIRE(info.is_latest == false);
        REQUIRE(info.warning == "");
        REQUIRE(info.is_discovered == true);
    }
}

TEST_CASE("PartSkipArchive parses plate index, FTPS paths, URLs, and cache keys", "[PartSkip][BambuNetworking]") {
    using namespace Slic3r::PartSkipArchive;

    SECTION("parse_plate_index_from_gcode_file handles LAN and cloud formats") {
        REQUIRE(parse_plate_index_from_gcode_file("/data/Metadata/plate_1.gcode") == 1);
        REQUIRE(parse_plate_index_from_gcode_file("/data/Metadata/plate_3.gcode") == 3);
        REQUIRE(parse_plate_index_from_gcode_file("PLATE_12.GCODE") == 12);
        REQUIRE(parse_plate_index_from_gcode_file("Metadata/plate_2.gcode.3mf") == 2);
        REQUIRE(parse_plate_index_from_gcode_file("plate_0.gcode") == -1);
        REQUIRE(parse_plate_index_from_gcode_file("benchy.gcode") == -1);
        REQUIRE(parse_plate_index_from_gcode_file("") == -1);
    }

    SECTION("normalize_job_stem strips paths and archive extensions") {
        REQUIRE(normalize_job_stem("/cache/My Print.gcode.3mf") == "my print");
        REQUIRE(normalize_job_stem("My Print.3MF") == "my print");
        REQUIRE(normalize_job_stem("  My Print  ") == "my print");
    }

    SECTION("build_ftps_3mf_candidate_paths prioritizes A1 /cache and deduplicates") {
        const auto paths = build_ftps_3mf_candidate_paths("My Part", "/data/Metadata/plate_1.gcode");
        REQUIRE(!paths.empty());
        REQUIRE(paths.front() == "/cache/My Part.gcode.3mf");
        REQUIRE(std::find(paths.begin(), paths.end(), "/My Part.gcode.3mf") != paths.end());
        REQUIRE(std::find(paths.begin(), paths.end(), "/cache/My Part.3mf") != paths.end());

        const auto direct = build_ftps_3mf_candidate_paths("widget.gcode.3mf", "/cache/widget.gcode.3mf");
        REQUIRE(direct.front() == "/cache/widget.gcode.3mf");
        REQUIRE(std::count(direct.begin(), direct.end(), "/cache/widget.gcode.3mf") == 1);
    }

    SECTION("encode_ftps_url preserves slashes and percent-encodes spaces and special characters") {
        REQUIRE(encode_ftps_url("192.168.1.50", "/cache/My Part #1.gcode.3mf", 990) ==
                "ftps://192.168.1.50:990/cache/My%20Part%20%231.gcode.3mf");
    }

    SECTION("sanitize_cache_key handles short dev_id and separates LAN job_id=0 tasks") {
        const std::string k1 = sanitize_cache_key("A1", "0", "PartA", "/data/Metadata/plate_1.gcode", 1);
        const std::string k2 = sanitize_cache_key("A1", "0", "PartB", "/data/Metadata/plate_1.gcode", 1);
        REQUIRE(!k1.empty());
        REQUIRE(k1 != k2);
    }
}

TEST_CASE("PartSkipArchive extracts metadata from .3mf and validates local-session cache", "[PartSkip][BambuNetworking]") {
    using namespace Slic3r::PartSkipArchive;

    const auto tmp_root = std::filesystem::temp_directory_path() / "orca_test_partskip_archive";
    std::error_code ec;
    std::filesystem::remove_all(tmp_root, ec);
    std::filesystem::create_directories(tmp_root, ec);

    const std::string archive_path = (tmp_root / "Bracket_Plate.gcode.3mf").string();
    {
        mz_zip_archive zip{};
        REQUIRE(Slic3r::open_zip_writer(&zip, archive_path));
        const std::string png_bytes = "\x89PNG\r\n\x1a\nFAKEPICKIMAGE";
        const std::string slice_xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<config><plate>"
            "<metadata key=\"index\" value=\"2\"/>"
            "<metadata key=\"label_object_enabled\" value=\"true\"/>"
            "<object identify_id=\"101\" name=\"Bracket_L\"/>"
            "<object identify_id=\"102\" name=\"Bracket_R\"/>"
            "</plate></config>\n";
        REQUIRE(mz_zip_writer_add_mem(&zip, "Metadata/pick_2.png", png_bytes.data(), png_bytes.size(), MZ_DEFAULT_COMPRESSION));
        REQUIRE(mz_zip_writer_add_mem(&zip, "Metadata/slice_info.config", slice_xml.data(), slice_xml.size(), MZ_DEFAULT_COMPRESSION));
        REQUIRE(mz_zip_writer_finalize_archive(&zip));
        REQUIRE(Slic3r::close_zip_writer(&zip));
    }

    SECTION("extract_partskip_metadata_from_3mf extracts single-plate pick image and creates model_settings stub") {
        const std::string dest_dir = (tmp_root / "extracted").string();
        int resolved_plate = -1;
        // Request plate 1 even though archive only contains plate 2 -> auto-resolves to plate 2.
        REQUIRE(extract_partskip_metadata_from_3mf(archive_path, 1, dest_dir, &resolved_plate));
        REQUIRE(resolved_plate == 2);
        REQUIRE(std::filesystem::exists(tmp_root / "extracted" / "Metadata" / "pick_2.png"));
        REQUIRE(std::filesystem::exists(tmp_root / "extracted" / "Metadata" / "slice_info.config"));
        REQUIRE(std::filesystem::exists(tmp_root / "extracted" / "Metadata" / "model_settings.config"));
    }

    SECTION("local-session cache matches active print and rejects mismatched jobs") {
        clear_local_sent_3mf_cache();
        record_local_sent_3mf("03919A000000001", "Bracket_Plate", 2, archive_path);

        REQUIRE(find_matching_local_3mf("03919A000000001", "Bracket_Plate.gcode.3mf", "/data/Metadata/plate_2.gcode") == archive_path);
        // Must reject when printer is running a different job than the cached one
        REQUIRE(find_matching_local_3mf("03919A000000001", "Totally_Different_Print", "/data/Metadata/plate_1.gcode",
                                        "Bracket_Plate", archive_path).empty());
        // Plater fallback succeeds when project stem matches subtask_name
        clear_local_sent_3mf_cache();
        REQUIRE(find_matching_local_3mf("03919A000000001", "Bracket_Plate", "/data/Metadata/plate_2.gcode",
                                        "Bracket_Plate.3mf", archive_path) == archive_path);
    }

    std::filesystem::remove_all(tmp_root, ec);
}
