(function () {
    'use strict';

    const M = window.TopSurfaceMath;

    const state = {
        nozzleDiameter: 0.4,
        bounds: {
            lineWidth: [0.28, 0.44],
            flowRatio: [0.86, 1.06],
            speed: [30, 150]
        },
        tileSize: 24,
        tileHeight: 2.0,
        samples: [],
        rsm: null,
        gp: null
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

    function setStatus(text) {
        document.getElementById('status-msg').textContent = text;
    }

    function readBoundsFromUI() {
        const lwMin = parseFloat(document.getElementById('lw-min').value);
        const lwMax = parseFloat(document.getElementById('lw-max').value);
        const flMin = parseFloat(document.getElementById('fl-min').value);
        const flMax = parseFloat(document.getElementById('fl-max').value);
        const spMin = parseFloat(document.getElementById('sp-min').value);
        const spMax = parseFloat(document.getElementById('sp-max').value);

        state.bounds = {
            lineWidth: [Math.min(lwMin, lwMax), Math.max(lwMin, lwMax)],
            flowRatio: [Math.min(flMin, flMax), Math.max(flMin, flMax)],
            speed: [Math.min(spMin, spMax), Math.max(spMin, spMax)]
        };
        state.tileSize = Math.max(14, Math.min(50, parseFloat(document.getElementById('tile-size').value) || 24));
        state.tileHeight = Math.max(1.2, Math.min(5.0, parseFloat(document.getElementById('tile-height').value) || 2.0));
    }

    function writeBoundsToUI() {
        document.getElementById('lw-min').value = state.bounds.lineWidth[0];
        document.getElementById('lw-max').value = state.bounds.lineWidth[1];
        document.getElementById('fl-min').value = state.bounds.flowRatio[0];
        document.getElementById('fl-max').value = state.bounds.flowRatio[1];
        document.getElementById('sp-min').value = state.bounds.speed[0];
        document.getElementById('sp-max').value = state.bounds.speed[1];
        document.getElementById('tile-size').value = state.tileSize;
        document.getElementById('tile-height').value = state.tileHeight;
    }

    function saveSession() {
        sendToHost({
            command: 'save_session',
            session: {
                nozzleDiameter: state.nozzleDiameter,
                bounds: state.bounds,
                tileSize: state.tileSize,
                tileHeight: state.tileHeight,
                samples: state.samples
            }
        });
    }

    function scoreToColor(val) {
        // 1..10 mapped cleanly: deep red -> amber -> emerald green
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

    function drawHeatmap(canvasId, model, xAxis, yAxis, fixedCoded, scoredCoded) {
        const cv = document.getElementById(canvasId);
        const ctx = cv.getContext('2d');
        const W = cv.width, H = cv.height;
        ctx.clearRect(0, 0, W, H);

        if (!model) {
            ctx.fillStyle = '#2e3137';
            ctx.fillRect(0, 0, W, H);
            ctx.fillStyle = '#9aa0a6';
            ctx.font = '11px sans-serif';
            ctx.textAlign = 'center';
            ctx.fillText('Score >= 4 tiles', W / 2, H / 2);
            return;
        }

        const res = 26;
        const { grid } = M.sampleContourGrid(model, state.bounds, xAxis, yAxis, fixedCoded, res);
        const cellW = W / res;
        const cellH = H / res;
        for (let r = 0; r < res; r++) {
            for (let c = 0; c < res; c++) {
                ctx.fillStyle = scoreToColor(grid[r][c]);
                ctx.fillRect(c * cellW, r * cellH, Math.ceil(cellW), Math.ceil(cellH));
            }
        }

        // Overlay scored points
        for (const p of scoredCoded) {
            const px = ((p.coded[xAxis] + 1) * 0.5) * W;
            const py = ((1 - p.coded[yAxis]) * 0.5) * H;
            ctx.beginPath();
            ctx.arc(px, py, 3.8, 0, Math.PI * 2);
            ctx.fillStyle = '#111827';
            ctx.fill();
            ctx.lineWidth = 1.4;
            ctx.strokeStyle = '#ffffff';
            ctx.stroke();
        }
    }

    function recomputeModels() {
        const scored = state.samples.filter(s => typeof s.score === 'number' && isFinite(s.score));
        state.rsm = scored.length >= 4 ? M.fitQuadraticRSM(state.samples, state.bounds) : null;
        state.gp  = scored.length >= 2 ? M.fitGaussianProcess(state.samples, state.bounds) : null;

        document.getElementById('kpi-scored').textContent = `${scored.length} / ${state.samples.length}`;
        document.getElementById('btn-suggest-bo').disabled = scored.length < 3;
        document.getElementById('btn-reprint-batch').disabled = state.samples.length === 0;

        let bestSample = null;
        for (const s of scored) {
            if (!bestSample || s.score > bestSample.score) bestSample = s;
        }

        if (bestSample) {
            document.getElementById('kpi-best').textContent = `${bestSample.score.toFixed(1)} / 10 (#${bestSample.id})`;
            document.getElementById('btn-apply-best').disabled = false;
        } else {
            document.getElementById('kpi-best').textContent = '—';
            document.getElementById('btn-apply-best').disabled = true;
        }

        if (state.rsm) {
            document.getElementById('kpi-r2').textContent = state.rsm.r2.toFixed(3);
            const opt = state.rsm.optimum;
            document.getElementById('kpi-opt').textContent = `W ${opt.lineWidth} • F ${opt.flowRatio} • S ${opt.speed}`;
            const wf = Math.abs(state.rsm.effects.widthFlowInteraction);
            const ws = Math.abs(state.rsm.effects.widthSpeedInteraction);
            const fs = Math.abs(state.rsm.effects.flowSpeedInteraction);
            let strong = 'Weak interactions';
            const topInt = Math.max(wf, ws, fs);
            if (topInt > 0.25) {
                if (topInt === wf) strong = 'Strong Width × Flow interaction';
                else if (topInt === ws) strong = 'Strong Width × Speed interaction';
                else strong = 'Strong Flow × Speed interaction';
            }
            document.getElementById('interaction-badge').textContent = strong;
        } else {
            document.getElementById('kpi-r2').textContent = '—';
            document.getElementById('kpi-opt').textContent = '—';
            document.getElementById('interaction-badge').textContent = scored.length > 0 ? 'Score >= 4 for RSM' : 'Awaiting scores';
        }

        const useModel = (document.getElementById('heatmap-model').value === 'rsm' && state.rsm) ? state.rsm : (state.gp || state.rsm);
        const anchorCoded = bestSample ? M.encodePoint(bestSample, state.bounds) : [0, 0, 0];
        const scoredCoded = scored.map(s => ({ coded: M.encodePoint(s, state.bounds), score: s.score }));

        drawHeatmap('cv-wf', useModel, 0, 1, anchorCoded[2], scoredCoded);
        drawHeatmap('cv-ws', useModel, 0, 2, anchorCoded[1], scoredCoded);
        drawHeatmap('cv-fs', useModel, 1, 2, anchorCoded[0], scoredCoded);
    }

    function renderTableAndMap() {
        const tbody = document.getElementById('samples-tbody');
        const mapEl = document.getElementById('plate-map');
        tbody.innerHTML = '';
        mapEl.innerHTML = '';

        if (state.samples.length === 0) {
            tbody.innerHTML = '<tr><td colspan="7" style="text-align:center;color:var(--muted);padding:18px;">Click <b>Generate 13 Box-Behnken Tiles on Plate</b> to begin.</td></tr>';
            recomputeModels();
            return;
        }

        const bestScore = state.samples.reduce((m, s) => (typeof s.score === 'number' && s.score > m ? s.score : m), -Infinity);

        for (const s of state.samples) {
            const tr = document.createElement('tr');
            if (typeof s.score === 'number' && s.score === bestScore) tr.className = 'best-row';
            const gpText = s.predictedMean != null ? `${s.predictedMean} ±${s.predictedStd}` : '—';
            tr.innerHTML = `
                <td><b>#${s.id}</b></td>
                <td>B${s.batch} <span style="color:var(--muted);font-size:10px;">${s.source}</span></td>
                <td>${s.lineWidth.toFixed(3)}</td>
                <td>${s.flowRatio.toFixed(3)}</td>
                <td>${s.speed.toFixed(0)}</td>
                <td style="color:var(--muted);">${gpText}</td>
                <td><input type="number" class="score-input" min="1" max="10" step="0.5" placeholder="1-10" value="${s.score != null ? s.score : ''}" data-id="${s.id}" /></td>
            `;
            tbody.appendChild(tr);

            const cell = document.createElement('div');
            cell.className = 'tile-cell' + (s.score != null ? ' scored' : '');
            cell.innerHTML = `<div class="tid">#${s.id}</div><div>${s.lineWidth.toFixed(2)} / ${s.flowRatio.toFixed(2)}</div><div>${s.speed.toFixed(0)} mm/s</div>`;
            mapEl.appendChild(cell);
        }

        tbody.querySelectorAll('input.score-input').forEach(inp => {
            inp.addEventListener('change', (e) => {
                const id = parseInt(e.target.dataset.id, 10);
                const raw = e.target.value.trim();
                const sample = state.samples.find(x => x.id === id);
                if (!sample) return;
                if (raw === '') {
                    sample.score = null;
                } else {
                    const v = parseFloat(raw);
                    sample.score = isFinite(v) ? Math.max(1, Math.min(10, v)) : null;
                    if (sample.score != null) e.target.value = sample.score;
                }
                recomputeModels();
                renderTableAndMap();
                saveSession();
            });
        });

        recomputeModels();
    }

    function sendTilesToPlate(tiles, clearPlate) {
        readBoundsFromUI();
        sendToHost({
            command: 'generate_plate',
            clearPlate: !!clearPlate,
            tileSize: state.tileSize,
            tileHeight: state.tileHeight,
            tiles: tiles
        });
        setStatus(`Placed ${tiles.length} labeled calibration tiles onto the build plate. Slice, print, and score each tile 1–10.`);
    }

    // Event wiring
    document.getElementById('btn-gen-bb').addEventListener('click', () => {
        readBoundsFromUI();
        state.samples = M.generateBoxBehnken13(state.bounds);
        renderTableAndMap();
        saveSession();
        sendTilesToPlate(state.samples, true);
    });

    document.getElementById('btn-suggest-bo').addEventListener('click', () => {
        readBoundsFromUI();
        const batchSize = parseInt(document.getElementById('bo-batch-size').value, 10) || 4;
        const exploration = parseFloat(document.getElementById('bo-exploration').value);
        const nextTiles = M.suggestNextBayesianBatch(state.samples, state.bounds, { batchSize, exploration });
        if (nextTiles.length === 0) {
            setStatus('Need at least 3 scored tiles before Bayesian Optimization can suggest the next batch.');
            return;
        }
        state.samples = state.samples.concat(nextTiles);
        renderTableAndMap();
        saveSession();
        sendTilesToPlate(nextTiles, true);
    });

    document.getElementById('btn-reprint-batch').addEventListener('click', () => {
        if (state.samples.length === 0) return;
        const maxBatch = state.samples.reduce((m, s) => Math.max(m, s.batch || 1), 1);
        const latest = state.samples.filter(s => (s.batch || 1) === maxBatch);
        sendTilesToPlate(latest, true);
    });

    document.getElementById('btn-apply-best').addEventListener('click', () => {
        const scored = state.samples.filter(s => typeof s.score === 'number' && isFinite(s.score));
        if (scored.length === 0) return;
        const best = scored.slice().sort((a, b) => b.score - a.score)[0];
        sendToHost({
            command: 'apply_settings',
            lineWidth: best.lineWidth,
            flowRatio: best.flowRatio,
            speed: best.speed,
            score: best.score,
            sampleId: best.id
        });
        setStatus(`Applied Tile #${best.id} (Width=${best.lineWidth}mm, Flow=${best.flowRatio}, Speed=${best.speed}mm/s) to active Process preset!`);
    });

    document.getElementById('btn-reset').addEventListener('click', () => {
        state.samples = [];
        renderTableAndMap();
        saveSession();
        setStatus('Session cleared.');
    });

    document.getElementById('btn-export-json').addEventListener('click', () => {
        const blob = new Blob([JSON.stringify(state, null, 2)], { type: 'application/json' });
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = 'top_surface_optimizer_session.json';
        a.click();
    });

    document.getElementById('bo-exploration').addEventListener('input', (e) => {
        document.getElementById('bo-exp-label').textContent = parseFloat(e.target.value).toFixed(2);
    });

    document.getElementById('heatmap-model').addEventListener('change', () => recomputeModels());

    // Host -> JS initialization hook
    window.TopSurfaceApp = {
        init: function (payload) {
            if (!payload) return;
            if (payload.darkMode === false) document.body.classList.add('light');
            else document.body.classList.remove('light');

            const nozzle = payload.nozzleDiameter || 0.4;
            state.nozzleDiameter = nozzle;
            document.getElementById('nozzle-badge').textContent = `${nozzle.toFixed(2)} mm nozzle`;

            if (payload.session && payload.session.bounds) {
                state.bounds = payload.session.bounds;
                state.tileSize = payload.session.tileSize || 24;
                state.tileHeight = payload.session.tileHeight || 2.0;
                state.samples = Array.isArray(payload.session.samples) ? payload.session.samples : [];
            } else {
                // Sensible nozzle-scaled defaults matching the video's design space
                state.bounds = {
                    lineWidth: [M.roundTo(nozzle * 0.70, 2), M.roundTo(nozzle * 1.15, 2)],
                    flowRatio: [0.86, 1.06],
                    speed: [30, 150]
                };
            }
            writeBoundsToUI();
            renderTableAndMap();
            if (state.samples.length > 0) {
                setStatus(`Restored saved session (${state.samples.length} samples).`);
            }
        },
        notify: function (msg) {
            setStatus(msg);
        }
    };

    // Host -> JS handler invoked by WebViewHostDialog::call_web_handler(..., "HandleTopSurface")
    window.HandleTopSurface = function (raw) {
        let msg = raw;
        if (typeof raw === 'string') {
            try { msg = JSON.parse(raw); } catch (e) { return; }
        }
        if (!msg) return;
        if (msg.cmd === 'init') {
            window.TopSurfaceApp.init(msg);
        } else if (msg.cmd === 'notify') {
            window.TopSurfaceApp.notify(msg.message || '');
        }
    };

    // Signal readiness to C++ host
    sendToHost({ command: 'ready' });
})();
