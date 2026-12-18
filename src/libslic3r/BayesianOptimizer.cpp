#include "BayesianOptimizer.hpp"

#include <Eigen/Cholesky>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>

namespace Slic3r {

namespace {

constexpr double kSqrt5     = 2.2360679774997896964;
constexpr double kInvSqrt2  = 0.70710678118654752440;
constexpr double kInvSqrt2Pi = 0.39894228040143267794;
constexpr double kTwoPi     = 6.28318530717958647692;

inline double normal_pdf(double z)
{
    return kInvSqrt2Pi * std::exp(-0.5 * z * z);
}

inline double normal_cdf(double z)
{
    return 0.5 * std::erfc(-z * kInvSqrt2);
}

// Joe & Kuo (2008) Sobol direction number parameters for dimensions 2..16.
struct SobolDimDef {
    uint32_t s;
    uint32_t a;
    std::array<uint32_t, 6> m;
};

constexpr std::array<SobolDimDef, 15> kSobolDims = {{
    { 1,  0, { 1, 0, 0, 0, 0, 0 } },       // dim 2
    { 2,  1, { 1, 3, 0, 0, 0, 0 } },       // dim 3
    { 3,  1, { 1, 3, 1, 0, 0, 0 } },       // dim 4
    { 3,  2, { 1, 1, 1, 0, 0, 0 } },       // dim 5
    { 4,  1, { 1, 1, 3, 3, 0, 0 } },       // dim 6
    { 4,  4, { 1, 3, 5, 13, 0, 0 } },      // dim 7
    { 5,  2, { 1, 1, 5, 5, 17, 0 } },      // dim 8
    { 5,  4, { 1, 1, 5, 5, 5, 0 } },       // dim 9
    { 5,  7, { 1, 1, 7, 11, 19, 0 } },     // dim 10
    { 5, 11, { 1, 1, 5, 1, 1, 0 } },       // dim 11
    { 5, 13, { 1, 1, 1, 3, 11, 0 } },      // dim 12
    { 5, 14, { 1, 3, 5, 5, 31, 0 } },      // dim 13
    { 6,  1, { 1, 3, 3, 9, 7, 49 } },      // dim 14
    { 6, 13, { 1, 1, 1, 15, 21, 21 } },    // dim 15
    { 6, 16, { 1, 3, 1, 13, 27, 49 } }     // dim 16
}};

double halton_value(uint32_t index, uint32_t base)
{
    double f = 1.0;
    double r = 0.0;
    while (index > 0) {
        f /= static_cast<double>(base);
        r += f * static_cast<double>(index % base);
        index /= base;
    }
    return r;
}

// Generate `n_points` deterministic low-discrepancy points in [0, 1]^dim
// using Sobol (up to 16D) + Halton primes (for dim > 16) with deterministic
// Cranley-Patterson shift seeded by `seed`.
std::vector<std::vector<double>> generate_sobol_unit(size_t dim, size_t n_points, uint64_t seed)
{
    std::vector<std::vector<double>> pts(n_points, std::vector<double>(dim, 0.5));
    if (dim == 0 || n_points == 0)
        return pts;

    constexpr int kBits = 31;
    constexpr double kInvScale = 1.0 / static_cast<double>(1ULL << kBits);

    // Build direction numbers for up to 16 Sobol dimensions.
    const size_t sobol_dims = std::min<size_t>(dim, 16);
    std::vector<std::array<uint32_t, kBits>> V(sobol_dims);

    // Dimension 0 (van der Corput base 2)
    for (int k = 0; k < kBits; ++k)
        V[0][k] = 1u << (kBits - 1 - k);

    for (size_t d = 1; d < sobol_dims; ++d) {
        const SobolDimDef &def = kSobolDims[d - 1];
        for (uint32_t k = 0; k < def.s; ++k)
            V[d][k] = def.m[k] << (kBits - 1 - k);
        for (int k = static_cast<int>(def.s); k < kBits; ++k) {
            uint32_t v = V[d][k - def.s] ^ (V[d][k - def.s] >> def.s);
            for (uint32_t j = 1; j < def.s; ++j) {
                if ((def.a >> (def.s - 1 - j)) & 1u)
                    v ^= V[d][k - j];
            }
            V[d][k] = v;
        }
    }

    // Deterministic Cranley-Patterson shift so fixed seed is reproducible and avoids origin corner.
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> u01(0.0, 1.0);
    std::vector<double> shift(dim, 0.0);
    for (size_t d = 0; d < dim; ++d)
        shift[d] = u01(rng);

    static constexpr std::array<uint32_t, 12> kExtraPrimes = { 59, 61, 67, 71, 73, 79, 83, 89, 97, 101, 103, 107 };

    for (size_t i = 0; i < n_points; ++i) {
        const uint32_t idx  = static_cast<uint32_t>(i + 1);
        const uint32_t gray = idx ^ (idx >> 1);
        for (size_t d = 0; d < sobol_dims; ++d) {
            uint32_t x = 0;
            uint32_t g = gray;
            for (int bit = 0; g != 0 && bit < kBits; ++bit, g >>= 1) {
                if (g & 1u)
                    x ^= V[d][bit];
            }
            double val = static_cast<double>(x) * kInvScale + shift[d];
            val -= std::floor(val);
            pts[i][d] = std::clamp(val, 0.0, 1.0);
        }
        for (size_t d = sobol_dims; d < dim; ++d) {
            const uint32_t base = kExtraPrimes[(d - sobol_dims) % kExtraPrimes.size()];
            double val = halton_value(idx, base) + shift[d];
            val -= std::floor(val);
            pts[i][d] = std::clamp(val, 0.0, 1.0);
        }
    }
    return pts;
}

double quantize_single(const BoParamSpec &spec, double val)
{
    if (!std::isfinite(val))
        val = 0.5 * (spec.min_val + spec.max_val);

    if (spec.type == BoParamType::Categorical) {
        const int max_idx = spec.categories.empty()
            ? std::max(0, static_cast<int>(std::llround(spec.max_val)))
            : static_cast<int>(spec.categories.size()) - 1;
        const int idx = std::clamp(static_cast<int>(std::llround(val)), 0, max_idx);
        return static_cast<double>(idx);
    }

    const double lo = std::min(spec.min_val, spec.max_val);
    const double hi = std::max(spec.min_val, spec.max_val);
    val = std::clamp(val, lo, hi);

    if (spec.type == BoParamType::Integer) {
        double step = (spec.step > 0.0) ? std::max(1.0, std::round(spec.step)) : 1.0;
        double q = lo + std::round((val - lo) / step) * step;
        return std::clamp(std::round(q), std::ceil(lo - 1e-9), std::floor(hi + 1e-9));
    }

    if (spec.step > 0.0) {
        double q = lo + std::round((val - lo) / spec.step) * spec.step;
        val = std::clamp(q, lo, hi);
    }
    return val;
}

double normalize_single(const BoParamSpec &spec, double raw)
{
    if (spec.type == BoParamType::Categorical) {
        return quantize_single(spec, raw);
    }
    const double lo = std::min(spec.min_val, spec.max_val);
    const double hi = std::max(spec.min_val, spec.max_val);
    const double span = hi - lo;
    if (span <= 1e-12)
        return 0.5;
    // Do NOT clamp out-of-bounds historical observations onto [0, 1] walls:
    // clamping collapses distinct out-of-range observations onto identical boundary
    // coordinates with conflicting scores and inflates sigma_n.
    return (raw - lo) / span;
}

double denormalize_single(const BoParamSpec &spec, double u)
{
    if (spec.type == BoParamType::Categorical) {
        const size_t n_cat = spec.categories.empty()
            ? static_cast<size_t>(std::max<int>(1, static_cast<int>(std::llround(spec.max_val)) + 1))
            : spec.categories.size();
        const int idx = std::clamp(static_cast<int>(std::floor(std::clamp(u, 0.0, 0.999999999) * static_cast<double>(n_cat))),
                                   0, static_cast<int>(n_cat) - 1);
        return static_cast<double>(idx);
    }
    const double lo = std::min(spec.min_val, spec.max_val);
    const double hi = std::max(spec.min_val, spec.max_val);
    return quantize_single(spec, lo + std::clamp(u, 0.0, 1.0) * (hi - lo));
}

inline double dim_diff_sq(const BoParamSpec &spec, double u_a, double u_b)
{
    if (spec.type == BoParamType::Categorical) {
        return (std::llround(u_a) == std::llround(u_b)) ? 0.0 : 1.0;
    }
    const double d = u_a - u_b;
    return d * d;
}

} // namespace

BayesianOptimizer::BayesianOptimizer(std::vector<BoParamSpec> specs)
    : m_specs(std::move(specs))
{
    m_tune_indices.reserve(m_specs.size());
    m_context_indices.reserve(m_specs.size());
    for (size_t d = 0; d < m_specs.size(); ++d) {
        if (m_specs[d].is_context)
            m_context_indices.push_back(d);
        else
            m_tune_indices.push_back(d);
    }
    m_lengthscales.assign(m_specs.size(), 0.5);
}

std::vector<double> BayesianOptimizer::quantize_point(const std::vector<double> &x) const
{
    std::vector<double> out(m_specs.size(), 0.0);
    for (size_t d = 0; d < m_specs.size(); ++d) {
        const double raw = (d < x.size()) ? x[d] : 0.5 * (m_specs[d].min_val + m_specs[d].max_val);
        out[d] = quantize_single(m_specs[d], raw);
    }
    return out;
}

std::vector<double> BayesianOptimizer::normalize_point(const std::vector<double> &x) const
{
    std::vector<double> u(m_specs.size(), 0.5);
    for (size_t d = 0; d < m_specs.size(); ++d) {
        const double raw = (d < x.size()) ? x[d] : 0.5 * (m_specs[d].min_val + m_specs[d].max_val);
        u[d] = normalize_single(m_specs[d], raw);
    }
    return u;
}

std::vector<double> BayesianOptimizer::denormalize_point(const std::vector<double> &u) const
{
    std::vector<double> x(m_specs.size(), 0.0);
    for (size_t d = 0; d < m_specs.size(); ++d) {
        const double v = (d < u.size()) ? u[d] : 0.5;
        x[d] = denormalize_single(m_specs[d], v);
    }
    return x;
}

double BayesianOptimizer::kernel_normalized(const std::vector<double> &u,
                                            const std::vector<double> &v,
                                            const std::vector<double> &ell,
                                            double                     sigma_f) const
{
    double r2 = 0.0;
    for (size_t d = 0; d < m_specs.size(); ++d) {
        const double inv_l = 1.0 / std::max(ell[d], 1e-6);
        r2 += dim_diff_sq(m_specs[d], u[d], v[d]) * inv_l * inv_l;
    }
    const double r = std::sqrt(std::max(0.0, r2));
    const double s5r = kSqrt5 * r;
    return (sigma_f * sigma_f) * (1.0 + s5r + (5.0 / 3.0) * r2) * std::exp(-s5r);
}

bool BayesianOptimizer::factorize_with_jitter(const Eigen::MatrixXd       &K_base,
                                              Eigen::LLT<Eigen::MatrixXd> &llt_out,
                                              double                      &jitter_out) const
{
    const Eigen::Index n = K_base.rows();
    for (double jit = 1e-6; jit <= 1e-2 + 1e-12; jit *= 10.0) {
        Eigen::MatrixXd K = K_base;
        K.diagonal().array() += jit;
        llt_out.compute(K);
        if (llt_out.info() == Eigen::Success) {
            // Verify diagonal entries of L are strictly positive and finite.
            bool ok = true;
            for (Eigen::Index i = 0; i < n; ++i) {
                const double diag = llt_out.matrixL()(i, i);
                if (!std::isfinite(diag) || diag <= 0.0) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                jitter_out = jit;
                return true;
            }
        }
    }
    return false;
}

std::vector<std::vector<double>> BayesianOptimizer::generate_initial_design(
    const std::vector<BoParamSpec> &specs,
    size_t                          n_points,
    uint64_t                        seed)
{
    std::vector<size_t> tune_idx;
    for (size_t d = 0; d < specs.size(); ++d) {
        if (!specs[d].is_context)
            tune_idx.push_back(d);
    }
    const size_t D_tune = tune_idx.size();
    if (D_tune == 0 || n_points == 0)
        return {};

    std::vector<std::vector<double>> unit_tune;
    unit_tune.reserve(n_points);

    if (D_tune == 1) {
        // Stratified uniform grid covering [0, 1]
        for (size_t i = 0; i < n_points; ++i) {
            const double u = (n_points == 1) ? 0.5 : static_cast<double>(i) / static_cast<double>(n_points - 1);
            unit_tune.push_back({ u });
        }
    } else if (D_tune == 2 && n_points == 9) {
        // Central Composite Design (CCD): 4 corners + 4 axial midpoints + 1 center
        unit_tune = {
            { 0.0, 0.0 }, { 1.0, 0.0 }, { 0.0, 1.0 }, { 1.0, 1.0 },
            { 0.0, 0.5 }, { 1.0, 0.5 }, { 0.5, 0.0 }, { 0.5, 1.0 },
            { 0.5, 0.5 }
        };
    } else if (D_tune == 3 && n_points == 13) {
        // Exact 13-point Box-Behnken Design (12 edge midpoints + 1 center)
        unit_tune = {
            { 0.0, 0.0, 0.5 }, { 1.0, 0.0, 0.5 }, { 0.0, 1.0, 0.5 }, { 1.0, 1.0, 0.5 },
            { 0.0, 0.5, 0.0 }, { 1.0, 0.5, 0.0 }, { 0.0, 0.5, 1.0 }, { 1.0, 0.5, 1.0 },
            { 0.5, 0.0, 0.0 }, { 0.5, 1.0, 0.0 }, { 0.5, 0.0, 1.0 }, { 0.5, 1.0, 1.0 },
            { 0.5, 0.5, 0.5 }
        };
    } else {
        // Deterministic Sobol low-discrepancy sequence
        unit_tune = generate_sobol_unit(D_tune, n_points, seed);
    }

    std::vector<std::vector<double>> result;
    result.reserve(unit_tune.size());
    for (const auto &u_row : unit_tune) {
        std::vector<double> pt(specs.size(), 0.0);
        for (size_t d = 0; d < specs.size(); ++d) {
            if (specs[d].is_context) {
                pt[d] = quantize_single(specs[d], 0.5 * (specs[d].min_val + specs[d].max_val));
            }
        }
        for (size_t k = 0; k < D_tune; ++k) {
            const size_t d = tune_idx[k];
            pt[d] = denormalize_single(specs[d], u_row[k]);
        }
        result.push_back(std::move(pt));
    }
    return result;
}

void BayesianOptimizer::fit(const std::vector<BoObservation> &observations)
{
    m_fitted = false;
    m_train_u.clear();
    const size_t D = m_specs.size();
    m_lengthscales.assign(D, 0.5);
    m_sigma_f = 1.0;
    m_sigma_n = 0.1;
    m_jitter  = 1e-6;

    // Filter finite observations.
    std::vector<BoObservation> valid;
    valid.reserve(observations.size());
    for (const auto &obs : observations) {
        if (!std::isfinite(obs.y) || obs.x.size() < D)
            continue;
        bool x_ok = true;
        for (size_t d = 0; d < D; ++d) {
            if (!std::isfinite(obs.x[d])) {
                x_ok = false;
                break;
            }
        }
        if (x_ok)
            valid.push_back(obs);
    }

    const size_t n = valid.size();
    if (n == 0 || D == 0)
        return;

    m_train_u.reserve(n);
    Eigen::VectorXd y_raw(static_cast<Eigen::Index>(n));
    m_best_y = -std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < n; ++i) {
        m_train_u.push_back(normalize_point(valid[i].x));
        y_raw(static_cast<Eigen::Index>(i)) = valid[i].y;
        m_best_y = std::max(m_best_y, valid[i].y);
    }

    m_y_mean = y_raw.mean();
    double var = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double d = y_raw(static_cast<Eigen::Index>(i)) - m_y_mean;
        var += d * d;
    }
    const double raw_std = (n > 1) ? std::sqrt(var / static_cast<double>(n)) : 0.0;
    const bool constant_y = (raw_std < 1e-6);
    m_y_std = constant_y ? 1.0 : raw_std;

    m_train_y_norm = (y_raw.array() - m_y_mean) / m_y_std;
    m_best_y_norm  = (m_best_y - m_y_mean) / m_y_std;

    // Precompute per-dimension squared distance matrices for fast ARD LML & gradient evaluation.
    std::vector<Eigen::MatrixXd> dist2(D, Eigen::MatrixXd::Zero(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n)));
    for (size_t d = 0; d < D; ++d) {
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = i + 1; j < n; ++j) {
                const double sq = dim_diff_sq(m_specs[d], m_train_u[i][d], m_train_u[j][d]);
                dist2[d](static_cast<Eigen::Index>(i), static_cast<Eigen::Index>(j)) = sq;
                dist2[d](static_cast<Eigen::Index>(j), static_cast<Eigen::Index>(i)) = sq;
            }
        }
    }

    auto build_K = [&](const std::vector<double> &ell, double sigma_f, double sigma_n) -> Eigen::MatrixXd {
        Eigen::MatrixXd r2 = Eigen::MatrixXd::Zero(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        for (size_t d = 0; d < D; ++d) {
            const double inv_l2 = 1.0 / (ell[d] * ell[d]);
            r2.noalias() += inv_l2 * dist2[d];
        }
        Eigen::MatrixXd K(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        const double sf2 = sigma_f * sigma_f;
        for (Eigen::Index i = 0; i < static_cast<Eigen::Index>(n); ++i) {
            K(i, i) = sf2 + sigma_n * sigma_n;
            for (Eigen::Index j = i + 1; j < static_cast<Eigen::Index>(n); ++j) {
                const double r2ij = std::max(0.0, r2(i, j));
                const double r    = std::sqrt(r2ij);
                const double s5r  = kSqrt5 * r;
                const double kval = sf2 * (1.0 + s5r + (5.0 / 3.0) * r2ij) * std::exp(-s5r);
                K(i, j) = kval;
                K(j, i) = kval;
            }
        }
        return K;
    };

    // Hyperparameter bounds in log-space:
    //   ell_d   in [0.05, 2.5] (with weakly-informative BoTorch-style Log-Normal MAP prior so
    //                           noisy contextual data cannot collapse all tuning axes to flat planes)
    //   sigma_f in [0.15, 3.0]
    //   sigma_n in [0.01, 1.0]
    const size_t n_params = D + 2;
    std::vector<double> lb(n_params), ub(n_params);
    for (size_t d = 0; d < D; ++d) {
        lb[d] = std::log(0.05);
        ub[d] = std::log(2.5);
    }
    lb[D]     = std::log(0.15);
    ub[D]     = std::log(3.0);
    lb[D + 1] = std::log(0.01);
    ub[D + 1] = std::log(1.0);

    const double prior_mu_log_l = std::log(0.65);
    const double prior_inv_var_l = 1.0 / (0.75 * 0.75);

    auto eval_lml_and_grad = [&](const std::vector<double> &theta,
                                 double                    &lml_out,
                                 std::vector<double>       &grad_out) -> bool {
        std::vector<double> ell(D);
        for (size_t d = 0; d < D; ++d)
            ell[d] = std::exp(theta[d]);
        const double sf = std::exp(theta[D]);
        const double sn = std::exp(theta[D + 1]);
        const double sf2 = sf * sf;
        const double sn2 = sn * sn;

        Eigen::MatrixXd r2 = Eigen::MatrixXd::Zero(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        for (size_t d = 0; d < D; ++d)
            r2.noalias() += (1.0 / (ell[d] * ell[d])) * dist2[d];

        Eigen::MatrixXd K(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        Eigen::MatrixXd dK_common(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        for (Eigen::Index i = 0; i < static_cast<Eigen::Index>(n); ++i) {
            K(i, i) = sf2 + sn2;
            dK_common(i, i) = 0.0;
            for (Eigen::Index j = i + 1; j < static_cast<Eigen::Index>(n); ++j) {
                const double r2ij = std::max(0.0, r2(i, j));
                const double r    = std::sqrt(r2ij);
                const double s5r  = kSqrt5 * r;
                const double es5r = std::exp(-s5r);
                const double kval = sf2 * (1.0 + s5r + (5.0 / 3.0) * r2ij) * es5r;
                K(i, j) = kval;
                K(j, i) = kval;
                // d(k)/d(log ell_d) = sf2 * (5/3) * (1 + sqrt(5)*r) * exp(-sqrt(5)*r) * (dist2_d / ell_d^2)
                const double c = sf2 * (5.0 / 3.0) * (1.0 + s5r) * es5r;
                dK_common(i, j) = c;
                dK_common(j, i) = c;
            }
        }

        Eigen::LLT<Eigen::MatrixXd> llt;
        double jit = 1e-6;
        if (!factorize_with_jitter(K, llt, jit))
            return false;

        const Eigen::VectorXd alpha = llt.solve(m_train_y_norm);
        double log_det = 0.0;
        for (Eigen::Index i = 0; i < static_cast<Eigen::Index>(n); ++i)
            log_det += 2.0 * std::log(llt.matrixL()(i, i));

        const double quad = m_train_y_norm.dot(alpha);
        lml_out = -0.5 * quad - 0.5 * log_det - 0.5 * static_cast<double>(n) * std::log(kTwoPi);
        // Weakly-informative Log-Normal MAP prior on ARD lengthscales.
        for (size_t d = 0; d < D; ++d) {
            const double diff = theta[d] - prior_mu_log_l;
            lml_out -= 0.5 * diff * diff * prior_inv_var_l;
        }
        if (!std::isfinite(lml_out))
            return false;

        // W = alpha * alpha^T - K^{-1}
        Eigen::MatrixXd K_inv = Eigen::MatrixXd::Identity(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        llt.solveInPlace(K_inv);
        const Eigen::MatrixXd W = alpha * alpha.transpose() - K_inv;

        grad_out.assign(n_params, 0.0);
        // Gradient w.r.t. log(ell_d)
        const Eigen::MatrixXd W_common = W.cwiseProduct(dK_common);
        for (size_t d = 0; d < D; ++d) {
            const double inv_l2 = 1.0 / (ell[d] * ell[d]);
            grad_out[d] = 0.5 * inv_l2 * W_common.cwiseProduct(dist2[d]).sum()
                        - (theta[d] - prior_mu_log_l) * prior_inv_var_l;
        }
        // Gradient w.r.t. log(sigma_f): dK/d(log sf) = 2 * K_signal
        Eigen::MatrixXd K_sig = K;
        K_sig.diagonal().array() -= sn2;
        grad_out[D] = W.cwiseProduct(K_sig).sum();
        // Gradient w.r.t. log(sigma_n): dK/d(log sn) = 2 * sn^2 * I
        grad_out[D + 1] = sn2 * W.diagonal().sum();

        for (double g : grad_out) {
            if (!std::isfinite(g))
                return false;
        }
        return true;
    };

    bool found_best = false;
    double best_lml = -std::numeric_limits<double>::infinity();
    std::vector<double> best_theta(n_params, 0.0);

    // Optimize ARD hyperparameters only when we have enough non-constant data.
    if (n >= 4 && !constant_y) {
        const std::array<double, 3> init_ells = { 0.35, 1.0, 2.2 };
        const std::array<double, 3> init_sns  = { 0.05, 0.15, 0.10 };

        for (size_t s = 0; s < init_ells.size(); ++s) {
            std::vector<double> theta(n_params);
            for (size_t d = 0; d < D; ++d)
                theta[d] = std::log(init_ells[s]);
            theta[D]     = std::log(1.0);
            theta[D + 1] = std::log(init_sns[s]);

            // Projected Adam ascent (45 iterations per start => <= 135 evals total)
            std::vector<double> m(n_params, 0.0), v(n_params, 0.0), grad(n_params, 0.0);
            constexpr double lr    = 0.14;
            constexpr double beta1 = 0.85;
            constexpr double beta2 = 0.99;
            constexpr double eps   = 1e-8;

            for (int iter = 1; iter <= 45; ++iter) {
                double lml = 0.0;
                if (!eval_lml_and_grad(theta, lml, grad))
                    break;
                if (lml > best_lml) {
                    best_lml   = lml;
                    best_theta = theta;
                    found_best = true;
                }
                const double b1_corr = 1.0 - std::pow(beta1, iter);
                const double b2_corr = 1.0 - std::pow(beta2, iter);
                double max_step = 0.0;
                for (size_t p = 0; p < n_params; ++p) {
                    m[p] = beta1 * m[p] + (1.0 - beta1) * grad[p];
                    v[p] = beta2 * v[p] + (1.0 - beta2) * grad[p] * grad[p];
                    const double m_hat = m[p] / b1_corr;
                    const double v_hat = v[p] / b2_corr;
                    const double delta = lr * m_hat / (std::sqrt(v_hat) + eps);
                    const double next  = std::clamp(theta[p] + delta, lb[p], ub[p]);
                    max_step = std::max(max_step, std::abs(next - theta[p]));
                    theta[p] = next;
                }
                if (max_step < 1e-4)
                    break;
            }
        }
    }

    if (found_best) {
        for (size_t d = 0; d < D; ++d)
            m_lengthscales[d] = std::exp(best_theta[d]);
        m_sigma_f = std::exp(best_theta[D]);
        m_sigma_n = std::exp(best_theta[D + 1]);
    } else {
        m_lengthscales.assign(D, 0.5);
        m_sigma_f = 1.0;
        m_sigma_n = constant_y ? 0.1 : 0.15;
    }

    Eigen::MatrixXd K_final = build_K(m_lengthscales, m_sigma_f, m_sigma_n);
    if (!factorize_with_jitter(K_final, m_llt, m_jitter)) {
        // Deterministic isotropic fallback.
        m_lengthscales.assign(D, 0.5);
        m_sigma_f = 1.0;
        m_sigma_n = 0.25;
        K_final = build_K(m_lengthscales, m_sigma_f, m_sigma_n);
        if (!factorize_with_jitter(K_final, m_llt, m_jitter)) {
            K_final = Eigen::MatrixXd::Identity(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
            m_llt.compute(K_final);
            m_jitter = 1e-2;
        }
    }

    m_alpha  = m_llt.solve(m_train_y_norm);
    m_fitted = true;
}

BoPrediction BayesianOptimizer::predict(const std::vector<double> &x,
                                        double                     xi,
                                        double                     beta) const
{
    BoPrediction pred;
    if (!m_fitted || m_train_u.empty())
        return pred;

    const std::vector<double> u = normalize_point(x);
    const size_t n = m_train_u.size();
    Eigen::VectorXd k_star(static_cast<Eigen::Index>(n));
    for (size_t i = 0; i < n; ++i)
        k_star(static_cast<Eigen::Index>(i)) = kernel_normalized(u, m_train_u[i], m_lengthscales, m_sigma_f);

    const double mu_norm = k_star.dot(m_alpha);
    const Eigen::VectorXd v = m_llt.matrixL().solve(k_star);
    const double var_norm = std::max(0.0, m_sigma_f * m_sigma_f - v.squaredNorm());
    const double std_norm = std::sqrt(var_norm);

    pred.mean = m_y_mean + m_y_std * mu_norm;
    pred.std  = m_y_std * std_norm;

    if (std_norm > 1e-9) {
        const double imp = mu_norm - m_best_y_norm - xi;
        const double z   = imp / std_norm;
        pred.ei = std::max(0.0, m_y_std * (imp * normal_cdf(z) + std_norm * normal_pdf(z)));
    } else {
        pred.ei = 0.0;
    }
    pred.ucb = pred.mean + beta * pred.std;
    return pred;
}

std::vector<BoSuggestion> BayesianOptimizer::suggest_batch(
    size_t                                  batch_size,
    BoAcquisition                           acq,
    double                                  beta_or_xi,
    const std::vector<std::vector<double>> &fixed_contexts,
    uint64_t                                seed) const
{
    if (batch_size == 0 || m_tune_indices.empty())
        return {};

    if (!m_fitted) {
        auto doe = generate_initial_design(m_specs, batch_size, seed);
        std::vector<BoSuggestion> out;
        out.reserve(doe.size());
        for (auto &pt : doe)
            out.push_back(BoSuggestion{ std::move(pt), BoPrediction{} });
        return out;
    }

    const size_t D_tune = m_tune_indices.size();
    const bool use_contexts = !m_context_indices.empty() && !fixed_contexts.empty();

    // Working Kriging Believer GP state (keeps learned ARD hyperparameters fixed,
    // updates Cholesky + alpha as each batch fantasy is appended).
    std::vector<std::vector<double>> kb_u = m_train_u;
    Eigen::VectorXd kb_y_norm = m_train_y_norm;
    Eigen::LLT<Eigen::MatrixXd> kb_llt = m_llt;
    Eigen::VectorXd kb_alpha = m_alpha;

    auto is_in_bounds_tune = [&](const std::vector<double> &u) -> bool {
        for (size_t d : m_tune_indices) {
            if (m_specs[d].type == BoParamType::Categorical)
                continue;
            if (u[d] < -1e-9 || u[d] > 1.0 + 1e-9)
                return false;
        }
        return true;
    };

    auto kb_predict_u = [&](const std::vector<double> &u, double best_y_norm, double xi_override = -1.0) -> BoPrediction {
        const size_t n = kb_u.size();
        Eigen::VectorXd k_star(static_cast<Eigen::Index>(n));
        for (size_t i = 0; i < n; ++i)
            k_star(static_cast<Eigen::Index>(i)) = kernel_normalized(u, kb_u[i], m_lengthscales, m_sigma_f);

        const double mu_norm = k_star.dot(kb_alpha);
        const Eigen::VectorXd v = kb_llt.matrixL().solve(k_star);
        const double var_norm = std::max(0.0, m_sigma_f * m_sigma_f - v.squaredNorm());
        const double std_norm = std::sqrt(var_norm);

        BoPrediction p;
        p.mean = m_y_mean + m_y_std * mu_norm;
        p.std  = m_y_std * std_norm;
        const double base_xi = (acq == BoAcquisition::ExpectedImprovement) ? std::max(0.0, beta_or_xi) : 0.01;
        const double xi   = (xi_override >= 0.0) ? xi_override : base_xi;
        const double beta = (acq == BoAcquisition::UCB) ? std::max(0.0, beta_or_xi) : 2.0;
        if (std_norm > 1e-9) {
            const double imp = mu_norm - best_y_norm - xi;
            const double z   = imp / std_norm;
            p.ei = std::max(0.0, m_y_std * (imp * normal_cdf(z) + std_norm * normal_pdf(z)));
        }
        p.ucb = p.mean + beta * p.std;
        return p;
    };

    // Noisy-BO plug-in GP posterior mean incumbent (mu* = max_i mu(u_i)):
    // In noiseless data mu(u_i) == y_i; under noisy human scores (1-10 ratings), using raw max(y_i)
    // sets the EI baseline far above the smoothed posterior mean everywhere, pushing Z = (mu - y*)/std
    // deep into the negative tail where EI degenerates into pure variance chasing at hypercube corners.
    double kb_best_y_norm = -std::numeric_limits<double>::infinity();
    double kb_best_any    = -std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < m_train_u.size(); ++i) {
        const BoPrediction p = kb_predict_u(m_train_u[i], 0.0);
        const double mu_n = (p.mean - m_y_mean) / m_y_std;
        kb_best_any = std::max(kb_best_any, mu_n);
        if (is_in_bounds_tune(m_train_u[i]))
            kb_best_y_norm = std::max(kb_best_y_norm, mu_n);
    }
    if (!std::isfinite(kb_best_y_norm))
        kb_best_y_norm = std::isfinite(kb_best_any) ? kb_best_any : m_best_y_norm;

    // Per-context plug-in posterior mean incumbents for contextual EI so easy contexts (e.g. 5 mm bridge)
    // do not crush Expected Improvement on harder contexts (e.g. 30/50 mm bridges) and noisy outliers
    // do not force variance-only corner chasing.
    std::vector<double> kb_best_y_norm_ctx;
    std::vector<double> init_best_y_norm_ctx;
    if (use_contexts) {
        kb_best_y_norm_ctx.resize(fixed_contexts.size(), -std::numeric_limits<double>::infinity());
        for (size_t c = 0; c < fixed_contexts.size(); ++c) {
            std::vector<double> target_cu(m_context_indices.size(), 0.5);
            for (size_t k = 0; k < m_context_indices.size(); ++k) {
                const size_t d = m_context_indices[k];
                const double raw_c = (k < fixed_contexts[c].size())
                    ? fixed_contexts[c][k]
                    : 0.5 * (m_specs[d].min_val + m_specs[d].max_val);
                target_cu[k] = normalize_single(m_specs[d], raw_c);
            }

            double best_in_bounds = -std::numeric_limits<double>::infinity();
            double best_any       = -std::numeric_limits<double>::infinity();
            for (size_t i = 0; i < m_train_u.size(); ++i) {
                std::vector<double> u_eval = m_train_u[i];
                for (size_t k = 0; k < m_context_indices.size(); ++k)
                    u_eval[m_context_indices[k]] = target_cu[k];
                const BoPrediction p = kb_predict_u(u_eval, 0.0);
                const double mu_n = (p.mean - m_y_mean) / m_y_std;
                best_any = std::max(best_any, mu_n);
                if (is_in_bounds_tune(m_train_u[i]))
                    best_in_bounds = std::max(best_in_bounds, mu_n);
            }

            if (std::isfinite(best_in_bounds))
                kb_best_y_norm_ctx[c] = best_in_bounds;
            else if (std::isfinite(best_any))
                kb_best_y_norm_ctx[c] = best_any;
            else
                kb_best_y_norm_ctx[c] = 0.0;
        }
        init_best_y_norm_ctx = kb_best_y_norm_ctx;
    }

    auto kb_refit_cholesky = [&]() {
        const size_t n = kb_u.size();
        Eigen::MatrixXd K(static_cast<Eigen::Index>(n), static_cast<Eigen::Index>(n));
        const double diag_add = m_sigma_n * m_sigma_n;
        for (size_t i = 0; i < n; ++i) {
            K(static_cast<Eigen::Index>(i), static_cast<Eigen::Index>(i)) = m_sigma_f * m_sigma_f + diag_add;
            for (size_t j = i + 1; j < n; ++j) {
                const double kv = kernel_normalized(kb_u[i], kb_u[j], m_lengthscales, m_sigma_f);
                K(static_cast<Eigen::Index>(i), static_cast<Eigen::Index>(j)) = kv;
                K(static_cast<Eigen::Index>(j), static_cast<Eigen::Index>(i)) = kv;
            }
        }
        double jit = m_jitter;
        if (!factorize_with_jitter(K, kb_llt, jit)) {
            K.diagonal().array() += 1e-2;
            kb_llt.compute(K);
        }
        kb_alpha = kb_llt.solve(kb_y_norm);
    };

    // Assemble normalized full vector from unit tunable vector + optional context values.
    auto assemble_u = [&](const std::vector<double> &u_tune, const std::vector<double> *ctx_raw) -> std::vector<double> {
        std::vector<double> u(m_specs.size(), 0.5);
        for (size_t k = 0; k < D_tune; ++k) {
            const size_t d = m_tune_indices[k];
            if (m_specs[d].type == BoParamType::Categorical)
                u[d] = denormalize_single(m_specs[d], u_tune[k]);
            else
                u[d] = std::clamp(u_tune[k], 0.0, 1.0);
        }
        for (size_t k = 0; k < m_context_indices.size(); ++k) {
            const size_t d = m_context_indices[k];
            const double raw_c = (ctx_raw && k < ctx_raw->size())
                ? (*ctx_raw)[k]
                : 0.5 * (m_specs[d].min_val + m_specs[d].max_val);
            u[d] = normalize_single(m_specs[d], raw_c);
        }
        return u;
    };

    double active_slot_xi = (acq == BoAcquisition::ExpectedImprovement) ? std::max(0.0, beta_or_xi) : 0.01;
    auto score_u_tune = [&](const std::vector<double> &u_tune) -> double {
        if (!use_contexts) {
            const BoPrediction p = kb_predict_u(assemble_u(u_tune, nullptr), kb_best_y_norm, active_slot_xi);
            return (acq == BoAcquisition::ExpectedImprovement) ? p.ei : p.ucb;
        }
        double sum_acq = 0.0;
        double max_acq = -std::numeric_limits<double>::infinity();
        for (size_t c = 0; c < fixed_contexts.size(); ++c) {
            const BoPrediction p = kb_predict_u(assemble_u(u_tune, &fixed_contexts[c]), kb_best_y_norm_ctx[c], active_slot_xi);
            const double a = (acq == BoAcquisition::ExpectedImprovement) ? p.ei : p.ucb;
            sum_acq += a;
            max_acq = std::max(max_acq, a);
        }
        const double avg_acq = sum_acq / static_cast<double>(fixed_contexts.size());
        return 0.7 * avg_acq + 0.3 * max_acq;
    };

    auto quantize_u_tune = [&](const std::vector<double> &u_tune) -> std::vector<double> {
        std::vector<double> q(D_tune, 0.0);
        for (size_t k = 0; k < D_tune; ++k)
            q[k] = denormalize_single(m_specs[m_tune_indices[k]], u_tune[k]);
        return q;
    };

    // Collect unique previously observed tunable designs (deduplicated across contexts)
    // so stage-aware spacing knows whether we are in early exploration or local refinement.
    std::vector<std::vector<double>> observed_tune;
    observed_tune.reserve(m_train_u.size());
    for (const auto &u_row : m_train_u) {
        std::vector<double> q_obs(D_tune, 0.0);
        for (size_t k = 0; k < D_tune; ++k) {
            const size_t d = m_tune_indices[k];
            if (m_specs[d].type == BoParamType::Categorical)
                q_obs[k] = quantize_single(m_specs[d], u_row[d]);
            else
                q_obs[k] = quantize_single(m_specs[d], m_specs[d].min_val + u_row[d] * (m_specs[d].max_val - m_specs[d].min_val));
        }
        bool seen = false;
        for (const auto &prev : observed_tune) {
            bool same = true;
            for (size_t k = 0; k < D_tune; ++k) {
                if (std::abs(prev[k] - q_obs[k]) > 1e-6) {
                    same = false;
                    break;
                }
            }
            if (same) {
                seen = true;
                break;
            }
        }
        if (!seen)
            observed_tune.push_back(std::move(q_obs));
    }

    // Stage-aware normalized RMS separation floor in tunable space:
    //   Early exploration (< 12 unique designs): 0.25 (prevents near-duplicates like 0.72 vs 0.73)
    //   Transition (12..24 unique designs):      linear decay 0.25 -> 0.08
    //   Refinement (>= 24 unique designs):       0.05 (allows fine local tuning without clumping)
    const size_t n_unique_obs = observed_tune.size();
    double stage_min_dist = 0.05;
    if (n_unique_obs < 12)
        stage_min_dist = 0.25;
    else if (n_unique_obs < 24)
        stage_min_dist = 0.25 - (0.25 - 0.08) * (static_cast<double>(n_unique_obs - 12) / 12.0);

    auto tune_rms_dist = [&](const std::vector<double> &a, const std::vector<double> &b_pt) -> double {
        double sum_sq = 0.0;
        for (size_t k = 0; k < D_tune; ++k) {
            const size_t d = m_tune_indices[k];
            const BoParamSpec &sp = m_specs[d];
            double diff = 0.0;
            if (sp.type == BoParamType::Categorical) {
                diff = (std::abs(a[k] - b_pt[k]) > 0.5) ? 0.5 : 0.0;
            } else {
                const double span = sp.max_val - sp.min_val;
                diff = (span > 1e-12) ? ((a[k] - b_pt[k]) / span) : 0.0;
                // A 2-level discrete/stepped axis (e.g. fan in {90, 100}) otherwise yields diff = 1.0
                // and lets two proposals share identical continuous axes while only toggling one switch.
                // Weight 0.08 keeps a toggle-only flip strictly below the 0.05 refinement RMS floor.
                if (sp.step > 0.0 && span > 1e-12) {
                    const double n_steps = span / sp.step;
                    if (n_steps <= 1.5)
                        diff *= 0.08;
                    else if (n_steps <= 2.5)
                        diff *= 0.40;
                }
            }
            sum_sq += diff * diff;
        }
        return std::sqrt(sum_sq / static_cast<double>(D_tune));
    };

    std::vector<std::vector<double>> chosen_tune;
    chosen_tune.reserve(batch_size);

    auto is_duplicate_tune = [&](const std::vector<double> &q_tune) -> bool {
        for (const auto &prev : chosen_tune) {
            bool same = true;
            for (size_t k = 0; k < D_tune; ++k) {
                if (std::abs(prev[k] - q_tune[k]) > 1e-9) {
                    same = false;
                    break;
                }
            }
            if (same)
                return true;
        }
        return false;
    };

    // Intra-batch separation floor stays wider (>= 0.22) than historical-observation spacing so
    // parallel coupons printed on the same plate always cover genuinely distinct settings.
    const double intra_batch_min_dist = std::max(stage_min_dist, 0.22);

    auto is_too_close_tune = [&](const std::vector<double> &q_tune, double obs_min_dist, double batch_min_dist) -> bool {
        if (is_duplicate_tune(q_tune))
            return true;
        if (batch_min_dist > 0.0) {
            for (const auto &prev : chosen_tune) {
                if (tune_rms_dist(prev, q_tune) < batch_min_dist)
                    return true;
            }
        }
        if (obs_min_dist > 0.0) {
            for (const auto &obs_pt : observed_tune) {
                if (tune_rms_dist(obs_pt, q_tune) < obs_min_dist)
                    return true;
            }
        }
        return false;
    };

    std::vector<BoSuggestion> suggestions;
    suggestions.reserve(batch_size);

    constexpr size_t kNumCandidates = 2048;
    constexpr size_t kTopRefine     = 8;
    static constexpr std::array<double, 4> kSteps = { 0.10, 0.03, 0.01, 0.003 };

    for (size_t b = 0; b < batch_size; ++b) {
        // Portfolio exploration ramp across batch slots: slot 0 exploits near the GP peak
        // (low xi), while later slots ramp toward the user's exploration slider so parallel
        // batches mix interior exploitation with boundary/uncertainty exploration.
        if (acq == BoAcquisition::ExpectedImprovement) {
            const double user_xi = std::max(0.0, beta_or_xi);
            const double frac = (batch_size > 1) ? (static_cast<double>(b) / static_cast<double>(batch_size - 1)) : 1.0;
            active_slot_xi = std::min(user_xi, 0.01) + frac * std::max(0.0, user_xi - 0.01);
        }
        auto cands = generate_sobol_unit(D_tune, kNumCandidates, seed + 7919ULL * (b + 1));

        std::vector<double> cand_scores(cands.size(), 0.0);
        std::vector<std::vector<double>> cand_q(cands.size());
        for (size_t i = 0; i < cands.size(); ++i) {
            cand_scores[i] = score_u_tune(cands[i]);
            cand_q[i]      = quantize_u_tune(cands[i]);
        }

        // Graceful spacing ladder: try full stage_min_dist & intra_batch_min_dist first, relaxing only if discrete space is too tight.
        const std::array<double, 4> scale_ladder = { 1.0, 0.5, 0.25, 0.0 };
        double active_obs_dist   = 0.0;
        double active_batch_dist = 0.0;
        std::vector<std::pair<double, size_t>> ranked;
        ranked.reserve(cands.size());
        bool enforce_spacing = false;

        for (double sc_mult : scale_ladder) {
            const double trial_obs   = stage_min_dist * sc_mult;
            const double trial_batch = intra_batch_min_dist * sc_mult;
            ranked.clear();
            for (size_t i = 0; i < cands.size(); ++i) {
                if (!is_too_close_tune(cand_q[i], trial_obs, trial_batch))
                    ranked.emplace_back(cand_scores[i], i);
            }
            if (!ranked.empty()) {
                active_obs_dist   = trial_obs;
                active_batch_dist = trial_batch;
                enforce_spacing   = true;
                break;
            }
        }
        if (ranked.empty()) {
            for (size_t i = 0; i < cands.size(); ++i)
                ranked.emplace_back(cand_scores[i], i);
        }

        const size_t n_top = std::min(kTopRefine, ranked.size());
        std::partial_sort(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(n_top), ranked.end(),
                          [](const auto &a, const auto &b_item) { return a.first > b_item.first; });

        std::vector<double> best_u_tune = cands[ranked[0].second];
        double best_score = ranked[0].first;

        // Multi-start local coordinate refinement around top candidates.
        for (size_t t = 0; t < n_top; ++t) {
            std::vector<double> cur = cands[ranked[t].second];
            double cur_score = ranked[t].first;

            for (double step : kSteps) {
                bool improved = true;
                int pass = 0;
                while (improved && pass < 3) {
                    improved = false;
                    ++pass;
                    for (size_t k = 0; k < D_tune; ++k) {
                        const size_t d = m_tune_indices[k];
                        if (m_specs[d].type == BoParamType::Categorical) {
                            const size_t n_cat = m_specs[d].categories.empty()
                                ? static_cast<size_t>(std::max<int>(1, static_cast<int>(std::llround(m_specs[d].max_val)) + 1))
                                : m_specs[d].categories.size();
                            const double orig = cur[k];
                            double best_cat_u = orig;
                            for (size_t c = 0; c < n_cat; ++c) {
                                cur[k] = (static_cast<double>(c) + 0.5) / static_cast<double>(n_cat);
                                if (enforce_spacing && is_too_close_tune(quantize_u_tune(cur), active_obs_dist, active_batch_dist))
                                    continue;
                                const double sc = score_u_tune(cur);
                                if (sc > cur_score + 1e-12) {
                                    cur_score  = sc;
                                    best_cat_u = cur[k];
                                    improved   = true;
                                }
                            }
                            cur[k] = best_cat_u;
                        } else {
                            const double orig = cur[k];
                            for (double dir : { -1.0, 1.0 }) {
                                const double cand_v = std::clamp(orig + dir * step, 0.0, 1.0);
                                if (std::abs(cand_v - orig) < 1e-12)
                                    continue;
                                cur[k] = cand_v;
                                if (enforce_spacing && is_too_close_tune(quantize_u_tune(cur), active_obs_dist, active_batch_dist)) {
                                    cur[k] = orig;
                                    continue;
                                }
                                const double sc = score_u_tune(cur);
                                if (sc > cur_score + 1e-12) {
                                    cur_score = sc;
                                    improved  = true;
                                    break;
                                } else {
                                    cur[k] = orig;
                                }
                            }
                        }
                    }
                }
            }

            if (cur_score > best_score && (!enforce_spacing || !is_too_close_tune(quantize_u_tune(cur), active_obs_dist, active_batch_dist))) {
                best_score  = cur_score;
                best_u_tune = std::move(cur);
            }
        }

        // Denormalize & quantize chosen tunable point.
        std::vector<double> x_best(m_specs.size(), 0.0);
        std::vector<double> q_chosen(D_tune, 0.0);
        for (size_t k = 0; k < D_tune; ++k) {
            const size_t d = m_tune_indices[k];
            x_best[d] = denormalize_single(m_specs[d], best_u_tune[k]);
            q_chosen[k] = x_best[d];
        }
        chosen_tune.push_back(std::move(q_chosen));
        for (size_t k = 0; k < m_context_indices.size(); ++k) {
            const size_t d = m_context_indices[k];
            if (use_contexts && k < fixed_contexts.front().size())
                x_best[d] = quantize_single(m_specs[d], fixed_contexts.front()[k]);
            else
                x_best[d] = quantize_single(m_specs[d], 0.5 * (m_specs[d].min_val + m_specs[d].max_val));
        }

        // Report prediction from the TRUE (unfantasized) posterior at x_best.
        BoPrediction true_pred;
        const double xi_report = (acq == BoAcquisition::ExpectedImprovement) ? std::max(0.0, beta_or_xi) : 0.01;
        const double beta_report = (acq == BoAcquisition::UCB) ? std::max(0.0, beta_or_xi) : 2.0;
        if (!use_contexts) {
            true_pred = predict(x_best, xi_report, beta_report);
        } else {
            double mean_acc = 0.0, std_acc = 0.0, ei_acc = 0.0, ucb_acc = 0.0;
            for (size_t c = 0; c < fixed_contexts.size(); ++c) {
                const auto &ctx = fixed_contexts[c];
                std::vector<double> x_ctx = x_best;
                for (size_t k = 0; k < m_context_indices.size() && k < ctx.size(); ++k)
                    x_ctx[m_context_indices[k]] = ctx[k];
                const BoPrediction pc = predict(x_ctx, xi_report, beta_report);
                double ei_ctx = 0.0;
                const double std_norm = pc.std / m_y_std;
                if (std_norm > 1e-9) {
                    const double mu_norm = (pc.mean - m_y_mean) / m_y_std;
                    const double imp = mu_norm - init_best_y_norm_ctx[c] - xi_report;
                    const double z   = imp / std_norm;
                    ei_ctx = std::max(0.0, m_y_std * (imp * normal_cdf(z) + std_norm * normal_pdf(z)));
                }
                mean_acc += pc.mean;
                std_acc  += pc.std;
                ei_acc   += ei_ctx;
                ucb_acc  += pc.ucb;
            }
            const double inv_m = 1.0 / static_cast<double>(fixed_contexts.size());
            true_pred.mean = mean_acc * inv_m;
            true_pred.std  = std_acc * inv_m;
            true_pred.ei   = ei_acc * inv_m;
            true_pred.ucb  = ucb_acc * inv_m;
        }

        suggestions.push_back(BoSuggestion{ x_best, true_pred });

        // Kriging Believer fantasy update for next batch member:
        // Appending mu(x_best) reduces posterior variance near x_best to spread the batch,
        // while keeping the EI incumbent pinned to the real observed posterior mean so an
        // unprinted fantasy cannot starve subsequent slots of exploitation.
        if (b + 1 < batch_size) {
            if (!use_contexts) {
                const std::vector<double> u_fant = normalize_point(x_best);
                const BoPrediction fp = kb_predict_u(u_fant, kb_best_y_norm);
                const double y_f_norm = (fp.mean - m_y_mean) / m_y_std;
                kb_u.push_back(u_fant);
                kb_y_norm.conservativeResize(kb_y_norm.size() + 1);
                kb_y_norm(kb_y_norm.size() - 1) = y_f_norm;
            } else {
                // Evaluate all per-context fantasy means against the CURRENT (kb_u, kb_llt, kb_alpha)
                // BEFORE mutating kb_u; pushing mid-loop makes k_star larger than kb_alpha/kb_llt
                // on c >= 1 and triggers out-of-bounds reads in Release builds.
                std::vector<std::vector<double>> fant_u;
                std::vector<double>              fant_y_norm;
                fant_u.reserve(fixed_contexts.size());
                fant_y_norm.reserve(fixed_contexts.size());
                for (size_t c = 0; c < fixed_contexts.size(); ++c) {
                    std::vector<double> x_ctx = x_best;
                    for (size_t k = 0; k < m_context_indices.size() && k < fixed_contexts[c].size(); ++k)
                        x_ctx[m_context_indices[k]] = fixed_contexts[c][k];
                    std::vector<double> u_fant = normalize_point(x_ctx);
                    const BoPrediction fp = kb_predict_u(u_fant, kb_best_y_norm_ctx[c]);
                    fant_y_norm.push_back((fp.mean - m_y_mean) / m_y_std);
                    fant_u.push_back(std::move(u_fant));
                }
                const Eigen::Index old_n = kb_y_norm.size();
                kb_y_norm.conservativeResize(old_n + static_cast<Eigen::Index>(fant_u.size()));
                for (size_t c = 0; c < fant_u.size(); ++c) {
                    kb_u.push_back(std::move(fant_u[c]));
                    kb_y_norm(old_n + static_cast<Eigen::Index>(c)) = fant_y_norm[c];
                }
            }
            kb_refit_cholesky();
        }
    }

    return suggestions;
}

std::vector<double> BayesianOptimizer::optimize_for_context(
    const std::vector<double> &context_vals,
    uint64_t                   seed) const
{
    std::vector<double> result(m_specs.size(), 0.0);
    for (size_t d = 0; d < m_specs.size(); ++d)
        result[d] = quantize_single(m_specs[d], 0.5 * (m_specs[d].min_val + m_specs[d].max_val));
    for (size_t k = 0; k < m_context_indices.size() && k < context_vals.size(); ++k)
        result[m_context_indices[k]] = quantize_single(m_specs[m_context_indices[k]], context_vals[k]);

    if (!m_fitted || m_tune_indices.empty())
        return result;

    const size_t D_tune = m_tune_indices.size();

    auto eval_mean = [&](const std::vector<double> &u_tune) -> double {
        std::vector<double> x = result;
        for (size_t k = 0; k < D_tune; ++k) {
            const size_t d = m_tune_indices[k];
            x[d] = denormalize_single(m_specs[d], u_tune[k]);
        }
        return predict(x).mean;
    };

    auto cands = generate_sobol_unit(D_tune, 2048, seed);
    // Seed with all observed training points' tunable coordinates so sharp proven peaks
    // on narrow ridges are always evaluated and refined even when Sobol misses them.
    cands.reserve(cands.size() + m_train_u.size());
    for (const auto &tu : m_train_u) {
        if (tu.size() < m_specs.size())
            continue;
        std::vector<double> u_obs(D_tune, 0.0);
        bool in_box = true;
        for (size_t k = 0; k < D_tune; ++k) {
            const double v = tu[m_tune_indices[k]];
            if (v < -1e-9 || v > 1.0 + 1e-9) {
                in_box = false;
                break;
            }
            u_obs[k] = std::clamp(v, 0.0, 1.0);
        }
        if (in_box)
            cands.push_back(std::move(u_obs));
    }
    std::vector<std::pair<double, size_t>> ranked;
    ranked.reserve(cands.size());
    for (size_t i = 0; i < cands.size(); ++i)
        ranked.emplace_back(eval_mean(cands[i]), i);

    const size_t n_top = std::min<size_t>(16, ranked.size());
    std::partial_sort(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(n_top), ranked.end(),
                      [](const auto &a, const auto &b) { return a.first > b.first; });

    std::vector<double> best_u = cands[ranked[0].second];
    double best_mu = ranked[0].first;
    static constexpr std::array<double, 4> kSteps = { 0.10, 0.03, 0.01, 0.003 };

    for (size_t t = 0; t < n_top; ++t) {
        std::vector<double> cur = cands[ranked[t].second];
        double cur_mu = ranked[t].first;
        for (double step : kSteps) {
            bool improved = true;
            int pass = 0;
            while (improved && pass < 3) {
                improved = false;
                ++pass;
                for (size_t k = 0; k < D_tune; ++k) {
                    const size_t d = m_tune_indices[k];
                    if (m_specs[d].type == BoParamType::Categorical) {
                        const size_t n_cat = m_specs[d].categories.empty()
                            ? static_cast<size_t>(std::max<int>(1, static_cast<int>(std::llround(m_specs[d].max_val)) + 1))
                            : m_specs[d].categories.size();
                        double best_cat_u = cur[k];
                        for (size_t c = 0; c < n_cat; ++c) {
                            cur[k] = (static_cast<double>(c) + 0.5) / static_cast<double>(n_cat);
                            const double mu = eval_mean(cur);
                            if (mu > cur_mu + 1e-12) {
                                cur_mu     = mu;
                                best_cat_u = cur[k];
                                improved   = true;
                            }
                        }
                        cur[k] = best_cat_u;
                    } else {
                        const double orig = cur[k];
                        for (double dir : { -1.0, 1.0 }) {
                            const double nv = std::clamp(orig + dir * step, 0.0, 1.0);
                            if (std::abs(nv - orig) < 1e-12)
                                continue;
                            cur[k] = nv;
                            const double mu = eval_mean(cur);
                            if (mu > cur_mu + 1e-12) {
                                cur_mu   = mu;
                                improved = true;
                                break;
                            } else {
                                cur[k] = orig;
                            }
                        }
                    }
                }
            }
        }
        if (cur_mu > best_mu) {
            best_mu = cur_mu;
            best_u  = std::move(cur);
        }
    }

    for (size_t k = 0; k < D_tune; ++k) {
        const size_t d = m_tune_indices[k];
        result[d] = denormalize_single(m_specs[d], best_u[k]);
    }
    return result;
}

std::vector<BoBoundExpansion> BayesianOptimizer::adapt_bounds(
    std::vector<BoParamSpec>               &specs,
    const std::vector<BoObservation>       &observations,
    const std::vector<BoHardBounds>        &hard_bounds,
    const std::vector<std::vector<double>> &fixed_contexts,
    uint64_t                                seed)
{
    std::vector<BoBoundExpansion> expansions;
    if (specs.empty() || observations.size() < 2)
        return expansions;

    const size_t D = specs.size();
    std::vector<size_t> tune_indices;
    std::vector<size_t> ctx_indices;
    for (size_t d = 0; d < D; ++d) {
        if (specs[d].is_context)
            ctx_indices.push_back(d);
        else
            tune_indices.push_back(d);
    }
    if (tune_indices.empty())
        return expansions;

    // Collect unique measured tunable groups ranked by average observed y.
    // Expansion is strictly evidence-driven from MEASURED observations (never from unmeasured
    // GP extrapolation into corners the user hasn't even printed yet).
    struct TuneGroup {
        std::vector<double> x_rep;
        double sum_y { 0.0 };
        size_t count { 0 };
        double mean_y() const { return count > 0 ? (sum_y / double(count)) : 0.0; }
    };
    std::vector<TuneGroup> groups;
    for (const auto &ob : observations) {
        if (ob.x.size() != D || !std::isfinite(ob.y))
            continue;
        bool matched = false;
        for (auto &g : groups) {
            bool same = true;
            for (size_t d : tune_indices) {
                if (std::abs(g.x_rep[d] - ob.x[d]) > 1e-6) {
                    same = false;
                    break;
                }
            }
            if (same) {
                g.sum_y += ob.y;
                g.count += 1;
                matched = true;
                break;
            }
        }
        if (!matched) {
            TuneGroup g;
            g.x_rep = ob.x;
            g.sum_y = ob.y;
            g.count = 1;
            groups.push_back(std::move(g));
        }
    }
    if (groups.size() < 4)
        return expansions;

    std::sort(groups.begin(), groups.end(), [](const TuneGroup &a, const TuneGroup &b) {
        return a.mean_y() > b.mean_y();
    });

    // Gather measured top-tier candidates: top 25% (at least 2) overall + per-context measured winners
    // (only for contexts that actually show score differentiation).
    std::vector<std::vector<double>> pressing_pts;
    const size_t n_top_measured = std::clamp<size_t>(std::max<size_t>(2, (groups.size() + 3) / 4), 1, groups.size());
    for (size_t i = 0; i < n_top_measured; ++i)
        pressing_pts.push_back(groups[i].x_rep);

    if (!ctx_indices.empty() && !fixed_contexts.empty()) {
        for (size_t c = 0; c < fixed_contexts.size(); ++c) {
            const auto &ctx = fixed_contexts[c];
            double best_y = -std::numeric_limits<double>::infinity();
            double worst_y = std::numeric_limits<double>::infinity();
            const BoObservation *best_ob = nullptr;
            for (const auto &ob : observations) {
                if (ob.x.size() != D || !std::isfinite(ob.y))
                    continue;
                bool ctx_match = true;
                for (size_t k = 0; k < ctx_indices.size() && k < ctx.size(); ++k) {
                    const size_t d = ctx_indices[k];
                    const double span = std::max(1e-9, specs[d].max_val - specs[d].min_val);
                    if (std::abs(ob.x[d] - ctx[k]) > 0.02 * span + 1e-6) {
                        ctx_match = false;
                        break;
                    }
                }
                if (ctx_match) {
                    worst_y = std::min(worst_y, ob.y);
                    if (ob.y > best_y) {
                        best_y  = ob.y;
                        best_ob = &ob;
                    }
                }
            }
            if (best_ob && (best_y - worst_y) > 0.25)
                pressing_pts.push_back(best_ob->x);
        }
    }
    (void)seed;

    auto snap_down = [](const BoParamSpec &sp, double v) -> double {
        if (sp.step > 0.0)
            v = std::floor(v / sp.step + 1e-9) * sp.step;
        if (sp.type == BoParamType::Integer)
            v = std::floor(v + 1e-9);
        return v;
    };
    auto snap_up = [](const BoParamSpec &sp, double v) -> double {
        if (sp.step > 0.0)
            v = std::ceil(v / sp.step - 1e-9) * sp.step;
        if (sp.type == BoParamType::Integer)
            v = std::ceil(v - 1e-9);
        return v;
    };

    for (size_t d : tune_indices) {
        BoParamSpec &sp = specs[d];
        if (sp.type == BoParamType::Categorical)
            continue;
        const double old_min = sp.min_val;
        const double old_max = sp.max_val;
        const double span    = old_max - old_min;
        if (span <= 1e-9)
            continue;

        const double hard_min = (d < hard_bounds.size() && std::isfinite(hard_bounds[d].min_val))
            ? hard_bounds[d].min_val
            : (old_min - 2.0 * span);
        const double hard_max = (d < hard_bounds.size() && std::isfinite(hard_bounds[d].max_val))
            ? hard_bounds[d].max_val
            : (old_max + 2.0 * span);

        const bool is_two_level = (sp.step > 0.0 && (span / sp.step) <= 1.5);

        bool top_near_low  = false;
        bool top_near_high = false;
        for (const auto &pt : pressing_pts) {
            if (d >= pt.size() || !std::isfinite(pt[d]))
                continue;
            if (pt[d] <= old_min + 0.08 * span + 1e-9)
                top_near_low = true;
            if (pt[d] >= old_max - 0.08 * span - 1e-9)
                top_near_high = true;
        }

        // Verify that measured points near the pressed bound actually outperform the rest of the domain
        // (prevents expanding bounds on noisy/flat axes or 2-level toggles like 90% vs 100% fan).
        double low_sum = 0.0, not_low_sum = 0.0;
        size_t low_cnt = 0,   not_low_cnt = 0;
        double high_sum = 0.0, not_high_sum = 0.0;
        size_t high_cnt = 0,   not_high_cnt = 0;
        for (const auto &g : groups) {
            const double xv = g.x_rep[d];
            const double yv = g.mean_y();
            if (xv <= old_min + 0.12 * span + 1e-9) {
                low_sum += yv;
                ++low_cnt;
            } else {
                not_low_sum += yv;
                ++not_low_cnt;
            }
            if (xv >= old_max - 0.12 * span - 1e-9) {
                high_sum += yv;
                ++high_cnt;
            } else {
                not_high_sum += yv;
                ++not_high_cnt;
            }
        }

        const double min_margin = is_two_level ? 0.35 : 0.15;
        const bool press_low  = top_near_low  && low_cnt > 0  && not_low_cnt > 0
                             && ((low_sum / double(low_cnt)) > (not_low_sum / double(not_low_cnt)) + min_margin);
        const bool press_high = top_near_high && high_cnt > 0 && not_high_cnt > 0
                             && ((high_sum / double(high_cnt)) > (not_high_sum / double(not_high_cnt)) + min_margin);

        double new_min = old_min;
        double new_max = old_max;
        if (press_low && old_min > hard_min + 1e-9) {
            double cand = snap_down(sp, old_min - 0.15 * span);
            if (cand >= old_min - 1e-9)
                cand = (sp.step > 0.0) ? (old_min - sp.step) : (old_min - 0.15 * span);
            new_min = std::max(hard_min, cand);
        }
        if (press_high && old_max < hard_max - 1e-9) {
            double cand = snap_up(sp, old_max + 0.15 * span);
            if (cand <= old_max + 1e-9)
                cand = (sp.step > 0.0) ? (old_max + sp.step) : (old_max + 0.15 * span);
            new_max = std::min(hard_max, cand);
        }

        if (new_min < old_min - 1e-9 || new_max > old_max + 1e-9) {
            sp.min_val = new_min;
            sp.max_val = new_max;
            BoBoundExpansion exp;
            exp.param_index = d;
            exp.key         = sp.key;
            exp.old_min     = old_min;
            exp.old_max     = old_max;
            exp.new_min     = new_min;
            exp.new_max     = new_max;
            if (new_min < old_min - 1e-9 && new_max > old_max + 1e-9)
                exp.reason = "measured top results outperformed along both bounds";
            else if (new_min < old_min - 1e-9)
                exp.reason = "measured top results outperformed along lower bound";
            else
                exp.reason = "measured top results outperformed along upper bound";
            expansions.push_back(std::move(exp));
        }
    }

    return expansions;
}

} // namespace Slic3r
