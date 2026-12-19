'use strict';

const assert = require('assert');
const { performance } = require('perf_hooks');
const BE = require('./bayesian_engine.js');

let passed = 0;
function test(name, fn) {
    fn();
    passed++;
    console.log(`  PASS: ${name}`);
}

console.log('Running bayesian_engine.test.js...');

test('DoE generates 1D grid, 2D CCD-9, 3D Box-Behnken-13, and 6D mixed Sobol', () => {
    const d1 = BE.initDoe({
        params: [{ key: 'a', type: 'continuous', min: 10, max: 20, step: 0.5 }],
        nPoints: 5
    }).points;
    assert.strictEqual(d1.length, 5);
    assert.strictEqual(d1[0][0], 10);
    assert.strictEqual(d1[4][0], 20);

    const d2 = BE.initDoe({
        params: [
            { key: 'a', type: 'continuous', min: 0, max: 10 },
            { key: 'b', type: 'continuous', min: 0, max: 10 }
        ],
        nPoints: 9
    }).points;
    assert.strictEqual(d2.length, 9);
    assert.deepStrictEqual(d2[8], [5, 5]);

    const d3 = BE.initDoe({
        params: [
            { key: 'len', type: 'continuous', min: 3, max: 10, step: 0.05 },
            { key: 'flow', type: 'continuous', min: 0.75, max: 1.0, step: 0.01 },
            { key: 'speed', type: 'continuous', min: 75, max: 100, step: 0.5 }
        ],
        nPoints: 13
    }).points;
    assert.strictEqual(d3.length, 13);
    assert.deepStrictEqual(d3[12], [6.5, 0.88, 87.5]);

    const d6 = BE.initDoe({
        params: [
            { key: 'p1', type: 'continuous', min: 0, max: 1 },
            { key: 'p2', type: 'integer', min: 10, max: 50, step: 5 },
            { key: 'p3', type: 'categorical', categories: ['monotonic', 'concentric', 'hilbert'] },
            { key: 'p4', type: 'continuous', min: 0.8, max: 1.1 },
            { key: 'p5', type: 'integer', min: 0, max: 100, step: 10 },
            { key: 'p6', type: 'continuous', min: 0.2, max: 0.6 },
            { key: 'ctx', type: 'continuous', min: 5, max: 50, isContext: true }
        ],
        nPoints: 16,
        seed: 42
    }).points;
    assert.strictEqual(d6.length, 16);
    for (const row of d6) {
        assert.strictEqual(row.length, 7);
        assert.ok(row[2] >= 0 && row[2] <= 2 && Number.isInteger(row[2]));
        assert.strictEqual(row[6], 27.5);
    }
});

test('Analytic LogEI (logH) is continuous across branch boundaries and non-vanishing at z = -30', () => {
    const { logH, erfc, erfcxPos } = BE._math;
    assert.ok(Math.abs(erfc(0) - 1.0) < 1e-13);
    assert.ok(Math.abs(erfcxPos(0) - 1.0) < 1e-13);
    assert.ok(Math.abs(erfc(1.0) - 0.15729920705028513) < 1e-13);
    assert.ok(Math.abs(erfcxPos(5.0) - 0.11070463773308018) < 1e-12);

    // Continuity at z = -1 and z = -25
    const left1 = logH(-1.0 - 1e-7);
    const right1 = logH(-1.0 + 1e-7);
    assert.ok(Math.abs(left1 - right1) < 1e-5, `Discontinuity at z=-1: ${left1} vs ${right1}`);

    const left25 = logH(-25.0 - 1e-6);
    const right25 = logH(-25.0 + 1e-6);
    assert.ok(Math.abs(left25 - right25) < 1e-4, `Discontinuity at z=-25: ${left25} vs ${right25}`);

    // Strictly monotonic and finite deep in negative tail where raw EI underflows to 0
    const zs = [-50, -30, -15, -8, -3, -1, 0, 2, 10];
    for (let i = 0; i < zs.length; i++) {
        const v = logH(zs[i]);
        assert.ok(Number.isFinite(v), `logH(${zs[i]}) not finite: ${v}`);
        if (i > 0) {
            assert.ok(v > logH(zs[i - 1]), `logH not increasing at z=${zs[i]}`);
        }
    }
});

test('4D ARD GP recovers relevant vs irrelevant lengthscales with calibrated noise prior', () => {
    const specs = [
        { key: 'x0', type: 'continuous', min: 0, max: 1 },
        { key: 'x1', type: 'continuous', min: 0, max: 1 },
        { key: 'x2', type: 'continuous', min: 0, max: 1 },
        { key: 'x3', type: 'continuous', min: 0, max: 1 }
    ];
    const pts = BE.initDoe({ params: specs, nPoints: 24, seed: 7 }).points;
    const obs = pts.map(x => ({
        x,
        y: 10.0 * Math.exp(-8.0 * (x[0] - 0.7) ** 2 - 6.0 * (x[1] - 0.3) ** 2)
    }));
    const bo = new BE.BayesianOptimizer(specs);
    bo.fit(obs);
    assert.strictEqual(bo.fitted, true);
    const relMax = Math.max(bo.lengthscales[0], bo.lengthscales[1]);
    const irrelMin = Math.min(bo.lengthscales[2], bo.lengthscales[3]);
    assert.ok(relMax < irrelMin, `Expected relevant ells (${bo.lengthscales.slice(0, 2)}) < irrelevant (${bo.lengthscales.slice(2)})`);
    assert.ok(bo.sigmaN < 0.25, `Expected low noise on noiseless function, got sigmaN=${bo.sigmaN}`);
});

test('Real 13-point PET-CF Scarf Box-Behnken regression: walks along #4 instead of dead corners', () => {
    const params = [
        { key: 'seam_slope_min_length', label: 'Scarf Length', type: 'continuous', min: 3, max: 10, step: 0.05 },
        { key: 'scarf_joint_flow_ratio', label: 'Scarf Flow', type: 'continuous', min: 0.75, max: 1.0, step: 0.01 },
        { key: 'scarf_joint_speed', label: 'Scarf Speed', type: 'continuous', min: 75, max: 100, step: 0.5 }
    ];
    // Actual Bambu PET-CF Batch 1 measurements (#4 = [10, 1.00, 87.5] -> 8.5 winner!)
    const obs = [
        { x: [3.0, 0.75, 87.5], y: 6.5 },
        { x: [10.0, 0.75, 87.5], y: 7.5 },
        { x: [3.0, 1.00, 87.5], y: 6.5 },
        { x: [10.0, 1.00, 87.5], y: 8.5 },
        { x: [3.0, 0.88, 75.0], y: 6.0 },
        { x: [10.0, 0.88, 75.0], y: 6.0 },
        { x: [3.0, 0.88, 100.0], y: 6.5 },
        { x: [10.0, 0.88, 100.0], y: 6.5 },
        { x: [6.5, 0.75, 75.0], y: 6.0 },
        { x: [6.5, 1.00, 75.0], y: 6.0 },
        { x: [6.5, 0.75, 100.0], y: 6.0 },
        { x: [6.5, 1.00, 100.0], y: 6.5 },
        { x: [6.5, 0.88, 87.5], y: 5.5 }
    ];

    const t0 = performance.now();
    const res = BE.fitAndSuggest({
        params,
        observations: obs,
        batchSize: 6,
        acquisition: 'ei',
        exploration: 0.15,
        autoExpandBounds: true,
        seed: 100 + 13 * 13,
        nozzleDiameter: 0.4
    });
    const elapsedMs = performance.now() - t0;

    assert.strictEqual(res.fitted, true);
    assert.strictEqual(res.suggestions.length, 6);

    // Bounds should expand on length (> 10) and flow (> 1.00), while speed stays [75, 100]
    const lenParam = res.adaptedParams.find(p => p.key === 'seam_slope_min_length');
    const flowParam = res.adaptedParams.find(p => p.key === 'scarf_joint_flow_ratio');
    const spdParam = res.adaptedParams.find(p => p.key === 'scarf_joint_speed');
    assert.ok(lenParam.max >= 11.5, `Expected length upper bound >= 11.5, got ${lenParam.max}`);
    assert.ok(flowParam.max >= 1.05, `Expected flow upper bound >= 1.05, got ${flowParam.max}`);
    assert.strictEqual(spdParam.min, 75);
    assert.strictEqual(spdParam.max, 100);

    // Slot 0 (#14) MUST exploit directly along the #4 ridge: high length, high flow, ~87.5 mm/s speed!
    const s0 = res.suggestions[0];
    console.log('    PET-CF Batch 2 proposals:', res.suggestions.map((s, i) =>
        `#${14 + i}=[${s.x.join(', ')}] mu=${s.mean.toFixed(2)} std=${s.std.toFixed(2)}`
    ).join(' | '));
    console.log(`    PET-CF fit+6-batch elapsed: ${elapsedMs.toFixed(1)} ms (noiseStd=${res.noiseStd.toFixed(3)}, ell=[${res.lengthscales.map(v => v.toFixed(2)).join(', ')}])`);

    assert.ok(s0.x[0] >= 10.5, `Slot 0 length should extend beyond #4 (10.0), got ${s0.x[0]}`);
    assert.ok(s0.x[1] >= 0.98, `Slot 0 flow should track #4 (>= 0.98), got ${s0.x[1]}`);
    assert.ok(s0.x[2] >= 82.0 && s0.x[2] <= 93.0, `Slot 0 speed should stay near winning 87.5 band, got ${s0.x[2]}`);
    assert.ok(s0.mean >= 7.8, `Slot 0 predicted mean should be high (>= 7.8), got ${s0.mean}`);

    // None of the top 3 suggestions should be dumped into the dead 3 mm / low-length corner
    for (let i = 0; i < 3; i++) {
        assert.ok(res.suggestions[i].x[0] >= 8.0, `Top-3 suggestion #${14 + i} jumped to low-length dead zone: ${res.suggestions[i].x}`);
    }

    // All 6 suggestions must be distinct
    for (let i = 0; i < 6; i++) {
        for (let j = i + 1; j < 6; j++) {
            const same = res.suggestions[i].x.every((v, d) => Math.abs(v - res.suggestions[j].x[d]) < 1e-6);
            assert.ok(!same, `Duplicate suggestions at slots ${i} and ${j}`);
        }
    }

    assert.ok(elapsedMs < 350, `fitAndSuggest took too long: ${elapsedMs.toFixed(1)} ms`);
});

test('3D closed-loop BO converges close to hidden interior optimum', () => {
    const specs = [
        { key: 'w', type: 'continuous', min: 0.30, max: 0.50, step: 0.01 },
        { key: 'f', type: 'continuous', min: 0.90, max: 1.10, step: 0.01 },
        { key: 's', type: 'continuous', min: 40, max: 120, step: 5 }
    ];
    const truth = x => 10.0 - 40.0 * (x[0] - 0.38) ** 2 - 50.0 * (x[1] - 1.02) ** 2 - 0.0012 * (x[2] - 75) ** 2;
    const initPts = BE.initDoe({ params: specs, nPoints: 13, seed: 42 }).points;
    const obs = initPts.map(x => ({ x, y: truth(x) }));

    let bestY = Math.max(...obs.map(o => o.y));
    for (let round = 0; round < 3; round++) {
        const res = BE.fitAndSuggest({
            params: specs,
            observations: obs,
            batchSize: 4,
            acquisition: 'ei',
            exploration: 0.15,
            autoExpandBounds: false,
            seed: 200 + round * 37
        });
        for (const s of res.suggestions) {
            const y = truth(s.x);
            obs.push({ x: s.x, y });
            if (y > bestY) bestY = y;
        }
    }
    assert.ok(bestY >= 9.75, `Expected closed-loop BO to reach >= 9.75/10, got ${bestY.toFixed(3)}`);
});

test('Contextual Multi-Span Bridge BO: deterministic, no fan-only toggle clones, historical envelope in deriveBridgeTiers', () => {
    const params = [
        { key: 'bridge_speed', type: 'integer', min: 15, max: 50, step: 5 },
        { key: 'bridge_flow', type: 'continuous', min: 0.85, max: 1.05, step: 0.02 },
        { key: 'bridge_density', type: 'integer', min: 85, max: 115, step: 5 },
        { key: 'bridge_fan_speed', type: 'integer', min: 80, max: 100, step: 20 },
        { key: 'bridge_span_mm', type: 'continuous', min: 5, max: 50, isContext: true }
    ];
    const spans = [5, 15, 30, 50];
    // True optimum depends on span: short spans like faster speed & 1.0 flow; long spans like slower speed & 0.90 flow
    const truth = x => {
        const sp = x[4];
        const targetSpd = sp < 20 ? 40 : 20;
        const targetFlow = sp < 20 ? 1.00 : 0.90;
        return Math.max(1.0, 9.5 - 0.008 * (x[0] - targetSpd) ** 2 - 45.0 * (x[1] - targetFlow) ** 2
            - 0.004 * (x[2] - 100) ** 2 - 0.0005 * (x[3] - 100) ** 2);
    };
    const baseDesigns = [
        [20, 0.90, 95, 100],
        [40, 1.00, 100, 100],
        [30, 0.95, 105, 80],
        [15, 0.85, 90, 100],
        [50, 1.05, 110, 80]
    ];
    const obs = [];
    for (const d of baseDesigns) {
        for (const sp of spans) {
            const x = d.concat([sp]);
            obs.push({ x, y: truth(x) });
        }
    }

    const r1 = BE.fitAndSuggest({
        params, observations: obs, batchSize: 4, acquisition: 'ei', exploration: 0.2,
        autoExpandBounds: false, fixedContexts: spans.map(s => [s]), seed: 303
    });
    const r2 = BE.fitAndSuggest({
        params, observations: obs, batchSize: 4, acquisition: 'ei', exploration: 0.2,
        autoExpandBounds: false, fixedContexts: spans.map(s => [s]), seed: 303
    });
    assert.deepStrictEqual(r1.suggestions.map(s => s.x), r2.suggestions.map(s => s.x), 'Contextual BO must be deterministic');

    // No pair of suggestions may differ ONLY by the 2-level fan toggle
    for (let i = 0; i < r1.suggestions.length; i++) {
        for (let j = i + 1; j < r1.suggestions.length; j++) {
            const a = r1.suggestions[i].x;
            const b = r1.suggestions[j].x;
            const nonFanSame = Math.abs(a[0] - b[0]) < 1e-6 && Math.abs(a[1] - b[1]) < 1e-6 && Math.abs(a[2] - b[2]) < 1e-6;
            assert.ok(!nonFanSame, `Fan-only toggle clone detected: ${a} vs ${b}`);
        }
    }

    // deriveBridgeTiers with narrowed current bounds must still preserve historical winner outside current min
    const narrowedParams = params.map(p => Object.assign({}, p));
    narrowedParams[0].min = 25; // hides historical 15 & 20 mm/s optimal long-span speeds
    const tiers = BE.deriveBridgeTiers({
        params: narrowedParams,
        observations: obs,
        shortSpan: 5,
        mediumSpan: 15,
        longSpan: 50,
        curveSpans: [5, 10, 15, 22.5, 30, 40, 50]
    });
    assert.strictEqual(tiers.fitted, true);
    assert.strictEqual(tiers.curveKnots.length, 7);
    assert.ok(tiers.longTier.values.bridge_speed <= 25,
        `Expected long-span tier to recover historical low speed <= 25, got ${tiers.longTier.values.bridge_speed}`);
    assert.ok(tiers.shortTier.values.bridge_speed > tiers.longTier.values.bridge_speed,
        `Expected short-span speed (${tiers.shortTier.values.bridge_speed}) > long-span speed (${tiers.longTier.values.bridge_speed})`);
});

test('predictGrid produces finite 22x22 matrix using cached fitted model', () => {
    const params = [
        { key: 'a', type: 'continuous', min: 0, max: 1 },
        { key: 'b', type: 'continuous', min: 0, max: 1 },
        { key: 'c', type: 'continuous', min: 0, max: 1 }
    ];
    const pts = BE.initDoe({ params, nPoints: 13 }).points;
    const obs = pts.map(x => ({ x, y: 5.0 + 3.0 * x[0] - 2.0 * (x[1] - 0.5) ** 2 }));
    const fitRes = BE.fitAndSuggest({ params, observations: obs, batchSize: 0 });
    const gRes = BE.predictGrid({
        params,
        observations: obs,
        xAxis: 0,
        yAxis: 1,
        anchor: [0.5, 0.5, 0.5],
        resolution: 22,
        canvasId: 'cv-0',
        model: fitRes._model
    });
    assert.strictEqual(gRes.grid.length, 22);
    assert.strictEqual(gRes.grid[0].length, 22);
    for (const row of gRes.grid) {
        for (const v of row) assert.ok(Number.isFinite(v));
    }
    // Mean should increase along xAxis=0
    assert.ok(gRes.grid[11][21] > gRes.grid[11][0] + 1.5);
});

console.log(`All ${passed} tests passed!`);
