#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/BayesianOptimizer.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/ConfigParamBridge.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Slic3r;

TEST_CASE("BayesianOptimizer: dimension-adaptive DoE (1D, 2D CCD, 3D Box-Behnken, 6D Sobol)", "[BayesianOptimizer]")
{
    // 1D stratified uniform grid
    {
        std::vector<BoParamSpec> specs = {
            { "x0", "X0", BoParamType::Continuous, 10.0, 50.0, 0.0, {}, false }
        };
        auto pts = BayesianOptimizer::generate_initial_design(specs, 5, 123);
        REQUIRE(pts.size() == 5);
        for (const auto &p : pts) {
            REQUIRE(p.size() == 1);
            CHECK(p[0] >= 10.0);
            CHECK(p[0] <= 50.0);
        }
        CHECK_THAT(pts.front()[0], Catch::Matchers::WithinAbs(10.0, 1e-6));
        CHECK_THAT(pts.back()[0], Catch::Matchers::WithinAbs(50.0, 1e-6));
    }

    // 2D Central Composite Design (9 points)
    {
        std::vector<BoParamSpec> specs = {
            { "x0", "X0", BoParamType::Continuous, 0.2, 0.6, 0.01, {}, false },
            { "x1", "X1", BoParamType::Integer,    20.0, 100.0, 5.0, {}, false }
        };
        auto pts = BayesianOptimizer::generate_initial_design(specs, 9, 42);
        REQUIRE(pts.size() == 9);
        for (const auto &p : pts) {
            REQUIRE(p.size() == 2);
            CHECK(p[0] >= 0.2 - 1e-9);
            CHECK(p[0] <= 0.6 + 1e-9);
            CHECK(p[1] >= 20.0);
            CHECK(p[1] <= 100.0);
            CHECK(std::abs(p[1] - std::round(p[1])) < 1e-9);
        }
    }

    // 3D exact Box-Behnken (13 points)
    {
        std::vector<BoParamSpec> specs = {
            { "lw",    "Line Width", BoParamType::Continuous, 0.28, 0.44, 0.01, {}, false },
            { "flow",  "Flow",       BoParamType::Continuous, 0.86, 1.06, 0.01, {}, false },
            { "speed", "Speed",      BoParamType::Integer,    30.0, 150.0, 5.0, {}, false }
        };
        auto pts = BayesianOptimizer::generate_initial_design(specs, 13, 99);
        REQUIRE(pts.size() == 13);
        // Last point is the center point
        CHECK_THAT(pts.back()[0], Catch::Matchers::WithinAbs(0.36, 1e-6));
        CHECK_THAT(pts.back()[1], Catch::Matchers::WithinAbs(0.96, 1e-6));
        CHECK_THAT(pts.back()[2], Catch::Matchers::WithinAbs(90.0, 1e-6));
    }

    // 6D Sobol: deterministic for fixed seed, strictly within bounds
    {
        std::vector<BoParamSpec> specs;
        for (int i = 0; i < 6; ++i)
            specs.push_back({ "p" + std::to_string(i), "P", BoParamType::Continuous, -2.0 + i, 5.0 + i, 0.0, {}, false });

        auto pts_a = BayesianOptimizer::generate_initial_design(specs, 16, 777);
        auto pts_b = BayesianOptimizer::generate_initial_design(specs, 16, 777);
        REQUIRE(pts_a.size() == 16);
        REQUIRE(pts_a == pts_b);
        for (const auto &p : pts_a) {
            REQUIRE(p.size() == 6);
            for (size_t d = 0; d < 6; ++d) {
                CHECK(p[d] >= specs[d].min_val - 1e-9);
                CHECK(p[d] <= specs[d].max_val + 1e-9);
            }
        }
    }
}

TEST_CASE("BayesianOptimizer: 4D ARD Matern-5/2 lengthscales and optimization convergence", "[BayesianOptimizer]")
{
    // True optimum at x0 = 0.72, x1 = 0.30; x2 and x3 are completely irrelevant.
    auto objective = [](const std::vector<double> &x) -> double {
        const double d0 = x[0] - 0.72;
        const double d1 = x[1] - 0.30;
        return 10.0 * std::exp(-6.0 * (d0 * d0 + d1 * d1));
    };

    std::vector<BoParamSpec> specs = {
        { "x0", "Relevant 0",   BoParamType::Continuous, 0.0, 1.0, 0.0, {}, false },
        { "x1", "Relevant 1",   BoParamType::Continuous, 0.0, 1.0, 0.0, {}, false },
        { "x2", "Irrelevant 2", BoParamType::Continuous, 0.0, 1.0, 0.0, {}, false },
        { "x3", "Irrelevant 3", BoParamType::Continuous, 0.0, 1.0, 0.0, {}, false }
    };

    BayesianOptimizer bo(specs);

    // Start with 10 initial Sobol points, then run 10 sequential BO steps (20 total evals).
    std::vector<BoObservation> obs;
    for (const auto &pt : BayesianOptimizer::generate_initial_design(specs, 10, 101))
        obs.push_back({ pt, objective(pt) });

    double best_y = -1e9;
    for (const auto &o : obs)
        best_y = std::max(best_y, o.y);

    for (int step = 0; step < 10; ++step) {
        bo.fit(obs);
        REQUIRE(bo.is_fitted());
        auto next = bo.suggest_batch(1, BoAcquisition::ExpectedImprovement, 0.01, {}, 200 + step);
        REQUIRE(next.size() == 1);
        const double y = objective(next[0].x);
        obs.push_back({ next[0].x, y });
        best_y = std::max(best_y, y);
    }

    // Final fit on all 20 observations
    bo.fit(obs);
    const auto &ell = bo.fitted_lengthscales();
    REQUIRE(ell.size() == 4);

    // Irrelevant dimensions (2, 3) must have larger ARD lengthscales than relevant dimensions (0, 1).
    const double max_rel   = std::max(ell[0], ell[1]);
    const double min_irrel = std::min(ell[2], ell[3]);
    CHECK(min_irrel > max_rel);

    // BO must converge close to the global maximum (10.0) within 20 evaluations.
    CHECK(best_y > 9.0);
}

TEST_CASE("BayesianOptimizer: Cholesky numerical resilience on duplicates and constant y", "[BayesianOptimizer]")
{
    std::vector<BoParamSpec> specs = {
        { "a", "A", BoParamType::Continuous, 0.0, 10.0, 0.0, {}, false },
        { "b", "B", BoParamType::Continuous, 0.0, 10.0, 0.0, {}, false }
    };

    // Case 1: Duplicate identical x observations with constant y
    {
        BayesianOptimizer bo(specs);
        std::vector<BoObservation> obs = {
            { { 5.0, 5.0 }, 7.0 },
            { { 5.0, 5.0 }, 7.0 },
            { { 5.0, 5.0 }, 7.0 },
            { { 5.0, 5.0 }, 7.0 },
            { { 5.0, 5.0 }, 7.0 }
        };
        bo.fit(obs);
        REQUIRE(bo.is_fitted());

        const BoPrediction p = bo.predict({ 2.5, 7.5 });
        CHECK(std::isfinite(p.mean));
        CHECK(std::isfinite(p.std));
        CHECK(std::isfinite(p.ei));
        CHECK(std::isfinite(p.ucb));
        CHECK(p.std >= 0.0);

        auto batch = bo.suggest_batch(3, BoAcquisition::ExpectedImprovement, 0.01, {}, 7);
        REQUIRE(batch.size() == 3);
        for (const auto &s : batch) {
            CHECK(std::isfinite(s.x[0]));
            CHECK(std::isfinite(s.x[1]));
            CHECK(std::isfinite(s.prediction.mean));
            CHECK(std::isfinite(s.prediction.std));
        }
    }

    // Case 2: Duplicate identical x with different y (noisy repeats)
    {
        BayesianOptimizer bo(specs);
        std::vector<BoObservation> obs = {
            { { 1.0, 2.0 }, 3.0 },
            { { 1.0, 2.0 }, 5.0 },
            { { 8.0, 7.0 }, 9.0 },
            { { 8.0, 7.0 }, 8.5 },
            { { 4.0, 4.0 }, 6.0 }
        };
        bo.fit(obs);
        REQUIRE(bo.is_fitted());
        const BoPrediction p = bo.predict({ 8.0, 7.0 });
        CHECK(std::isfinite(p.mean));
        CHECK(std::isfinite(p.std));
        CHECK(p.mean > 6.5);
    }
}

TEST_CASE("BayesianOptimizer: Contextual BO multi-span bridge parameter recovery", "[BayesianOptimizer]")
{
    // Ground truth f(speed, flow | span):
    //   span = 4 mm  -> optimal (speed = 80, flow = 1.02)
    //   span = 40 mm -> optimal (speed = 28, flow = 0.85)
    auto bridge_quality = [](double speed, double flow, double span) -> double {
        const double t          = std::clamp((span - 4.0) / (40.0 - 4.0), 0.0, 1.0);
        const double opt_speed  = 80.0 * (1.0 - t) + 28.0 * t;
        const double opt_flow   = 1.02 * (1.0 - t) + 0.85 * t;
        const double ds         = (speed - opt_speed) / 25.0;
        const double df         = (flow - opt_flow) / 0.08;
        return 10.0 * std::exp(-0.5 * (ds * ds + df * df));
    };

    std::vector<BoParamSpec> specs = {
        { "bridge_speed",   "Bridge Speed", BoParamType::Continuous, 15.0, 100.0, 1.0,  {}, false },
        { "bridge_flow",    "Bridge Flow",  BoParamType::Continuous, 0.75, 1.15,  0.01, {}, false },
        { "bridge_span_mm", "Bridge Span",  BoParamType::Continuous, 4.0,  50.0,  0.0,  {}, true  }
    };

    const std::vector<double> coupon_spans = { 5.0, 15.0, 30.0, 50.0 };
    const std::vector<std::vector<double>> fixed_contexts = { { 5.0 }, { 15.0 }, { 30.0 }, { 50.0 } };

    // Feed 12 simulated 4-span coupons (48 observations): 8 initial DoE + 4 contextual BO coupons.
    std::vector<BoObservation> obs;
    auto init_coupons = BayesianOptimizer::generate_initial_design(specs, 8, 55);
    for (const auto &c : init_coupons) {
        for (double span : coupon_spans) {
            obs.push_back({ { c[0], c[1], span }, bridge_quality(c[0], c[1], span) });
        }
    }

    BayesianOptimizer bo(specs);
    for (int round = 0; round < 2; ++round) {
        bo.fit(obs);
        auto next_coupons = bo.suggest_batch(2, BoAcquisition::ExpectedImprovement, 0.02, fixed_contexts, 900 + round);
        REQUIRE(next_coupons.size() == 2);
        for (const auto &sug : next_coupons) {
            for (double span : coupon_spans) {
                obs.push_back({ { sug.x[0], sug.x[1], span }, bridge_quality(sug.x[0], sug.x[1], span) });
            }
        }
    }

    REQUIRE(obs.size() == 48);
    bo.fit(obs);

    const auto opt_short = bo.optimize_for_context({ 4.0 }, 11);
    const auto opt_long  = bo.optimize_for_context({ 40.0 }, 12);
    REQUIRE(opt_short.size() == 3);
    REQUIRE(opt_long.size() == 3);

    // Short span (4 mm) must recover high speed (~80) & high flow (~1.02).
    // Long span (40 mm) must recover low speed (~28) & low flow (~0.85).
    CHECK(opt_short[0] > 60.0);
    CHECK(opt_short[1] > 0.96);
    CHECK(opt_long[0] < 45.0);
    CHECK(opt_long[1] < 0.92);
    CHECK(opt_short[0] > opt_long[0] + 25.0);
    CHECK(opt_short[1] > opt_long[1] + 0.08);
}

TEST_CASE("ConfigParamBridge: apply_bo_value_to_config round-trips all option types and handles unknown keys", "[BayesianOptimizer]")
{
    DynamicPrintConfig cfg;

    // coFloat
    REQUIRE(apply_bo_value_to_config(cfg, "bridge_flow", 0.92));
    CHECK_THAT(cfg.opt_float("bridge_flow"), Catch::Matchers::WithinAbs(0.92, 1e-6));

    // coPercent
    REQUIRE(apply_bo_value_to_config(cfg, "bridge_density", 95.0));
    {
        const auto *opt = cfg.opt<ConfigOptionPercent>("bridge_density");
        REQUIRE(opt != nullptr);
        CHECK_THAT(opt->value, Catch::Matchers::WithinAbs(95.0, 1e-6));
    }

    // coFloatOrPercent
    REQUIRE(apply_bo_value_to_config(cfg, "top_surface_line_width", 0.38));
    {
        const auto *opt = cfg.opt<ConfigOptionFloatOrPercent>("top_surface_line_width");
        REQUIRE(opt != nullptr);
        CHECK_THAT(opt->value, Catch::Matchers::WithinAbs(0.38, 1e-6));
        CHECK_FALSE(opt->percent);
    }

    // coFloats (non-nullable)
    REQUIRE(apply_bo_value_to_config(cfg, "nozzle_diameter", 0.6));
    {
        const auto *opt = cfg.opt<ConfigOptionFloats>("nozzle_diameter");
        REQUIRE(opt != nullptr);
        REQUIRE(!opt->empty());
        CHECK_THAT(opt->get_at(0), Catch::Matchers::WithinAbs(0.6, 1e-6));
    }

    // coFloatsNullable
    REQUIRE(apply_bo_value_to_config(cfg, "top_solid_infill_flow_ratio", 0.96));
    {
        const auto *opt = cfg.opt<ConfigOptionFloatsNullable>("top_solid_infill_flow_ratio");
        REQUIRE(opt != nullptr);
        REQUIRE(!opt->empty());
        CHECK_THAT(opt->get_at(0), Catch::Matchers::WithinAbs(0.96, 1e-6));
    }

    // coFloatsOrPercentsNullable
    REQUIRE(apply_bo_value_to_config(cfg, "overhang_3_4_speed", 35.0));
    {
        const auto *opt = cfg.opt<ConfigOptionFloatsOrPercentsNullable>("overhang_3_4_speed");
        REQUIRE(opt != nullptr);
        REQUIRE(!opt->empty());
        CHECK_THAT(opt->get_at(0).value, Catch::Matchers::WithinAbs(35.0, 1e-6));
    }

    // coInt
    REQUIRE(apply_bo_value_to_config(cfg, "top_shell_layers", 6.0));
    CHECK(cfg.opt_int("top_shell_layers") == 6);

    // coInts (alias bridge_fan_speed -> overhang_fan_speed)
    REQUIRE(apply_bo_value_to_config(cfg, "bridge_fan_speed", 85.0));
    {
        const auto *opt = cfg.opt<ConfigOptionInts>("overhang_fan_speed");
        REQUIRE(opt != nullptr);
        REQUIRE(!opt->empty());
        CHECK(opt->get_at(0) == 85);
    }

    // coBool
    REQUIRE(apply_bo_value_to_config(cfg, "enable_length_tiered_bridges", 1.0));
    CHECK(cfg.opt_bool("enable_length_tiered_bridges") == true);

    // coEnum (by string and by index)
    REQUIRE(apply_bo_value_to_config(cfg, "top_surface_pattern", 0.0, "monotonicline"));
    CHECK(cfg.opt_enum<InfillPattern>("top_surface_pattern") == ipMonotonicLine);

    REQUIRE(apply_bo_value_to_config(cfg, "ironing_type", 0.0, "top"));
    CHECK(cfg.opt_enum<IroningType>("ironing_type") == IroningType::TopSurfaces);

    // Unknown key & non-finite value must fail gracefully without throwing
    CHECK_FALSE(apply_bo_value_to_config(cfg, "nonexistent_orca_param_xyz", 1.0));
    CHECK_FALSE(apply_bo_value_to_config(cfg, "bridge_flow", std::numeric_limits<double>::quiet_NaN()));

    // list_tunable_print_config_keys returns populated metadata
    const nlohmann::json catalog = list_tunable_print_config_keys(&cfg);
    REQUIRE(catalog.is_array());
    CHECK(catalog.size() > 50);
}

TEST_CASE("BayesianOptimizer: Contextual EI uses per-context incumbent so harder contexts are not ignored", "[BayesianOptimizer]")
{
    // Easy context (span = 5 mm) scores 10.0 everywhere (already saturated).
    // Hard context (span = 50 mm) peaks at 5.0 around speed = 70 mm/s, and is poor (1.5) at low speeds.
    // With a global best_y = 10.0, EI at span = 50 mm would be ~0 and BO would ignore speed = 70.
    // With per-context best_y, BO must actively propose candidates near the hard context's optimum.
    auto quality = [](double speed, double span) -> double {
        if (span < 20.0)
            return 10.0;
        const double ds = (speed - 70.0) / 10.0;
        return 1.5 + 3.5 * std::exp(-0.5 * ds * ds);
    };

    std::vector<BoParamSpec> specs = {
        { "bridge_speed",   "Bridge Speed", BoParamType::Continuous, 20.0, 80.0, 1.0, {}, false },
        { "bridge_span_mm", "Bridge Span",  BoParamType::Continuous, 5.0,  50.0, 0.0, {}, true  }
    };
    const std::vector<std::vector<double>> contexts = { { 5.0 }, { 50.0 } };

    // Initial observations mostly in low speed [20, 45] where 50 mm is poor, plus one hint at 60.
    std::vector<BoObservation> obs;
    for (double sp : { 20.0, 25.0, 30.0, 35.0, 40.0, 45.0, 60.0 }) {
        for (const auto &ctx : contexts)
            obs.push_back({ { sp, ctx[0] }, quality(sp, ctx[0]) });
    }

    BayesianOptimizer bo(specs);
    bo.fit(obs);
    REQUIRE(bo.is_fitted());

    auto batch = bo.suggest_batch(3, BoAcquisition::ExpectedImprovement, 0.01, contexts, 42);
    REQUIRE(batch.size() == 3);

    // At least one suggestion must explore/exploit the high-speed region (> 55 mm/s) for the hard 50 mm context,
    // and the reported EI must be meaningfully positive (not crushed to ~0 by span=5mm scoring 10.0).
    bool explored_hard_opt = false;
    double max_ei = 0.0;
    for (const auto &s : batch) {
        if (s.x[0] > 55.0)
            explored_hard_opt = true;
        max_ei = std::max(max_ei, s.prediction.ei);
    }
    CHECK(explored_hard_opt);
    CHECK(max_ei > 0.05);
}

TEST_CASE("BayesianOptimizer: suggest_batch avoids duplicate quantized points under high noise", "[BayesianOptimizer]")
{
    std::vector<BoParamSpec> specs = {
        { "speed",   "Speed",   BoParamType::Integer,    25.0, 75.0,  5.0,  {}, false },
        { "flow",    "Flow",    BoParamType::Continuous, 0.72, 1.02,  0.02, {}, false },
        { "density", "Density", BoParamType::Integer,    85.0, 115.0, 5.0,  {}, false }
    };

    // Noisy conflicting observations to push sigma_n high (which previously caused Kriging Believer
    // to repeat the exact same quantized point multiple times in a single batch).
    std::vector<BoObservation> obs = {
        { { 45.0, 0.72, 110.0 }, 8.5 },
        { { 45.0, 0.72, 110.0 }, 4.0 },
        { { 45.0, 0.72, 110.0 }, 7.0 },
        { { 30.0, 0.90, 95.0  }, 5.0 },
        { { 30.0, 0.90, 95.0  }, 3.0 },
        { { 65.0, 0.80, 100.0 }, 6.0 },
        { { 65.0, 0.80, 100.0 }, 3.5 },
        { { 55.0, 0.96, 90.0  }, 4.5 },
        { { 70.0, 1.00, 115.0 }, 3.0 }
    };

    BayesianOptimizer bo(specs);
    bo.fit(obs);
    REQUIRE(bo.is_fitted());

    auto batch = bo.suggest_batch(6, BoAcquisition::ExpectedImprovement, 0.01, {}, 1337);
    REQUIRE(batch.size() == 6);

    for (size_t i = 0; i < batch.size(); ++i) {
        for (size_t j = i + 1; j < batch.size(); ++j) {
            const bool same =
                std::abs(batch[i].x[0] - batch[j].x[0]) < 1e-9 &&
                std::abs(batch[i].x[1] - batch[j].x[1]) < 1e-9 &&
                std::abs(batch[i].x[2] - batch[j].x[2]) < 1e-9;
            CHECK_FALSE(same);
        }
    }
}

TEST_CASE("BayesianOptimizer: out-of-bounds historical observations do not collide on boundary walls", "[BayesianOptimizer]")
{
    // New bounds are [25, 75], while historical points at 10 and 20 lie outside the lower bound.
    // Unclamped normalization preserves their distinct distances instead of collapsing both onto x=25.
    std::vector<BoParamSpec> specs = {
        { "speed", "Speed", BoParamType::Continuous, 25.0, 75.0, 1.0, {}, false }
    };

    std::vector<BoObservation> obs = {
        { { 10.0 }, 1.0 },
        { { 20.0 }, 5.0 },
        { { 25.0 }, 6.5 },
        { { 40.0 }, 9.0 },
        { { 55.0 }, 7.0 },
        { { 70.0 }, 4.0 }
    };

    BayesianOptimizer bo(specs);
    bo.fit(obs);
    REQUIRE(bo.is_fitted());

    // Prediction at x=25 should closely reflect the true observation at 25 (6.5),
    // not get dragged down to ~4 by clamped 10.0 and 20.0 observations.
    const BoPrediction p25 = bo.predict({ 25.0 });
    CHECK(p25.mean > 5.8);
    CHECK(p25.mean < 7.2);

    // Suggestions must still stay strictly within the current [25, 75] bounds.
    auto batch = bo.suggest_batch(3, BoAcquisition::ExpectedImprovement, 0.01, {}, 99);
    REQUIRE(batch.size() == 3);
    for (const auto &s : batch) {
        CHECK(s.x[0] >= 25.0 - 1e-9);
        CHECK(s.x[0] <= 75.0 + 1e-9);
    }
}

TEST_CASE("BayesianOptimizer: stage-aware minimum batch distance prevents early near-duplicate clustering", "[BayesianOptimizer]")
{
    // Reproduces an early-round 4D contextual bridge study (8 initial coupons, batch size 6):
    // early batches must maintain broad normalized RMS separation (>= 0.25) instead of
    // emitting near-duplicates differing by 0.01 on one axis.
    std::vector<BoParamSpec> specs = {
        { "bridge_speed",     "Speed",   BoParamType::Integer,    15.0, 90.0,  5.0,  {}, false },
        { "bridge_flow",      "Flow",    BoParamType::Continuous, 0.75, 1.10,  0.01, {}, false },
        { "bridge_density",   "Density", BoParamType::Integer,    85.0, 105.0, 5.0,  {}, false },
        { "bridge_fan_speed", "Fan",     BoParamType::Integer,    40.0, 100.0, 10.0, {}, false },
        { "bridge_span_mm",   "Span",    BoParamType::Continuous, 4.0,  50.0,  0.0,  {}, true  }
    };
    const std::vector<std::vector<double>> ctxs = { { 5.0 }, { 15.0 }, { 30.0 }, { 50.0 } };

    auto init = BayesianOptimizer::generate_initial_design(specs, 8, 42);
    std::vector<BoObservation> obs;
    for (const auto &pt : init) {
        for (const auto &c : ctxs) {
            const double y = 6.0 + 3.0 * std::exp(-std::pow((pt[1] - 0.75) / 0.06, 2.0));
            obs.push_back({ { pt[0], pt[1], pt[2], pt[3], c[0] }, y });
        }
    }

    BayesianOptimizer bo(specs);
    bo.fit(obs);
    auto batch = bo.suggest_batch(6, BoAcquisition::ExpectedImprovement, 0.02, ctxs, 204);
    REQUIRE(batch.size() == 6);

    auto norm_rms_dist = [&](const std::vector<double> &a, const std::vector<double> &b) {
        double sum_sq = 0.0;
        for (size_t d = 0; d < 4; ++d) {
            const double span = specs[d].max_val - specs[d].min_val;
            const double diff = (a[d] - b[d]) / span;
            sum_sq += diff * diff;
        }
        return std::sqrt(sum_sq / 4.0);
    };

    for (size_t i = 0; i < batch.size(); ++i) {
        for (size_t j = i + 1; j < batch.size(); ++j) {
            CHECK(norm_rms_dist(batch[i].x, batch[j].x) >= 0.24);
        }
    }
}

TEST_CASE("BayesianOptimizer: adapt_bounds expands pressed bounds and respects hard caps", "[BayesianOptimizer]")
{
    std::vector<BoParamSpec> specs = {
        { "bridge_flow",  "Flow",  BoParamType::Continuous, 0.75, 1.10, 0.01, {}, false },
        { "bridge_speed", "Speed", BoParamType::Integer,    20.0, 80.0, 5.0,  {}, false }
    };
    const std::vector<BoHardBounds> hard = {
        { 0.50, 1.35 },
        { 10.0, 120.0 }
    };

    // High scores press against low bridge_flow (0.75) while bridge_speed peaks strictly in the interior (50).
    std::vector<BoObservation> obs = {
        { { 0.75, 50.0 }, 9.6 },
        { { 0.76, 50.0 }, 9.4 },
        { { 0.85, 50.0 }, 7.5 },
        { { 0.95, 50.0 }, 5.5 },
        { { 1.05, 50.0 }, 3.5 },
        { { 0.90, 25.0 }, 4.0 },
        { { 0.90, 75.0 }, 4.2 }
    };

    const auto expansions = BayesianOptimizer::adapt_bounds(specs, obs, hard, {}, 77);
    REQUIRE_FALSE(expansions.empty());

    // bridge_flow lower bound must have expanded downward below 0.75, clamped above hard_min (0.50).
    CHECK(specs[0].min_val < 0.75);
    CHECK(specs[0].min_val >= 0.50);
    CHECK_THAT(specs[0].max_val, Catch::Matchers::WithinAbs(1.10, 1e-6));

    // bridge_speed interior optimum should leave its bounds untouched.
    CHECK_THAT(specs[1].min_val, Catch::Matchers::WithinAbs(20.0, 1e-6));
    CHECK_THAT(specs[1].max_val, Catch::Matchers::WithinAbs(80.0, 1e-6));
}

TEST_CASE("BayesianOptimizer: adapt_bounds requires measured edge evidence and ignores unmeasured GP extrapolation", "[BayesianOptimizer]")
{
    // Lowest measured flow is 0.72 (far from 0.60 lower bound), and fan is a 2-level axis {90, 100}
    // where 100 scores slightly better than 90: neither flow_min nor fan_min should expand.
    std::vector<BoParamSpec> specs = {
        { "bridge_speed",     "Speed",   BoParamType::Integer,    25.0, 90.0,  5.0,  {}, false },
        { "bridge_flow",      "Flow",    BoParamType::Continuous, 0.60, 1.02,  0.01, {}, false },
        { "bridge_density",   "Density", BoParamType::Integer,    85.0, 120.0, 5.0,  {}, false },
        { "bridge_fan_speed", "Fan",     BoParamType::Integer,    90.0, 100.0, 10.0, {}, false }
    };
    const std::vector<BoHardBounds> hard = {
        { 10.0, 400.0 },
        { 0.55, 1.35  },
        { 70.0, 135.0 },
        { 0.0,  100.0 }
    };

    std::vector<BoObservation> obs = {
        { { 40.0, 0.76,  95.0, 100.0 }, 6.0 },
        { { 50.0, 0.99,  85.0,  90.0 }, 5.2 },
        { { 25.0, 0.72, 115.0,  90.0 }, 6.8 },
        { { 70.0, 0.94, 110.0, 100.0 }, 6.8 },
        { { 50.0, 0.93, 110.0, 100.0 }, 6.5 },
        { { 45.0, 0.95, 105.0, 100.0 }, 6.5 }
    };

    BayesianOptimizer::adapt_bounds(specs, obs, hard, {}, 42);
    CHECK_THAT(specs[1].min_val, Catch::Matchers::WithinAbs(0.60, 1e-6));
    CHECK_THAT(specs[3].min_val, Catch::Matchers::WithinAbs(90.0, 1e-6));
    CHECK_THAT(specs[0].max_val, Catch::Matchers::WithinAbs(90.0, 1e-6));

    // Also verify suggest_batch does not emit two proposals identical on (speed, flow, density)
    // that only toggle the 2-level fan axis.
    BayesianOptimizer bo(specs);
    bo.fit(obs);
    auto batch = bo.suggest_batch(6, BoAcquisition::ExpectedImprovement, 0.02, {}, 300);
    REQUIRE(batch.size() == 6);
    for (size_t i = 0; i < batch.size(); ++i) {
        for (size_t j = i + 1; j < batch.size(); ++j) {
            const bool same_cont =
                std::abs(batch[i].x[0] - batch[j].x[0]) < 1e-6 &&
                std::abs(batch[i].x[1] - batch[j].x[1]) < 1e-6 &&
                std::abs(batch[i].x[2] - batch[j].x[2]) < 1e-6;
            CHECK_FALSE(same_cont);
        }
    }
}

TEST_CASE("BayesianOptimizer: noisy contextual BO avoids corner collapse and toggle-only clones at n=20", "[BayesianOptimizer]")
{
    std::vector<BoParamSpec> specs = {
        { "bridge_speed",     "Speed",   BoParamType::Integer,    15.0, 90.0,  5.0,  {}, false },
        { "bridge_flow",      "Flow",    BoParamType::Continuous, 0.60, 1.02,  0.01, {}, false },
        { "bridge_density",   "Density", BoParamType::Integer,    85.0, 120.0, 5.0,  {}, false },
        { "bridge_fan_speed", "Fan",     BoParamType::Integer,    90.0, 100.0, 10.0, {}, false },
        { "bridge_span_mm",   "Span",    BoParamType::Continuous, 4.0,  50.0,  0.0,  {}, true  }
    };

    struct Row { double spd, flow, dens, fan, s5, s15, s30, s50; };
    const std::vector<Row> rows = {
        { 40, 0.76,  95, 100, 9, 7,   6, 2   },
        { 50, 0.99,  85,  90, 9, 7,   3, 2   },
        { 25, 0.84, 100, 100, 9, 7,   6, 3   },
        { 30, 0.72,  95,  90, 9, 7,   6, 3   },
        { 55, 0.87, 110, 100, 9, 7,   5, 4   },
        { 45, 0.95, 105, 100, 9, 7,   5, 5   },
        { 70, 0.80,  90,  90, 9, 7.5, 5, 4   },
        { 70, 1.01, 105, 100, 9, 7,   5, 3   },
        { 25, 0.72, 115,  90, 9, 8,   5, 5   },
        { 25, 0.73, 115,  90, 9, 8,   5, 4   },
        { 30, 0.79, 100,  90, 9, 7,   5, 4   },
        { 50, 0.93, 110, 100, 9, 7,   5, 5   },
        { 70, 0.94, 110, 100, 9, 9,   6, 3   },
        { 25, 0.87, 110,  90, 9, 8,   5, 4   },
        { 90, 0.60, 120,  90, 9, 7,   5, 4.5 },
        { 65, 0.60, 120, 100, 9, 7,   4, 4   },
        { 90, 0.73, 120, 100, 9, 7,   4, 3   },
        { 90, 0.60, 100,  90, 9, 7.5, 4, 4   },
        { 90, 0.60,  85, 100, 9, 8,   5, 4   },
        { 60, 0.74, 110,  90, 9, 7,   4, 4   }
    };
    std::vector<BoObservation> obs;
    for (const auto &r : rows) {
        obs.push_back({ { r.spd, r.flow, r.dens, r.fan,  5.0 }, r.s5  });
        obs.push_back({ { r.spd, r.flow, r.dens, r.fan, 15.0 }, r.s15 });
        obs.push_back({ { r.spd, r.flow, r.dens, r.fan, 30.0 }, r.s30 });
        obs.push_back({ { r.spd, r.flow, r.dens, r.fan, 50.0 }, r.s50 });
    }

    const std::vector<std::vector<double>> active_ctx = { { 30.0 }, { 50.0 } };
    BayesianOptimizer bo(specs);
    bo.fit(obs);
    REQUIRE(bo.is_fitted());

    auto batch = bo.suggest_batch(6, BoAcquisition::ExpectedImprovement, 0.085, active_ctx, 360);
    REQUIRE(batch.size() == 6);

    // 0) Multi-context Kriging Believer must be strictly deterministic (guards against kb_u/kb_alpha size mismatch on c >= 1).
    auto batch_repeat = bo.suggest_batch(6, BoAcquisition::ExpectedImprovement, 0.085, active_ctx, 360);
    REQUIRE(batch_repeat.size() == batch.size());
    for (size_t i = 0; i < batch.size(); ++i) {
        REQUIRE(batch_repeat[i].x.size() == batch[i].x.size());
        for (size_t d = 0; d < batch[i].x.size(); ++d)
            CHECK_THAT(batch_repeat[i].x[d], Catch::Matchers::WithinAbs(batch[i].x[d], 1e-12));
        CHECK_THAT(batch_repeat[i].prediction.mean, Catch::Matchers::WithinAbs(batch[i].prediction.mean, 1e-12));
    }

    // 1) ARD lengthscales on continuous tuning axes must stay well-resolved (not collapsed to flat 5.0 planes).
    const auto &ells = bo.fitted_lengthscales();
    REQUIRE(ells.size() == 5);
    CHECK(ells[0] < 2.2);
    CHECK(ells[1] < 2.2);
    CHECK(ells[2] < 2.2);
    CHECK(ells[4] < 1.0); // span is strongest driver

    // 2) Top proposal and majority of the batch must target genuinely high-scoring regions (mean >= 5.0).
    CHECK(batch[0].prediction.mean > 5.2);
    CHECK(batch[0].prediction.ei > 0.15);
    int high_mean_count = 0;
    for (const auto &s : batch)
        if (s.prediction.mean >= 5.0)
            ++high_mean_count;
    CHECK(high_mean_count >= 4);

    // 3) No toggle-only clones, wide intra-batch diversity, multiple speeds, and interior flow exploration.
    int interior_flow_count = 0;
    bool has_mid_speed = false;
    for (size_t i = 0; i < batch.size(); ++i) {
        if (batch[i].x[1] >= 0.63 && batch[i].x[1] <= 0.99)
            ++interior_flow_count;
        if (batch[i].x[0] >= 25.0)
            has_mid_speed = true;
        for (size_t j = i + 1; j < batch.size(); ++j) {
            const bool same_cont =
                std::abs(batch[i].x[0] - batch[j].x[0]) < 1e-6 &&
                std::abs(batch[i].x[1] - batch[j].x[1]) < 1e-6 &&
                std::abs(batch[i].x[2] - batch[j].x[2]) < 1e-6;
            CHECK_FALSE(same_cont);
            const double d_spd  = (batch[i].x[0] - batch[j].x[0]) / 75.0;
            const double d_flow = (batch[i].x[1] - batch[j].x[1]) / 0.42;
            const double d_dens = (batch[i].x[2] - batch[j].x[2]) / 35.0;
            const double cont_rms = std::sqrt((d_spd * d_spd + d_flow * d_flow + d_dens * d_dens) / 3.0);
            CHECK(cont_rms >= 0.20);
        }
    }
    CHECK(interior_flow_count >= 2);
    CHECK(has_mid_speed);
}

TEST_CASE("optimize_for_context evaluates observed sharp ridge peaks cleanly", "[BayesianOptimizer]")
{
    std::vector<BoParamSpec> specs = {
        { "bridge_speed",     "Speed",   BoParamType::Integer,    10.0,  90.0, 5.0,  {}, false },
        { "bridge_flow",      "Flow",    BoParamType::Continuous, 0.60,  1.00, 0.01, {}, false },
        { "bridge_density",   "Density", BoParamType::Integer,    85.0, 145.0, 5.0,  {}, false },
        { "bridge_fan_speed", "Fan",     BoParamType::Integer,    80.0, 100.0, 5.0,  {}, false },
        { "bridge_span_mm",   "Span",    BoParamType::Continuous,  4.0,  50.0, 0.0,  {}, true  }
    };

    // Sharp proven peak at 30 mm (10 mm/s, 0.77, 145%, 100% -> 9.0) surrounded by mediocre points,
    // and a distinct peak at 15 mm (70 mm/s, 0.94, 110%, 100% -> 9.0).
    std::vector<BoObservation> obs = {
        { { 40.0, 0.76,  95.0, 100.0, 15.0 }, 7.0 },
        { { 40.0, 0.76,  95.0, 100.0, 30.0 }, 5.0 },
        { { 70.0, 0.94, 110.0, 100.0, 15.0 }, 9.0 },
        { { 70.0, 0.94, 110.0, 100.0, 30.0 }, 5.5 },
        { { 35.0, 0.78, 145.0,  90.0, 30.0 }, 2.0 },
        { { 55.0, 0.77, 145.0,  90.0, 30.0 }, 2.0 },
        { { 10.0, 0.74,  95.0, 100.0, 30.0 }, 7.0 },
        { { 10.0, 0.77, 120.0, 100.0, 30.0 }, 8.0 },
        { { 10.0, 0.77, 145.0, 100.0, 30.0 }, 9.0 },
        { { 15.0, 0.83, 120.0, 100.0, 30.0 }, 8.0 }
    };

    BayesianOptimizer bo(specs);
    bo.fit(obs);
    REQUIRE(bo.is_fitted());

    const auto x30 = bo.optimize_for_context({ 30.0 }, 200);
    const BoPrediction p30 = bo.predict(x30);
    CHECK(p30.mean >= 8.2);
    CHECK(x30[0] <= 15.0);
    CHECK(x30[2] >= 135.0);

    const auto x15 = bo.optimize_for_context({ 15.0 }, 201);
    const BoPrediction p15 = bo.predict(x15);
    CHECK(p15.mean >= 8.4);
    CHECK(x15[0] >= 45.0);
}
