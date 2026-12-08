#pragma once

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <unordered_map>

namespace Slic3r::GUI {

struct CostDisplayPrefs
{
    std::string currency_override;
    double      markup_percent         = 0.0;
    double      fixed_fee              = 0.0;
    double      hourly_rate            = 0.0;
    double      failure_buffer_percent = 0.0;

    // Default preview views (Summary, Line type, All plates)
    bool default_show_filament    = true;
    bool default_show_electricity = true;
    bool default_show_wear        = true;
    bool default_show_fixed_fee   = true;
    bool default_show_markup      = true;
    bool default_show_total       = true;

    // "Customer's Order" view
    std::string order_title              = "Customer's Order";
    bool        order_show_filament_usage = true;
    bool        order_show_print_time     = true;
    bool        order_show_filament_cost  = true;
    bool        order_show_electricity    = true;
    bool        order_show_wear           = false;
    bool        order_show_fixed_fee      = true;
    bool        order_show_markup         = false;
    bool        order_show_total_price    = true;
    bool        order_show_unit_price     = true;
};

struct CostBreakdown
{
    std::string currency_code   = "USD";
    std::string currency_symbol = "$";
    double      filament_cost   = 0.0;
    double      electricity_kwh = 0.0;
    double      electricity_cost = 0.0;
    double      wear_cost       = 0.0;
    double      failure_buffer  = 0.0;
    double      fixed_fee       = 0.0;
    double      subtotal_cost   = 0.0;
    double      markup_cost     = 0.0;
    double      total_cost      = 0.0;
    int         item_count      = 1;
    double      unit_price      = 0.0;
};

inline double parse_app_double(const AppConfig *cfg, const std::string &key, double fallback = 0.0)
{
    if (!cfg)
        return fallback;
    const std::string val = cfg->get(key);
    if (val.empty())
        return fallback;
    try {
        double v = std::stod(val);
        return std::isfinite(v) ? v : fallback;
    } catch (...) {
        return fallback;
    }
}

inline bool parse_app_bool(const AppConfig *cfg, const std::string &key, bool fallback)
{
    if (!cfg)
        return fallback;
    const std::string val = cfg->get(key);
    if (val.empty())
        return fallback;
    return val == "1" || val == "true" || val == "True";
}

inline CostDisplayPrefs load_cost_display_prefs(const AppConfig *cfg)
{
    CostDisplayPrefs p;
    if (!cfg)
        return p;

    p.currency_override      = cfg->get("cost_default_currency");
    p.markup_percent         = std::max(0.0, parse_app_double(cfg, "cost_markup_percent", 0.0));
    p.fixed_fee              = std::max(0.0, parse_app_double(cfg, "cost_fixed_fee", 0.0));
    p.hourly_rate            = std::max(0.0, parse_app_double(cfg, "cost_hourly_rate", 0.0));
    p.failure_buffer_percent = std::max(0.0, parse_app_double(cfg, "cost_failure_buffer_percent", 0.0));

    p.default_show_filament    = parse_app_bool(cfg, "cost_default_show_filament", true);
    p.default_show_electricity = parse_app_bool(cfg, "cost_default_show_electricity", true);
    p.default_show_wear        = parse_app_bool(cfg, "cost_default_show_wear", true);
    p.default_show_fixed_fee   = parse_app_bool(cfg, "cost_default_show_fixed_fee", true);
    p.default_show_markup      = parse_app_bool(cfg, "cost_default_show_markup", true);
    p.default_show_total       = parse_app_bool(cfg, "cost_default_show_total", true);

    const std::string title = cfg->get("cost_order_title");
    if (!title.empty())
        p.order_title = title;
    p.order_show_filament_usage = parse_app_bool(cfg, "cost_order_show_filament_usage", true);
    p.order_show_print_time     = parse_app_bool(cfg, "cost_order_show_print_time", true);
    p.order_show_filament_cost  = parse_app_bool(cfg, "cost_order_show_filament_cost", true);
    p.order_show_electricity    = parse_app_bool(cfg, "cost_order_show_electricity_cost", true);
    p.order_show_wear           = parse_app_bool(cfg, "cost_order_show_wear_cost", false);
    p.order_show_fixed_fee      = parse_app_bool(cfg, "cost_order_show_fixed_fee", true);
    p.order_show_markup         = parse_app_bool(cfg, "cost_order_show_markup", false);
    p.order_show_total_price    = parse_app_bool(cfg, "cost_order_show_total_price", true);
    p.order_show_unit_price     = parse_app_bool(cfg, "cost_order_show_unit_price", true);
    return p;
}

inline std::string currency_code_to_symbol(const std::string &code_in)
{
    std::string code = code_in;
    // Trim whitespace
    while (!code.empty() && std::isspace(static_cast<unsigned char>(code.front()))) code.erase(code.begin());
    while (!code.empty() && std::isspace(static_cast<unsigned char>(code.back())))  code.pop_back();
    if (code.empty() || code == "Auto")
        return "$";

    std::string upper = code;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

    // Note: Unicode currency symbols here (U+20A0..U+20CF and U+0E3F) depend on
    // ranges_currency_symbols / ranges_thai_baht_symbol in ImGuiWrapper.cpp::init_font()
    // so ImGui renders the glyphs instead of '?' under every UI language.
    static const std::unordered_map<std::string, std::string> kSymbols = {
        { "USD", "$" },
        { "EUR", u8"\u20AC" },
        { "PHP", u8"\u20B1" },
        { "GBP", u8"\u00A3" },
        { "JPY", u8"\u00A5" },
        { "CNY", u8"\u00A5" },
        { "CAD", "C$" },
        { "AUD", "A$" },
        { "CHF", "CHF " },
        { "KRW", u8"\u20A9" },
        { "INR", u8"\u20B9" },
        { "SGD", "S$" },
        { "MYR", "RM " },
        { "THB", u8"\u0E3F" },
        { "BRL", "R$" },
        { "MXN", "MX$" },
    };

    if (auto it = kSymbols.find(upper); it != kSymbols.end())
        return it->second;

    // Allow users who typed a custom symbol or code directly (e.g. "₱", "€", "PLN")
    if (code.size() <= 4 && std::all_of(code.begin(), code.end(), [](unsigned char c) { return std::isalpha(c); }))
        return upper + " ";
    return code;
}

inline std::string format_currency_amount(const std::string &symbol, double amount)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.2f", std::max(0.0, amount));
    return symbol + std::string(buf);
}

inline CostBreakdown compute_cost_breakdown(
    double                  filament_cost,
    double                  print_time_seconds,
    double                  printer_power_watts,
    double                  printer_electricity_cost_per_kwh,
    const std::string      &filament_currency,
    const std::string      &printer_currency,
    const CostDisplayPrefs &prefs,
    int                     item_count = 1)
{
    CostBreakdown cb;

    // Resolve display currency: explicit app override -> filament currency -> printer currency -> USD
    if (!prefs.currency_override.empty() && prefs.currency_override != "Auto")
        cb.currency_code = prefs.currency_override;
    else if (!filament_currency.empty())
        cb.currency_code = filament_currency;
    else if (!printer_currency.empty())
        cb.currency_code = printer_currency;
    else
        cb.currency_code = "USD";
    cb.currency_symbol = currency_code_to_symbol(cb.currency_code);

    const double hours   = std::max(0.0, print_time_seconds) / 3600.0;
    cb.filament_cost     = std::max(0.0, filament_cost);
    cb.electricity_kwh   = std::max(0.0, printer_power_watts) * hours / 1000.0;
    cb.electricity_cost  = cb.electricity_kwh * std::max(0.0, printer_electricity_cost_per_kwh);
    cb.wear_cost         = hours * std::max(0.0, prefs.hourly_rate);
    const double base    = cb.filament_cost + cb.electricity_cost + cb.wear_cost;
    cb.failure_buffer    = base * (std::max(0.0, prefs.failure_buffer_percent) / 100.0);
    cb.fixed_fee         = std::max(0.0, prefs.fixed_fee);
    cb.subtotal_cost     = base + cb.failure_buffer + cb.fixed_fee;
    cb.markup_cost       = cb.subtotal_cost * (std::max(0.0, prefs.markup_percent) / 100.0);
    cb.total_cost        = cb.subtotal_cost + cb.markup_cost;
    cb.item_count        = std::max(1, item_count);
    cb.unit_price        = cb.total_cost / static_cast<double>(cb.item_count);
    return cb;
}

inline CostBreakdown compute_cost_breakdown_from_config(
    double                  filament_cost,
    double                  print_time_seconds,
    const DynamicPrintConfig *full_config,
    const AppConfig        *app_config,
    int                     item_count = 1)
{
    double      watts     = 0.0;
    double      kwh_rate  = 0.0;
    std::string fil_cur   = "USD";
    std::string prn_cur   = "USD";

    if (full_config) {
        if (const auto *opt = full_config->opt<ConfigOptionFloat>("printer_power_consumption"))
            watts = opt->value;
        if (const auto *opt = full_config->opt<ConfigOptionFloat>("printer_electricity_cost"))
            kwh_rate = opt->value;
        if (const auto *opt = full_config->opt<ConfigOptionString>("printer_cost_currency"); opt && !opt->value.empty())
            prn_cur = opt->value;
        if (const auto *opt = full_config->opt<ConfigOptionStrings>("filament_cost_currency"); opt && !opt->values.empty() && !opt->values.front().empty())
            fil_cur = opt->values.front();
    }

    const CostDisplayPrefs prefs = load_cost_display_prefs(app_config);
    return compute_cost_breakdown(filament_cost, print_time_seconds, watts, kwh_rate, fil_cur, prn_cur, prefs, item_count);
}

inline std::string build_customer_order_quote_text(
    const CostBreakdown    &cb,
    const CostDisplayPrefs &prefs,
    const std::string      &time_text,
    const std::string      &filament_usage_text)
{
    std::ostringstream oss;
    oss << prefs.order_title << "\n";
    oss << "----------------------------\n";
    if (prefs.order_show_filament_usage && !filament_usage_text.empty())
        oss << "Material: " << filament_usage_text << "\n";
    if (prefs.order_show_print_time && !time_text.empty())
        oss << "Print Time: " << time_text << "\n";
    if (prefs.order_show_filament_cost)
        oss << "Filament Cost: " << format_currency_amount(cb.currency_symbol, cb.filament_cost) << "\n";
    if (prefs.order_show_electricity && cb.electricity_cost > 0.0)
        oss << "Electricity Cost: " << format_currency_amount(cb.currency_symbol, cb.electricity_cost) << "\n";
    if (prefs.order_show_wear && (cb.wear_cost + cb.failure_buffer) > 0.0)
        oss << "Machine / Overhead: " << format_currency_amount(cb.currency_symbol, cb.wear_cost + cb.failure_buffer) << "\n";
    if (prefs.order_show_fixed_fee && cb.fixed_fee > 0.0)
        oss << "Handling / Fixed Fee: " << format_currency_amount(cb.currency_symbol, cb.fixed_fee) << "\n";
    if (prefs.order_show_markup && cb.markup_cost > 0.0)
        oss << "Markup: " << format_currency_amount(cb.currency_symbol, cb.markup_cost) << "\n";
    if (prefs.order_show_total_price)
        oss << "Total Price: " << format_currency_amount(cb.currency_symbol, cb.total_cost) << "\n";
    if (prefs.order_show_unit_price && cb.item_count > 1)
        oss << "Unit Price (" << cb.item_count << " pcs): " << format_currency_amount(cb.currency_symbol, cb.unit_price) << "\n";
    return oss.str();
}

} // namespace Slic3r::GUI
