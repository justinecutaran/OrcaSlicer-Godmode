'use strict';
const assert = require('assert');
const M = require('./optimizer_math.js');

const bounds = {
    lineWidth: [0.28, 0.44],
    flowRatio: [0.86, 1.06],
    speed: [30, 150]
};

// 1. Box-Behnken 13-point design verification
const bb = M.generateBoxBehnken13(bounds);
assert.strictEqual(bb.length, 13, 'Box-Behnken 3-factor design must have exactly 13 points');
for (const p of bb) {
    assert(p.lineWidth >= bounds.lineWidth[0] - 1e-6 && p.lineWidth <= bounds.lineWidth[1] + 1e-6);
    assert(p.flowRatio >= bounds.flowRatio[0] - 1e-6 && p.flowRatio <= bounds.flowRatio[1] + 1e-6);
    assert(p.speed >= bounds.speed[0] - 1e-6 && p.speed <= bounds.speed[1] + 1e-6);
}
// Point 13 is the exact center
assert.strictEqual(bb[12].lineWidth, 0.36);
assert.strictEqual(bb[12].flowRatio, 0.96);
assert.strictEqual(bb[12].speed, 90);

// 2. Quadratic RSM exact fit on a known 3D response surface with peak at (W=0.33, F=0.92, S=60)
function trueSurface(pt) {
    const c = M.encodePoint(pt, bounds);
    const [x1, x2, x3] = c;
    // Peak near coded (-0.375, -0.4, -0.5) with width*flow interaction
    const val = 9.5 - 2.2 * (x1 + 0.375) ** 2 - 2.5 * (x2 + 0.4) ** 2 - 1.4 * (x3 + 0.5) ** 2 + 0.9 * (x1 + 0.375) * (x2 + 0.4);
    return Math.max(1, Math.min(10, val));
}

const scoredBB = bb.map(s => Object.assign({}, s, { score: trueSurface(s) }));
const rsm = M.fitQuadraticRSM(scoredBB, bounds);
assert(rsm !== null, 'RSM fit must succeed on 13 Box-Behnken points');
assert(rsm.r2 > 0.99, `Expected R^2 > 0.99 on quadratic surface, got ${rsm.r2}`);
assert(Math.abs(rsm.optimum.lineWidth - 0.33) < 0.02, `Expected optimal width ~0.33, got ${rsm.optimum.lineWidth}`);
assert(Math.abs(rsm.optimum.flowRatio - 0.92) < 0.02, `Expected optimal flow ~0.92, got ${rsm.optimum.flowRatio}`);
assert(Math.abs(rsm.optimum.speed - 60) < 10, `Expected optimal speed ~60, got ${rsm.optimum.speed}`);

// 3. Gaussian Process interpolation & Bayesian Optimization batch convergence
const gp = M.fitGaussianProcess(scoredBB, bounds);
assert(gp !== null);
const centerPred = gp.predict(scoredBB[12]);
assert(Math.abs(centerPred.mean - scoredBB[12].score) < 0.35, 'GP must closely match observed training point');

const batch2 = M.suggestNextBayesianBatch(scoredBB, bounds, { batchSize: 4, exploration: 0.15 });
assert.strictEqual(batch2.length, 4, 'Bayesian batch must return 4 distinct candidate points');
const maxBatch1 = Math.max(...scoredBB.map(s => s.score));
const scoredBatch2 = batch2.map(s => Object.assign({}, s, { score: trueSurface(s) }));
const maxBatch2 = Math.max(...scoredBatch2.map(s => s.score));
assert(maxBatch2 >= maxBatch1 - 0.1 && maxBatch2 > 8.8, `Expected BO batch 2 to reach near-optimum (>8.8), got ${maxBatch2}`);

// 4. Bridge span finalization / exclusion helpers
{
    const spans = [5, 15, 30, 50];
    const samples = [
        { id: 1, spanScores: { '5': 9.5, '15': 8.5, '30': 7.0, '50': 5.5 } },
        { id: 2, spanScores: { '5': 9.0, '15': 9.0, '30': 8.0, '50': 6.5 } }
    ];
    const best = M.computeBridgeSpanBestScores(samples, spans);
    assert.strictEqual(best['5'], 9.5);
    assert.strictEqual(best['15'], 9.0);
    assert.strictEqual(best['30'], 8.0);
    assert.strictEqual(best['50'], 6.5);

    // Auto-finalize at >= 9.0 excludes 5 and 15, leaving [30, 50] active
    const r1 = M.computeAutoFinalizedSpans(spans, samples, [], {}, 9.0, true);
    assert.deepStrictEqual(r1.excludedSpans, [5, 15]);
    assert.deepStrictEqual(r1.newlyFinalized, [5, 15]);
    assert.deepStrictEqual(M.getActiveBridgeSpans(spans, r1.excludedSpans), [30, 50]);

    // Manual override keeps 15 active even when best score >= threshold
    const r2 = M.computeAutoFinalizedSpans(spans, samples, [5], { '15': true }, 9.0, true);
    assert.deepStrictEqual(r2.excludedSpans, [5]);
    assert.deepStrictEqual(r2.newlyFinalized, []);
    assert.deepStrictEqual(M.getActiveBridgeSpans(spans, r2.excludedSpans), [15, 30, 50]);

    // Auto-finalize disabled preserves manual exclusions without auto-adding
    const r3 = M.computeAutoFinalizedSpans(spans, samples, [50], {}, 9.0, false);
    assert.deepStrictEqual(r3.excludedSpans, [50]);
    assert.deepStrictEqual(r3.newlyFinalized, []);
    assert.deepStrictEqual(M.getActiveBridgeSpans(spans, r3.excludedSpans), [5, 15, 30]);
}

console.log(`ALL TOP SURFACE OPTIMIZER MATH TESTS PASSED! (R^2=${rsm.r2.toFixed(4)}, B1 best=${maxBatch1.toFixed(2)}, B2 best=${maxBatch2.toFixed(2)})`);
