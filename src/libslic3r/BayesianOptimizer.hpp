#pragma once

#include <Eigen/Dense>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Slic3r {

enum class BoParamType {
    Continuous,
    Integer,
    Categorical
};

struct BoParamSpec {
    std::string              key;
    std::string              label;
    BoParamType              type       { BoParamType::Continuous };
    double                   min_val    { 0.0 };
    double                   max_val    { 1.0 };
    double                   step       { 0.0 }; // optional quantization step (0 = unquantized)
    std::vector<std::string> categories;         // used when type == Categorical
    bool                     is_context { false }; // true => observed context axis, not chosen by optimizer
};

struct BoObservation {
    std::vector<double> x; // raw values in parameter space (length == specs.size())
    double              y { 0.0 }; // scalar objective to MAXIMIZE
};

struct BoPrediction {
    double mean { 0.0 };
    double std  { 0.0 };
    double ei   { 0.0 };
    double ucb  { 0.0 };
};

enum class BoAcquisition {
    ExpectedImprovement,
    UCB
};

struct BoSuggestion {
    std::vector<double> x;
    BoPrediction        prediction;
};

struct BoHardBounds {
    double min_val { -1e18 };
    double max_val {  1e18 };
};

struct BoBoundExpansion {
    size_t      param_index { 0 };
    std::string key;
    double      old_min { 0.0 };
    double      old_max { 0.0 };
    double      new_min { 0.0 };
    double      new_max { 0.0 };
    std::string reason;
};

// Universal N-dimensional, mixed-type, Contextual Bayesian Optimization engine
// backed by an ARD Matern-5/2 Gaussian Process (Eigen3 only).
class BayesianOptimizer {
public:
    explicit BayesianOptimizer(std::vector<BoParamSpec> specs = {});

    const std::vector<BoParamSpec>& specs() const { return m_specs; }
    bool is_fitted() const { return m_fitted; }

    // Automatically expand tunable parameter bounds when top measured winners or GP posterior
    // peaks press within 10% of an initial box edge, clamped by physical safety hard_bounds.
    static std::vector<BoBoundExpansion> adapt_bounds(
        std::vector<BoParamSpec>               &specs,
        const std::vector<BoObservation>       &observations,
        const std::vector<BoHardBounds>        &hard_bounds    = {},
        const std::vector<std::vector<double>> &fixed_contexts = {},
        uint64_t                                seed           = 42);

    // Dimension-adaptive initial Design of Experiments (DoE) spanning tunable dims:
    //   D_tune == 1           -> stratified uniform grid
    //   D_tune == 2 (n == 9)  -> Central Composite Design (CCD)
    //   D_tune == 3 (n == 13) -> exact Box-Behnken (BB3)
    //   otherwise             -> deterministic Sobol low-discrepancy sequence
    static std::vector<std::vector<double>> generate_initial_design(
        const std::vector<BoParamSpec> &specs,
        size_t                          n_points,
        uint64_t                        seed = 42);

    // Fit ARD Matern-5/2 GP hyperparameters via log marginal likelihood maximization
    // with automatic Cholesky jitter escalation and deterministic isotropic fallback.
    void fit(const std::vector<BoObservation> &observations);

    // Predict posterior mean, standard deviation, EI, and UCB at point x.
    BoPrediction predict(const std::vector<double> &x,
                         double                     xi   = 0.01,
                         double                     beta = 2.0) const;

    // Suggest a diverse parallel batch via Sobol global search + multi-start local
    // refinement + Kriging Believer fantasization. When context dims exist and
    // fixed_contexts is non-empty, scores candidates across all provided contexts.
    std::vector<BoSuggestion> suggest_batch(
        size_t                                  batch_size,
        BoAcquisition                           acq            = BoAcquisition::ExpectedImprovement,
        double                                  beta_or_xi     = 0.01,
        const std::vector<std::vector<double>> &fixed_contexts = {},
        uint64_t                                seed           = 42) const;

    // Find argmax_x mu(x, context_vals) for a specific context slice (e.g. bridge span length).
    std::vector<double> optimize_for_context(
        const std::vector<double> &context_vals,
        uint64_t                   seed = 42) const;

    // Clamp & quantize a raw parameter vector to respect spec bounds, Integer, Categorical, and step.
    std::vector<double> quantize_point(const std::vector<double> &x) const;

    const std::vector<double>& fitted_lengthscales() const { return m_lengthscales; }
    double                     fitted_signal_std() const { return m_sigma_f; }
    double                     fitted_noise_std() const { return m_sigma_n; }
    double                     fitted_jitter() const { return m_jitter; }
    double                     best_observed_y() const { return m_best_y; }

private:
    std::vector<double> normalize_point(const std::vector<double> &x) const;
    std::vector<double> denormalize_point(const std::vector<double> &u) const;
    double              kernel_normalized(const std::vector<double> &u,
                                          const std::vector<double> &v,
                                          const std::vector<double> &ell,
                                          double                     sigma_f) const;

    bool factorize_with_jitter(const Eigen::MatrixXd            &K_base,
                               Eigen::LLT<Eigen::MatrixXd>      &llt_out,
                               double                           &jitter_out) const;

    std::vector<BoParamSpec> m_specs;
    std::vector<size_t>      m_tune_indices;
    std::vector<size_t>      m_context_indices;

    // Fitted GP state
    bool                             m_fitted { false };
    std::vector<std::vector<double>> m_train_u;
    Eigen::VectorXd                  m_train_y_norm;
    Eigen::VectorXd                  m_alpha;
    Eigen::LLT<Eigen::MatrixXd>      m_llt;

    std::vector<double> m_lengthscales;
    double              m_sigma_f      { 1.0 };
    double              m_sigma_n      { 0.1 };
    double              m_jitter       { 1e-6 };
    double              m_y_mean       { 0.0 };
    double              m_y_std        { 1.0 };
    double              m_best_y       { 0.0 };
    double              m_best_y_norm  { 0.0 };
};

} // namespace Slic3r
