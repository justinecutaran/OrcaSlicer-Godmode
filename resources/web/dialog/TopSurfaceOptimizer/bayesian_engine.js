// Universal N-dimensional, mixed-type, Contextual Bayesian Optimization engine
// Pure JavaScript UMD module (runs in WebView2 browser & Node.js — zero C++ rebuilds).
//
// Implements:
//   - Dimension-adaptive DoE (1D grid, 2D CCD-9, 3D Box-Behnken-13, N-D Joe-Kuo Sobol)
//   - ARD Matern-5/2 Gaussian Process with Hvarfner/BoTorch dimension-scaled MAP priors
//     on lengthscales, noise variance, and outputscale (analytical LML + projected Adam)
//   - Numerically stable Analytic LogEI (Ament et al., NeurIPS 2023) & UCB
//   - Noisy-BO plug-in posterior mean incumbents (global & per-context)
//   - Kriging Believer batching with crisp fantasy variance reduction and decoupled
//     historical dedup vs. intra-batch spacing
//   - Winner- & GP-peak-seeded multi-start coordinate + diagonal acquisition refinement
//   - Evidence-driven adaptive bound expansion with physical hard-bound caps
//   - Smooth multi-knot bridge curve & tier derivation over full historical envelope

(function (root, factory) {
    if (typeof module === 'object' && module.exports) {
        module.exports = factory();
    } else {
        root.BayesianEngine = factory();
    }
}(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    const SQRT5 = Math.sqrt(5.0);
    const INV_SQRT2 = Math.SQRT1_2;
    const INV_SQRT2PI = 1.0 / Math.sqrt(2.0 * Math.PI);
    const TWO_PI = 2.0 * Math.PI;
    const C1_LOG_H = 0.5 * Math.log(2.0 * Math.PI);
    const C2_LOG_H = 0.5 * Math.log(Math.PI / 2.0);

    // -------------------------------------------------------------------------
    // High-accuracy error functions & Analytic LogEI (Ament et al., NeurIPS 2023)
    // -------------------------------------------------------------------------

    // Rational Chebyshev approximation of erfcx(x) = exp(x^2) * erfc(x) for x >= 0
    // (Cody 1969 / Winitzki-style; accurate to < 1e-14 across all x >= 0 without overflow).
    function erfcxPos(x) {
        if (x < 0.0) {
            return Math.exp(x * x) * (2.0 - Math.exp(-x * x) * erfcxPos(-x));
        }
        if (x === 0.0) return 1.0;

        if (x <= 4.0) {
            // Rational approximation for erfcx(x) on [0, 4] (Cody 1969)
            const p = [
                5.64188496988670089e-1,
                8.88314979438837594e0,
                6.61191906371416295e1,
                2.98635138197400131e2,
                8.81952221241769090e2,
                1.71204761263407058e3,
                2.05107837782607147e3,
                1.23033935479799725e3,
                2.15311535474403846e-8
            ];
            const q = [
                1.0,
                1.57449261107098347e1,
                1.17693950891312499e2,
                5.37181101862009858e2,
                1.62138957456669019e3,
                3.29079923573345963e3,
                4.36261909014324716e3,
                3.43936767414372164e3,
                1.23033935480374942e3
            ];
            let xnum = p[8] * x;
            let xden = x;
            for (let i = 0; i < 7; i++) {
                xnum = (xnum + p[i]) * x;
                xden = (xden + q[i + 1]) * x;
            }
            return (xnum + p[7]) / (xden + q[8]);
        }

        if (x < 26.543) {
            // Rational approximation for erfcx(x) on [4, 26.5] (Cody 1969)
            const invX2 = 1.0 / (x * x);
            const p = [
                3.05326634961232344e-1,
                3.60344899949804439e-1,
                1.25781726111229246e-1,
                1.60837851487422766e-2,
                6.58749161529837803e-4,
                1.63153871373020978e-2
            ];
            const q = [
                1.0,
                2.56852019228982242e0,
                1.87295284992346047e0,
                5.27905102951428412e-1,
                6.05183413124413191e-2,
                2.33520497626869185e-3
            ];
            let xnum = p[5] * invX2;
            let xden = invX2;
            for (let i = 0; i < 4; i++) {
                xnum = (xnum + p[i]) * invX2;
                xden = (xden + q[i + 1]) * invX2;
            }
            const corr = invX2 * (xnum + p[4]) / (xden + q[5]);
            return (1.0 / Math.sqrt(Math.PI) - corr) / x;
        }

        // Asymptotic expansion for x >= 26.543: erfcx(x) ~ (1 / (sqrt(pi)*x)) * (1 - 1/(2x^2) + 3/(4x^4) - 15/(8x^6))
        const invX2 = 1.0 / (x * x);
        return (1.0 / (Math.sqrt(Math.PI) * x)) * (1.0 - 0.5 * invX2 + 0.75 * invX2 * invX2 - 1.875 * invX2 * invX2 * invX2);
    }

    function erfc(x) {
        if (x >= 0.0) {
            if (x > 27.0) return 0.0;
            return Math.exp(-x * x) * erfcxPos(x);
        }
        return 2.0 - erfc(-x);
    }

    function normalPdf(z) {
        return INV_SQRT2PI * Math.exp(-0.5 * z * z);
    }

    function normalCdf(z) {
        return 0.5 * erfc(-z * INV_SQRT2);
    }

    // Numerically stable log(1 - exp(a)) for a < 0 (Maechler 2012)
    function log1mexp(a) {
        if (a >= 0.0) return -Infinity;
        if (a > -Math.LN2) {
            return Math.log(-Math.expm1(a));
        }
        return Math.log1p(-Math.exp(a));
    }

    // Analytic log(phi(z) + z * Phi(z)) — Ament et al., NeurIPS 2023 Eq. (9)
    // Strictly smooth and non-vanishing for arbitrarily negative z.
    function logH(z) {
        if (z > -1.0) {
            return Math.log(Math.max(1e-300, normalPdf(z) + z * normalCdf(z)));
        }
        if (z > -25.0) {
            const absZ = -z;
            const term = erfcxPos(absZ * INV_SQRT2) * absZ;
            const arg = Math.log(Math.max(1e-300, term)) + C2_LOG_H;
            return -0.5 * z * z - C1_LOG_H + log1mexp(Math.min(-1e-15, arg));
        }
        // Asymptotic expansion: phi(z) + z*Phi(z) = phi(z) * (1/z^2 - 3/z^4 + 15/z^6 - ...)
        const invZ2 = 1.0 / (z * z);
        return -0.5 * z * z - C1_LOG_H - 2.0 * Math.log(-z) + Math.log1p(-3.0 * invZ2 + 15.0 * invZ2 * invZ2);
    }

    function computeLogEiAndEi(muNorm, stdNorm, bestYNorm, xi, yStd) {
        if (!(stdNorm > 1e-12)) {
            return { logEi: -1e30, ei: 0.0 };
        }
        const z = (muNorm - bestYNorm - xi) / stdNorm;
        const logEiNorm = logH(z) + Math.log(stdNorm);
        const logEi = logEiNorm + Math.log(Math.max(1e-12, yStd));
        const ei = logEi < -700.0 ? 0.0 : Math.exp(Math.min(700.0, logEi));
        return { logEi, ei };
    }

    // -------------------------------------------------------------------------
    // Deterministic seeded PRNG & Joe-Kuo (2008) Sobol low-discrepancy sequence
    // -------------------------------------------------------------------------

    function createRng(seed) {
        let a = (Number(seed) >>> 0) || 1;
        return function nextU01() {
            a = (a + 0x6D2B79F5) >>> 0;
            let t = Math.imul(a ^ (a >>> 15), 1 | a);
            t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
            return ((t ^ (t >>> 14)) >>> 0) / 4294967296.0;
        };
    }

    const SOBOL_DIMS = [
        { s: 1, a: 0,  m: [1, 0, 0, 0, 0, 0] },      // dim 2
        { s: 2, a: 1,  m: [1, 3, 0, 0, 0, 0] },      // dim 3
        { s: 3, a: 1,  m: [1, 3, 1, 0, 0, 0] },      // dim 4
        { s: 3, a: 2,  m: [1, 1, 1, 0, 0, 0] },      // dim 5
        { s: 4, a: 1,  m: [1, 1, 3, 3, 0, 0] },      // dim 6
        { s: 4, a: 4,  m: [1, 3, 5, 13, 0, 0] },     // dim 7
        { s: 5, a: 2,  m: [1, 1, 5, 5, 17, 0] },     // dim 8
        { s: 5, a: 4,  m: [1, 1, 5, 5, 5, 0] },      // dim 9
        { s: 5, a: 7,  m: [1, 1, 7, 11, 19, 0] },    // dim 10
        { s: 5, a: 11, m: [1, 1, 5, 1, 1, 0] },      // dim 11
        { s: 5, a: 13, m: [1, 1, 1, 3, 11, 0] },     // dim 12
        { s: 5, a: 14, m: [1, 3, 5, 5, 31, 0] },     // dim 13
        { s: 6, a: 1,  m: [1, 3, 3, 9, 7, 49] },     // dim 14
        { s: 6, a: 13, m: [1, 1, 1, 15, 21, 21] },   // dim 15
        { s: 6, a: 16, m: [1, 3, 1, 13, 27, 49] }    // dim 16
    ];

    const EXTRA_PRIMES = [59, 61, 67, 71, 73, 79, 83, 89, 97, 101, 103, 107];

    function haltonValue(index, base) {
        let f = 1.0;
        let r = 0.0;
        let i = index;
        while (i > 0) {
            f /= base;
            r += f * (i % base);
            i = Math.floor(i / base);
        }
        return r;
    }

    function generateSobolUnit(dim, nPoints, seed) {
        if (dim <= 0 || nPoints <= 0) return [];
        const K_BITS = 31;
        const INV_SCALE = 1.0 / 2147483648.0; // 2^31
        const sobolDims = Math.min(dim, 16);

        const V = new Array(sobolDims);
        V[0] = new Uint32Array(K_BITS);
        for (let k = 0; k < K_BITS; k++) {
            V[0][k] = (1 << (K_BITS - 1 - k)) >>> 0;
        }
        for (let d = 1; d < sobolDims; d++) {
            const def = SOBOL_DIMS[d - 1];
            const vd = new Uint32Array(K_BITS);
            for (let k = 0; k < def.s; k++) {
                vd[k] = (def.m[k] << (K_BITS - 1 - k)) >>> 0;
            }
            for (let k = def.s; k < K_BITS; k++) {
                let v = (vd[k - def.s] ^ (vd[k - def.s] >>> def.s)) >>> 0;
                for (let j = 1; j < def.s; j++) {
                    if (((def.a >>> (def.s - 1 - j)) & 1) !== 0) {
                        v = (v ^ vd[k - j]) >>> 0;
                    }
                }
                vd[k] = v;
            }
            V[d] = vd;
        }

        const rng = createRng(seed);
        const shift = new Float64Array(dim);
        for (let d = 0; d < dim; d++) shift[d] = rng();

        const pts = new Array(nPoints);
        for (let i = 0; i < nPoints; i++) {
            const idx = (i + 1) >>> 0;
            const gray = (idx ^ (idx >>> 1)) >>> 0;
            const row = new Array(dim);
            for (let d = 0; d < sobolDims; d++) {
                let x = 0;
                let g = gray;
                const vd = V[d];
                for (let bit = 0; g !== 0 && bit < K_BITS; bit++, g >>>= 1) {
                    if ((g & 1) !== 0) x = (x ^ vd[bit]) >>> 0;
                }
                let val = (x >>> 0) * INV_SCALE + shift[d];
                val -= Math.floor(val);
                row[d] = Math.max(0.0, Math.min(1.0, val));
            }
            for (let d = sobolDims; d < dim; d++) {
                const base = EXTRA_PRIMES[(d - sobolDims) % EXTRA_PRIMES.length];
                let val = haltonValue(idx, base) + shift[d];
                val -= Math.floor(val);
                row[d] = Math.max(0.0, Math.min(1.0, val));
            }
            pts[i] = row;
        }
        return pts;
    }

    // -------------------------------------------------------------------------
    // Parameter Specs, Normalization, Quantization, and DoE
    // -------------------------------------------------------------------------

    function normalizeSpec(raw) {
        const typeStr = String(raw.type || 'continuous').toLowerCase();
        const type = (typeStr === 'integer' || typeStr === 'int') ? 'integer'
            : (typeStr === 'categorical' || typeStr === 'enum') ? 'categorical'
                : 'continuous';
        let min = Number(raw.min != null ? raw.min : (raw.min_val != null ? raw.min_val : 0.0));
        let max = Number(raw.max != null ? raw.max : (raw.max_val != null ? raw.max_val : 1.0));
        if (!Number.isFinite(min)) min = 0.0;
        if (!Number.isFinite(max)) max = 1.0;
        if (max < min) {
            const tmp = min;
            min = max;
            max = tmp;
        }
        const categories = Array.isArray(raw.categories) ? raw.categories.slice() : [];
        if (type === 'categorical' && categories.length > 0) {
            min = 0;
            max = Math.max(0, categories.length - 1);
        }
        let step = Number(raw.step != null ? raw.step : 0.0);
        if (!Number.isFinite(step) || step < 0.0) step = 0.0;
        return {
            key: String(raw.key || ''),
            label: String(raw.label || raw.key || ''),
            type,
            min,
            max,
            step,
            categories,
            isContext: Boolean(raw.isContext || raw.is_context)
        };
    }

    function cleanFloat(v) {
        if (!Number.isFinite(v)) return v;
        return Math.round(v * 1e10) / 1e10;
    }

    function quantizeSingle(spec, val) {
        if (!Number.isFinite(val)) val = 0.5 * (spec.min + spec.max);
        if (spec.type === 'categorical') {
            const maxIdx = spec.categories.length > 0
                ? spec.categories.length - 1
                : Math.max(0, Math.round(spec.max));
            return Math.max(0, Math.min(maxIdx, Math.round(val)));
        }
        const lo = Math.min(spec.min, spec.max);
        const hi = Math.max(spec.min, spec.max);
        let clamped = Math.max(lo, Math.min(hi, val));
        if (spec.type === 'integer') {
            const step = spec.step > 0.0 ? Math.max(1.0, Math.round(spec.step)) : 1.0;
            const q = lo + Math.round((clamped - lo) / step) * step;
            return Math.max(Math.ceil(lo - 1e-9), Math.min(Math.floor(hi + 1e-9), Math.round(q)));
        }
        if (spec.step > 0.0) {
            const q = lo + Math.round((clamped - lo) / spec.step) * spec.step;
            clamped = Math.max(lo, Math.min(hi, q));
        }
        return cleanFloat(clamped);
    }

    function normalizeSingle(spec, raw) {
        if (spec.type === 'categorical') {
            return quantizeSingle(spec, raw);
        }
        const lo = Math.min(spec.min, spec.max);
        const hi = Math.max(spec.min, spec.max);
        const span = hi - lo;
        if (span <= 1e-12) return 0.5;
        // Unclamped so historical out-of-bounds points retain true relative distances
        return (raw - lo) / span;
    }

    function denormalizeSingle(spec, u) {
        if (spec.type === 'categorical') {
            const nCat = spec.categories.length > 0
                ? spec.categories.length
                : Math.max(1, Math.round(spec.max) + 1);
            const idx = Math.max(0, Math.min(nCat - 1, Math.floor(Math.max(0.0, Math.min(0.999999999, u)) * nCat)));
            return idx;
        }
        const lo = Math.min(spec.min, spec.max);
        const hi = Math.max(spec.min, spec.max);
        const uc = Math.max(0.0, Math.min(1.0, u));
        return quantizeSingle(spec, lo + uc * (hi - lo));
    }

    function dimDiffSq(spec, ua, ub) {
        if (spec.type === 'categorical') {
            return Math.round(ua) === Math.round(ub) ? 0.0 : 1.0;
        }
        const d = ua - ub;
        return d * d;
    }

    function generateInitialDesign(rawSpecs, nPoints, seed) {
        const specs = (rawSpecs || []).map(normalizeSpec);
        const tuneIdx = [];
        for (let d = 0; d < specs.length; d++) {
            if (!specs[d].isContext) tuneIdx.push(d);
        }
        const dTune = tuneIdx.length;
        const nPts = Math.max(0, Math.floor(Number(nPoints) || 0));
        if (dTune === 0 || nPts === 0) return [];

        let unitTune;
        if (dTune === 1) {
            unitTune = [];
            for (let i = 0; i < nPts; i++) {
                unitTune.push([nPts === 1 ? 0.5 : i / (nPts - 1)]);
            }
        } else if (dTune === 2 && nPts === 9) {
            unitTune = [
                [0.0, 0.0], [1.0, 0.0], [0.0, 1.0], [1.0, 1.0],
                [0.0, 0.5], [1.0, 0.5], [0.5, 0.0], [0.5, 1.0],
                [0.5, 0.5]
            ];
        } else if (dTune === 3 && nPts === 13) {
            unitTune = [
                [0.0, 0.0, 0.5], [1.0, 0.0, 0.5], [0.0, 1.0, 0.5], [1.0, 1.0, 0.5],
                [0.0, 0.5, 0.0], [1.0, 0.5, 0.0], [0.0, 0.5, 1.0], [1.0, 0.5, 1.0],
                [0.5, 0.0, 0.0], [0.5, 1.0, 0.0], [0.5, 0.0, 1.0], [0.5, 1.0, 1.0],
                [0.5, 0.5, 0.5]
            ];
        } else {
            unitTune = generateSobolUnit(dTune, nPts, seed != null ? seed : 42);
        }

        const out = new Array(unitTune.length);
        for (let r = 0; r < unitTune.length; r++) {
            const uRow = unitTune[r];
            const pt = new Array(specs.length).fill(0.0);
            for (let d = 0; d < specs.length; d++) {
                if (specs[d].isContext) {
                    pt[d] = quantizeSingle(specs[d], 0.5 * (specs[d].min + specs[d].max));
                }
            }
            for (let k = 0; k < dTune; k++) {
                const d = tuneIdx[k];
                pt[d] = denormalizeSingle(specs[d], uRow[k]);
            }
            out[r] = pt;
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // Flat Float64Array Cholesky & Linear Solvers
    // -------------------------------------------------------------------------

    function choleskyDecompose(K, n, jitter) {
        const L = new Float64Array(n * n);
        for (let i = 0; i < n; i++) {
            const iOff = i * n;
            for (let j = 0; j <= i; j++) {
                const jOff = j * n;
                let sum = K[iOff + j] + (i === j ? jitter : 0.0);
                for (let k = 0; k < j; k++) {
                    sum -= L[iOff + k] * L[jOff + k];
                }
                if (i === j) {
                    if (!Number.isFinite(sum) || sum <= 0.0) return null;
                    L[iOff + j] = Math.sqrt(sum);
                } else {
                    L[iOff + j] = sum / L[jOff + j];
                }
            }
        }
        return L;
    }

    function factorizeWithJitter(K, n) {
        for (let jit = 1e-6; jit <= 1e-2 + 1e-12; jit *= 10.0) {
            const L = choleskyDecompose(K, n, jit);
            if (L !== null) return { L, jitter: jit };
        }
        return null;
    }

    function solveLowerVec(L, n, b) {
        const y = new Float64Array(n);
        for (let i = 0; i < n; i++) {
            const iOff = i * n;
            let sum = b[i];
            for (let k = 0; k < i; k++) sum -= L[iOff + k] * y[k];
            y[i] = sum / L[iOff + i];
        }
        return y;
    }

    function solveUpperTransposeVec(L, n, y) {
        const x = new Float64Array(n);
        for (let i = n - 1; i >= 0; i--) {
            let sum = y[i];
            for (let k = i + 1; k < n; k++) sum -= L[k * n + i] * x[k];
            x[i] = sum / L[i * n + i];
        }
        return x;
    }

    function solveCholeskyVec(L, n, b) {
        return solveUpperTransposeVec(L, n, solveLowerVec(L, n, b));
    }

    function invertFromCholesky(L, n) {
        // Compute K^{-1} = L^{-T} L^{-1}
        const Linv = new Float64Array(n * n);
        for (let i = 0; i < n; i++) {
            const iOff = i * n;
            const diag = L[iOff + i];
            Linv[iOff + i] = 1.0 / diag;
            for (let j = 0; j < i; j++) {
                let sum = 0.0;
                for (let k = j; k < i; k++) {
                    sum += L[iOff + k] * Linv[k * n + j];
                }
                Linv[iOff + j] = -sum / diag;
            }
        }
        const Kinv = new Float64Array(n * n);
        for (let i = 0; i < n; i++) {
            for (let j = i; j < n; j++) {
                let sum = 0.0;
                for (let k = j; k < n; k++) {
                    sum += Linv[k * n + i] * Linv[k * n + j];
                }
                Kinv[i * n + j] = sum;
                Kinv[j * n + i] = sum;
            }
        }
        return Kinv;
    }

    // -------------------------------------------------------------------------
    // Physical Hard Bounds & Evidence-Driven Bound Adaptation
    // -------------------------------------------------------------------------

    function computeHardBoundsForSpecs(rawSpecs, nozzleDiameter, tunableKeys) {
        const specs = (rawSpecs || []).map(normalizeSpec);
        const nozzleD = (Number.isFinite(nozzleDiameter) && nozzleDiameter > 0.05) ? nozzleDiameter : 0.4;
        const keyMeta = new Map();
        if (Array.isArray(tunableKeys)) {
            for (const tk of tunableKeys) {
                if (tk && tk.key) keyMeta.set(tk.key, tk);
            }
        }

        return specs.map(s => {
            if (s.type === 'categorical' || s.isContext) {
                return { min: s.min, max: s.max };
            }
            let lo = -1e18;
            let hi = 1e18;
            const meta = keyMeta.get(s.key);
            if (meta) {
                if (Number.isFinite(meta.min) && meta.min > -1e15) lo = Math.max(lo, meta.min);
                if (Number.isFinite(meta.max) && meta.max < 1e15) hi = Math.min(hi, meta.max);
            }

            const k = s.key.toLowerCase();
            if (k.includes('fan_speed') || k.includes('seam_gap') || k.includes('infill_wall_overlap')) {
                lo = Math.max(lo, 0.0);
                hi = Math.min(hi, 100.0);
            } else if (k.includes('bridge_density')) {
                lo = Math.max(lo, 70.0);
                hi = Math.min(hi, 150.0);
            } else if (k.includes('flow_ratio') || k === 'bridge_flow') {
                lo = Math.max(lo, 0.55);
                hi = Math.min(hi, 1.35);
            } else if (k.includes('line_width')) {
                lo = Math.max(lo, Math.max(0.15, nozzleD * 0.55));
                hi = Math.min(hi, Math.max(1.20, nozzleD * 2.50));
            } else if (k.includes('seam_slope_min_length')) {
                lo = Math.max(lo, 1.0);
                hi = Math.min(hi, 50.0);
            } else if (k.includes('speed')) {
                lo = Math.max(lo, 10.0);
                hi = Math.min(hi, 400.0);
            } else if (k.includes('temperature')) {
                lo = Math.max(lo, 150.0);
                hi = Math.min(hi, 350.0);
            } else if (k.includes('pressure_advance')) {
                lo = Math.max(lo, 0.0);
                hi = Math.min(hi, 0.50);
            } else if (k.includes('retraction_length')) {
                lo = Math.max(lo, 0.0);
                hi = Math.min(hi, 12.0);
            } else if (k.includes('acceleration')) {
                lo = Math.max(lo, 100.0);
                hi = Math.min(hi, 30000.0);
            } else if (k.includes('angle')) {
                lo = Math.max(lo, 0.0);
                hi = Math.min(hi, 360.0);
            } else {
                const span = Math.max(1e-6, s.max - s.min);
                lo = Math.max(lo, s.min - 3.0 * span);
                hi = Math.min(hi, s.max + 3.0 * span);
            }

            // Never shrink explicit user bounds
            lo = Math.min(lo, s.min);
            hi = Math.max(hi, s.max);
            return { min: lo, max: hi };
        });
    }

    function adaptBounds(specs, observations, hardBounds, fixedContexts) {
        const expansions = [];
        if (!specs || specs.length === 0 || !observations || observations.length < 2) {
            return expansions;
        }
        const D = specs.length;
        const tuneIndices = [];
        const ctxIndices = [];
        for (let d = 0; d < D; d++) {
            if (specs[d].isContext) ctxIndices.push(d);
            else tuneIndices.push(d);
        }
        if (tuneIndices.length === 0) return expansions;

        const groups = [];
        for (const ob of observations) {
            if (!ob || !Array.isArray(ob.x) || ob.x.length < D || !Number.isFinite(ob.y)) continue;
            let matched = false;
            for (const g of groups) {
                let same = true;
                for (const d of tuneIndices) {
                    if (Math.abs(g.xRep[d] - ob.x[d]) > 1e-6) {
                        same = false;
                        break;
                    }
                }
                if (same) {
                    g.sumY += ob.y;
                    g.count += 1;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                groups.push({ xRep: ob.x.slice(), sumY: ob.y, count: 1 });
            }
        }
        if (groups.length < 4) return expansions;

        groups.sort((a, b) => (b.sumY / b.count) - (a.sumY / a.count));

        const nTopMeasured = Math.max(1, Math.min(groups.length, Math.max(2, Math.floor((groups.length + 3) / 4))));
        const pressingPts = [];
        for (let i = 0; i < nTopMeasured; i++) pressingPts.push(groups[i].xRep);

        if (ctxIndices.length > 0 && Array.isArray(fixedContexts) && fixedContexts.length > 0) {
            for (const ctx of fixedContexts) {
                let bestY = -Infinity;
                let worstY = Infinity;
                let bestOb = null;
                for (const ob of observations) {
                    if (!ob || !Array.isArray(ob.x) || ob.x.length < D || !Number.isFinite(ob.y)) continue;
                    let ctxMatch = true;
                    for (let k = 0; k < ctxIndices.length && k < ctx.length; k++) {
                        const d = ctxIndices[k];
                        const span = Math.max(1e-9, specs[d].max - specs[d].min);
                        if (Math.abs(ob.x[d] - ctx[k]) > 0.02 * span + 1e-6) {
                            ctxMatch = false;
                            break;
                        }
                    }
                    if (ctxMatch) {
                        if (ob.y < worstY) worstY = ob.y;
                        if (ob.y > bestY) {
                            bestY = ob.y;
                            bestOb = ob;
                        }
                    }
                }
                if (bestOb && (bestY - worstY) > 0.25) {
                    pressingPts.push(bestOb.x);
                }
            }
        }

        const snapDown = (sp, v) => {
            if (sp.step > 0.0) v = Math.floor(v / sp.step + 1e-9) * sp.step;
            if (sp.type === 'integer') v = Math.floor(v + 1e-9);
            return cleanFloat(v);
        };
        const snapUp = (sp, v) => {
            if (sp.step > 0.0) v = Math.ceil(v / sp.step - 1e-9) * sp.step;
            if (sp.type === 'integer') v = Math.ceil(v - 1e-9);
            return cleanFloat(v);
        };

        const EXPAND_FRAC = 0.25;

        for (const d of tuneIndices) {
            const sp = specs[d];
            if (sp.type === 'categorical') continue;
            const oldMin = sp.min;
            const oldMax = sp.max;
            const span = oldMax - oldMin;
            if (span <= 1e-9) continue;

            const hb = (Array.isArray(hardBounds) && hardBounds[d]) ? hardBounds[d] : null;
            const hardMin = (hb && Number.isFinite(hb.min)) ? hb.min : (oldMin - 2.0 * span);
            const hardMax = (hb && Number.isFinite(hb.max)) ? hb.max : (oldMax + 2.0 * span);
            const isTwoLevel = sp.step > 0.0 && (span / sp.step) <= 1.5;

            let topNearLow = false;
            let topNearHigh = false;
            for (const pt of pressingPts) {
                if (d >= pt.length || !Number.isFinite(pt[d])) continue;
                if (pt[d] <= oldMin + 0.08 * span + 1e-9) topNearLow = true;
                if (pt[d] >= oldMax - 0.08 * span - 1e-9) topNearHigh = true;
            }

            let lowSum = 0.0, notLowSum = 0.0, lowCnt = 0, notLowCnt = 0;
            let highSum = 0.0, notHighSum = 0.0, highCnt = 0, notHighCnt = 0;
            for (const g of groups) {
                const xv = g.xRep[d];
                const yv = g.sumY / g.count;
                if (xv <= oldMin + 0.12 * span + 1e-9) { lowSum += yv; lowCnt++; }
                else { notLowSum += yv; notLowCnt++; }
                if (xv >= oldMax - 0.12 * span - 1e-9) { highSum += yv; highCnt++; }
                else { notHighSum += yv; notHighCnt++; }
            }

            const minMargin = isTwoLevel ? 0.35 : 0.15;
            const pressLow = topNearLow && lowCnt > 0 && notLowCnt > 0
                && ((lowSum / lowCnt) > (notLowSum / notLowCnt) + minMargin);
            const pressHigh = topNearHigh && highCnt > 0 && notHighCnt > 0
                && ((highSum / highCnt) > (notHighSum / notHighCnt) + minMargin);

            let newMin = oldMin;
            let newMax = oldMax;
            if (pressLow && oldMin > hardMin + 1e-9) {
                let cand = snapDown(sp, oldMin - EXPAND_FRAC * span);
                if (cand >= oldMin - 1e-9) {
                    cand = sp.step > 0.0 ? cleanFloat(oldMin - sp.step) : cleanFloat(oldMin - EXPAND_FRAC * span);
                }
                newMin = Math.max(hardMin, cand);
            }
            if (pressHigh && oldMax < hardMax - 1e-9) {
                let cand = snapUp(sp, oldMax + EXPAND_FRAC * span);
                if (cand <= oldMax + 1e-9) {
                    cand = sp.step > 0.0 ? cleanFloat(oldMax + sp.step) : cleanFloat(oldMax + EXPAND_FRAC * span);
                }
                newMax = Math.min(hardMax, cand);
            }

            if (newMin < oldMin - 1e-9 || newMax > oldMax + 1e-9) {
                sp.min = newMin;
                sp.max = newMax;
                const expandedLow = newMin < oldMin - 1e-12;
                const expandedHigh = newMax > oldMax + 1e-12;
                const reason = (expandedLow && expandedHigh)
                    ? 'measured top results outperformed along both bounds'
                    : (expandedLow ? 'measured top results outperformed along lower bound'
                        : 'measured top results outperformed along upper bound');
                expansions.push({
                    paramIndex: d,
                    key: sp.key,
                    oldMin,
                    oldMax,
                    newMin,
                    newMax,
                    expandedLow,
                    expandedHigh,
                    reason
                });
            }
        }
        return expansions;
    }

    // -------------------------------------------------------------------------
    // Core BayesianOptimizer Class (ARD Matern-5/2 GP + LogEI + Kriging Believer)
    // -------------------------------------------------------------------------

    class BayesianOptimizer {
        constructor(rawSpecs) {
            this.specs = (rawSpecs || []).map(normalizeSpec);
            this.tuneIndices = [];
            this.contextIndices = [];
            for (let d = 0; d < this.specs.length; d++) {
                if (this.specs[d].isContext) this.contextIndices.push(d);
                else this.tuneIndices.push(d);
            }
            this.fitted = false;
            this.trainU = [];
            this.trainYNorm = new Float64Array(0);
            this.yMean = 0.0;
            this.yStd = 1.0;
            this.bestY = -Infinity;
            this.bestYNorm = 0.0;
            this.lengthscales = new Array(this.specs.length).fill(0.5);
            this.sigmaF = 1.0;
            this.sigmaN = 0.12;
            this.jitter = 1e-6;
            this.L = null;
            this.alpha = null;
        }

        normalizePoint(x) {
            const D = this.specs.length;
            const u = new Array(D);
            for (let d = 0; d < D; d++) {
                const raw = (d < x.length && Number.isFinite(x[d])) ? x[d] : 0.5 * (this.specs[d].min + this.specs[d].max);
                u[d] = normalizeSingle(this.specs[d], raw);
            }
            return u;
        }

        denormalizePoint(u) {
            const D = this.specs.length;
            const x = new Array(D);
            for (let d = 0; d < D; d++) {
                const uv = d < u.length ? u[d] : 0.5;
                x[d] = denormalizeSingle(this.specs[d], uv);
            }
            return x;
        }

        kernelNormalized(u, v, ell, sigmaF) {
            const D = this.specs.length;
            let r2 = 0.0;
            for (let d = 0; d < D; d++) {
                const invL = 1.0 / Math.max(ell[d], 1e-6);
                r2 += dimDiffSq(this.specs[d], u[d], v[d]) * invL * invL;
            }
            const r = Math.sqrt(Math.max(0.0, r2));
            const s5r = SQRT5 * r;
            return (sigmaF * sigmaF) * (1.0 + s5r + (5.0 / 3.0) * r2) * Math.exp(-s5r);
        }

        fit(observations) {
            this.fitted = false;
            this.trainU = [];
            const D = this.specs.length;
            this.lengthscales = new Array(D).fill(0.5);
            this.sigmaF = 1.0;
            this.sigmaN = 0.12;
            this.jitter = 1e-6;
            this.L = null;
            this.alpha = null;

            const valid = [];
            if (Array.isArray(observations)) {
                for (const ob of observations) {
                    if (!ob || !Array.isArray(ob.x) || ob.x.length < D || !Number.isFinite(ob.y)) continue;
                    let ok = true;
                    for (let d = 0; d < D; d++) {
                        if (!Number.isFinite(ob.x[d])) { ok = false; break; }
                    }
                    if (ok) valid.push(ob);
                }
            }
            const n = valid.length;
            if (n === 0 || D === 0) return;

            const yRaw = new Float64Array(n);
            let sumY = 0.0;
            this.bestY = -Infinity;
            for (let i = 0; i < n; i++) {
                this.trainU.push(this.normalizePoint(valid[i].x));
                const yv = valid[i].y;
                yRaw[i] = yv;
                sumY += yv;
                if (yv > this.bestY) this.bestY = yv;
            }
            this.yMean = sumY / n;
            let varSum = 0.0;
            for (let i = 0; i < n; i++) {
                const diff = yRaw[i] - this.yMean;
                varSum += diff * diff;
            }
            const rawStd = n > 1 ? Math.sqrt(varSum / n) : 0.0;
            const constantY = rawStd < 1e-6;
            this.yStd = constantY ? 1.0 : rawStd;

            this.trainYNorm = new Float64Array(n);
            for (let i = 0; i < n; i++) {
                this.trainYNorm[i] = (yRaw[i] - this.yMean) / this.yStd;
            }
            this.bestYNorm = (this.bestY - this.yMean) / this.yStd;

            // Precompute per-dimension squared distances
            const dist2 = new Array(D);
            for (let d = 0; d < D; d++) {
                const mat = new Float64Array(n * n);
                const sp = this.specs[d];
                for (let i = 0; i < n; i++) {
                    const ui = this.trainU[i][d];
                    for (let j = i + 1; j < n; j++) {
                        const sq = dimDiffSq(sp, ui, this.trainU[j][d]);
                        mat[i * n + j] = sq;
                        mat[j * n + i] = sq;
                    }
                }
                dist2[d] = mat;
            }

            const buildK = (ell, sf, sn) => {
                const K = new Float64Array(n * n);
                const sf2 = sf * sf;
                const sn2 = sn * sn;
                const invL2 = new Float64Array(D);
                for (let d = 0; d < D; d++) invL2[d] = 1.0 / (ell[d] * ell[d]);
                for (let i = 0; i < n; i++) {
                    const iOff = i * n;
                    K[iOff + i] = sf2 + sn2;
                    for (let j = i + 1; j < n; j++) {
                        let r2ij = 0.0;
                        const idx = iOff + j;
                        for (let d = 0; d < D; d++) r2ij += invL2[d] * dist2[d][idx];
                        const r = Math.sqrt(Math.max(0.0, r2ij));
                        const s5r = SQRT5 * r;
                        const kv = sf2 * (1.0 + s5r + (5.0 / 3.0) * r2ij) * Math.exp(-s5r);
                        K[idx] = kv;
                        K[j * n + i] = kv;
                    }
                }
                return K;
            };

            // Hyperparameter bounds & calibrated BoTorch/Hvarfner MAP priors in log-space:
            //   ell_d   in [0.05, 3.0], log(ell_d) ~ N(log(0.65) + 0.5*log(D), 0.85^2)
            //   sigma_f in [0.15, 3.0], log(sf)    ~ N(0.0, 0.50^2)
            //   sigma_n in [0.01, 0.85], log(sn)   ~ N(-2.0, 0.60^2) [BoTorch LogNormal(-4,1) on sn^2]
            const nParams = D + 2;
            const lb = new Float64Array(nParams);
            const ub = new Float64Array(nParams);
            for (let d = 0; d < D; d++) {
                lb[d] = Math.log(0.05);
                ub[d] = Math.log(3.0);
            }
            lb[D] = Math.log(0.15);
            ub[D] = Math.log(3.0);
            lb[D + 1] = Math.log(0.01);
            ub[D + 1] = Math.log(0.85);

            const priorMuLogL = Math.log(0.65) + 0.5 * Math.log(Math.max(1, D));
            const priorInvVarL = 1.0 / (0.85 * 0.85);
            const priorMuLogSf = 0.0;
            const priorInvVarSf = 1.0 / (0.50 * 0.50);
            const priorMuLogSn = -2.0;
            const priorInvVarSn = 1.0 / (0.60 * 0.60);

            const evalLmlAndGrad = (theta) => {
                const ell = new Float64Array(D);
                const invL2 = new Float64Array(D);
                for (let d = 0; d < D; d++) {
                    ell[d] = Math.exp(theta[d]);
                    invL2[d] = 1.0 / (ell[d] * ell[d]);
                }
                const sf = Math.exp(theta[D]);
                const sn = Math.exp(theta[D + 1]);
                const sf2 = sf * sf;
                const sn2 = sn * sn;

                const K = new Float64Array(n * n);
                const dKCommon = new Float64Array(n * n);
                for (let i = 0; i < n; i++) {
                    const iOff = i * n;
                    K[iOff + i] = sf2 + sn2;
                    for (let j = i + 1; j < n; j++) {
                        const idx = iOff + j;
                        let r2ij = 0.0;
                        for (let d = 0; d < D; d++) r2ij += invL2[d] * dist2[d][idx];
                        const r = Math.sqrt(Math.max(0.0, r2ij));
                        const s5r = SQRT5 * r;
                        const es5r = Math.exp(-s5r);
                        const kv = sf2 * (1.0 + s5r + (5.0 / 3.0) * r2ij) * es5r;
                        K[idx] = kv;
                        K[j * n + i] = kv;
                        const c = sf2 * (5.0 / 3.0) * (1.0 + s5r) * es5r;
                        dKCommon[idx] = c;
                        dKCommon[j * n + i] = c;
                    }
                }

                const fac = factorizeWithJitter(K, n);
                if (!fac) return null;
                const L = fac.L;
                const alpha = solveCholeskyVec(L, n, this.trainYNorm);

                let logDet = 0.0;
                let quad = 0.0;
                for (let i = 0; i < n; i++) {
                    logDet += 2.0 * Math.log(L[i * n + i]);
                    quad += this.trainYNorm[i] * alpha[i];
                }

                let lml = -0.5 * quad - 0.5 * logDet - 0.5 * n * Math.log(TWO_PI);
                for (let d = 0; d < D; d++) {
                    const diff = theta[d] - priorMuLogL;
                    lml -= 0.5 * diff * diff * priorInvVarL;
                }
                {
                    const diffSf = theta[D] - priorMuLogSf;
                    lml -= 0.5 * diffSf * diffSf * priorInvVarSf;
                    const diffSn = theta[D + 1] - priorMuLogSn;
                    lml -= 0.5 * diffSn * diffSn * priorInvVarSn;
                }
                if (!Number.isFinite(lml)) return null;

                const Kinv = invertFromCholesky(L, n);
                const W = new Float64Array(n * n);
                for (let i = 0; i < n; i++) {
                    const ai = alpha[i];
                    const iOff = i * n;
                    for (let j = 0; j < n; j++) {
                        W[iOff + j] = ai * alpha[j] - Kinv[iOff + j];
                    }
                }

                const grad = new Float64Array(nParams);
                for (let d = 0; d < D; d++) {
                    const dm = dist2[d];
                    let acc = 0.0;
                    for (let idx = 0; idx < n * n; idx++) {
                        acc += W[idx] * dKCommon[idx] * dm[idx];
                    }
                    grad[d] = 0.5 * invL2[d] * acc - (theta[d] - priorMuLogL) * priorInvVarL;
                }

                let accSf = 0.0;
                let accSn = 0.0;
                for (let i = 0; i < n; i++) {
                    const iOff = i * n;
                    for (let j = 0; j < n; j++) {
                        const idx = iOff + j;
                        const kSig = i === j ? (K[idx] - sn2) : K[idx];
                        accSf += W[idx] * kSig;
                    }
                    accSn += W[iOff + i];
                }
                grad[D] = accSf - (theta[D] - priorMuLogSf) * priorInvVarSf;
                grad[D + 1] = sn2 * accSn - (theta[D + 1] - priorMuLogSn) * priorInvVarSn;

                for (let p = 0; p < nParams; p++) {
                    if (!Number.isFinite(grad[p])) return null;
                }
                return { lml, grad };
            };

            let foundBest = false;
            let bestLml = -Infinity;
            let bestTheta = new Float64Array(nParams);

            if (n >= 4 && !constantY) {
                const starts = [
                    { l: 0.35, sn: 0.06 },
                    { l: 0.85, sn: 0.14 },
                    { l: 1.80, sn: 0.10 },
                    { l: 0.55, sn: 0.25 }
                ];
                const lr = 0.14;
                const beta1 = 0.85;
                const beta2 = 0.99;
                const eps = 1e-8;

                for (const st of starts) {
                    const theta = new Float64Array(nParams);
                    for (let d = 0; d < D; d++) theta[d] = Math.log(st.l);
                    theta[D] = 0.0;
                    theta[D + 1] = Math.log(st.sn);

                    const m = new Float64Array(nParams);
                    const v = new Float64Array(nParams);

                    for (let iter = 1; iter <= 50; iter++) {
                        const res = evalLmlAndGrad(theta);
                        if (!res) break;
                        if (res.lml > bestLml) {
                            bestLml = res.lml;
                            bestTheta = theta.slice();
                            foundBest = true;
                        }
                        const b1Corr = 1.0 - Math.pow(beta1, iter);
                        const b2Corr = 1.0 - Math.pow(beta2, iter);
                        let maxStep = 0.0;
                        for (let p = 0; p < nParams; p++) {
                            const g = res.grad[p];
                            m[p] = beta1 * m[p] + (1.0 - beta1) * g;
                            v[p] = beta2 * v[p] + (1.0 - beta2) * g * g;
                            const mHat = m[p] / b1Corr;
                            const vHat = v[p] / b2Corr;
                            const delta = lr * mHat / (Math.sqrt(vHat) + eps);
                            const next = Math.max(lb[p], Math.min(ub[p], theta[p] + delta));
                            const stepAbs = Math.abs(next - theta[p]);
                            if (stepAbs > maxStep) maxStep = stepAbs;
                            theta[p] = next;
                        }
                        if (maxStep < 1e-4) break;
                    }
                }
            }

            if (foundBest) {
                for (let d = 0; d < D; d++) this.lengthscales[d] = Math.exp(bestTheta[d]);
                this.sigmaF = Math.exp(bestTheta[D]);
                this.sigmaN = Math.exp(bestTheta[D + 1]);
            } else {
                this.lengthscales = new Array(D).fill(0.5);
                this.sigmaF = 1.0;
                this.sigmaN = constantY ? 0.10 : 0.15;
            }

            let KFinal = buildK(this.lengthscales, this.sigmaF, this.sigmaN);
            let fac = factorizeWithJitter(KFinal, n);
            if (!fac) {
                this.lengthscales = new Array(D).fill(0.5);
                this.sigmaF = 1.0;
                this.sigmaN = 0.25;
                KFinal = buildK(this.lengthscales, this.sigmaF, this.sigmaN);
                fac = factorizeWithJitter(KFinal, n);
            }
            if (!fac) {
                const I = new Float64Array(n * n);
                for (let i = 0; i < n; i++) I[i * n + i] = 1.0;
                fac = { L: I, jitter: 1e-2 };
            }

            this.L = fac.L;
            this.jitter = fac.jitter;
            this.alpha = solveCholeskyVec(this.L, n, this.trainYNorm);
            this.fitted = true;
        }

        predictNormalized(u, xi, beta, bestYNormOverride) {
            const n = this.trainU.length;
            const kStar = new Float64Array(n);
            for (let i = 0; i < n; i++) {
                kStar[i] = this.kernelNormalized(u, this.trainU[i], this.lengthscales, this.sigmaF);
            }
            let muNorm = 0.0;
            for (let i = 0; i < n; i++) muNorm += kStar[i] * this.alpha[i];
            const v = solveLowerVec(this.L, n, kStar);
            let vNormSq = 0.0;
            for (let i = 0; i < n; i++) vNormSq += v[i] * v[i];
            const varNorm = Math.max(0.0, this.sigmaF * this.sigmaF - vNormSq);
            const stdNorm = Math.sqrt(varNorm);

            const mean = this.yMean + this.yStd * muNorm;
            const std = this.yStd * stdNorm;
            const bY = bestYNormOverride != null ? bestYNormOverride : this.bestYNorm;
            const { logEi, ei } = computeLogEiAndEi(muNorm, stdNorm, bY, xi != null ? xi : 0.0, this.yStd);
            const ucb = mean + (beta != null ? beta : 2.0) * std;
            return { mean, std, ei, logEi, ucb, muNorm, stdNorm };
        }

        predict(x, xi, beta) {
            if (!this.fitted || this.trainU.length === 0) {
                return { mean: 0.0, std: 0.0, ei: 0.0, logEi: -1e30, ucb: 0.0 };
            }
            const u = this.normalizePoint(x);
            return this.predictNormalized(u, xi != null ? xi : 0.0, beta != null ? beta : 2.0);
        }

        optimizeForContext(contextVals, seed) {
            const D = this.specs.length;
            const result = new Array(D).fill(0.0);
            for (let d = 0; d < D; d++) {
                result[d] = quantizeSingle(this.specs[d], 0.5 * (this.specs[d].min + this.specs[d].max));
            }
            const ctxArr = Array.isArray(contextVals) ? contextVals : [];
            for (let k = 0; k < this.contextIndices.length && k < ctxArr.length; k++) {
                const d = this.contextIndices[k];
                result[d] = quantizeSingle(this.specs[d], ctxArr[k]);
            }
            const dTune = this.tuneIndices.length;
            if (!this.fitted || dTune === 0) return result;

            const ctxNorm = new Array(this.contextIndices.length);
            for (let k = 0; k < this.contextIndices.length; k++) {
                const d = this.contextIndices[k];
                ctxNorm[k] = normalizeSingle(this.specs[d], result[d]);
            }

            const evalMeanU = (uTune) => {
                const u = new Array(D).fill(0.5);
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    u[d] = this.specs[d].type === 'categorical'
                        ? denormalizeSingle(this.specs[d], uTune[k])
                        : Math.max(0.0, Math.min(1.0, uTune[k]));
                }
                for (let k = 0; k < this.contextIndices.length; k++) {
                    u[this.contextIndices[k]] = ctxNorm[k];
                }
                return this.predictNormalized(u, 0.0, 0.0).mean;
            };

            const cands = generateSobolUnit(dTune, 2048, seed != null ? seed : 101);
            // Seed with all in-bounds observed points so narrow peaks are never missed
            for (const tu of this.trainU) {
                if (tu.length < D) continue;
                const uObs = new Array(dTune);
                let inBox = true;
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    const v = tu[d];
                    if (this.specs[d].type === 'categorical') {
                        const nCat = this.specs[d].categories.length > 0
                            ? this.specs[d].categories.length
                            : Math.max(1, Math.round(this.specs[d].max) + 1);
                        uObs[k] = (Math.round(v) + 0.5) / nCat;
                    } else {
                        if (v < -1e-9 || v > 1.0 + 1e-9) { inBox = false; break; }
                        uObs[k] = Math.max(0.0, Math.min(1.0, v));
                    }
                }
                if (inBox) cands.push(uObs);
            }

            const scored = cands.map((u, idx) => ({ score: evalMeanU(u), idx }));
            scored.sort((a, b) => b.score - a.score);
            const nTop = Math.min(16, scored.length);
            let bestU = cands[scored[0].idx].slice();
            let bestMu = scored[0].score;
            const kSteps = [0.10, 0.03, 0.01, 0.003];

            for (let t = 0; t < nTop; t++) {
                const cur = cands[scored[t].idx].slice();
                let curMu = scored[t].score;
                for (const step of kSteps) {
                    let improved = true;
                    let pass = 0;
                    while (improved && pass < 3) {
                        improved = false;
                        pass++;
                        for (let k = 0; k < dTune; k++) {
                            const d = this.tuneIndices[k];
                            if (this.specs[d].type === 'categorical') {
                                const nCat = this.specs[d].categories.length > 0
                                    ? this.specs[d].categories.length
                                    : Math.max(1, Math.round(this.specs[d].max) + 1);
                                const orig = cur[k];
                                let bestCat = orig;
                                for (let c = 0; c < nCat; c++) {
                                    cur[k] = (c + 0.5) / nCat;
                                    const sc = evalMeanU(cur);
                                    if (sc > curMu + 1e-12) {
                                        curMu = sc;
                                        bestCat = cur[k];
                                        improved = true;
                                    }
                                }
                                cur[k] = bestCat;
                            } else {
                                const orig = cur[k];
                                for (const dir of [-1.0, 1.0]) {
                                    const candV = Math.max(0.0, Math.min(1.0, orig + dir * step));
                                    if (Math.abs(candV - orig) < 1e-12) continue;
                                    cur[k] = candV;
                                    const sc = evalMeanU(cur);
                                    if (sc > curMu + 1e-12) {
                                        curMu = sc;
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
                if (curMu > bestMu) {
                    bestMu = curMu;
                    bestU = cur.slice();
                }
            }

            for (let k = 0; k < dTune; k++) {
                const d = this.tuneIndices[k];
                result[d] = denormalizeSingle(this.specs[d], bestU[k]);
            }
            return result;
        }

        suggestBatch(batchSize, acq, betaOrXi, fixedContexts, seed) {
            const q = Math.max(0, Math.floor(Number(batchSize) || 0));
            const dTune = this.tuneIndices.length;
            if (q === 0 || dTune === 0) return [];

            if (!this.fitted) {
                return generateInitialDesign(this.specs, q, seed != null ? seed : 42).map(pt => ({
                    x: pt,
                    prediction: { mean: 0.0, std: 0.0, ei: 0.0, logEi: -1e30, ucb: 0.0 }
                }));
            }

            const D = this.specs.length;
            const isUcb = String(acq || 'ei').toLowerCase() === 'ucb';
            const contexts = Array.isArray(fixedContexts) ? fixedContexts : [];
            const useContexts = this.contextIndices.length > 0 && contexts.length > 0;
            const baseSeed = seed != null ? Number(seed) : 100;

            // Working Kriging Believer GP state: real observations retain m_sigma_n^2, while
            // pending fantasy rows use crisp variance (<= 0.05^2) so pending coupons naturally
            // collapse local uncertainty without needing oversized hard exclusion spheres.
            const kbU = this.trainU.map(row => row.slice());
            const kbYNorm = Array.from(this.trainYNorm);
            const kbNoise2 = new Array(kbU.length).fill(this.sigmaN * this.sigmaN);
            const fantasyNoise2 = Math.min(this.sigmaN * this.sigmaN, 0.05 * 0.05);
            let kbL = this.L;
            let kbAlpha = this.alpha;

            const isInBoundsTune = (u) => {
                for (const d of this.tuneIndices) {
                    if (this.specs[d].type === 'categorical') continue;
                    if (u[d] < -1e-9 || u[d] > 1.0 + 1e-9) return false;
                }
                return true;
            };

            const kbPredictU = (u, bestYNorm, xiVal, betaVal) => {
                const n = kbU.length;
                const kStar = new Float64Array(n);
                for (let i = 0; i < n; i++) {
                    kStar[i] = this.kernelNormalized(u, kbU[i], this.lengthscales, this.sigmaF);
                }
                let muNorm = 0.0;
                for (let i = 0; i < n; i++) muNorm += kStar[i] * kbAlpha[i];
                const v = solveLowerVec(kbL, n, kStar);
                let vNormSq = 0.0;
                for (let i = 0; i < n; i++) vNormSq += v[i] * v[i];
                const varNorm = Math.max(0.0, this.sigmaF * this.sigmaF - vNormSq);
                const stdNorm = Math.sqrt(varNorm);

                const mean = this.yMean + this.yStd * muNorm;
                const std = this.yStd * stdNorm;
                const { logEi, ei } = computeLogEiAndEi(muNorm, stdNorm, bestYNorm, xiVal, this.yStd);
                const ucb = mean + betaVal * std;
                return { mean, std, ei, logEi, ucb, muNorm, stdNorm };
            };

            const kbRefitCholesky = () => {
                const n = kbU.length;
                const K = new Float64Array(n * n);
                const sf2 = this.sigmaF * this.sigmaF;
                for (let i = 0; i < n; i++) {
                    const iOff = i * n;
                    K[iOff + i] = sf2 + kbNoise2[i];
                    for (let j = i + 1; j < n; j++) {
                        const kv = this.kernelNormalized(kbU[i], kbU[j], this.lengthscales, this.sigmaF);
                        K[iOff + j] = kv;
                        K[j * n + i] = kv;
                    }
                }
                let fac = factorizeWithJitter(K, n);
                if (!fac) {
                    const L = choleskyDecompose(K, n, 1e-2);
                    fac = { L: L || K, jitter: 1e-2 };
                }
                kbL = fac.L;
                kbAlpha = solveCholeskyVec(kbL, n, Float64Array.from(kbYNorm));
            };

            // Noisy-BO plug-in posterior mean incumbent(s)
            let kbBestYNorm = -Infinity;
            let kbBestAny = -Infinity;
            for (let i = 0; i < this.trainU.length; i++) {
                const p = kbPredictU(this.trainU[i], 0.0, 0.0, 0.0);
                if (p.muNorm > kbBestAny) kbBestAny = p.muNorm;
                if (isInBoundsTune(this.trainU[i]) && p.muNorm > kbBestYNorm) kbBestYNorm = p.muNorm;
            }
            if (!Number.isFinite(kbBestYNorm)) {
                kbBestYNorm = Number.isFinite(kbBestAny) ? kbBestAny : this.bestYNorm;
            }

            const kbBestYNormCtx = [];
            const initBestYNormCtx = [];
            if (useContexts) {
                for (let c = 0; c < contexts.length; c++) {
                    const targetCu = new Array(this.contextIndices.length);
                    for (let k = 0; k < this.contextIndices.length; k++) {
                        const d = this.contextIndices[k];
                        const rawC = k < contexts[c].length ? contexts[c][k] : 0.5 * (this.specs[d].min + this.specs[d].max);
                        targetCu[k] = normalizeSingle(this.specs[d], rawC);
                    }
                    let bestIn = -Infinity;
                    let bestAny = -Infinity;
                    for (let i = 0; i < this.trainU.length; i++) {
                        const uEval = this.trainU[i].slice();
                        for (let k = 0; k < this.contextIndices.length; k++) {
                            uEval[this.contextIndices[k]] = targetCu[k];
                        }
                        const p = kbPredictU(uEval, 0.0, 0.0, 0.0);
                        if (p.muNorm > bestAny) bestAny = p.muNorm;
                        if (isInBoundsTune(this.trainU[i]) && p.muNorm > bestIn) bestIn = p.muNorm;
                    }
                    const inc = Number.isFinite(bestIn) ? bestIn : (Number.isFinite(bestAny) ? bestAny : 0.0);
                    kbBestYNormCtx.push(inc);
                    initBestYNormCtx.push(inc);
                }
            }

            const assembleU = (uTune, ctxRaw) => {
                const u = new Array(D).fill(0.5);
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    u[d] = this.specs[d].type === 'categorical'
                        ? denormalizeSingle(this.specs[d], uTune[k])
                        : Math.max(0.0, Math.min(1.0, uTune[k]));
                }
                for (let k = 0; k < this.contextIndices.length; k++) {
                    const d = this.contextIndices[k];
                    const rawC = (ctxRaw && k < ctxRaw.length) ? ctxRaw[k] : 0.5 * (this.specs[d].min + this.specs[d].max);
                    u[d] = normalizeSingle(this.specs[d], rawC);
                }
                return u;
            };

            const quantizeUTune = (uTune) => {
                const out = new Array(dTune);
                for (let k = 0; k < dTune; k++) {
                    out[k] = denormalizeSingle(this.specs[this.tuneIndices[k]], uTune[k]);
                }
                return out;
            };

            // Collect unique historical observed tunable designs (for tight dedup + winner seeding)
            const observedTune = [];
            const observedRanked = [];
            for (let i = 0; i < this.trainU.length; i++) {
                const uRow = this.trainU[i];
                const qObs = new Array(dTune);
                const uUnit = new Array(dTune);
                let inBox = true;
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    const sp = this.specs[d];
                    if (sp.type === 'categorical') {
                        qObs[k] = quantizeSingle(sp, uRow[d]);
                        const nCat = sp.categories.length > 0 ? sp.categories.length : Math.max(1, Math.round(sp.max) + 1);
                        uUnit[k] = (Math.round(qObs[k]) + 0.5) / nCat;
                    } else {
                        const raw = sp.min + uRow[d] * (sp.max - sp.min);
                        qObs[k] = quantizeSingle(sp, raw);
                        if (uRow[d] < -1e-9 || uRow[d] > 1.0 + 1e-9) inBox = false;
                        uUnit[k] = Math.max(0.0, Math.min(1.0, uRow[d]));
                    }
                }
                let idxExist = -1;
                for (let j = 0; j < observedTune.length; j++) {
                    let same = true;
                    for (let k = 0; k < dTune; k++) {
                        if (Math.abs(observedTune[j][k] - qObs[k]) > 1e-6) { same = false; break; }
                    }
                    if (same) { idxExist = j; break; }
                }
                const yVal = this.yMean + this.yStd * this.trainYNorm[i];
                if (idxExist < 0) {
                    observedTune.push(qObs);
                    observedRanked.push({ uUnit, inBox, sumY: yVal, count: 1 });
                } else {
                    observedRanked[idxExist].sumY += yVal;
                    observedRanked[idxExist].count += 1;
                }
            }
            observedRanked.sort((a, b) => (b.sumY / b.count) - (a.sumY / a.count));

            // Decoupled spacing metric:
            //   - Historical dedup floor (0.05 RMS) blocks near-clones (e.g. 0.72 vs 0.73)
            //     WITHOUT blacking out Box-Behnken ridges around proven winners.
            //   - Moderate intra-batch floor (0.16 RMS) keeps parallel plate coupons distinct
            //     while letting Kriging Believer walk smoothly along high-value ridges.
            const OBS_MIN_DIST = 0.05;
            const INTRA_BATCH_MIN_DIST = 0.16;

            const tuneRmsDist = (a, bPt) => {
                let sumSq = 0.0;
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    const sp = this.specs[d];
                    let diff = 0.0;
                    if (sp.type === 'categorical') {
                        diff = Math.abs(a[k] - bPt[k]) > 0.5 ? 0.5 : 0.0;
                    } else {
                        const span = sp.max - sp.min;
                        diff = span > 1e-12 ? (a[k] - bPt[k]) / span : 0.0;
                        // Down-weight 2-level toggles so fan-only flips never pass as distinct points
                        if (sp.step > 0.0 && span > 1e-12) {
                            const nSteps = span / sp.step;
                            if (nSteps <= 1.5) diff *= 0.08;
                            else if (nSteps <= 2.5) diff *= 0.40;
                        }
                    }
                    sumSq += diff * diff;
                }
                return Math.sqrt(sumSq / dTune);
            };

            const chosenTune = [];
            const isDuplicateTune = (qTune) => {
                for (const prev of chosenTune) {
                    let same = true;
                    for (let k = 0; k < dTune; k++) {
                        if (Math.abs(prev[k] - qTune[k]) > 1e-9) { same = false; break; }
                    }
                    if (same) return true;
                }
                return false;
            };

            const isTooCloseTune = (qTune, obsMinDist, batchMinDist) => {
                if (isDuplicateTune(qTune)) return true;
                if (batchMinDist > 0.0) {
                    for (const prev of chosenTune) {
                        if (tuneRmsDist(prev, qTune) < batchMinDist) return true;
                    }
                }
                if (obsMinDist > 0.0) {
                    for (const obsPt of observedTune) {
                        if (tuneRmsDist(obsPt, qTune) < obsMinDist) return true;
                    }
                }
                return false;
            };

            // Precompute GP posterior mean peak(s) to seed acquisition search directly on optimal ridges
            const gpSeedUnits = [];
            const seedContexts = useContexts ? contexts : [[]];
            for (let c = 0; c < seedContexts.length; c++) {
                const xOpt = this.optimizeForContext(seedContexts[c], baseSeed + 503 + c * 31);
                const uOpt = new Array(dTune);
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    const sp = this.specs[d];
                    if (sp.type === 'categorical') {
                        const nCat = sp.categories.length > 0 ? sp.categories.length : Math.max(1, Math.round(sp.max) + 1);
                        uOpt[k] = (Math.round(xOpt[d]) + 0.5) / nCat;
                    } else {
                        uOpt[k] = Math.max(0.0, Math.min(1.0, normalizeSingle(sp, xOpt[d])));
                    }
                }
                gpSeedUnits.push(uOpt);
            }

            // Build local perturbation seeds around GP peaks & top observed winners
            const buildFocusedSeeds = () => {
                const seeds = [];
                const centers = gpSeedUnits.slice();
                const nObsSeeds = Math.min(4, observedRanked.length);
                for (let i = 0; i < nObsSeeds; i++) {
                    if (observedRanked[i].inBox) centers.push(observedRanked[i].uUnit);
                }
                const offsets = [0.05, 0.12, 0.22];
                for (const ctr of centers) {
                    seeds.push(ctr.slice());
                    for (const off of offsets) {
                        for (let k = 0; k < dTune; k++) {
                            const d = this.tuneIndices[k];
                            if (this.specs[d].type === 'categorical') continue;
                            for (const dir of [-1.0, 1.0]) {
                                const p = ctr.slice();
                                p[k] = Math.max(0.0, Math.min(1.0, p[k] + dir * off));
                                seeds.push(p);
                            }
                        }
                        // Diagonal probes along continuous axes toward higher/lower corners
                        if (dTune >= 2) {
                            for (let a = 0; a < Math.min(dTune, 4); a++) {
                                if (this.specs[this.tuneIndices[a]].type === 'categorical') continue;
                                for (let bIdx = a + 1; bIdx < Math.min(dTune, 4); bIdx++) {
                                    if (this.specs[this.tuneIndices[bIdx]].type === 'categorical') continue;
                                    for (const sa of [-1.0, 1.0]) {
                                        for (const sb of [-1.0, 1.0]) {
                                            const p = ctr.slice();
                                            p[a] = Math.max(0.0, Math.min(1.0, p[a] + sa * off));
                                            p[bIdx] = Math.max(0.0, Math.min(1.0, p[bIdx] + sb * off));
                                            seeds.push(p);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                return seeds;
            };

            const focusedSeeds = buildFocusedSeeds();
            const userXi = !isUcb ? Math.max(0.0, Number(betaOrXi) || 0.0) : 0.0;
            const userBeta = isUcb ? Math.max(0.1, Number(betaOrXi) || 1.5) : 2.0;

            let activeSlotXi = 0.0;
            let activeSlotBeta = userBeta;

            const scoreUTune = (uTune) => {
                if (!useContexts) {
                    const p = kbPredictU(assembleU(uTune, null), kbBestYNorm, activeSlotXi, activeSlotBeta);
                    return isUcb ? p.ucb : p.logEi;
                }
                if (isUcb) {
                    let sumAcq = 0.0;
                    let maxAcq = -Infinity;
                    for (let c = 0; c < contexts.length; c++) {
                        const p = kbPredictU(assembleU(uTune, contexts[c]), kbBestYNormCtx[c], activeSlotXi, activeSlotBeta);
                        sumAcq += p.ucb;
                        if (p.ucb > maxAcq) maxAcq = p.ucb;
                    }
                    return 0.7 * (sumAcq / contexts.length) + 0.3 * maxAcq;
                }
                // LogSumExp-style aggregation of per-context LogEI (preserves non-vanishing gradient
                // even when all contexts are in negative-z tail, while weighting average + worst-case)
                let maxLog = -Infinity;
                const logs = new Float64Array(contexts.length);
                for (let c = 0; c < contexts.length; c++) {
                    const p = kbPredictU(assembleU(uTune, contexts[c]), kbBestYNormCtx[c], activeSlotXi, activeSlotBeta);
                    logs[c] = p.logEi;
                    if (p.logEi > maxLog) maxLog = p.logEi;
                }
                let sumExp = 0.0;
                for (let c = 0; c < contexts.length; c++) {
                    sumExp += Math.exp(Math.max(-700.0, logs[c] - maxLog));
                }
                const logMeanEi = maxLog + Math.log(sumExp / contexts.length);
                return 0.7 * logMeanEi + 0.3 * maxLog;
            };

            const suggestions = [];
            const kSteps = [0.10, 0.03, 0.01, 0.003];
            const scaleLadder = [1.0, 0.5, 0.25, 0.0];

            for (let b = 0; b < q; b++) {
                // Slot 0 ALWAYS uses pure LogEI (xi = 0.0) or tight UCB so the #1 coupon sits
                // directly on the predicted optimal path; later slots gently ramp exploration.
                const frac = q > 1 ? b / (q - 1) : 0.0;
                activeSlotXi = isUcb ? 0.0 : (b === 0 ? 0.0 : frac * userXi);
                activeSlotBeta = isUcb ? (b === 0 ? Math.min(userBeta, 1.0) : (Math.min(userBeta, 1.0) + frac * Math.max(0.0, userBeta - 1.0))) : 2.0;

                const sobolCands = generateSobolUnit(dTune, 1536, baseSeed + 7919 * (b + 1));
                const cands = focusedSeeds.concat(sobolCands);
                const candScores = new Float64Array(cands.length);
                const candQ = new Array(cands.length);
                for (let i = 0; i < cands.length; i++) {
                    candScores[i] = scoreUTune(cands[i]);
                    candQ[i] = quantizeUTune(cands[i]);
                }

                let activeObsDist = 0.0;
                let activeBatchDist = 0.0;
                let enforceSpacing = false;
                let ranked = [];

                for (const scMult of scaleLadder) {
                    const trialObs = OBS_MIN_DIST * scMult;
                    const trialBatch = INTRA_BATCH_MIN_DIST * scMult;
                    ranked = [];
                    for (let i = 0; i < cands.length; i++) {
                        if (!isTooCloseTune(candQ[i], trialObs, trialBatch)) {
                            ranked.push({ score: candScores[i], idx: i });
                        }
                    }
                    if (ranked.length > 0) {
                        activeObsDist = trialObs;
                        activeBatchDist = trialBatch;
                        enforceSpacing = true;
                        break;
                    }
                }
                if (ranked.length === 0) {
                    for (let i = 0; i < cands.length; i++) {
                        ranked.push({ score: candScores[i], idx: i });
                    }
                }

                ranked.sort((a, bItem) => bItem.score - a.score);
                const nTop = Math.min(10, ranked.length);
                let bestUTune = cands[ranked[0].idx].slice();
                let bestScore = ranked[0].score;

                // Multi-start coordinate + pairwise diagonal refinement
                for (let t = 0; t < nTop; t++) {
                    const cur = cands[ranked[t].idx].slice();
                    let curScore = ranked[t].score;

                    for (const step of kSteps) {
                        let improved = true;
                        let pass = 0;
                        while (improved && pass < 3) {
                            improved = false;
                            pass++;
                            for (let k = 0; k < dTune; k++) {
                                const d = this.tuneIndices[k];
                                if (this.specs[d].type === 'categorical') {
                                    const nCat = this.specs[d].categories.length > 0
                                        ? this.specs[d].categories.length
                                        : Math.max(1, Math.round(this.specs[d].max) + 1);
                                    const orig = cur[k];
                                    let bestCat = orig;
                                    for (let c = 0; c < nCat; c++) {
                                        cur[k] = (c + 0.5) / nCat;
                                        if (enforceSpacing && isTooCloseTune(quantizeUTune(cur), activeObsDist, activeBatchDist)) continue;
                                        const sc = scoreUTune(cur);
                                        if (sc > curScore + 1e-12) {
                                            curScore = sc;
                                            bestCat = cur[k];
                                            improved = true;
                                        }
                                    }
                                    cur[k] = bestCat;
                                } else {
                                    const orig = cur[k];
                                    for (const dir of [-1.0, 1.0]) {
                                        const candV = Math.max(0.0, Math.min(1.0, orig + dir * step));
                                        if (Math.abs(candV - orig) < 1e-12) continue;
                                        cur[k] = candV;
                                        if (enforceSpacing && isTooCloseTune(quantizeUTune(cur), activeObsDist, activeBatchDist)) {
                                            cur[k] = orig;
                                            continue;
                                        }
                                        const sc = scoreUTune(cur);
                                        if (sc > curScore + 1e-12) {
                                            curScore = sc;
                                            improved = true;
                                            break;
                                        } else {
                                            cur[k] = orig;
                                        }
                                    }
                                }
                            }
                            // Diagonal moves on continuous pairs so coupled ridges climb cleanly
                            if (dTune >= 2 && dTune <= 6) {
                                for (let a = 0; a < dTune; a++) {
                                    if (this.specs[this.tuneIndices[a]].type === 'categorical') continue;
                                    for (let bIdx = a + 1; bIdx < dTune; bIdx++) {
                                        if (this.specs[this.tuneIndices[bIdx]].type === 'categorical') continue;
                                        const origA = cur[a];
                                        const origB = cur[bIdx];
                                        let diagImproved = false;
                                        for (const sa of [-1.0, 1.0]) {
                                            for (const sb of [-1.0, 1.0]) {
                                                const ca = Math.max(0.0, Math.min(1.0, origA + sa * step));
                                                const cb = Math.max(0.0, Math.min(1.0, origB + sb * step));
                                                if (Math.abs(ca - origA) < 1e-12 && Math.abs(cb - origB) < 1e-12) continue;
                                                cur[a] = ca;
                                                cur[bIdx] = cb;
                                                if (enforceSpacing && isTooCloseTune(quantizeUTune(cur), activeObsDist, activeBatchDist)) {
                                                    cur[a] = origA;
                                                    cur[bIdx] = origB;
                                                    continue;
                                                }
                                                const sc = scoreUTune(cur);
                                                if (sc > curScore + 1e-12) {
                                                    curScore = sc;
                                                    improved = true;
                                                    diagImproved = true;
                                                    break;
                                                } else {
                                                    cur[a] = origA;
                                                    cur[bIdx] = origB;
                                                }
                                            }
                                            if (diagImproved) break;
                                        }
                                    }
                                }
                            }
                        }
                    }

                    if (curScore > bestScore && (!enforceSpacing || !isTooCloseTune(quantizeUTune(cur), activeObsDist, activeBatchDist))) {
                        bestScore = curScore;
                        bestUTune = cur.slice();
                    }
                }

                // Denormalize & quantize chosen tunable point
                const xBest = new Array(D).fill(0.0);
                const qChosen = new Array(dTune);
                for (let k = 0; k < dTune; k++) {
                    const d = this.tuneIndices[k];
                    xBest[d] = denormalizeSingle(this.specs[d], bestUTune[k]);
                    qChosen[k] = xBest[d];
                }
                chosenTune.push(qChosen);
                for (let k = 0; k < this.contextIndices.length; k++) {
                    const d = this.contextIndices[k];
                    if (useContexts && k < contexts[0].length) {
                        xBest[d] = quantizeSingle(this.specs[d], contexts[0][k]);
                    } else {
                        xBest[d] = quantizeSingle(this.specs[d], 0.5 * (this.specs[d].min + this.specs[d].max));
                    }
                }

                // Report prediction from TRUE (unfantasized) posterior at xBest
                let truePred;
                if (!useContexts) {
                    const uBest = this.normalizePoint(xBest);
                    truePred = this.predictNormalized(uBest, activeSlotXi, activeSlotBeta, kbBestYNorm);
                } else {
                    let meanAcc = 0.0, stdAcc = 0.0, eiAcc = 0.0, ucbAcc = 0.0;
                    for (let c = 0; c < contexts.length; c++) {
                        const xCtx = xBest.slice();
                        for (let k = 0; k < this.contextIndices.length && k < contexts[c].length; k++) {
                            xCtx[this.contextIndices[k]] = contexts[c][k];
                        }
                        const uCtx = this.normalizePoint(xCtx);
                        const pc = this.predictNormalized(uCtx, activeSlotXi, activeSlotBeta, initBestYNormCtx[c]);
                        meanAcc += pc.mean;
                        stdAcc += pc.std;
                        eiAcc += pc.ei;
                        ucbAcc += pc.ucb;
                    }
                    const invM = 1.0 / contexts.length;
                    truePred = {
                        mean: meanAcc * invM,
                        std: stdAcc * invM,
                        ei: eiAcc * invM,
                        ucb: ucbAcc * invM
                    };
                }

                suggestions.push({ x: xBest, prediction: truePred });

                // Kriging Believer fantasy update (evaluate all context means BEFORE mutating kbU!)
                if (b + 1 < q) {
                    if (!useContexts) {
                        const uFant = this.normalizePoint(xBest);
                        const fp = kbPredictU(uFant, kbBestYNorm, 0.0, 0.0);
                        kbU.push(uFant);
                        kbYNorm.push(fp.muNorm);
                        kbNoise2.push(fantasyNoise2);
                    } else {
                        const fantU = [];
                        const fantY = [];
                        for (let c = 0; c < contexts.length; c++) {
                            const xCtx = xBest.slice();
                            for (let k = 0; k < this.contextIndices.length && k < contexts[c].length; k++) {
                                xCtx[this.contextIndices[k]] = contexts[c][k];
                            }
                            const uFant = this.normalizePoint(xCtx);
                            const fp = kbPredictU(uFant, kbBestYNormCtx[c], 0.0, 0.0);
                            fantU.push(uFant);
                            fantY.push(fp.muNorm);
                        }
                        for (let c = 0; c < fantU.length; c++) {
                            kbU.push(fantU[c]);
                            kbYNorm.push(fantY[c]);
                            kbNoise2.push(fantasyNoise2);
                        }
                    }
                    kbRefitCholesky();
                }
            }

            return suggestions;
        }
    }

    // -------------------------------------------------------------------------
    // High-Level Studio API (1:1 drop-in replacement for the 4 C++ bo_* commands)
    // -------------------------------------------------------------------------

    function vecToNamedObj(specs, x) {
        const obj = {};
        for (let d = 0; d < specs.length && d < x.length; d++) {
            const sp = specs[d];
            if (sp.type === 'categorical' && sp.categories.length > 0) {
                const idx = Math.max(0, Math.min(sp.categories.length - 1, Math.round(x[d])));
                obj[sp.key] = sp.categories[idx];
            } else {
                obj[sp.key] = x[d];
            }
        }
        return obj;
    }

    function gcdInt(a, b) {
        let x = Math.abs(Math.round(a));
        let y = Math.abs(Math.round(b));
        while (y !== 0) {
            const t = x % y;
            x = y;
            y = t;
        }
        return x;
    }

    function initDoe(payload) {
        const specs = (payload.params || []).map(normalizeSpec);
        const nPoints = Math.max(1, Math.min(64, Math.floor(Number(payload.nPoints || 13))));
        const seed = payload.seed != null ? Number(payload.seed) : 42;
        return {
            cmd: 'bo_doe_result',
            points: generateInitialDesign(specs, nPoints, seed)
        };
    }

    function fitAndSuggest(payload) {
        const specs = (payload.params || []).map(normalizeSpec);
        const obs = Array.isArray(payload.observations) ? payload.observations : [];
        const batchSize = Math.max(0, Math.min(16, Math.floor(Number(payload.batchSize != null ? payload.batchSize : 4))));
        const expl = Math.max(0.0, Math.min(1.0, Number(payload.exploration != null ? payload.exploration : 0.15)));
        const seed = payload.seed != null ? Number(payload.seed) : 42;
        const contexts = Array.isArray(payload.fixedContexts) ? payload.fixedContexts : [];
        const acq = String(payload.acquisition || 'ei').toLowerCase() === 'ucb' ? 'ucb' : 'ei';
        // Calibrated exploration mapping: EI xi in [0.0, 0.12] standardized units; UCB beta in [0.5, 3.0]
        const betaOrXi = acq === 'ucb' ? (0.5 + 2.5 * expl) : (0.12 * expl);
        const autoExpand = payload.autoExpandBounds !== false;

        let boundExpansions = [];
        if (autoExpand && batchSize > 0 && obs.length >= 3 && specs.length > 0) {
            const hardBounds = computeHardBoundsForSpecs(specs, payload.nozzleDiameter, payload.tunableKeys);
            boundExpansions = adaptBounds(specs, obs, hardBounds, contexts);
        }

        const adaptedParams = specs.map(s => ({ key: s.key, min: s.min, max: s.max }));

        const bo = new BayesianOptimizer(specs);
        bo.fit(obs);

        const suggestions = [];
        if (batchSize > 0 && bo.fitted) {
            const suggs = bo.suggestBatch(batchSize, acq, betaOrXi, contexts, seed);
            for (const s of suggs) {
                suggestions.push({
                    x: s.x,
                    mean: s.prediction.mean,
                    std: s.prediction.std,
                    ei: s.prediction.ei,
                    ucb: s.prediction.ucb
                });
            }
        }

        const queryPredictions = [];
        if (bo.fitted && Array.isArray(payload.queryPoints)) {
            for (const qx of payload.queryPoints) {
                if (Array.isArray(qx) && qx.length === specs.length && qx.every(Number.isFinite)) {
                    const p = bo.predict(qx);
                    queryPredictions.push({ mean: p.mean, std: p.std });
                } else {
                    queryPredictions.push(null);
                }
            }
        }

        let predictedOptimum = null;
        if (bo.fitted) {
            const ctxMid = contexts.length > 0 ? contexts[Math.floor(contexts.length / 2)] : [];
            const optX = bo.optimizeForContext(ctxMid, seed + 17);
            const optP = bo.predict(optX);
            predictedOptimum = {
                x: optX,
                values: vecToNamedObj(specs, optX),
                mean: optP.mean,
                std: optP.std
            };
        }

        const result = {
            cmd: 'bo_suggest_result',
            fitted: bo.fitted,
            lengthscales: bo.lengthscales.slice(),
            signalStd: bo.sigmaF,
            noiseStd: bo.sigmaN,
            bestObservedY: bo.bestY,
            adaptedParams,
            boundExpansions,
            predictedOptimum,
            queryPredictions,
            suggestions
        };
        Object.defineProperty(result, '_model', { value: bo, enumerable: false });
        return result;
    }

    function predictGrid(payload) {
        const specs = (payload.params || []).map(normalizeSpec);
        const obs = Array.isArray(payload.observations) ? payload.observations : [];
        const xAxis = Number(payload.xAxis || 0);
        const yAxis = Number(payload.yAxis || 1);
        const res = Math.max(8, Math.min(40, Math.floor(Number(payload.resolution || 22))));

        const anchor = specs.map(s => 0.5 * (s.min + s.max));
        if (Array.isArray(payload.anchor)) {
            for (let d = 0; d < specs.length && d < payload.anchor.length; d++) {
                if (Number.isFinite(payload.anchor[d])) anchor[d] = payload.anchor[d];
            }
        }

        let bo = payload.model;
        if (!bo || !bo.fitted) {
            bo = new BayesianOptimizer(specs);
            bo.fit(obs);
        }

        const grid = [];
        if (bo.fitted && xAxis < specs.length && yAxis < specs.length) {
            const xSpec = specs[xAxis];
            const ySpec = specs[yAxis];
            for (let r = 0; r < res; r++) {
                const uy = 1.0 - r / (res - 1);
                const yv = ySpec.min + uy * (ySpec.max - ySpec.min);
                const row = new Array(res);
                for (let c = 0; c < res; c++) {
                    const ux = c / (res - 1);
                    const xv = xSpec.min + ux * (xSpec.max - xSpec.min);
                    const pt = anchor.slice();
                    pt[xAxis] = xv;
                    pt[yAxis] = yv;
                    row[c] = bo.predict(pt).mean;
                }
                grid.push(row);
            }
        }

        return {
            cmd: 'bo_grid_result',
            canvasId: payload.canvasId || '',
            grid
        };
    }

    function deriveBridgeTiers(payload) {
        const specs = (payload.params || []).map(normalizeSpec);
        const obs = Array.isArray(payload.observations) ? payload.observations : [];
        const sSpan = Number(payload.shortSpan != null ? payload.shortSpan : 4.0);
        const mSpan = Number(payload.mediumSpan != null ? payload.mediumSpan : 12.0);
        const lSpan = Number(payload.longSpan != null ? payload.longSpan : 35.0);

        // Widen derivation bounds to the full historical observation envelope + integer step GCD
        const deriveSpecs = specs.map(s => Object.assign({}, s, { categories: s.categories.slice() }));
        for (let d = 0; d < deriveSpecs.length; d++) {
            const sp = deriveSpecs[d];
            if (sp.isContext || sp.type === 'categorical') continue;
            for (const o of obs) {
                if (o && Array.isArray(o.x) && d < o.x.length && Number.isFinite(o.x[d])) {
                    if (o.x[d] < sp.min) sp.min = o.x[d];
                    if (o.x[d] > sp.max) sp.max = o.x[d];
                }
            }
            if (sp.step > 0.0 && sp.type === 'integer') {
                let g = Math.max(1, Math.round(sp.step));
                const base = sp.min;
                for (const o of obs) {
                    if (o && Array.isArray(o.x) && d < o.x.length && Number.isFinite(o.x[d])) {
                        const diff = Math.abs(Math.round(o.x[d] - base));
                        if (diff > 0) g = gcdInt(g, diff);
                    }
                }
                sp.step = Math.max(1, g);
            }
        }

        const bo = new BayesianOptimizer(deriveSpecs);
        bo.fit(obs);
        if (!bo.fitted) {
            return { cmd: 'bo_bridge_tiers_result', fitted: false };
        }

        const xShort = bo.optimizeForContext([sSpan], 101);
        const xMed = bo.optimizeForContext([mSpan], 102);
        const xLong = bo.optimizeForContext([lSpan], 103);
        const pShort = bo.predict(xShort);
        const pMed = bo.predict(xMed);
        const pLong = bo.predict(xLong);

        let curveSpans = [];
        if (Array.isArray(payload.curveSpans)) {
            for (const v of payload.curveSpans) {
                const n = Number(v);
                if (Number.isFinite(n) && n > 0.0) curveSpans.push(n);
            }
        }
        if (curveSpans.length === 0) curveSpans = [sSpan, mSpan, lSpan];
        curveSpans.sort((a, b) => a - b);
        const dedupSpans = [];
        for (const sp of curveSpans) {
            if (dedupSpans.length === 0 || Math.abs(sp - dedupSpans[dedupSpans.length - 1]) >= 1e-3) {
                dedupSpans.push(sp);
            }
        }

        const curveKnots = dedupSpans.map((sp, i) => {
            const xk = bo.optimizeForContext([sp], 200 + i * 17);
            const pk = bo.predict(xk);
            return {
                span: sp,
                x: xk,
                values: vecToNamedObj(deriveSpecs, xk),
                mean: pk.mean,
                std: pk.std
            };
        });

        return {
            cmd: 'bo_bridge_tiers_result',
            fitted: true,
            shortTier: { span: sSpan, x: xShort, values: vecToNamedObj(deriveSpecs, xShort), mean: pShort.mean, std: pShort.std },
            mediumTier: { span: mSpan, x: xMed, values: vecToNamedObj(deriveSpecs, xMed), mean: pMed.mean, std: pMed.std },
            longTier: { span: lSpan, x: xLong, values: vecToNamedObj(deriveSpecs, xLong), mean: pLong.mean, std: pLong.std },
            curveKnots
        };
    }

    return {
        BayesianOptimizer,
        generateInitialDesign,
        computeHardBoundsForSpecs,
        adaptBounds,
        initDoe,
        fitAndSuggest,
        predictGrid,
        deriveBridgeTiers,
        _math: { erfc, erfcxPos, normalPdf, normalCdf, log1mexp, logH, computeLogEiAndEi }
    };
}));
