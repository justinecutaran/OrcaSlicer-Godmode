#include <catch2/catch_test_macros.hpp>

#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"

using namespace Slic3r;

namespace {

size_t count_ironing_in_entity(const ExtrusionEntity *entity)
{
    if (!entity)
        return 0;
    if (const auto *coll = dynamic_cast<const ExtrusionEntityCollection *>(entity)) {
        size_t total = 0;
        for (const ExtrusionEntity *child : coll->entities)
            total += count_ironing_in_entity(child);
        return total;
    }
    if (const auto *path = dynamic_cast<const ExtrusionPath *>(entity))
        return path->role() == erIroning ? 1 : 0;
    if (const auto *mp = dynamic_cast<const ExtrusionMultiPath *>(entity)) {
        size_t total = 0;
        for (const ExtrusionPath &p : mp->paths)
            if (p.role() == erIroning)
                ++total;
        return total;
    }
    if (const auto *loop = dynamic_cast<const ExtrusionLoop *>(entity)) {
        size_t total = 0;
        for (const ExtrusionPath &p : loop->paths)
            if (p.role() == erIroning)
                ++total;
        return total;
    }
    return 0;
}

size_t count_ironing_paths(const PrintObject &obj)
{
    size_t count = 0;
    for (const Layer *layer : obj.layers())
        for (const LayerRegion *region : layer->regions())
            for (const ExtrusionEntity *entity : region->fills.entities)
                count += count_ironing_in_entity(entity);
    return count;
}

} // namespace

TEST_CASE("Ironing thin-top filter evaluates pre-inset width on standalone bars", "[IroningThinTops]")
{
    // Object 0: 2.1 mm x 20 mm x 2 mm bar (above 2.0 mm pre-inset, 1.5 mm post-inset with 0.3 mm inset)
    // Object 1: 1.8 mm x 20 mm x 2 mm bar (below 2.0 mm pre-inset)
    TriangleMesh wide_bar = make_cube(2.1, 20.0, 2.0);
    TriangleMesh thin_bar = make_cube(1.8, 20.0, 2.0);
    thin_bar.translate(20.0f, 0.0f, 0.0f);

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "ironing_type", "top" },
        { "ironing_inset", 0.3 },
        { "ironing_ignore_thin_tops", true },
        { "ironing_min_top_width", 2.0 },
        { "enable_support", false },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" }
    });

    Print print;
    Model model;
    std::vector<TriangleMesh> meshes;
    meshes.push_back(std::move(wide_bar));
    meshes.push_back(std::move(thin_bar));
    Test::init_print(std::move(meshes), print, model, cfg, nullptr, false);
    print.process();

    REQUIRE(print.objects().size() == 2);
    REQUIRE(count_ironing_paths(*print.objects()[0]) > 0);
    REQUIRE(count_ironing_paths(*print.objects()[1]) == 0);
}

TEST_CASE("Layer with all thin tops terminates cleanly with zero ironing paths", "[IroningThinTops]")
{
    TriangleMesh thin_bar = make_cube(1.4, 20.0, 2.0);

    DynamicPrintConfig cfg = DynamicPrintConfig::full_print_config();
    cfg.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "ironing_type", "top" },
        { "ironing_ignore_thin_tops", true },
        { "ironing_min_top_width", 3.0 },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" }
    });

    Print print;
    Model model;
    Test::init_print({ std::move(thin_bar) }, print, model, cfg);
    print.process();

    REQUIRE(print.objects().size() == 1);
    REQUIRE(count_ironing_paths(*print.objects()[0]) == 0);
}

TEST_CASE("Disabling ironing thin-top filter matches stock G-code byte-for-byte", "[IroningThinTops]")
{
    DynamicPrintConfig cfg_stock = DynamicPrintConfig::full_print_config();
    cfg_stock.set_deserialize_strict({
        { "layer_height", 0.2 },
        { "initial_layer_print_height", 0.2 },
        { "ironing_type", "top" },
        { "skirt_loops", 0 },
        { "brim_type", "no_brim" }
    });

    DynamicPrintConfig cfg_explicit_off = cfg_stock;
    cfg_explicit_off.set_deserialize_strict({
        { "ironing_ignore_thin_tops", false },
        { "ironing_min_top_width", 5.0 }
    });

    auto extract_executable_gcode = [](const std::string &gcode) -> std::string {
        const size_t start = gcode.find("; EXECUTABLE_BLOCK_START");
        const size_t end   = gcode.find("; EXECUTABLE_BLOCK_END");
        if (start != std::string::npos && end != std::string::npos && end > start)
            return gcode.substr(start, end - start);
        const size_t pos = gcode.find("; CONFIG_BLOCK_START");
        return pos == std::string::npos ? gcode : gcode.substr(0, pos);
    };

    const std::string gcode_stock = extract_executable_gcode(Test::slice({ make_cube(1.5, 20.0, 2.0) }, cfg_stock));
    const std::string gcode_off   = extract_executable_gcode(Test::slice({ make_cube(1.5, 20.0, 2.0) }, cfg_explicit_off));

    REQUIRE(gcode_off == gcode_stock);
}
