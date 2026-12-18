// Pure mathematical engine for the Top Surface Optimizer calibration helper
// Implements:
//   1. 3-factor Box-Behnken Design (13 samples: 12 edge midpoints + 1 center)
//   2. Full 10-term Quadratic Response Surface Methodology (RSM) OLS fit
//   3. Gaussian Process Regressor (Matern 5/2 kernel + Cholesky solve)
//   4. Bayesian Optimization (Expected Improvement + Kriging Believer batching)

(function (root, factory) {
    if (typeof module === 'object' && module.exports) {
        module.exports = factory();
    } else {
        root.TopSurfaceMath = factory();
    }
}(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    // Coded Box-Behnken 3-factor design matrix (13 points: 12 edge midpoints + center)
    const BB3_CODED = [
        [-1, -1,  0],
        [ 1, -1,  0],
        [-1,  1,  0],
        [ 1,  1,  0],
        [-1,  0, -1],
        [ 1,  0, -1],
        [-1,  0,  1],
        [ 1,  0,  1],
        [ 0, -1, -1],
        [ 0,  1, -1],
        [ 0, -1,  1],
        [ 0,  1,  1],
        [ 0,  0,  0]
    ];

    function roundTo(val, decimals) {
        const p = Math.pow(10, decimals);
        return Math.round(val * p) / p;
    }

    function clamp(v, lo, hi) {
        return Math.max(lo, Math.min(hi, v));
    }

    function decodePoint(coded, bounds) {
        const mapAxis = (c, minV, maxV) => 0.5 * (minV + maxV) + 0.5 * (maxV - minV) * c;
        return {
            lineWidth: roundTo(mapAxis(coded[0], bounds.lineWidth[0], bounds.lineWidth[1]), 3),
            flowRatio: roundTo(mapAxis(coded[1], bounds.flowRatio[0], bounds.flowRatio[1]), 3),
            speed:     roundTo(mapAxis(coded[2], bounds.speed[0],     bounds.speed[1]),     1)
        };
    }

    function encodePoint(pt, bounds) {
        const norm = (v, lo, hi) => {
            const span = hi - lo;
            if (Math.abs(span) < 1e-9) return 0;
            return (2.0 * (v - lo) / span) - 1.0;
        };
        return [
            norm(pt.lineWidth, bounds.lineWidth[0], bounds.lineWidth[1]),
            norm(pt.flowRatio, bounds.flowRatio[0], bounds.flowRatio[1]),
            norm(pt.speed,     bounds.speed[0],     bounds.speed[1])
        ];
    }

    function generateBoxBehnken13(bounds) {
        return BB3_CODED.map((coded, idx) => {
            const p = decodePoint(coded, bounds);
            return {
                id: idx + 1,
                batch: 1,
                source: 'Box-Behnken',
                lineWidth: p.lineWidth,
                flowRatio: p.flowRatio,
                speed: p.speed,
                score: null
            };
        });
    }

    // --- Linear Algebra Helpers ---
    function solveLinearSystem(A, b) {
        const n = b.length;
        const M = A.map((row, i) => row.slice().concat([b[i]]));
        for (let col = 0; col < n; col++) {
            let pivot = col;
            for (let r = col + 1; r < n; r++) {
                if (Math.abs(M[r][col]) > Math.abs(M[pivot][col])) pivot = r;
            }
            if (Math.abs(M[pivot][col]) < 1e-12) return null;
            if (pivot !== col) {
                const tmp = M[col]; M[col] = M[pivot]; M[pivot] = tmp;
            }
            const div = M[col][col];
            for (let j = col; j <= n; j++) M[col][j] /= div;
            for (let r = 0; r < n; r++) {
                if (r === col) continue;
                const f = M[r][col];
                for (let j = col; j <= n; j++) M[r][j] -= f * M[col][j];
            }
        }
        return M.map(row => row[n]);
    }

    function choleskyDecomp(K) {
        const n = K.length;
        const L = Array.from({ length: n }, () => new Array(n).fill(0));
        for (let i = 0; i < n; i++) {
            for (let j = 0; j <= i; j++) {
                let sum = K[i][j];
                for (let k = 0; k < j; k++) sum -= L[i][k] * L[j][k];
                if (i === j) {
                    if (sum <= 1e-12) sum = 1e-12;
                    L[i][j] = Math.sqrt(sum);
                } else {
                    L[i][j] = sum / L[j][j];
                }
            }
        }
        return L;
    }

    function choleskySolve(L, b) {
        const n = b.length;
        const y = new Array(n).fill(0);
        for (let i = 0; i < n; i++) {
            let s = b[i];
            for (let k = 0; k < i; k++) s -= L[i][k] * y[k];
            y[i] = s / L[i][i];
        }
        const x = new Array(n).fill(0);
        for (let i = n - 1; i >= 0; i--) {
            let s = y[i];
            for (let k = i + 1; k < n; k++) s -= L[k][i] * x[k];
            x[i] = s / L[i][i];
        }
        return x;
    }

    function forwardSolve(L, b) {
        const n = b.length;
        const y = new Array(n).fill(0);
        for (let i = 0; i < n; i++) {
            let s = b[i];
            for (let k = 0; k < i; k++) s -= L[i][k] * y[k];
            y[i] = s / L[i][i];
        }
        return y;
    }

    // Standard normal PDF and CDF (Abramowitz & Stegun 7.1.26)
    function normPdf(z) {
        return Math.exp(-0.5 * z * z) / Math.sqrt(2.0 * Math.PI);
    }

    function normCdf(z) {
        const sign = z < 0 ? -1 : 1;
        const x = Math.abs(z) / Math.SQRT2;
        const t = 1.0 / (1.0 + 0.3275911 * x);
        const a1 = 0.254829592, a2 = -0.284496736, a3 = 1.421413741, a4 = -1.453152027, a5 = 1.061405429;
        const erf = 1.0 - (((((a5 * t + a4) * t) + a3) * t + a2) * t + a1) * t * Math.exp(-x * x);
        return 0.5 * (1.0 + sign * erf);
    }

    // --- 2. Quadratic Response Surface Model (RSM) ---
    function rsmFeatures(x) {
        const [x1, x2, x3] = x;
        return [1, x1, x2, x3, x1 * x1, x2 * x2, x3 * x3, x1 * x2, x1 * x3, x2 * x3];
    }

    function fitQuadraticRSM(samples, bounds) {
        const scored = samples.filter(s => typeof s.score === 'number' && isFinite(s.score));
        if (scored.length < 4) return null;

        const p = 10;
        const X = scored.map(s => rsmFeatures(encodePoint(s, bounds)));
        const y = scored.map(s => s.score);

        // Regularized normal equations (ridge lambda keeps fit stable if <10 samples)
        const lambda = scored.length >= 10 ? 1e-6 : 0.05;
        const XtX = Array.from({ length: p }, () => new Array(p).fill(0));
        const Xty = new Array(p).fill(0);

        for (let i = 0; i < scored.length; i++) {
            for (let a = 0; a < p; a++) {
                Xty[a] += X[i][a] * y[i];
                for (let b = 0; b < p; b++) {
                    XtX[a][b] += X[i][a] * X[i][b];
                }
            }
        }
        for (let a = 1; a < p; a++) XtX[a][a] += lambda;

        const beta = solveLinearSystem(XtX, Xty);
        if (!beta) return null;

        const predictCoded = (x) => {
            const f = rsmFeatures(x);
            let sum = 0;
            for (let i = 0; i < p; i++) sum += beta[i] * f[i];
            return sum;
        };

        const yMean = y.reduce((a, b) => a + b, 0) / y.length;
        let ssRes = 0, ssTot = 0;
        for (let i = 0; i < scored.length; i++) {
            const pred = predictCoded(encodePoint(scored[i], bounds));
            ssRes += (y[i] - pred) * (y[i] - pred);
            ssTot += (y[i] - yMean) * (y[i] - yMean);
        }
        const r2 = ssTot > 1e-9 ? Math.max(0, 1.0 - ssRes / ssTot) : 1.0;
        const rmse = Math.sqrt(ssRes / scored.length);

        // Coarse + fine grid search for predicted RSM optimum inside [-1, 1]^3
        let bestCoded = [0, 0, 0];
        let bestPred = -Infinity;
        const steps = 11;
        for (let i = 0; i < steps; i++) {
            const x1 = -1 + (2 * i) / (steps - 1);
            for (let j = 0; j < steps; j++) {
                const x2 = -1 + (2 * j) / (steps - 1);
                for (let k = 0; k < steps; k++) {
                    const x3 = -1 + (2 * k) / (steps - 1);
                    const v = predictCoded([x1, x2, x3]);
                    if (v > bestPred) {
                        bestPred = v;
                        bestCoded = [x1, x2, x3];
                    }
                }
            }
        }
        // Local refinement around coarse best
        for (let step = 0.1; step >= 0.01; step *= 0.5) {
            for (let d1 = -2; d1 <= 2; d1++) {
                for (let d2 = -2; d2 <= 2; d2++) {
                    for (let d3 = -2; d3 <= 2; d3++) {
                        const cand = [
                            clamp(bestCoded[0] + d1 * step, -1, 1),
                            clamp(bestCoded[1] + d2 * step, -1, 1),
                            clamp(bestCoded[2] + d3 * step, -1, 1)
                        ];
                        const v = predictCoded(cand);
                        if (v > bestPred) {
                            bestPred = v;
                            bestCoded = cand;
                        }
                    }
                }
            }
        }

        const optPt = decodePoint(bestCoded, bounds);
        return {
            beta,
            r2,
            rmse,
            predictCoded,
            predict: (pt) => predictCoded(encodePoint(pt, bounds)),
            optimum: {
                lineWidth: optPt.lineWidth,
                flowRatio: optPt.flowRatio,
                speed: optPt.speed,
                predictedScore: clamp(bestPred, 1, 10),
                coded: bestCoded
            },
            effects: {
                lineWidth: beta[1],
                flowRatio: beta[2],
                speed: beta[3],
                widthFlowInteraction: beta[7],
                widthSpeedInteraction: beta[8],
                flowSpeedInteraction: beta[9]
            }
        };
    }

    // --- 3. Gaussian Process Regressor (Matern 5/2 kernel) ---
    function matern52(x1, x2, lengthScale, signalVar) {
        let d2 = 0;
        for (let i = 0; i < x1.length; i++) {
            const diff = (x1[i] - x2[i]) / lengthScale;
            d2 += diff * diff;
        }
        const r = Math.sqrt(d2);
        const s5r = Math.sqrt(5.0) * r;
        return signalVar * (1.0 + s5r + (5.0 / 3.0) * d2) * Math.exp(-s5r);
    }

    function fitGaussianProcess(samples, bounds, opts) {
        const scored = samples.filter(s => typeof s.score === 'number' && isFinite(s.score));
        if (scored.length === 0) return null;

        const lengthScale = (opts && opts.lengthScale) || 0.75;
        const noiseVar    = (opts && opts.noiseVar)    || 0.04;
        const X = scored.map(s => encodePoint(s, bounds));
        const yRaw = scored.map(s => s.score);
        const yMean = yRaw.reduce((a, b) => a + b, 0) / yRaw.length;
        const yCentered = yRaw.map(v => v - yMean);
        const yVar = Math.max(0.5, yCentered.reduce((a, v) => a + v * v, 0) / yRaw.length);
        const signalVar = (opts && opts.signalVar) || yVar;

        const n = X.length;
        const K = Array.from({ length: n }, () => new Array(n).fill(0));
        for (let i = 0; i < n; i++) {
            for (let j = 0; j <= i; j++) {
                const kv = matern52(X[i], X[j], lengthScale, signalVar);
                K[i][j] = kv;
                K[j][i] = kv;
            }
            K[i][i] += noiseVar;
        }

        const L = choleskyDecomp(K);
        const alpha = choleskySolve(L, yCentered);

        function predictCoded(x) {
            const kStar = X.map(xi => matern52(x, xi, lengthScale, signalVar));
            let mu = yMean;
            for (let i = 0; i < n; i++) mu += kStar[i] * alpha[i];
            const v = forwardSolve(L, kStar);
            let vNorm2 = 0;
            for (let i = 0; i < n; i++) vNorm2 += v[i] * v[i];
            const variance = Math.max(1e-8, signalVar - vNorm2);
            return { mean: mu, std: Math.sqrt(variance) };
        }

        return {
            n,
            yMean,
            lengthScale,
            signalVar,
            noiseVar,
            predictCoded,
            predict: (pt) => predictCoded(encodePoint(pt, bounds))
        };
    }

    // --- 4. Bayesian Optimization (Expected Improvement + Kriging Believer Batching) ---
    function expectedImprovement(mean, std, bestY, xi) {
        if (std <= 1e-7) return Math.max(0, mean - bestY - xi);
        const imp = mean - bestY - xi;
        const z = imp / std;
        return imp * normCdf(z) + std * normPdf(z);
    }

    function suggestNextBayesianBatch(samples, bounds, opts) {
        const scored = samples.filter(s => typeof s.score === 'number' && isFinite(s.score));
        if (scored.length < 3) return [];

        const batchSize = clamp((opts && opts.batchSize) || 4, 1, 9);
        // Exploitation factor: 0.0 (max exploitation) .. 1.0 (high exploration)
        // Video emphasizes high exploitation around the promising cluster -> default 0.15
        const exploration = (opts && typeof opts.exploration === 'number') ? clamp(opts.exploration, 0, 1) : 0.15;
        const xi = 0.005 + exploration * 0.35;
        const ucbKappa = 0.25 + exploration * 2.2;
        const minDist = 0.16; // minimum coded-space separation between suggested points

        // Candidate grid + dense local cluster around top scored points
        const candidates = [];
        const gSteps = 9;
        for (let i = 0; i < gSteps; i++) {
            const x1 = -1 + (2 * i) / (gSteps - 1);
            for (let j = 0; j < gSteps; j++) {
                const x2 = -1 + (2 * j) / (gSteps - 1);
                for (let k = 0; k < gSteps; k++) {
                    const x3 = -1 + (2 * k) / (gSteps - 1);
                    candidates.push([x1, x2, x3]);
                }
            }
        }
        const sortedTop = scored.slice().sort((a, b) => b.score - a.score).slice(0, 3);
        for (const top of sortedTop) {
            const c = encodePoint(top, bounds);
            const offsets = [-0.24, -0.12, 0, 0.12, 0.24];
            for (const d1 of offsets) {
                for (const d2 of offsets) {
                    for (const d3 of offsets) {
                        if (d1 === 0 && d2 === 0 && d3 === 0) continue;
                        candidates.push([
                            clamp(c[0] + d1, -1, 1),
                            clamp(c[1] + d2, -1, 1),
                            clamp(c[2] + d3, -1, 1)
                        ]);
                    }
                }
            }
        }

        const workingSamples = scored.map(s => Object.assign({}, s));
        const existingCoded = samples.map(s => encodePoint(s, bounds));
        const suggestions = [];
        const nextIdStart = samples.reduce((m, s) => Math.max(m, s.id || 0), 0) + 1;
        const nextBatchNum = samples.reduce((m, s) => Math.max(m, s.batch || 1), 1) + 1;

        function dist3(a, b) {
            const dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return Math.sqrt(dx * dx + dy * dy + dz * dz);
        }

        for (let b = 0; b < batchSize; b++) {
            const gp = fitGaussianProcess(workingSamples, bounds, {
                lengthScale: 0.65 - 0.15 * (1 - exploration),
                noiseVar: 0.035
            });
            if (!gp) break;

            const bestY = workingSamples.reduce((m, s) => Math.max(m, s.score), -Infinity);
            let bestCand = null;
            let bestAcq = -Infinity;
            let bestPred = null;

            for (let ci = 0; ci < candidates.length; ci++) {
                const c = candidates[ci];
                let tooClose = false;
                for (let e = 0; e < existingCoded.length; e++) {
                    if (dist3(c, existingCoded[e]) < minDist) { tooClose = true; break; }
                }
                if (tooClose) continue;

                const pred = gp.predictCoded(c);
                const ei = expectedImprovement(pred.mean, pred.std, bestY, xi);
                const ucb = pred.mean + ucbKappa * pred.std;
                // Blend EI + slight UCB tie-breaker so high-exploitation stays crisp even when EI is flat
                const acq = ei * 10.0 + 0.05 * ucb;
                if (acq > bestAcq) {
                    bestAcq = acq;
                    bestCand = c;
                    bestPred = pred;
                }
            }

            if (!bestCand) break;
            const decoded = decodePoint(bestCand, bounds);
            const item = {
                id: nextIdStart + b,
                batch: nextBatchNum,
                source: 'Bayesian GP',
                lineWidth: decoded.lineWidth,
                flowRatio: decoded.flowRatio,
                speed: decoded.speed,
                predictedMean: roundTo(clamp(bestPred.mean, 1, 10), 2),
                predictedStd: roundTo(bestPred.std, 2),
                score: null
            };
            suggestions.push(item);
            existingCoded.push(bestCand);

            // Kriging Believer: fantasize observation at predicted mean to diversify the remaining batch
            workingSamples.push({
                lineWidth: decoded.lineWidth,
                flowRatio: decoded.flowRatio,
                speed: decoded.speed,
                score: bestPred.mean
            });
        }

        return suggestions;
    }

    function sampleContourGrid(model, bounds, xAxis, yAxis, fixedAxisVal, resolution) {
        const res = resolution || 25;
        const grid = [];
        let minV = Infinity, maxV = -Infinity;
        for (let r = 0; r < res; r++) {
            const row = [];
            const yCoded = 1 - (2 * r) / (res - 1); // top = +1, bottom = -1
            for (let c = 0; c < res; c++) {
                const xCoded = -1 + (2 * c) / (res - 1);
                const pt = [0, 0, 0];
                pt[xAxis] = xCoded;
                pt[yAxis] = yCoded;
                const fixedAxis = 3 - xAxis - yAxis;
                pt[fixedAxis] = fixedAxisVal;
                const raw = model.predictCoded(pt);
                const val = typeof raw === 'object' ? raw.mean : raw;
                row.push(val);
                if (val < minV) minV = val;
                if (val > maxV) maxV = val;
            }
            grid.push(row);
        }
        return { grid, minV, maxV, resolution: res };
    }

    function computeBridgeSpanBestScores(samples, spans) {
        const best = {};
        const list = Array.isArray(spans) ? spans : [];
        for (const sp of list) best[String(sp)] = null;
        if (!Array.isArray(samples)) return best;
        for (const s of samples) {
            const map = (s && s.spanScores && typeof s.spanScores === 'object') ? s.spanScores : null;
            if (!map) continue;
            for (const sp of list) {
                const key = String(sp);
                const v = map[key];
                if (typeof v === 'number' && isFinite(v)) {
                    if (best[key] === null || v > best[key]) best[key] = v;
                }
            }
        }
        return best;
    }

    function getActiveBridgeSpans(spans, excludedSpans) {
        const list = Array.isArray(spans) ? spans : [];
        const ex = new Set((Array.isArray(excludedSpans) ? excludedSpans : []).map(v => Number(v)));
        return list.filter(sp => !ex.has(Number(sp)));
    }

    function computeAutoFinalizedSpans(spans, samples, excludedSpans, manualOverrides, threshold, autoEnabled) {
        const list = Array.isArray(spans) ? spans : [];
        const validSet = new Set(list.map(v => Number(v)));
        const ex = new Set((Array.isArray(excludedSpans) ? excludedSpans : []).map(v => Number(v)).filter(v => validSet.has(v)));
        const newlyFinalized = [];
        const best = computeBridgeSpanBestScores(samples, list);
        const overrides = (manualOverrides && typeof manualOverrides === 'object') ? manualOverrides : {};
        const thr = (typeof threshold === 'number' && isFinite(threshold)) ? threshold : 9.0;

        if (autoEnabled) {
            for (const sp of list) {
                const key = String(sp);
                const b = best[key];
                if (b !== null && b >= thr && !ex.has(Number(sp)) && !overrides[key]) {
                    ex.add(Number(sp));
                    newlyFinalized.push(Number(sp));
                }
            }
        }
        return {
            excludedSpans: list.filter(sp => ex.has(Number(sp))),
            newlyFinalized,
            bestScores: best
        };
    }

    return {
        BB3_CODED,
        decodePoint,
        encodePoint,
        generateBoxBehnken13,
        fitQuadraticRSM,
        fitGaussianProcess,
        suggestNextBayesianBatch,
        sampleContourGrid,
        roundTo,
        computeBridgeSpanBestScores,
        getActiveBridgeSpans,
        computeAutoFinalizedSpans
    };
}));
