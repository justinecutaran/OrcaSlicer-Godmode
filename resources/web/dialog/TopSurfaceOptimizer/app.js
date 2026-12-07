(function () {
    'use strict';

    let nextReqId = 1;
    const pendingRequests = new Map();

    const state = {
        nozzleDiameter: 0.4,
        hasPlateModels: false,
        tunableKeys: [],
        templateId: 'top_surface',
        specimenType: 'flat_tile',
        tileSize: 24,
        tileHeight: 2.0,
        bridgeSpans: [5, 15, 30, 50],
        bridgeWidth: 6,
        pillarHeight: 6,
        params: [],          // [{ key, label, type, min, max, step, categories, isContext }]
        samples: [],         // [{ id, batch, source, x: [...], score: num|null, spanScores: { "5": num, ... }, predictedMean, predictedStd }]
        lastFit: null,
        derivedTiers: null
    };

    function sendToHost(payload) {
        const msg = JSON.stringify(payload);
        if (window.wx && typeof window.wx.postMessage === 'function') {
            window.wx.postMessage(msg);
        } else if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === 'function') {
            window.chrome.webview.postMessage(msg);
        } else if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.wx) {
            window.webkit.messageHandlers.wx.postMessage(msg);
        }
    }

    function callCpp(command, payload, onResult) {
        const requestId = nextReqId++;
        if (onResult) pendingRequests.set(requestId, onResult);
        sendToHost(Object.assign({ command, requestId }, payload));
        return requestId;
    }

    function setStatus(text) {
        document.getElementById('status-msg').textContent = text;
    }

    function roundTo(val, digits) {
        const f = Math.pow(10, digits);
        return Math.round(val * f) / f;
    }

    function getTemplates(nozzle) {
        return {
            top_surface: {
                subtitle: 'Optimize Top Surface Line Width, Flow Ratio, and Speed via 13-point Box-Behnken + C++ ARD GP',
                specimenType: 'flat_tile',
                doeCount: 13,
                params: [
                    { key: 'top_surface_line_width',      label: 'Top line width (mm)', type: 'continuous', min: roundTo(nozzle * 0.70, 2), max: roundTo(nozzle * 1.15, 2), step: 0.01, isContext: false },
                    { key: 'top_solid_infill_flow_ratio', label: 'Top flow ratio',      type: 'continuous', min: 0.86, max: 1.06, step: 0.01, isContext: false },
                    { key: 'top_surface_speed',           label: 'Top speed (mm/s)',    type: 'integer',    min: 30,   max: 150,  step: 5,    isContext: false }
                ]
            },
            multi_bridge: {
                subtitle: 'Contextual BO over bridge span lengths (5, 15, 30, 50 mm) -> derive Short / Medium / Long tiers in 1 click',
                specimenType: 'multi_span_bridge',
                doeCount: 6,
                params: [
                    { key: 'bridge_speed',     label: 'Bridge speed (mm/s)', type: 'integer',    min: 15,   max: 90,   step: 5,    isContext: false },
                    { key: 'bridge_flow',      label: 'Bridge flow',         type: 'continuous', min: 0.75, max: 1.10, step: 0.01, isContext: false },
                    { key: 'bridge_density',   label: 'Bridge density (%)',  type: 'integer',    min: 85,   max: 105,  step: 5,    isContext: false },
                    { key: 'bridge_fan_speed', label: 'Bridge fan (%)',      type: 'integer',    min: 40,   max: 100,  step: 10,   isContext: false },
                    { key: 'bridge_span_mm',   label: 'Span (mm)',           type: 'continuous', min: 4,    max: 50,   step: 0,    isContext: true  }
                ]
            },
            ironing: {
                subtitle: 'Optimize Ironing Flow, Speed, and Line Spacing on flat calibration tiles',
                specimenType: 'flat_tile',
                doeCount: 13,
                params: [
                    { key: 'ironing_flow',    label: 'Ironing flow (%)',     type: 'continuous', min: 8,    max: 28,   step: 1,    isContext: false },
                    { key: 'ironing_speed',   label: 'Ironing speed (mm/s)', type: 'integer',    min: 15,   max: 80,   step: 5,    isContext: false },
                    { key: 'ironing_spacing', label: 'Ironing spacing (mm)', type: 'continuous', min: 0.08, max: 0.25, step: 0.01, isContext: false }
                ]
            },
            overhangs: {
                subtitle: 'Optimize steep overhang speeds & part cooling fan speed (Flat Tile or Clone Selected Model)',
                specimenType: 'clone_selected',
                doeCount: 9,
                params: [
                    { key: 'overhang_3_4_speed', label: 'Overhang 50-75% speed', type: 'integer', min: 10, max: 60,  step: 5,  isContext: false },
                    { key: 'overhang_4_4_speed', label: 'Overhang 75-100% speed',type: 'integer', min: 5,  max: 40,  step: 5,  isContext: false },
                    { key: 'overhang_fan_speed', label: 'Overhang fan (%)',      type: 'integer', min: 50, max: 100, step: 10, isContext: false }
                ]
            },
            custom: {
                subtitle: 'Pick any 1-8 OrcaSlicer PrintConfig parameters + specimen generator for universal Bayesian tuning',
                specimenType: 'flat_tile',
                doeCount: 10,
                params: [
                    { key: 'outer_wall_speed',      label: 'Outer wall speed (mm/s)', type: 'integer',    min: 40,  max: 200, step: 10,   isContext: false },
                    { key: 'outer_wall_line_width', label: 'Outer wall width (mm)',   type: 'continuous', min: 0.36,max: 0.50,step: 0.01, isContext: false }
                ]
            }
        };
    }

    function tunableParams() {
        return state.params.filter(p => !p.isContext);
    }

    function hasContextParam() {
        return state.params.some(p => p.isContext);
    }

    function parseSpansInput() {
        const raw = document.getElementById('bridge-spans-input').value || '5, 15, 30, 50';
        const vals = raw.split(',').map(s => parseFloat(s.trim())).filter(v => isFinite(v) && v >= 2 && v <= 120);
        state.bridgeSpans = vals.length > 0 ? vals : [5, 15, 30, 50];
        document.getElementById('context-spans-label').textContent = '{' + state.bridgeSpans.join(', ') + '} mm';
    }

    function saveSession() {
        sendToHost({
            command: 'save_session',
            session: {
                version: 2,
                nozzleDiameter: state.nozzleDiameter,
                templateId: state.templateId,
                specimenType: state.specimenType,
                tileSize: state.tileSize,
                tileHeight: state.tileHeight,
                bridgeSpans: state.bridgeSpans,
                bridgeWidth: state.bridgeWidth,
                params: state.params,
                samples: state.samples
            }
        });
    }

    function migrateLegacySession(sess) {
        // Migrate v1 Top Surface Optimizer session cleanly without losing samples.
        const nozzle = sess.nozzleDiameter || state.nozzleDiameter;
        const tpl = getTemplates(nozzle).top_surface;
        if (sess.bounds) {
            if (Array.isArray(sess.bounds.lineWidth)) { tpl.params[0].min = sess.bounds.lineWidth[0]; tpl.params[0].max = sess.bounds.lineWidth[1]; }
            if (Array.isArray(sess.bounds.flowRatio)) { tpl.params[1].min = sess.bounds.flowRatio[0]; tpl.params[1].max = sess.bounds.flowRatio[1]; }
            if (Array.isArray(sess.bounds.speed))     { tpl.params[2].min = sess.bounds.speed[0];     tpl.params[2].max = sess.bounds.speed[1]; }
        }
        state.templateId = 'top_surface';
        state.specimenType = 'flat_tile';
        state.tileSize = sess.tileSize || 24;
        state.tileHeight = sess.tileHeight || 2.0;
        state.params = tpl.params;
        state.samples = (sess.samples || []).map((s, idx) => ({
            id: s.id || (idx + 1),
            batch: s.batch || 1,
            source: s.source || 'BB',
            x: [s.lineWidth, s.flowRatio, s.speed],
            score: (typeof s.score === 'number' && isFinite(s.score)) ? s.score : null,
            spanScores: {}
        }));
    }

    function formatParamVal(spec, val) {
        if (val == null || !isFinite(val)) return '—';
        if (spec.type === 'categorical' && Array.isArray(spec.categories) && spec.categories.length > 0) {
            const idx = Math.max(0, Math.min(spec.categories.length - 1, Math.round(val)));
            return spec.categories[idx];
        }
        if (spec.type === 'integer') return String(Math.round(val));
        const dec = (spec.step && spec.step < 0.1) ? 2 : ((Math.abs(spec.max - spec.min) <= 2.0) ? 3 : 2);
        return Number(val).toFixed(dec);
    }

    function collectObservations() {
        const obs = [];
        const ctxIdx = state.params.findIndex(p => p.isContext);
        for (const s of state.samples) {
            if (ctxIdx >= 0) {
                const map = s.spanScores || {};
                for (const sp of state.bridgeSpans) {
                    const sc = map[String(sp)];
                    if (typeof sc === 'number' && isFinite(sc)) {
                        const xCopy = s.x.slice();
                        xCopy[ctxIdx] = sp;
                        obs.push({ x: xCopy, y: sc });
                    }
                }
            } else if (typeof s.score === 'number' && isFinite(s.score)) {
                obs.push({ x: s.x.slice(), y: s.score });
            }
        }
        return obs;
    }

    function renderParamList() {
        const el = document.getElementById('param-list');
        el.innerHTML = '';
        const tune = tunableParams();
        document.getElementById('dim-count').textContent = String(tune.length);
        document.getElementById('custom-picker-box').style.display = (state.templateId === 'custom') ? 'block' : 'none';
        document.getElementById('context-badge-row').style.display = hasContextParam() ? 'block' : 'none';
        document.getElementById('bridge-tiers-card').style.display = (state.templateId === 'multi_bridge') ? 'block' : 'none';

        state.params.forEach((p, idx) => {
            if (p.isContext) return;
            const row = document.createElement('div');
            row.className = 'param-row';
            const canRemove = (state.templateId === 'custom' && tune.length > 1);
            if (p.type === 'categorical') {
                row.innerHTML = `
                    <div class="plabel" title="${p.key}">${p.label}</div>
                    <div style="grid-column:span 2;color:var(--muted);">${(p.categories || []).length} choices</div>
                    ${canRemove ? `<button class="rm-btn" data-idx="${idx}">&times;</button>` : '<span></span>'}
                `;
            } else {
                const stepAttr = p.step > 0 ? p.step : 'any';
                row.innerHTML = `
                    <div class="plabel" title="${p.key}">${p.label}</div>
                    <input type="number" class="pmin" data-idx="${idx}" step="${stepAttr}" value="${p.min}" />
                    <input type="number" class="pmax" data-idx="${idx}" step="${stepAttr}" value="${p.max}" />
                    ${canRemove ? `<button class="rm-btn" data-idx="${idx}">&times;</button>` : '<span></span>'}
                `;
            }
            el.appendChild(row);
        });

        el.querySelectorAll('input.pmin').forEach(inp => {
            inp.addEventListener('change', e => {
                const i = parseInt(e.target.dataset.idx, 10);
                const v = parseFloat(e.target.value);
                if (isFinite(v)) state.params[i].min = v;
                saveSession();
            });
        });
        el.querySelectorAll('input.pmax').forEach(inp => {
            inp.addEventListener('change', e => {
                const i = parseInt(e.target.dataset.idx, 10);
                const v = parseFloat(e.target.value);
                if (isFinite(v)) state.params[i].max = v;
                saveSession();
            });
        });
        el.querySelectorAll('button.rm-btn').forEach(btn => {
            btn.addEventListener('click', e => {
                const i = parseInt(e.target.dataset.idx, 10);
                state.params.splice(i, 1);
                state.samples = [];
                renderParamList();
                renderTableAndMap();
                saveSession();
            });
        });
    }

    function renderPickerResults(query) {
        const box = document.getElementById('param-results');
        box.innerHTML = '';
        const q = (query || '').trim().toLowerCase();
        const existing = new Set(state.params.map(p => p.key));
        const matches = state.tunableKeys.filter(k => {
            if (existing.has(k.key)) return false;
            if (!q) return true;
            return k.key.toLowerCase().includes(q) || (k.label || '').toLowerCase().includes(q) || (k.category || '').toLowerCase().includes(q);
        }).slice(0, 30);

        for (const item of matches) {
            const div = document.createElement('div');
            div.className = 'picker-item';
            div.innerHTML = `<span><b>${item.label}</b> <span style="color:var(--muted);">(${item.key})</span></span><span style="color:var(--muted);">${item.category}</span>`;
            div.addEventListener('click', () => {
                if (tunableParams().length >= 8) {
                    setStatus('Maximum 8 tunable parameters reached.');
                    return;
                }
                let lo = item.min, hi = item.max;
                if (typeof item.current_value === 'number' && isFinite(item.current_value) && item.type !== 'categorical') {
                    const base = item.current_value;
                    if (base > 0) {
                        lo = Math.max(item.min, roundTo(base * 0.75, 2));
                        hi = Math.min(item.max, roundTo(base * 1.25, 2));
                        if (hi <= lo) hi = Math.min(item.max, lo + 1);
                    }
                }
                state.params.push({
                    key: item.key,
                    label: item.label + (item.unit ? ` (${item.unit})` : ''),
                    type: item.type,
                    min: lo,
                    max: hi,
                    step: item.type === 'integer' ? 1 : 0.01,
                    categories: item.categories || [],
                    isContext: false
                });
                state.samples = [];
                renderParamList();
                renderPickerResults(document.getElementById('param-search').value);
                renderTableAndMap();
                saveSession();
            });
            box.appendChild(div);
        }
    }

    function updateSpecimenVisibility() {
        document.getElementById('specimen-select').value = state.specimenType;
        document.getElementById('flat-tile-opts').style.display = (state.specimenType === 'flat_tile') ? 'flex' : 'none';
        document.getElementById('bridge-coupon-opts').style.display = (state.specimenType === 'multi_span_bridge') ? 'flex' : 'none';
    }

    function scoreToColor(val) {
        const t = Math.max(0, Math.min(1, (val - 1.0) / 9.0));
        let r, g, b;
        if (t < 0.5) {
            const u = t * 2.0;
            r = Math.round(190 + 55 * u);
            g = Math.round(45 + 145 * u);
            b = Math.round(50 * (1 - u) + 30 * u);
        } else {
            const u = (t - 0.5) * 2.0;
            r = Math.round(245 * (1 - u) + 16 * u);
            g = Math.round(190 * (1 - u) + 185 * u);
            b = Math.round(30 * (1 - u) + 100 * u);
        }
        return `rgb(${r},${g},${b})`;
    }

    function drawEmptyHeatmap(canvasId, msg) {
        const cv = document.getElementById(canvasId);
        const ctx = cv.getContext('2d');
        ctx.clearRect(0, 0, cv.width, cv.height);
        ctx.fillStyle = '#2e3137';
        ctx.fillRect(0, 0, cv.width, cv.height);
        ctx.fillStyle = '#9aa0a6';
        ctx.font = '11px sans-serif';
        ctx.textAlign = 'center';
        ctx.fillText(msg || 'Score >= 2 observations', cv.width / 2, cv.height / 2);
    }

    function drawHeatmapGrid(canvasId, grid, xIdx, yIdx, obs) {
        const cv = document.getElementById(canvasId);
        const ctx = cv.getContext('2d');
        const W = cv.width, H = cv.height;
        ctx.clearRect(0, 0, W, H);
        if (!Array.isArray(grid) || grid.length === 0) {
            drawEmptyHeatmap(canvasId, 'Score >= 2 observations');
            return;
        }
        const res = grid.length;
        const cellW = W / res;
        const cellH = H / res;
        for (let r = 0; r < res; r++) {
            for (let c = 0; c < res; c++) {
                ctx.fillStyle = scoreToColor(grid[r][c]);
                ctx.fillRect(c * cellW, r * cellH, Math.ceil(cellW), Math.ceil(cellH));
            }
        }
        const pxSpec = state.params[xIdx];
        const pySpec = state.params[yIdx];
        const xSpan = Math.max(1e-9, pxSpec.max - pxSpec.min);
        const ySpan = Math.max(1e-9, pySpec.max - pySpec.min);
        for (const o of obs) {
            const ux = Math.max(0, Math.min(1, (o.x[xIdx] - pxSpec.min) / xSpan));
            const uy = Math.max(0, Math.min(1, (o.x[yIdx] - pySpec.min) / ySpan));
            ctx.beginPath();
            ctx.arc(ux * W, (1 - uy) * H, 3.5, 0, Math.PI * 2);
            ctx.fillStyle = '#111827';
            ctx.fill();
            ctx.lineWidth = 1.3;
            ctx.strokeStyle = '#ffffff';
            ctx.stroke();
        }
    }

    function refreshCppModelAndHeatmaps() {
        const obs = collectObservations();
        const totalSlots = hasContextParam() ? (state.samples.length * state.bridgeSpans.length) : state.samples.length;
        document.getElementById('kpi-scored').textContent = `${obs.length} / ${totalSlots}`;
        document.getElementById('btn-suggest-bo').disabled = obs.length < 2;
        document.getElementById('btn-reprint-batch').disabled = state.samples.length === 0;
        document.getElementById('btn-derive-tiers').disabled = obs.length < 4;

        let bestObs = null;
        for (const o of obs) {
            if (!bestObs || o.y > bestObs.y) bestObs = o;
        }
        if (bestObs) {
            document.getElementById('kpi-best').textContent = `${bestObs.y.toFixed(1)} / 10`;
            document.getElementById('btn-apply-best').disabled = false;
        } else {
            document.getElementById('kpi-best').textContent = '—';
            document.getElementById('btn-apply-best').disabled = true;
        }

        // Compute pairs for the 3 slice heatmaps
        const tuneIdx = [];
        state.params.forEach((p, idx) => { if (!p.isContext && p.type !== 'categorical') tuneIdx.push(idx); });
        const pairs = [];
        for (let a = 0; a < tuneIdx.length && pairs.length < 3; a++) {
            for (let b = a + 1; b < tuneIdx.length && pairs.length < 3; b++) {
                pairs.push([tuneIdx[a], tuneIdx[b]]);
            }
        }
        for (let k = 0; k < 3; k++) {
            if (k < pairs.length) {
                const [xi, yi] = pairs[k];
                document.getElementById(`ct-${k}`).textContent = `${state.params[xi].label} vs ${state.params[yi].label}`;
                document.getElementById(`ax-${k}`).textContent = `X: ${state.params[xi].key} • Y: ${state.params[yi].key}`;
            } else {
                document.getElementById(`ct-${k}`).textContent = '—';
                document.getElementById(`ax-${k}`).textContent = '';
                drawEmptyHeatmap(`cv-${k}`, 'N/A');
            }
        }

        if (obs.length < 2) {
            document.getElementById('kpi-noise').textContent = '—';
            document.getElementById('kpi-opt').textContent = '—';
            document.getElementById('ard-badge').textContent = 'Awaiting scores';
            document.getElementById('ard-ells').textContent = '';
            for (let k = 0; k < pairs.length; k++) drawEmptyHeatmap(`cv-${k}`, 'Score >= 2 obs');
            return;
        }

        const fixedContexts = hasContextParam() ? state.bridgeSpans.map(sp => [sp]) : [];
        callCpp('bo_fit_and_suggest', {
            params: state.params,
            observations: obs,
            batchSize: 0,
            fixedContexts: fixedContexts
        }, (res) => {
            state.lastFit = res;
            if (!res.fitted) return;
            document.getElementById('kpi-noise').textContent = Number(res.noiseStd).toFixed(3);

            if (res.predictedOptimum && res.predictedOptimum.x) {
                const parts = [];
                state.params.forEach((p, i) => {
                    if (!p.isContext && parts.length < 3)
                        parts.push(`${formatParamVal(p, res.predictedOptimum.x[i])}`);
                });
                document.getElementById('kpi-opt').textContent = `${parts.join(' • ')} (${res.predictedOptimum.mean.toFixed(1)})`;
            }

            if (Array.isArray(res.lengthscales)) {
                const ellText = state.params.map((p, i) => `${p.key.split('_').slice(-1)[0]}:${Number(res.lengthscales[i]).toFixed(2)}`).join('  ');
                document.getElementById('ard-ells').textContent = `ARD ℓ: ${ellText}`;
                // Most sensitive parameter has the smallest ARD lengthscale
                let minIdx = 0;
                for (let i = 1; i < res.lengthscales.length; i++) {
                    if (res.lengthscales[i] < res.lengthscales[minIdx]) minIdx = i;
                }
                document.getElementById('ard-badge').textContent = `Top driver: ${state.params[minIdx].label}`;
            }

            const anchor = (bestObs && bestObs.x) ? bestObs.x.slice() : state.params.map(p => 0.5 * (p.min + p.max));
            pairs.forEach(([xi, yi], k) => {
                callCpp('bo_predict_grid', {
                    params: state.params,
                    observations: obs,
                    xAxis: xi,
                    yAxis: yi,
                    anchor: anchor,
                    resolution: 22,
                    canvasId: `cv-${k}`
                }, (gRes) => {
                    drawHeatmapGrid(`cv-${k}`, gRes.grid, xi, yi, obs);
                });
            });
        });
    }

    function renderTableAndMap() {
        const thead = document.getElementById('samples-thead');
        const tbody = document.getElementById('samples-tbody');
        const mapEl = document.getElementById('plate-map');
        thead.innerHTML = '';
        tbody.innerHTML = '';
        mapEl.innerHTML = '';

        const tune = state.params.map((p, idx) => ({ p, idx })).filter(x => !x.p.isContext);
        const isContextual = hasContextParam();

        const hdrRow = document.createElement('tr');
        let hdrHtml = '<th>#</th><th>Batch</th>';
        for (const t of tune) hdrHtml += `<th>${t.p.label}</th>`;
        if (isContextual) {
            for (const sp of state.bridgeSpans) hdrHtml += `<th>${sp}mm</th>`;
        } else {
            hdrHtml += '<th>GP Pred</th><th>Score (1-10)</th>';
        }
        hdrRow.innerHTML = hdrHtml;
        thead.appendChild(hdrRow);

        const colCount = 2 + tune.length + (isContextual ? state.bridgeSpans.length : 2);
        if (state.samples.length === 0) {
            tbody.innerHTML = `<tr><td colspan="${colCount}" style="text-align:center;color:var(--muted);padding:18px;">Click <b>Generate Initial Batch on Plate</b> to begin.</td></tr>`;
            refreshCppModelAndHeatmaps();
            return;
        }

        const bestScore = state.samples.reduce((m, s) => (typeof s.score === 'number' && s.score > m ? s.score : m), -Infinity);

        for (const s of state.samples) {
            const tr = document.createElement('tr');
            if (!isContextual && typeof s.score === 'number' && s.score === bestScore) tr.className = 'best-row';
            let rowHtml = `<td><b>#${s.id}</b></td><td>B${s.batch} <span style="color:var(--muted);font-size:10px;">${s.source || ''}</span></td>`;
            for (const t of tune) rowHtml += `<td>${formatParamVal(t.p, s.x[t.idx])}</td>`;

            if (isContextual) {
                const map = s.spanScores || {};
                for (const sp of state.bridgeSpans) {
                    const v = map[String(sp)];
                    rowHtml += `<td><input type="number" class="score-input compact ctx-score" min="1" max="10" step="0.5" placeholder="-" value="${v != null ? v : ''}" data-id="${s.id}" data-span="${sp}" /></td>`;
                }
            } else {
                const gpText = s.predictedMean != null ? `${Number(s.predictedMean).toFixed(2)} ±${Number(s.predictedStd).toFixed(2)}` : '—';
                rowHtml += `<td style="color:var(--muted);">${gpText}</td>`;
                rowHtml += `<td><input type="number" class="score-input single-score" min="1" max="10" step="0.5" placeholder="1-10" value="${s.score != null ? s.score : ''}" data-id="${s.id}" /></td>`;
            }
            tr.innerHTML = rowHtml;
            tbody.appendChild(tr);

            const hasAnyScore = isContextual
                ? Object.values(s.spanScores || {}).some(v => typeof v === 'number' && isFinite(v))
                : (s.score != null);
            const cell = document.createElement('div');
            cell.className = 'tile-cell' + (hasAnyScore ? ' scored' : '');
            const summary = tune.slice(0, 3).map(t => formatParamVal(t.p, s.x[t.idx])).join(' / ');
            cell.innerHTML = `<div class="tid">#${s.id}</div><div>${summary}</div>`;
            mapEl.appendChild(cell);
        }

        tbody.querySelectorAll('input.single-score').forEach(inp => {
            inp.addEventListener('change', e => {
                const id = parseInt(e.target.dataset.id, 10);
                const sample = state.samples.find(x => x.id === id);
                if (!sample) return;
                const raw = e.target.value.trim();
                if (raw === '') sample.score = null;
                else {
                    const v = parseFloat(raw);
                    sample.score = isFinite(v) ? Math.max(1, Math.min(10, v)) : null;
                    if (sample.score != null) e.target.value = sample.score;
                }
                saveSession();
                renderTableAndMap();
            });
        });

        tbody.querySelectorAll('input.ctx-score').forEach(inp => {
            inp.addEventListener('change', e => {
                const id = parseInt(e.target.dataset.id, 10);
                const sp = String(e.target.dataset.span);
                const sample = state.samples.find(x => x.id === id);
                if (!sample) return;
                if (!sample.spanScores) sample.spanScores = {};
                const raw = e.target.value.trim();
                if (raw === '') delete sample.spanScores[sp];
                else {
                    const v = parseFloat(raw);
                    if (isFinite(v)) {
                        sample.spanScores[sp] = Math.max(1, Math.min(10, v));
                        e.target.value = sample.spanScores[sp];
                    }
                }
                saveSession();
                refreshCppModelAndHeatmaps();
            });
        });

        refreshCppModelAndHeatmaps();
    }

    function buildOverridesForPoint(x) {
        const overrides = [];
        state.params.forEach((p, idx) => {
            if (p.isContext) return;
            const num = x[idx];
            let str = '';
            if (p.type === 'categorical' && Array.isArray(p.categories) && p.categories.length > 0) {
                const ci = Math.max(0, Math.min(p.categories.length - 1, Math.round(num)));
                str = p.categories[ci];
            }
            overrides.push({ key: p.key, numValue: num, strValue: str });
        });
        return overrides;
    }

    function sendSpecimensToPlate(samples, clearPlate) {
        state.tileSize = Math.max(14, Math.min(50, parseFloat(document.getElementById('tile-size').value) || 24));
        state.tileHeight = Math.max(1.2, Math.min(6.0, parseFloat(document.getElementById('tile-height').value) || 2.0));
        state.bridgeWidth = Math.max(3, Math.min(20, parseFloat(document.getElementById('bridge-width-input').value) || 6));
        parseSpansInput();

        const specimens = samples.map(s => ({
            id: s.id,
            batch: s.batch || 1,
            label: `${state.templateId}_B${s.batch || 1}`,
            overrides: buildOverridesForPoint(s.x)
        }));

        sendToHost({
            command: 'bo_generate_plate',
            specimenType: state.specimenType,
            templateId: state.templateId,
            tileSize: state.tileSize,
            tileHeight: state.tileHeight,
            bridgeSpans: state.bridgeSpans,
            bridgeWidth: state.bridgeWidth,
            pillarHeight: state.pillarHeight,
            clearPlate: !!clearPlate,
            specimens: specimens
        });
    }

    function applyTemplate(templateId, resetSamples) {
        const tpl = getTemplates(state.nozzleDiameter)[templateId];
        if (!tpl) return;
        state.templateId = templateId;
        state.specimenType = tpl.specimenType;
        state.params = tpl.params.map(p => Object.assign({}, p));
        if (resetSamples) {
            state.samples = [];
            state.derivedTiers = null;
            document.getElementById('derived-tiers-summary').textContent = 'Score at least 2 multi-span coupons, then click Derive.';
            document.getElementById('btn-apply-tiers').disabled = true;
        }
        document.getElementById('template-select').value = templateId;
        document.getElementById('template-subtitle').textContent = tpl.subtitle;
        document.getElementById('doe-count').value = String(tpl.doeCount);
        updateSpecimenVisibility();
        renderParamList();
        if (templateId === 'custom') renderPickerResults('');
        renderTableAndMap();
    }

    // UI event wiring
    document.getElementById('template-select').addEventListener('change', e => {
        applyTemplate(e.target.value, true);
        saveSession();
    });

    document.getElementById('specimen-select').addEventListener('change', e => {
        state.specimenType = e.target.value;
        updateSpecimenVisibility();
        saveSession();
    });

    document.getElementById('param-search').addEventListener('input', e => {
        renderPickerResults(e.target.value);
    });

    document.getElementById('bridge-spans-input').addEventListener('change', () => {
        parseSpansInput();
        renderTableAndMap();
        saveSession();
    });

    document.getElementById('bo-exploration').addEventListener('input', e => {
        document.getElementById('bo-exp-label').textContent = parseFloat(e.target.value).toFixed(2);
    });

    document.getElementById('btn-gen-doe').addEventListener('click', () => {
        const nPts = Math.max(4, Math.min(32, parseInt(document.getElementById('doe-count').value, 10) || 13));
        parseSpansInput();
        callCpp('bo_init_doe', {
            params: state.params,
            nPoints: nPts,
            seed: 42
        }, (res) => {
            const pts = res.points || [];
            const dTune = tunableParams().length;
            const srcLabel = (dTune === 3 && pts.length === 13) ? 'BB' : (dTune === 2 && pts.length === 9 ? 'CCD' : 'DoE');
            state.samples = pts.map((x, idx) => ({
                id: idx + 1,
                batch: 1,
                source: srcLabel,
                x: x,
                score: null,
                spanScores: {}
            }));
            saveSession();
            renderTableAndMap();
            sendSpecimensToPlate(state.samples, true);
        });
    });

    document.getElementById('btn-suggest-bo').addEventListener('click', () => {
        const obs = collectObservations();
        if (obs.length < 2) {
            setStatus('Score at least 2 observations before requesting a Bayesian batch.');
            return;
        }
        const batchSize = parseInt(document.getElementById('bo-batch-size').value, 10) || 4;
        const exploration = parseFloat(document.getElementById('bo-exploration').value);
        const acquisition = document.getElementById('bo-acq').value || 'ei';
        const fixedContexts = hasContextParam() ? state.bridgeSpans.map(sp => [sp]) : [];

        callCpp('bo_fit_and_suggest', {
            params: state.params,
            observations: obs,
            batchSize: batchSize,
            acquisition: acquisition,
            exploration: exploration,
            fixedContexts: fixedContexts,
            seed: 100 + state.samples.length * 13
        }, (res) => {
            const suggs = res.suggestions || [];
            if (suggs.length === 0) return;
            const nextBatch = state.samples.reduce((m, s) => Math.max(m, s.batch || 1), 1) + 1;
            let nextId = state.samples.reduce((m, s) => Math.max(m, s.id || 0), 0) + 1;
            const added = suggs.map(s => ({
                id: nextId++,
                batch: nextBatch,
                source: 'BO',
                x: s.x,
                predictedMean: s.mean,
                predictedStd: s.std,
                score: null,
                spanScores: {}
            }));
            state.samples = state.samples.concat(added);
            saveSession();
            renderTableAndMap();
            sendSpecimensToPlate(added, true);
        });
    });

    document.getElementById('btn-derive-tiers').addEventListener('click', () => {
        const obs = collectObservations();
        callCpp('bo_derive_bridge_tiers', {
            params: state.params,
            observations: obs,
            shortSpan: 4.0,
            mediumSpan: 12.0,
            longSpan: 35.0
        }, (res) => {
            state.derivedTiers = res;
            const fmt = (t) => {
                const v = t.values || {};
                return `Speed ${v.bridge_speed ?? '—'} mm/s, Flow ${v.bridge_flow != null ? Number(v.bridge_flow).toFixed(2) : '—'}, Dens ${v.bridge_density ?? '—'}%, Fan ${v.bridge_fan_speed ?? '—'}% (pred ${Number(t.mean).toFixed(1)})`;
            };
            document.getElementById('derived-tiers-summary').innerHTML =
                `<b>Short (4 mm):</b> ${fmt(res.shortTier)}<br>` +
                `<b>Medium (12 mm):</b> ${fmt(res.mediumTier)}<br>` +
                `<b>Long (35 mm):</b> ${fmt(res.longTier)}`;
            document.getElementById('btn-apply-tiers').disabled = false;
            setStatus('Derived optimal Short / Medium / Long bridge profiles from Contextual GP.');
        });
    });

    document.getElementById('btn-apply-tiers').addEventListener('click', () => {
        if (!state.derivedTiers) return;
        sendToHost({
            command: 'bo_apply_bridge_tiers',
            shortMaxLen: 5.0,
            mediumMaxLen: 20.0,
            shortValues: state.derivedTiers.shortTier.values,
            mediumValues: state.derivedTiers.mediumTier.values,
            longValues: state.derivedTiers.longTier.values
        });
    });

    document.getElementById('btn-reprint-batch').addEventListener('click', () => {
        if (state.samples.length === 0) return;
        const maxBatch = state.samples.reduce((m, s) => Math.max(m, s.batch || 1), 1);
        const latest = state.samples.filter(s => (s.batch || 1) === maxBatch);
        sendSpecimensToPlate(latest, true);
    });

    document.getElementById('btn-apply-best').addEventListener('click', () => {
        const obs = collectObservations();
        if (obs.length === 0) return;
        const best = obs.slice().sort((a, b) => b.y - a.y)[0];
        sendToHost({
            command: 'bo_apply_winner',
            overrides: buildOverridesForPoint(best.x),
            score: best.y
        });
    });

    document.getElementById('btn-reset').addEventListener('click', () => {
        state.samples = [];
        state.derivedTiers = null;
        document.getElementById('derived-tiers-summary').textContent = 'Score at least 2 multi-span coupons, then click Derive.';
        document.getElementById('btn-apply-tiers').disabled = true;
        renderTableAndMap();
        saveSession();
        setStatus('Session cleared.');
    });

    document.getElementById('btn-export-json').addEventListener('click', () => {
        const blob = new Blob([JSON.stringify(state, null, 2)], { type: 'application/json' });
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = 'bayesian_optimizer_session.json';
        a.click();
    });

    window.HandleTopSurface = function (raw) {
        let msg = raw;
        if (typeof raw === 'string') {
            try { msg = JSON.parse(raw); } catch (e) { return; }
        }
        if (!msg) return;

        if (msg.cmd === 'init') {
            if (msg.darkMode === false) document.body.classList.add('light');
            else document.body.classList.remove('light');

            state.nozzleDiameter = msg.nozzleDiameter || 0.4;
            state.hasPlateModels = !!msg.hasPlateModels;
            state.tunableKeys = Array.isArray(msg.tunableKeys) ? msg.tunableKeys : [];
            document.getElementById('nozzle-badge').textContent = `${state.nozzleDiameter.toFixed(2)} mm nozzle`;

            if (msg.session && msg.session.version === 2 && Array.isArray(msg.session.params) && msg.session.params.length > 0) {
                state.templateId = msg.session.templateId || 'top_surface';
                state.specimenType = msg.session.specimenType || 'flat_tile';
                state.tileSize = msg.session.tileSize || 24;
                state.tileHeight = msg.session.tileHeight || 2.0;
                state.bridgeSpans = Array.isArray(msg.session.bridgeSpans) ? msg.session.bridgeSpans : [5, 15, 30, 50];
                state.bridgeWidth = msg.session.bridgeWidth || 6;
                state.params = msg.session.params;
                state.samples = Array.isArray(msg.session.samples) ? msg.session.samples : [];
                document.getElementById('template-select').value = state.templateId;
                document.getElementById('tile-size').value = state.tileSize;
                document.getElementById('tile-height').value = state.tileHeight;
                document.getElementById('bridge-spans-input').value = state.bridgeSpans.join(', ');
                document.getElementById('bridge-width-input').value = state.bridgeWidth;
                updateSpecimenVisibility();
                renderParamList();
                if (state.templateId === 'custom') renderPickerResults('');
                renderTableAndMap();
                if (state.samples.length > 0)
                    setStatus(`Restored saved session (${state.samples.length} specimens).`);
            } else if (msg.session && msg.session.bounds) {
                migrateLegacySession(msg.session);
                document.getElementById('template-select').value = state.templateId;
                document.getElementById('tile-size').value = state.tileSize;
                document.getElementById('tile-height').value = state.tileHeight;
                updateSpecimenVisibility();
                renderParamList();
                renderTableAndMap();
                setStatus(`Migrated legacy Top Surface session (${state.samples.length} tiles).`);
            } else {
                applyTemplate('top_surface', true);
            }
            return;
        }

        if (msg.cmd === 'notify') {
            setStatus(msg.message || '');
            return;
        }

        if (msg.requestId && pendingRequests.has(msg.requestId)) {
            const cb = pendingRequests.get(msg.requestId);
            pendingRequests.delete(msg.requestId);
            cb(msg);
        }
    };

    sendToHost({ command: 'ready' });
})();
