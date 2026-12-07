#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/CostEstimation.hpp"
#include "slic3r/GUI/HMS.hpp"
#include "slic3r/GUI/StartSequenceStudioDialog.hpp"

using namespace Slic3r;
using namespace Slic3r::GUI;
using Catch::Approx;

TEST_CASE("StartSequenceStudio evaluates Bambu A1 placeholders and reports syntax errors", "[StartSequenceStudio]")
{
    DynamicPrintConfig cfg;
    cfg.set_key_value("printer_model", new ConfigOptionString("Bambu Lab A1"));
    cfg.set_key_value("printable_height", new ConfigOptionFloat(256.0));
    cfg.set_key_value("printable_area", new ConfigOptionPoints{
        Vec2d(0., 0.), Vec2d(256., 0.), Vec2d(256., 256.), Vec2d(0., 256.)
    });
    cfg.set_key_value("nozzle_temperature_initial_layer", new ConfigOptionInts{ 225 });
    cfg.set_key_value("textured_plate_temp_initial_layer", new ConfigOptionInts{ 65 });

    SECTION("extract_start_sequence_printer_meta reads bed extents and detects A1") {
        const StartSequencePrinterMeta meta = extract_start_sequence_printer_meta(cfg);
        REQUIRE(meta.model == "Bambu Lab A1");
        REQUIRE(meta.bed_x == Approx(256.0));
        REQUIRE(meta.bed_y == Approx(256.0));
        REQUIRE(meta.max_z == Approx(256.0));
        REQUIRE(meta.is_a1);
    }

    SECTION("PlaceholderParser expands nozzle/bed variables and conditional {if} blocks") {
        const std::string raw =
            "M140 S[bed_temperature_initial_layer_single]\n"
            "M109 S[nozzle_temperature_initial_layer]\n"
            "{if nozzle_temperature_initial_layer[0] > 210}\n"
            "G1 E20 F240\n"
            "{endif}\n";
        const StartSequenceEvalResult res = evaluate_start_sequence_gcode(raw, cfg);
        REQUIRE(res.error.empty());
        REQUIRE(res.resolved_gcode.find("M140 S65") != std::string::npos);
        REQUIRE(res.resolved_gcode.find("M109 S225") != std::string::npos);
        REQUIRE(res.resolved_gcode.find("G1 E20 F240") != std::string::npos);
    }

    SECTION("PlaceholderParserError is caught and returned cleanly on invalid syntax") {
        const std::string bad = "M109 S[nozzle_temperature_initial_layer]\n{if broken_syntax == }\nG28\n";
        const StartSequenceEvalResult res = evaluate_start_sequence_gcode(bad, cfg);
        REQUIRE_FALSE(res.error.empty());
    }
}

TEST_CASE("CostEstimation calculates electricity, markup, currency, and Customer's Order quotes", "[CostEstimation]")
{
    CostDisplayPrefs prefs;
    prefs.markup_percent = 50.0;
    prefs.fixed_fee      = 25.0;
    prefs.hourly_rate    = 10.0;
    prefs.order_show_markup = false;

    // 2 hours print at 150 W = 0.30 kWh * 12 PHP/kWh = 3.60 PHP electricity
    // Filament = 100 PHP, wear = 20 PHP, fixed = 25 PHP => subtotal = 148.60
    // Markup 50% = 74.30 => Total = 222.90 PHP across 3 items => 74.30 PHP/pc
    const CostBreakdown cb = compute_cost_breakdown(
        100.0, 7200.0, 150.0, 12.0, "PHP", "PHP", prefs, 3);

    REQUIRE(cb.currency_code == "PHP");
    REQUIRE(cb.currency_symbol == u8"\u20B1");
    REQUIRE(cb.electricity_kwh == Approx(0.30));
    REQUIRE(cb.electricity_cost == Approx(3.60));
    REQUIRE(cb.wear_cost == Approx(20.0));
    REQUIRE(cb.subtotal_cost == Approx(148.60));
    REQUIRE(cb.markup_cost == Approx(74.30));
    REQUIRE(cb.total_cost == Approx(222.90));
    REQUIRE(cb.unit_price == Approx(74.30));

    const std::string quote = build_customer_order_quote_text(cb, prefs, "2h0m", "30.00 m / 90.0 g");
    REQUIRE(quote.find("Customer's Order") != std::string::npos);
    REQUIRE(quote.find("222.90") != std::string::npos);
    REQUIRE(quote.find("74.30") != std::string::npos);
    // Markup hidden when order_show_markup == false
    REQUIRE(quote.find("Markup:") == std::string::npos);
}

TEST_CASE("HMSQuery normalizes Bambu A1 codes and decodes structured fallback labels", "[HMS]")
{
    REQUIRE(HMSQuery::normalize_error_code("0300-0100_0001-0001") == "0300010000010001");
    REQUIRE(HMSQuery::normalize_error_code("0700-8002") == "07008002");

    const wxString ams_label = HMSQuery::describe_bambu_code_fallback("0701-2000-0002-0099");
    REQUIRE(ams_label.Contains("AMS"));
    REQUIRE(ams_label.Contains("Slot 1"));
    REQUIRE(ams_label.Contains("0701-2000-0002-0099"));

    const wxString bed_label = HMSQuery::describe_bambu_code_fallback("0300-0100-0001-0099");
    REQUIRE(bed_label.Contains("heatbed"));

    const wxString err_label = HMSQuery::describe_bambu_code_fallback("05004099");
    REQUIRE(err_label.Contains("System / Network / Storage"));
    REQUIRE(err_label.Contains("0500-4099"));
}
