(function () {
    'use strict';

    let nextReqId = 1;
    const pendingRequests = new Map();
    const history = window.StudioHistory ? window.StudioHistory.createHistory(60) : null;

    const state = {
        nozzleDiameter: 0.4,
        hasPlateModels: false,
        tunableKeys: [],
        activeContext: {
            filamentName: '',
            filamentIsUser: false,
            processName: '',
            layerHeight: 0.2,
            nozzleDiameter: 0.4,
            valueSets: []
        },
        loadedSetId: null,
        loadedSetMeta: null, // { name, filamentName, processName, layerHeight, nozzleDiameter }
        templateId: 'top_surface',
        specimenType: 'flat_tile',
        tileSize: 24,
        tileHeight: 2.0,
        bridgeSpans: [5, 15, 30, 50],
        excludedSpans: [],
        autoFinalizeEnabled: true,
        finalizeThreshold: 9.0,
        spanManualOverride: {},
        bridgeWidth: 6,
        pillarHeight: 6,
        params: [],          // [{ key, label, type, min, max, step, categories, isContext }]
        samples: [],         // [{ id, batch, source, x: [...], score: num|null, spanScores: { "5": num, ... }, predictedMean, predictedStd }]
        lastFit: null,
        derivedTiers: null,
        vizMode: '3d',       // '3d' | '2d'
        cube: {
            yaw: -1.08,
            pitch: 0.42,
            zoom: 1.0,
            xIdx: 0,
            yIdx: 1,
            zIdx: 2,
            spanFilter: 'avg',
            showWalls: true,
            showDrops: true,
            showLabels: true,
            showProposed: true,
            grids: { xy: null, xz: null, yz: null },
            hitTargets: [],
            hoveredKey: null,
            dragging: false,
            lastMouseX: 0,
            lastMouseY: 0
        }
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

    function captureSessionSnapshot() {
        const nameEl = document.getElementById('valueset-name');
        return {
            templateId: state.templateId,
            specimenType: state.specimenType,
            tileSize: state.tileSize,
            tileHeight: state.tileHeight,
            bridgeSpans: state.bridgeSpans.slice(),
            excludedSpans: state.excludedSpans.slice(),
            autoFinalizeEnabled: !!state.autoFinalizeEnabled,
            finalizeThreshold: Number(state.finalizeThreshold || 9.0),
            spanManualOverride: Object.assign({}, state.spanManualOverride),
            bridgeWidth: state.bridgeWidth,
            loadedSetId: state.loadedSetId,
            loadedSetMeta: state.loadedSetMeta ? Object.assign({}, state.loadedSetMeta) : null,
            valueSetName: nameEl ? nameEl.value : '',
            params: state.params.map(p => Object.assign({}, p, {
                categories: Array.isArray(p.categories) ? p.categories.slice() : []
            })),
            samples: state.samples.map(s => Object.assign({}, s, {
                x: Array.isArray(s.x) ? s.x.slice() : [],
                spanScores: s.spanScores ? Object.assign({}, s.spanScores) : {},
                spans: Array.isArray(s.spans) ? s.spans.slice() : undefined
            })),
            derivedTiers: state.derivedTiers || null
        };
    }

    function restoreSessionSnapshot(snap) {
        if (!snap) return;
        state.templateId = snap.templateId || 'top_surface';
        state.specimenType = snap.specimenType || 'flat_tile';
        state.tileSize = snap.tileSize || 24;
        state.tileHeight = snap.tileHeight || 2.0;
        state.bridgeSpans = Array.isArray(snap.bridgeSpans) ? snap.bridgeSpans.slice() : [5, 15, 30, 50];
        state.excludedSpans = Array.isArray(snap.excludedSpans) ? snap.excludedSpans.slice() : [];
        state.autoFinalizeEnabled = snap.autoFinalizeEnabled !== undefined ? !!snap.autoFinalizeEnabled : true;
        state.finalizeThreshold = typeof snap.finalizeThreshold === 'number' && isFinite(snap.finalizeThreshold) ? snap.finalizeThreshold : 9.0;
        state.spanManualOverride = snap.spanManualOverride ? Object.assign({}, snap.spanManualOverride) : {};
        state.bridgeWidth = snap.bridgeWidth || 6;
        state.loadedSetId = snap.loadedSetId || null;
        state.loadedSetMeta = snap.loadedSetMeta ? Object.assign({}, snap.loadedSetMeta) : null;
        state.params = Array.isArray(snap.params) ? snap.params.map(p => Object.assign({}, p)) : [];
        state.samples = Array.isArray(snap.samples) ? snap.samples.map(s => Object.assign({}, s, {
            x: Array.isArray(s.x) ? s.x.slice() : [],
            spanScores: s.spanScores ? Object.assign({}, s.spanScores) : {},
            spans: Array.isArray(s.spans) ? s.spans.slice() : undefined
        })) : [];
        state.derivedTiers = snap.derivedTiers || null;

        const tplEl = document.getElementById('template-select');
        if (tplEl) tplEl.value = state.templateId;
        const tpl = getTemplates(state.nozzleDiameter)[state.templateId];
        if (tpl) {
            const subEl = document.getElementById('template-subtitle');
            if (subEl) subEl.textContent = tpl.subtitle;
        }
        const tsEl = document.getElementById('tile-size');
        if (tsEl) tsEl.value = state.tileSize;
        const thEl = document.getElementById('tile-height');
        if (thEl) thEl.value = state.tileHeight;
        const bsEl = document.getElementById('bridge-spans-input');
        if (bsEl) bsEl.value = state.bridgeSpans.join(', ');
        const bwEl = document.getElementById('bridge-width-input');
        if (bwEl) bwEl.value = state.bridgeWidth;
        const nameEl = document.getElementById('valueset-name');
        if (nameEl && typeof snap.valueSetName === 'string') nameEl.value = snap.valueSetName;

        const applyTiersBtn = document.getElementById('btn-apply-tiers');
        if (applyTiersBtn) applyTiersBtn.disabled = !state.derivedTiers;
        if (!state.derivedTiers) {
            const sumEl = document.getElementById('derived-tiers-summary');
            if (sumEl) sumEl.textContent = 'Score at least 2 multi-span coupons, then click Derive.';
        }

        updateSpecimenVisibility();
        renderParamList();
        if (state.templateId === 'custom') renderPickerResults('');
        renderTableAndMap();
        renderActiveContextAndValueSets();
        saveSession();
    }

    function updateHistoryButtons() {
        const uBtn = document.getElementById('btn-undo');
        const rBtn = document.getElementById('btn-redo');
        if (!history) return;
        if (uBtn) {
            uBtn.disabled = !history.canUndo();
            uBtn.title = history.canUndo()
                ? `Undo: ${history.peekUndoLabel()} (Ctrl+Z)`
                : 'Undo (Ctrl+Z)';
        }
        if (rBtn) {
            rBtn.disabled = !history.canRedo();
            rBtn.title = history.canRedo()
                ? `Redo: ${history.peekRedoLabel()} (Ctrl+Y)`
                : 'Redo (Ctrl+Y)';
        }
    }

    function recordUndo(label, meta) {
        if (!history) return;
        history.push(label, captureSessionSnapshot(), meta || null);
        updateHistoryButtons();
    }

    function performUndo() {
        if (!history || !history.canUndo()) return;
        const entry = history.undo(captureSessionSnapshot());
        if (!entry || !entry.payload) return;
        restoreSessionSnapshot(entry.payload);
        if (entry.meta && entry.meta.deletedValueSet) {
            sendToHost({ command: 'save_value_set', valueSet: entry.meta.deletedValueSet });
        }
        updateHistoryButtons();
        setStatus(`Undid: ${entry.label}`);
    }

    function performRedo() {
        if (!history || !history.canRedo()) return;
        const entry = history.redo(captureSessionSnapshot());
        if (!entry || !entry.payload) return;
        restoreSessionSnapshot(entry.payload);
        if (entry.meta && entry.meta.deletedValueSet) {
            sendToHost({ command: 'delete_value_set', id: entry.meta.deletedValueSet.id });
        }
        updateHistoryButtons();
        setStatus(`Redid: ${entry.label}`);
    }

    function roundTo(val, digits) {
        const f = Math.pow(10, digits);
        return Math.round(val * f) / f;
    }

    function getTemplates(nozzle) {
        return {
            top_surface: {
                subtitle: 'Optimize Top Surface Line Width, Flow Ratio, and Speed via 13-point Box-Behnken + ARD LogEI GP',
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
            seams: {
                subtitle: 'Optimize Seam Gap, Scarf Joint Length, Steps, and Outer Wall Speed (Clone Selected Model or Flat Tile)',
                specimenType: 'clone_selected',
                doeCount: 8,
                params: [
                    { key: 'seam_gap',              label: 'Seam gap (%)',            type: 'integer', min: 0,  max: 20,  step: 1,  isContext: false },
                    { key: 'seam_slope_min_length', label: 'Scarf min length (mm)',   type: 'integer', min: 5,  max: 25,  step: 1,  isContext: false },
                    { key: 'seam_slope_steps',      label: 'Scarf steps',             type: 'integer', min: 5,  max: 20,  step: 1,  isContext: false },
                    { key: 'outer_wall_speed',      label: 'Outer wall speed (mm/s)', type: 'integer', min: 40, max: 180, step: 10, isContext: false }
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

    function isSpanExcluded(sp) {
        const n = Number(sp);
        return Array.isArray(state.excludedSpans) && state.excludedSpans.some(v => Number(v) === n);
    }

    function activeBridgeSpans() {
        const math = window.TopSurfaceMath;
        if (math && typeof math.getActiveBridgeSpans === 'function')
            return math.getActiveBridgeSpans(state.bridgeSpans, state.excludedSpans);
        return state.bridgeSpans.filter(sp => !isSpanExcluded(sp));
    }

    function spanBestScores() {
        const math = window.TopSurfaceMath;
        if (math && typeof math.computeBridgeSpanBestScores === 'function')
            return math.computeBridgeSpanBestScores(state.samples, state.bridgeSpans);
        const best = {};
        for (const sp of state.bridgeSpans) best[String(sp)] = null;
        for (const s of state.samples) {
            const map = s.spanScores || {};
            for (const sp of state.bridgeSpans) {
                const v = map[String(sp)];
                if (typeof v === 'number' && isFinite(v)) {
                    if (best[String(sp)] === null || v > best[String(sp)]) best[String(sp)] = v;
                }
            }
        }
        return best;
    }

    function updateContextSpansLabel() {
        const lbl = document.getElementById('context-spans-label');
        if (!lbl) return;
        const active = activeBridgeSpans();
        const excluded = state.bridgeSpans.filter(sp => isSpanExcluded(sp));
        if (excluded.length === 0) {
            lbl.textContent = '{' + state.bridgeSpans.join(', ') + '} mm';
        } else if (active.length === 0) {
            lbl.textContent = 'All finalized ({' + state.bridgeSpans.join(', ') + '} mm)';
        } else {
            lbl.textContent = '{' + active.join(', ') + '} mm (' + excluded.length + ' finalized: ' + excluded.join(', ') + ')';
        }
    }

    function renderBridgeSpanControls() {
        const wrap = document.getElementById('bridge-span-controls');
        const box = document.getElementById('bridge-span-checkboxes');
        const autoEl = document.getElementById('bridge-auto-finalize');
        const thrEl = document.getElementById('bridge-finalize-threshold');
        if (!wrap || !box) return;

        const show = (state.specimenType === 'multi_span_bridge') || hasContextParam();
        wrap.style.display = show ? 'flex' : 'none';
        if (autoEl) autoEl.checked = !!state.autoFinalizeEnabled;
        if (thrEl && document.activeElement !== thrEl) thrEl.value = Number(state.finalizeThreshold || 9.0).toFixed(1);
        updateContextSpansLabel();
        if (!show) return;

        const best = spanBestScores();
        const thr = Number(state.finalizeThreshold || 9.0);
        box.innerHTML = '';

        for (const sp of state.bridgeSpans) {
            const excluded = isSpanExcluded(sp);
            const b = best[String(sp)];
            const met = (b !== null && b >= thr);
            const lbl = document.createElement('label');
            lbl.className = 'span-chip ' + (excluded ? 'is-excluded' : (met ? 'is-met' : 'is-active'));
            lbl.title = excluded
                ? `${sp} mm is finalized/excluded from future coupons & BO acquisition (historical scores kept for GP & tier derivation). Click to re-enable.`
                : `${sp} mm is active for future coupons & BO acquisition${met ? ` (best ${b.toFixed(1)} ≥ ${thr.toFixed(1)} threshold)` : ''}. Uncheck to finalize/exclude.`;

            const cb = document.createElement('input');
            cb.type = 'checkbox';
            cb.checked = !excluded;
            cb.dataset.span = String(sp);
            cb.addEventListener('change', () => {
                recordUndo(cb.checked ? `Enable ${sp} mm span` : `Finalize ${sp} mm span`);
                const key = String(sp);
                if (cb.checked) {
                    state.excludedSpans = state.excludedSpans.filter(v => Number(v) !== Number(sp));
                    if (b !== null && b >= thr)
                        state.spanManualOverride[key] = true;
                    setStatus(`Re-enabled ${sp} mm span for future batches & BO acquisition.`);
                } else {
                    if (!isSpanExcluded(sp))
                        state.excludedSpans = state.bridgeSpans.filter(v => isSpanExcluded(v) || Number(v) === Number(sp));
                    delete state.spanManualOverride[key];
                    const rem = activeBridgeSpans();
                    setStatus(rem.length > 0
                        ? `Finalized/excluded ${sp} mm span. Active spans: ${rem.join(', ')} mm.`
                        : `Finalized/excluded ${sp} mm — all spans finalized! Click Derive Optimal Tiers or re-enable a span.`);
                }
                saveSession();
                renderBridgeSpanControls();
                renderTableAndMap();
            });

            const txt = document.createElement('span');
            txt.textContent = `${sp} mm`;

            const scoreBadge = document.createElement('span');
            scoreBadge.className = 'span-chip-score';
            if (excluded) {
                scoreBadge.textContent = b !== null ? `${b.toFixed(1)} ✓` : '✓';
            } else if (b !== null) {
                scoreBadge.textContent = b.toFixed(1);
            } else {
                scoreBadge.textContent = '—';
            }

            lbl.appendChild(cb);
            lbl.appendChild(txt);
            lbl.appendChild(scoreBadge);
            box.appendChild(lbl);
        }
    }

    function applyAutoFinalize(showNotice) {
        if (!hasContextParam() && state.specimenType !== 'multi_span_bridge') return [];
        const math = window.TopSurfaceMath;
        if (!math || typeof math.computeAutoFinalizedSpans !== 'function') return [];
        const res = math.computeAutoFinalizedSpans(
            state.bridgeSpans,
            state.samples,
            state.excludedSpans,
            state.spanManualOverride,
            Number(state.finalizeThreshold || 9.0),
            !!state.autoFinalizeEnabled
        );
        state.excludedSpans = res.excludedSpans;
        if (showNotice && res.newlyFinalized.length > 0) {
            const active = activeBridgeSpans();
            const finStr = res.newlyFinalized.map(v => `${v} mm`).join(', ');
            const thrStr = Number(state.finalizeThreshold || 9.0).toFixed(1);
            if (active.length === 0) {
                setStatus(`Auto-finalized ${finStr} (score ≥ ${thrStr}). All spans finalized — ready to Derive Optimal Tiers!`);
            } else {
                setStatus(`Auto-finalized ${finStr} (score ≥ ${thrStr}). Remaining active spans: ${active.join(', ')} mm.`);
            }
        }
        return res.newlyFinalized;
    }

    function parseSpansInput() {
        const raw = document.getElementById('bridge-spans-input').value || '5, 15, 30, 50';
        const vals = raw.split(',').map(s => parseFloat(s.trim())).filter(v => isFinite(v) && v >= 2 && v <= 120);
        state.bridgeSpans = vals.length > 0 ? vals : [5, 15, 30, 50];
        const validSet = new Set(state.bridgeSpans.map(v => Number(v)));
        state.excludedSpans = (state.excludedSpans || []).filter(v => validSet.has(Number(v)));
        renderBridgeSpanControls();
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
                excludedSpans: state.excludedSpans,
                autoFinalizeEnabled: state.autoFinalizeEnabled,
                finalizeThreshold: state.finalizeThreshold,
                spanManualOverride: state.spanManualOverride,
                bridgeWidth: state.bridgeWidth,
                loadedSetId: state.loadedSetId,
                loadedSetMeta: state.loadedSetMeta,
                params: state.params,
                samples: state.samples
            }
        });
    }

    function escapeHtml(str) {
        return String(str == null ? '' : str)
            .replace(/&/g, '&amp;')
            .replace(/</g, '&lt;')
            .replace(/>/g, '&gt;')
            .replace(/"/g, '&quot;');
    }

    function evaluateValueSetValidity(vs, ctx) {
        const curLH = Number(ctx.layerHeight || 0.2);
        const setLH = Number(vs.layerHeight || 0.2);
        const curNoz = Number(ctx.nozzleDiameter || 0.4);
        const setNoz = Number(vs.nozzleDiameter || 0.4);
        const curProc = String(ctx.processName || '');
        const setProc = String(vs.processName || '');

        if (Math.abs(curNoz - setNoz) >= 0.015) {
            return {
                status: 'invalid',
                badge: `Invalid · ${setNoz.toFixed(2)}mm ≠ ${curNoz.toFixed(2)}mm nozzle`,
                detail: `Calibrated for a ${setNoz.toFixed(2)} mm nozzle; active OrcaSlicer nozzle is ${curNoz.toFixed(2)} mm.`
            };
        }
        if (Math.abs(curLH - setLH) >= 0.005) {
            return {
                status: 'invalid',
                badge: `Invalid · ${setLH.toFixed(2)}mm ≠ ${curLH.toFixed(2)}mm LH`,
                detail: `Calibrated at ${setLH.toFixed(2)} mm layer height; active process "${curProc}" uses ${curLH.toFixed(2)} mm. Refine for this layer height.`
            };
        }
        if (curProc && setProc && curProc !== setProc) {
            return {
                status: 'warn',
                badge: `Diff process · ${setLH.toFixed(2)}mm LH`,
                detail: `Calibrated on process "${setProc}" (same ${setLH.toFixed(2)} mm layer height). Valid baseline, or refine for "${curProc}".`
            };
        }
        return {
            status: 'valid',
            badge: 'Valid',
            detail: `Matches active filament, process, and ${setLH.toFixed(2)} mm layer height.`
        };
    }

    function renderContextMismatchBanner() {
        const banner = document.getElementById('context-mismatch-banner');
        if (!banner) return;
        const meta = state.loadedSetMeta;
        if (!meta) {
            banner.style.display = 'none';
            return;
        }
        const ctx = state.activeContext;
        const filMismatch = meta.filamentName && ctx.filamentName && meta.filamentName !== ctx.filamentName;
        const validity = evaluateValueSetValidity(meta, ctx);

        if (!filMismatch && validity.status === 'valid') {
            banner.style.display = 'none';
            return;
        }

        banner.className = 'mismatch-banner' + ((validity.status === 'warn' && !filMismatch) ? ' is-warn' : '');
        const msg = filMismatch
            ? `Loaded set "${meta.name}" belongs to filament "${meta.filamentName}", but OrcaSlicer is now on "${ctx.filamentName}".`
            : `Loaded set "${meta.name}" (${meta.processName || 'unknown'}, ${Number(meta.layerHeight || 0.2).toFixed(2)} mm LH): ${validity.detail}`;
        banner.innerHTML = `
            <span>${escapeHtml(msg)}</span>
            <button id="btn-banner-refine" type="button" style="white-space:nowrap;">Save as Refinement for ${Number(ctx.layerHeight || 0.2).toFixed(2)}mm</button>
        `;
        banner.style.display = 'flex';
        const btn = document.getElementById('btn-banner-refine');
        if (btn) {
            btn.addEventListener('click', () => {
                const nameInput = document.getElementById('valueset-name');
                const baseName = (meta.name || state.templateId).replace(/\s*\([0-9.]+mm\)\s*$/, '');
                if (nameInput) nameInput.value = `${baseName} (${Number(ctx.layerHeight || 0.2).toFixed(2)}mm)`;
                state.loadedSetId = null;
                state.loadedSetMeta = {
                    name: nameInput ? nameInput.value : baseName,
                    filamentName: ctx.filamentName,
                    processName: ctx.processName,
                    layerHeight: ctx.layerHeight,
                    nozzleDiameter: ctx.nozzleDiameter
                };
                renderContextMismatchBanner();
                saveSession();
                setStatus(`Ready to refine existing ${state.samples.length} baseline sample(s) for ${ctx.processName} (${Number(ctx.layerHeight || 0.2).toFixed(2)} mm LH). Click "Save Set" when ready.`);
            });
        }
    }

    function loadValueSet(vs, asRefinementForCurrent) {
        if (!vs || !Array.isArray(vs.params) || vs.params.length === 0) return;
        recordUndo(asRefinementForCurrent ? `Refine Set "${vs.name || 'Untitled'}"` : `Load Set "${vs.name || 'Untitled'}"`);

        state.templateId = vs.templateId || 'custom';
        state.specimenType = vs.specimenType || 'flat_tile';
        state.tileSize = vs.tileSize || 24;
        state.tileHeight = vs.tileHeight || 2.0;
        state.bridgeSpans = Array.isArray(vs.bridgeSpans) && vs.bridgeSpans.length > 0 ? vs.bridgeSpans.slice() : [5, 15, 30, 50];
        state.excludedSpans = Array.isArray(vs.excludedSpans) ? vs.excludedSpans.slice() : [];
        state.autoFinalizeEnabled = (vs.autoFinalizeEnabled !== undefined) ? !!vs.autoFinalizeEnabled : true;
        state.finalizeThreshold = (typeof vs.finalizeThreshold === 'number' && isFinite(vs.finalizeThreshold)) ? vs.finalizeThreshold : 9.0;
        state.spanManualOverride = (vs.spanManualOverride && typeof vs.spanManualOverride === 'object') ? Object.assign({}, vs.spanManualOverride) : {};
        state.bridgeWidth = vs.bridgeWidth || 6;
        state.params = vs.params.map(p => Object.assign({}, p));
        state.samples = Array.isArray(vs.samples) ? vs.samples.map(s => Object.assign({}, s, {
            x: Array.isArray(s.x) ? s.x.slice() : [],
            spanScores: s.spanScores ? Object.assign({}, s.spanScores) : {}
        })) : [];
        state.derivedTiers = vs.derivedTiers || null;

        const ctx = state.activeContext;
        const nameInput = document.getElementById('valueset-name');
        if (asRefinementForCurrent) {
            const baseName = String(vs.name || state.templateId).replace(/\s*\([0-9.]+mm\)\s*$/, '');
            const newName = `${baseName} (${Number(ctx.layerHeight || 0.2).toFixed(2)}mm)`;
            state.loadedSetId = null;
            state.loadedSetMeta = {
                name: newName,
                filamentName: ctx.filamentName,
                processName: ctx.processName,
                layerHeight: ctx.layerHeight,
                nozzleDiameter: ctx.nozzleDiameter
            };
            if (nameInput) nameInput.value = newName;
        } else {
            state.loadedSetId = vs.id || null;
            state.loadedSetMeta = {
                name: vs.name || '',
                filamentName: vs.filamentName || ctx.filamentName,
                processName: vs.processName || '',
                layerHeight: vs.layerHeight || 0.2,
                nozzleDiameter: vs.nozzleDiameter || 0.4
            };
            if (nameInput) nameInput.value = vs.name || '';
        }

        document.getElementById('template-select').value = state.templateId;
        document.getElementById('tile-size').value = state.tileSize;
        document.getElementById('tile-height').value = state.tileHeight;
        document.getElementById('bridge-spans-input').value = state.bridgeSpans.join(', ');
        document.getElementById('bridge-width-input').value = state.bridgeWidth;
        updateSpecimenVisibility();
        renderParamList();
        if (state.templateId === 'custom') renderPickerResults('');
        renderTableAndMap();
        renderActiveContextAndValueSets();
        saveSession();

        const obsCount = collectObservations().length;
        if (asRefinementForCurrent) {
            setStatus(`Loaded "${vs.name}" (${state.samples.length} samples / ${obsCount} obs) as refinement baseline for ${ctx.processName} (${Number(ctx.layerHeight || 0.2).toFixed(2)} mm LH).`);
        } else {
            setStatus(`Loaded value set "${vs.name}" (${state.samples.length} samples / ${obsCount} scored obs intact).`);
        }
    }

    function renderActiveContextAndValueSets() {
        const ctx = state.activeContext;
        const filEl = document.getElementById('ctx-filament-name');
        const procEl = document.getElementById('ctx-process-name');
        const lhEl = document.getElementById('ctx-layer-pill');
        const nozEl = document.getElementById('ctx-nozzle-pill');
        const badgeEl = document.getElementById('filament-storage-badge');
        const listEl = document.getElementById('valueset-list');

        if (filEl) {
            filEl.textContent = ctx.filamentName || '(none)';
            filEl.title = ctx.filamentName || '';
        }
        if (procEl) {
            procEl.textContent = ctx.processName || '(none)';
            procEl.title = ctx.processName || '';
        }
        if (lhEl) lhEl.textContent = `${Number(ctx.layerHeight || 0.2).toFixed(2)} mm LH`;
        if (nozEl) nozEl.textContent = `${Number(ctx.nozzleDiameter || 0.4).toFixed(2)} mm Nozzle`;
        if (badgeEl) {
            if (ctx.filamentIsUser) {
                badgeEl.textContent = 'User Preset · Baked';
                badgeEl.className = 'badge';
            } else {
                badgeEl.textContent = 'System Preset · Sidecar';
                badgeEl.className = 'badge badge-warn';
            }
        }

        if (listEl) {
            listEl.innerHTML = '';
            const sets = Array.isArray(ctx.valueSets) ? ctx.valueSets : [];
            if (sets.length === 0) {
                const empty = document.createElement('div');
                empty.className = 'valueset-empty';
                empty.textContent = 'No calibration sets saved for this filament yet. Save your current dataset to keep all measurements intact for future refinement.';
                listEl.appendChild(empty);
            } else {
                sets.forEach(vs => {
                    const v = evaluateValueSetValidity(vs, ctx);
                    const item = document.createElement('div');
                    const isActive = state.loadedSetId && vs.id === state.loadedSetId;
                    item.className = 'valueset-item' + (isActive ? ' is-active' : '') + (v.status === 'invalid' ? ' is-invalid' : '');

                    const pillClass = v.status === 'valid' ? 'badge' : (v.status === 'warn' ? 'badge badge-warn' : 'badge badge-danger');
                    const sampleCount = Array.isArray(vs.samples) ? vs.samples.length : 0;
                    const bestTxt = (vs.summary && typeof vs.summary.bestScore === 'number') ? ` · best ${vs.summary.bestScore.toFixed(1)}` : '';
                    const lhTxt = Number(vs.layerHeight || 0.2).toFixed(2) + 'mm';

                    item.innerHTML = `
                        <div class="valueset-top">
                            <span class="valueset-name" title="${escapeHtml(vs.name || '')}">${escapeHtml(vs.name || 'Untitled')}</span>
                            <span class="${pillClass}" title="${escapeHtml(v.detail)}">${escapeHtml(v.badge)}</span>
                        </div>
                        <div class="valueset-meta">
                            ${escapeHtml(vs.processName || 'Unknown process')} &middot; ${lhTxt} &middot; ${sampleCount} samples${bestTxt}
                        </div>
                        <div class="valueset-actions">
                            <button type="button" class="vs-load-btn">${v.status === 'invalid' ? 'Load (Inspect)' : 'Load'}</button>
                            ${v.status !== 'valid' ? `<button type="button" class="vs-refine-btn primary">Refine for ${Number(ctx.layerHeight || 0.2).toFixed(2)}mm</button>` : ''}
                            <button type="button" class="vs-del-btn danger" style="margin-left:auto;">Delete</button>
                        </div>
                    `;

                    item.querySelector('.vs-load-btn').addEventListener('click', () => loadValueSet(vs, false));
                    const refBtn = item.querySelector('.vs-refine-btn');
                    if (refBtn) refBtn.addEventListener('click', () => loadValueSet(vs, true));
                    item.querySelector('.vs-del-btn').addEventListener('click', () => {
                        recordUndo(`Delete Set "${vs.name || 'Untitled'}"`, { deletedValueSet: vs });
                        if (state.loadedSetId === vs.id) {
                            state.loadedSetId = null;
                            state.loadedSetMeta = null;
                        }
                        saveSession();
                        sendToHost({ command: 'delete_value_set', id: vs.id });
                        setStatus(`Deleted calibration set "${vs.name || 'Untitled'}". Press Ctrl+Z or Undo to restore.`);
                    });

                    listEl.appendChild(item);
                });
            }
        }

        renderContextMismatchBanner();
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
                const expTag = p._expanded ? '<span class="expanded-tag" title="Automatically expanded by Bayesian Optimizer">auto</span>' : '';
                row.innerHTML = `
                    <div class="plabel" title="${p.key}">${p.label}${expTag}</div>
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
                if (isFinite(v) && v !== state.params[i].min) {
                    recordUndo(`Edit ${state.params[i].label} min`);
                    state.params[i].min = v;
                    delete state.params[i]._expanded;
                }
                saveSession();
                renderCube3D();
            });
        });
        el.querySelectorAll('input.pmax').forEach(inp => {
            inp.addEventListener('change', e => {
                const i = parseInt(e.target.dataset.idx, 10);
                const v = parseFloat(e.target.value);
                if (isFinite(v) && v !== state.params[i].max) {
                    recordUndo(`Edit ${state.params[i].label} max`);
                    state.params[i].max = v;
                    delete state.params[i]._expanded;
                }
                saveSession();
                renderCube3D();
            });
        });
        el.querySelectorAll('button.rm-btn').forEach(btn => {
            btn.addEventListener('click', e => {
                const i = parseInt(e.target.dataset.idx, 10);
                recordUndo(`Remove parameter ${state.params[i].label}`);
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
                recordUndo(`Add parameter ${item.label}`);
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
        renderBridgeSpanControls();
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

    function shortParamName(spec) {
        if (!spec) return '—';
        return (spec.label || spec.key || '')
            .replace(/^Bridge\s+/i, '')
            .replace(/^Top\s+/i, '')
            .replace(/^Ironing\s+/i, '')
            .replace(/^Overhang\s+/i, '')
            .replace(/\s*\([^)]*\)\s*/g, '')
            .trim() || spec.key;
    }

    function normalizeAxisCoord(paramIdx, val) {
        if (paramIdx < 0 || paramIdx >= state.params.length) return 0.5;
        const p = state.params[paramIdx];
        if (val == null || !isFinite(val)) return 0.5;
        const span = p.max - p.min;
        if (Math.abs(span) < 1e-12) return 0.5;
        return Math.max(-0.02, Math.min(1.02, (val - p.min) / span));
    }

    function sampleDisplayScore(sample) {
        if (hasContextParam()) {
            const map = sample.spanScores || {};
            const filt = state.cube.spanFilter;
            if (filt && filt !== 'avg' && filt !== 'avg_active') {
                const v = map[String(filt)];
                return (typeof v === 'number' && isFinite(v)) ? v : null;
            }
            const spanList = (filt === 'avg_active') ? activeBridgeSpans() : state.bridgeSpans;
            let sum = 0, cnt = 0;
            for (const sp of spanList) {
                const v = map[String(sp)];
                if (typeof v === 'number' && isFinite(v)) { sum += v; cnt++; }
            }
            return cnt > 0 ? (sum / cnt) : null;
        }
        return (typeof sample.score === 'number' && isFinite(sample.score)) ? sample.score : null;
    }

    function syncCubeControls() {
        const numericIndices = [];
        state.params.forEach((p, idx) => {
            if (!p.isContext && p.type !== 'categorical') numericIndices.push(idx);
        });
        const allAxisIndices = numericIndices.slice();
        state.params.forEach((p, idx) => {
            if (p.isContext && p.type !== 'categorical') allAxisIndices.push(idx);
        });

        const cube = state.cube;
        const validSet = new Set(allAxisIndices);
        if (!validSet.has(cube.xIdx)) cube.xIdx = numericIndices[0] ?? -1;
        if (!validSet.has(cube.yIdx) || cube.yIdx === cube.xIdx) {
            cube.yIdx = numericIndices.find(i => i !== cube.xIdx) ?? -1;
        }
        if (!validSet.has(cube.zIdx) || cube.zIdx === cube.xIdx || cube.zIdx === cube.yIdx) {
            cube.zIdx = numericIndices.find(i => i !== cube.xIdx && i !== cube.yIdx) ?? -1;
        }

        const axisSelects = [
            { id: 'cube-axis-x', prop: 'xIdx' },
            { id: 'cube-axis-y', prop: 'yIdx' },
            { id: 'cube-axis-z', prop: 'zIdx' }
        ];
        for (const a of axisSelects) {
            const sel = document.getElementById(a.id);
            if (!sel) continue;
            sel.innerHTML = '';
            if (allAxisIndices.length === 0) {
                const opt = document.createElement('option');
                opt.value = '-1';
                opt.textContent = '—';
                sel.appendChild(opt);
                sel.disabled = true;
        } else {
                sel.disabled = false;
                if (cube[a.prop] < 0) {
                    const noneOpt = document.createElement('option');
                    noneOpt.value = '-1';
                    noneOpt.textContent = '—';
                    sel.appendChild(noneOpt);
                }
                for (const idx of allAxisIndices) {
                    const opt = document.createElement('option');
                    opt.value = String(idx);
                    opt.textContent = shortParamName(state.params[idx]);
                    if (idx === cube[a.prop]) opt.selected = true;
                    sel.appendChild(opt);
                }
            }
        }

        const spanWrap = document.getElementById('cube-span-wrap');
        const spanSel = document.getElementById('cube-span-select');
        if (spanWrap && spanSel) {
            if (hasContextParam()) {
                spanWrap.style.display = 'inline-flex';
                const prev = cube.spanFilter || 'avg';
                spanSel.innerHTML = '';
                const avgOpt = document.createElement('option');
                avgOpt.value = 'avg';
                avgOpt.textContent = 'Avg (all)';
                spanSel.appendChild(avgOpt);
                const active = activeBridgeSpans();
                const hasExcl = active.length > 0 && active.length < state.bridgeSpans.length;
                if (hasExcl) {
                    const actOpt = document.createElement('option');
                    actOpt.value = 'avg_active';
                    actOpt.textContent = `Avg (active: ${active.join(',')})`;
                    spanSel.appendChild(actOpt);
                }
                for (const sp of state.bridgeSpans) {
                    const opt = document.createElement('option');
                    opt.value = String(sp);
                    opt.textContent = `${sp} mm${isSpanExcluded(sp) ? ' ✓' : ''}`;
                    spanSel.appendChild(opt);
                }
                const hasPrev = (prev === 'avg')
                    || (prev === 'avg_active' && hasExcl)
                    || state.bridgeSpans.some(sp => String(sp) === prev);
                cube.spanFilter = hasPrev ? prev : 'avg';
                spanSel.value = cube.spanFilter;
            } else {
                spanWrap.style.display = 'none';
                cube.spanFilter = 'avg';
            }
        }
    }

    function scoreToRgba(val, alpha) {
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
        return `rgba(${r},${g},${b},${alpha})`;
    }

    function renderCube3D() {
        const cv = document.getElementById('cv-3d');
        const stage = document.getElementById('cube-stage');
        if (!cv || !stage || state.vizMode !== '3d') return;

        const rect = stage.getBoundingClientRect();
        const W = Math.max(260, Math.floor(rect.width));
        const H = Math.max(220, Math.floor(rect.height));
        const dpr = Math.min(window.devicePixelRatio || 1, 2);
        if (cv.width !== Math.floor(W * dpr) || cv.height !== Math.floor(H * dpr)) {
            cv.width = Math.floor(W * dpr);
            cv.height = Math.floor(H * dpr);
        }

        const ctx = cv.getContext('2d');
        ctx.save();
        ctx.scale(dpr, dpr);
        ctx.clearRect(0, 0, W, H);

        const isLight = document.body.classList.contains('light');
        const cube = state.cube;
        const dist = 4.65;
        const cp = Math.cos(cube.pitch), sp = Math.sin(cube.pitch);
        const cy = Math.cos(cube.yaw),   sy = Math.sin(cube.yaw);

        const eye = [dist * cp * cy, dist * cp * sy, dist * sp];
        const invDist = 1.0 / dist;
        const fwd = [-eye[0] * invDist, -eye[1] * invDist, -eye[2] * invDist];

        // Camera right = normalize(fwd x [0,0,1]), up = right x fwd
        let rx = fwd[1], ry = -fwd[0], rz = 0;
        const rLen = Math.hypot(rx, ry);
        if (rLen < 1e-6) { rx = 1; ry = 0; } else { rx /= rLen; ry /= rLen; }
        const right = [rx, ry, rz];
        const up = [
            right[1] * fwd[2] - right[2] * fwd[1],
            right[2] * fwd[0] - right[0] * fwd[2],
            right[0] * fwd[1] - right[1] * fwd[0]
        ];

        const focal = Math.min(W, H) * 0.98 * cube.zoom;
        const cx0 = W * 0.5;
        const cy0 = H * 0.51;

        function project(px, py, pz) {
            const dx = px - eye[0], dy = py - eye[1], dz = pz - eye[2];
            const vx = dx * right[0] + dy * right[1] + dz * right[2];
            const vy = dx * up[0]    + dy * up[1]    + dz * up[2];
            const vz = dx * fwd[0]   + dy * fwd[1]   + dz * fwd[2];
            const s = focal / Math.max(0.5, vz);
            return { x: cx0 + vx * s, y: cy0 - vy * s, z: vz, s: s };
        }

        const backX = eye[0] >= 0 ? -1 : 1;
        const backY = eye[1] >= 0 ? -1 : 1;
        const backZ = eye[2] >= 0 ? -1 : 1;

        const faceFill = isLight ? 'rgba(15, 23, 42, 0.035)' : 'rgba(255, 255, 255, 0.035)';
        const gridStroke = isLight ? 'rgba(15, 23, 42, 0.10)' : 'rgba(255, 255, 255, 0.09)';
        const backEdgeStroke = isLight ? 'rgba(30, 41, 59, 0.36)' : 'rgba(148, 163, 184, 0.42)';
        const frontEdgeStroke = isLight ? 'rgba(30, 41, 59, 0.22)' : 'rgba(203, 213, 225, 0.24)';

        function drawQuad3D(pts, fillStyle, strokeStyle) {
            const p0 = project(pts[0][0], pts[0][1], pts[0][2]);
            const p1 = project(pts[1][0], pts[1][1], pts[1][2]);
            const p2 = project(pts[2][0], pts[2][1], pts[2][2]);
            const p3 = project(pts[3][0], pts[3][1], pts[3][2]);
            ctx.beginPath();
            ctx.moveTo(p0.x, p0.y);
            ctx.lineTo(p1.x, p1.y);
            ctx.lineTo(p2.x, p2.y);
            ctx.lineTo(p3.x, p3.y);
            ctx.closePath();
            if (fillStyle) { ctx.fillStyle = fillStyle; ctx.fill(); }
            if (strokeStyle) { ctx.strokeStyle = strokeStyle; ctx.stroke(); }
        }

        function drawBackFaceHeatmap(grid, planeType, planeConst) {
            if (!cube.showWalls || !Array.isArray(grid) || grid.length < 2) return;
            const res = grid.length;
            const step = res > 14 ? 2 : 1;
            const alpha = isLight ? 0.34 : 0.30;
            for (let r = 0; r < res; r += step) {
                const rNext = Math.min(res, r + step);
                // Grid row 0 = v_max (+1), row res-1 = v_min (-1)
                const vHi = 1 - 2 * (r / res);
                const vLo = 1 - 2 * (rNext / res);
                for (let c = 0; c < res; c += step) {
                    const cNext = Math.min(res, c + step);
                    const uLo = -1 + 2 * (c / res);
                    const uHi = -1 + 2 * (cNext / res);
                    const sampleVal = grid[Math.min(res - 1, r)][Math.min(res - 1, c)];
                    const color = scoreToRgba(sampleVal, alpha);
                    let pts;
                    if (planeType === 'xy') {
                        pts = [
                            [uLo, vLo, planeConst], [uHi, vLo, planeConst],
                            [uHi, vHi, planeConst], [uLo, vHi, planeConst]
                        ];
                    } else if (planeType === 'xz') {
                        pts = [
                            [uLo, planeConst, vLo], [uHi, planeConst, vLo],
                            [uHi, planeConst, vHi], [uLo, planeConst, vHi]
                        ];
                    } else {
                        pts = [
                            [planeConst, uLo, vLo], [planeConst, uHi, vLo],
                            [planeConst, uHi, vHi], [planeConst, uLo, vHi]
                        ];
                    }
                    drawQuad3D(pts, color, null);
                }
            }
        }

        function drawBackFaceGrid(planeType, planeConst) {
            ctx.strokeStyle = gridStroke;
            ctx.lineWidth = 1;
            const divs = 4;
            for (let i = 1; i < divs; i++) {
                const t = -1 + (2 * i) / divs;
                let a1, b1, a2, b2;
                if (planeType === 'xy') {
                    a1 = project(t, -1, planeConst); b1 = project(t, 1, planeConst);
                    a2 = project(-1, t, planeConst); b2 = project(1, t, planeConst);
                } else if (planeType === 'xz') {
                    a1 = project(t, planeConst, -1); b1 = project(t, planeConst, 1);
                    a2 = project(-1, planeConst, t); b2 = project(1, planeConst, t);
                } else {
                    a1 = project(planeConst, t, -1); b1 = project(planeConst, t, 1);
                    a2 = project(planeConst, -1, t); b2 = project(planeConst, 1, t);
                }
                ctx.beginPath();
                ctx.moveTo(a1.x, a1.y); ctx.lineTo(b1.x, b1.y);
                ctx.moveTo(a2.x, a2.y); ctx.lineTo(b2.x, b2.y);
                ctx.stroke();
            }
        }

        // 1. Draw the 3 back faces (base + GP heatmap + 4x4 grid)
        drawQuad3D([[-1,-1,backZ],[1,-1,backZ],[1,1,backZ],[-1,1,backZ]], faceFill, null);
        drawQuad3D([[-1,backY,-1],[1,backY,-1],[1,backY,1],[-1,backY,1]], faceFill, null);
        drawQuad3D([[backX,-1,-1],[backX,1,-1],[backX,1,1],[backX,-1,1]], faceFill, null);

        drawBackFaceHeatmap(cube.grids.xy, 'xy', backZ);
        drawBackFaceHeatmap(cube.grids.xz, 'xz', backY);
        drawBackFaceHeatmap(cube.grids.yz, 'yz', backX);

        drawBackFaceGrid('xy', backZ);
        drawBackFaceGrid('xz', backY);
        drawBackFaceGrid('yz', backX);

        // 2. Partition 12 cube edges into back edges (9) and front edges (3)
        const corners = [
            [-1,-1,-1], [1,-1,-1], [1,1,-1], [-1,1,-1],
            [-1,-1, 1], [1,-1, 1], [1,1, 1], [-1,1, 1]
        ];
        const edgePairs = [
            [0,1],[1,2],[2,3],[3,0],
            [4,5],[5,6],[6,7],[7,4],
            [0,4],[1,5],[2,6],[3,7]
        ];
        const frontCorner = [-backX, -backY, -backZ];
        const backEdges = [], frontEdges = [];
        for (const [i, j] of edgePairs) {
            const a = corners[i], b = corners[j];
            const touchesFront =
                (a[0] === frontCorner[0] && a[1] === frontCorner[1] && a[2] === frontCorner[2]) ||
                (b[0] === frontCorner[0] && b[1] === frontCorner[1] && b[2] === frontCorner[2]);
            if (touchesFront) frontEdges.push([a, b]);
            else backEdges.push([a, b]);
        }

        ctx.strokeStyle = backEdgeStroke;
        ctx.lineWidth = 1.25;
        ctx.beginPath();
        for (const [a, b] of backEdges) {
            const pa = project(a[0], a[1], a[2]);
            const pb = project(b[0], b[1], b[2]);
            ctx.moveTo(pa.x, pa.y);
            ctx.lineTo(pb.x, pb.y);
        }
        ctx.stroke();

        // 3. Gather samples + GP optimum for depth-sorted 3D rendering
        let bestScore = -Infinity;
        for (const s of state.samples) {
            const sc = sampleDisplayScore(s);
            if (sc != null && sc > bestScore) bestScore = sc;
        }

        const drawables = [];
        for (const s of state.samples) {
            const sc = sampleDisplayScore(s);
            const isScored = (sc != null);
            if (!isScored && !cube.showProposed) continue;
            const ux = normalizeAxisCoord(cube.xIdx, s.x[cube.xIdx]);
            const uy = normalizeAxisCoord(cube.yIdx, s.x[cube.yIdx]);
            const uz = normalizeAxisCoord(cube.zIdx, s.x[cube.zIdx]);
            const wx = 2 * ux - 1, wy = 2 * uy - 1, wz = 2 * uz - 1;
            const p = project(wx, wy, wz);
            const pFloor = project(wx, wy, -1);
            drawables.push({
                kind: isScored ? 'scored' : 'proposed',
                key: `s_${s.id}`,
                sample: s,
                score: sc,
                isBest: isScored && bestScore > -Infinity && Math.abs(sc - bestScore) < 1e-6,
                wx, wy, wz,
                p, pFloor
            });
        }

        const opt = state.lastFit && state.lastFit.predictedOptimum;
        if (opt && Array.isArray(opt.x) && opt.x.length >= state.params.length) {
            const ux = normalizeAxisCoord(cube.xIdx, opt.x[cube.xIdx]);
            const uy = normalizeAxisCoord(cube.yIdx, opt.x[cube.yIdx]);
            const uz = normalizeAxisCoord(cube.zIdx, opt.x[cube.zIdx]);
            const wx = 2 * ux - 1, wy = 2 * uy - 1, wz = 2 * uz - 1;
            drawables.push({
                kind: 'optimum',
                key: 'gp_opt',
                opt: opt,
                score: opt.mean,
                wx, wy, wz,
                p: project(wx, wy, wz),
                pFloor: project(wx, wy, -1)
            });
        }

        // Depth sort back-to-front (largest camera Z first)
        drawables.sort((a, b) => b.p.z - a.p.z);

        const hitTargets = [];

        for (const item of drawables) {
            const isHovered = (cube.hoveredKey === item.key);
            const depthScale = Math.max(0.68, Math.min(1.38, 4.65 / Math.max(1.5, item.p.z)));

            // Optional vertical drop-line to floor (z = -1)
            if ((cube.showDrops || isHovered) && item.wz > -0.98) {
                ctx.save();
                ctx.setLineDash(isHovered ? [4, 2] : [2, 3]);
                ctx.strokeStyle = isHovered
                    ? (isLight ? 'rgba(15,23,42,0.75)' : 'rgba(255,255,255,0.85)')
                    : (item.kind === 'proposed' ? 'rgba(56,189,248,0.28)' : (isLight ? 'rgba(15,23,42,0.20)' : 'rgba(255,255,255,0.20)'));
                ctx.lineWidth = isHovered ? 1.5 : 1;
                ctx.beginPath();
                ctx.moveTo(item.p.x, item.p.y);
                ctx.lineTo(item.pFloor.x, item.pFloor.y);
                ctx.stroke();
                ctx.setLineDash([]);
                // Floor shadow dot
                ctx.beginPath();
                ctx.arc(item.pFloor.x, item.pFloor.y, isHovered ? 3.2 : 2.1, 0, Math.PI * 2);
                ctx.fillStyle = item.kind === 'proposed' ? 'rgba(56,189,248,0.35)' : (isLight ? 'rgba(15,23,42,0.25)' : 'rgba(0,0,0,0.45)');
                ctx.fill();
                ctx.restore();
            }

            if (item.kind === 'scored') {
                const scoreBoost = 0.85 + 0.35 * Math.max(0, Math.min(1, (item.score - 1) / 9));
                const rad = (item.isBest ? 8.2 : 6.5) * depthScale * scoreBoost + (isHovered ? 2.0 : 0);

                // Shaded 3D sphere using radial gradient
                const grad = ctx.createRadialGradient(
                    item.p.x - rad * 0.32, item.p.y - rad * 0.34, rad * 0.12,
                    item.p.x, item.p.y, rad
                );
                grad.addColorStop(0, '#ffffff');
                grad.addColorStop(0.28, scoreToColor(item.score));
                grad.addColorStop(1, scoreToRgba(Math.max(1, item.score - 1.5), 0.95));

                ctx.beginPath();
                ctx.arc(item.p.x, item.p.y, rad, 0, Math.PI * 2);
                ctx.fillStyle = grad;
                ctx.fill();

                ctx.lineWidth = item.isBest ? 2.3 : (isHovered ? 2.2 : 1.1);
                ctx.strokeStyle = isHovered ? '#ffffff' : (item.isBest ? '#fbbf24' : (isLight ? 'rgba(15,23,42,0.55)' : 'rgba(255,255,255,0.65)'));
                ctx.stroke();

                if (item.isBest) {
                    ctx.beginPath();
                    ctx.arc(item.p.x, item.p.y, rad + 3.2, 0, Math.PI * 2);
                    ctx.strokeStyle = 'rgba(251, 191, 36, 0.55)';
                    ctx.lineWidth = 1.4;
                    ctx.stroke();
                }

                if (cube.showLabels || isHovered || item.isBest) {
                    ctx.font = `${(item.isBest || isHovered) ? '700' : '600'} 10px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif`;
                    ctx.textAlign = 'left';
                    ctx.textBaseline = 'middle';
                    const lbl = `#${item.sample.id}`;
                    const lx = item.p.x + rad + 3;
                    const ly = item.p.y - 1;
                    ctx.fillStyle = isLight ? 'rgba(255,255,255,0.82)' : 'rgba(15,23,42,0.75)';
                    ctx.fillText(lbl, lx + 1, ly + 1);
                    ctx.fillStyle = item.isBest ? '#fbbf24' : (isLight ? '#111827' : '#f1f5f9');
                    ctx.fillText(lbl, lx, ly);
                }

                hitTargets.push({ x: item.p.x, y: item.p.y, r: Math.max(10, rad + 3), item });
            } else if (item.kind === 'proposed') {
                const rad = 6.2 * depthScale + (isHovered ? 2.0 : 0);
                ctx.save();
                ctx.beginPath();
                ctx.arc(item.p.x, item.p.y, rad, 0, Math.PI * 2);
                ctx.fillStyle = isHovered ? 'rgba(56, 189, 248, 0.30)' : 'rgba(56, 189, 248, 0.14)';
                ctx.fill();
                ctx.setLineDash([3, 2]);
                ctx.lineWidth = isHovered ? 2.2 : 1.7;
                ctx.strokeStyle = '#38bdf8';
                ctx.stroke();
                ctx.setLineDash([]);
                ctx.restore();

                if (cube.showLabels || isHovered) {
                    ctx.font = '600 10px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif';
                    ctx.textAlign = 'left';
                    ctx.textBaseline = 'middle';
                    ctx.fillStyle = isLight ? '#0284c7' : '#7dd3fc';
                    ctx.fillText(`#${item.sample.id}`, item.p.x + rad + 3, item.p.y - 1);
                }
                hitTargets.push({ x: item.p.x, y: item.p.y, r: Math.max(10, rad + 3), item });
            } else if (item.kind === 'optimum') {
                const rad = 7.5 * depthScale + (isHovered ? 2.0 : 0);
                ctx.save();
                ctx.translate(item.p.x, item.p.y);
                ctx.rotate(Math.PI / 4);
                ctx.fillStyle = '#fbbf24';
                ctx.strokeStyle = '#ffffff';
                ctx.lineWidth = isHovered ? 2.2 : 1.5;
                ctx.fillRect(-rad * 0.72, -rad * 0.72, rad * 1.44, rad * 1.44);
                ctx.strokeRect(-rad * 0.72, -rad * 0.72, rad * 1.44, rad * 1.44);
                ctx.restore();

                ctx.font = '700 10px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif';
                ctx.textAlign = 'left';
                ctx.textBaseline = 'middle';
                ctx.fillStyle = '#fbbf24';
                ctx.fillText('Opt', item.p.x + rad + 3, item.p.y);
                hitTargets.push({ x: item.p.x, y: item.p.y, r: Math.max(11, rad + 4), item });
            }
        }

        // Hit targets stored front-to-back so closest point wins hover
        cube.hitTargets = hitTargets.reverse();

        // 4. Draw the 3 front cube edges subtly on top
        ctx.strokeStyle = frontEdgeStroke;
        ctx.lineWidth = 1.0;
        ctx.beginPath();
        for (const [a, b] of frontEdges) {
            const pa = project(a[0], a[1], a[2]);
            const pb = project(b[0], b[1], b[2]);
            ctx.moveTo(pa.x, pa.y);
            ctx.lineTo(pb.x, pb.y);
        }
        ctx.stroke();

        // 5. Axis titles & min/max tick labels along outer visible cube edges
        const labelColor = isLight ? '#1e293b' : '#cbd5e1';
        const tickColor = isLight ? '#64748b' : '#94a3b8';

        function drawAxisAnnotation(paramIdx, pMin3, pMax3, offsetDir) {
            if (paramIdx < 0 || paramIdx >= state.params.length) return;
            const spec = state.params[paramIdx];
            const lerp3 = (t) => [
                pMin3[0] + (pMax3[0] - pMin3[0]) * t,
                pMin3[1] + (pMax3[1] - pMin3[1]) * t,
                pMin3[2] + (pMax3[2] - pMin3[2]) * t
            ];
            const midPt = lerp3(0.5);
            const loPt = lerp3(0.10);
            const hiPt = lerp3(0.90);
            const mid = project(midPt[0] + offsetDir[0] * 1.45, midPt[1] + offsetDir[1] * 1.45, midPt[2] + offsetDir[2] * 1.45);
            const aOut = project(loPt[0] + offsetDir[0] * 0.80, loPt[1] + offsetDir[1] * 0.80, loPt[2] + offsetDir[2] * 0.80);
            const bOut = project(hiPt[0] + offsetDir[0] * 0.80, hiPt[1] + offsetDir[1] * 0.80, hiPt[2] + offsetDir[2] * 0.80);

            ctx.font = '700 11px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif';
            ctx.fillStyle = labelColor;
            ctx.textAlign = 'center';
            ctx.textBaseline = 'middle';
            ctx.fillText(shortParamName(spec), mid.x, mid.y);

            ctx.font = '500 9.5px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif';
            ctx.fillStyle = tickColor;
            ctx.fillText(formatParamVal(spec, spec.min), aOut.x, aOut.y);
            ctx.fillText(formatParamVal(spec, spec.max), bOut.x, bOut.y);
        }

        // X axis along front-bottom edge
        drawAxisAnnotation(cube.xIdx, [-1, -backY, backZ], [1, -backY, backZ], [0, -backY * 0.24, backZ * 0.12]);
        // Y axis along side-bottom edge
        drawAxisAnnotation(cube.yIdx, [-backX, -1, backZ], [-backX, 1, backZ], [-backX * 0.24, 0, backZ * 0.12]);
        // Z axis along outer vertical edge
        drawAxisAnnotation(cube.zIdx, [backX, -backY, -1], [backX, -backY, 1], [backX * 0.26, -backY * 0.22, 0]);

        // Empty-state prompt when no samples exist yet
        if (state.samples.length === 0) {
            ctx.font = '600 12px -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif';
            ctx.fillStyle = tickColor;
            ctx.textAlign = 'center';
            ctx.textBaseline = 'middle';
            ctx.fillText('Generate Initial Batch to plot samples inside the 3D cube', W * 0.5, H * 0.5);
        }

        ctx.restore();
    }

    function updateCubeTooltip(mouseX, mouseY) {
        const tt = document.getElementById('cube-tooltip');
        const stage = document.getElementById('cube-stage');
        if (!tt || !stage) return;

        let found = null;
        let bestDist = Infinity;
        for (const t of state.cube.hitTargets) {
            const d = Math.hypot(mouseX - t.x, mouseY - t.y);
            if (d <= t.r && d < bestDist) {
                bestDist = d;
                found = t.item;
            }
        }

        const newKey = found ? found.key : null;
        if (newKey !== state.cube.hoveredKey) {
            state.cube.hoveredKey = newKey;
            renderCube3D();
        }

        if (!found) {
            tt.style.display = 'none';
            return;
        }

        let html = '';
        if (found.kind === 'optimum') {
            html += `<div class="tt-title"><span>&#9733; GP Predicted Optimum</span><span style="color:#fbbf24;">${Number(found.opt.mean).toFixed(2)}</span></div>`;
            state.params.forEach((p, idx) => {
                if (p.isContext) return;
                html += `<div>${shortParamName(p)}: <b>${formatParamVal(p, found.opt.x[idx])}</b></div>`;
            });
            html += `<div class="tt-scores">Pred: ${Number(found.opt.mean).toFixed(2)} &plusmn; ${Number(found.opt.std).toFixed(2)}</div>`;
        } else {
            const s = found.sample;
            const badge = found.kind === 'proposed' ? '<span style="color:#38bdf8;">Proposed</span>' : `<span style="color:${scoreToColor(found.score)};">${found.score.toFixed(2)} / 10</span>`;
            html += `<div class="tt-title"><span>#${s.id} &middot; B${s.batch || 1} <span class="tt-sub">${s.source || ''}</span></span>${badge}</div>`;
            state.params.forEach((p, idx) => {
                if (p.isContext) return;
                html += `<div>${shortParamName(p)}: <b>${formatParamVal(p, s.x[idx])}</b></div>`;
            });
            if (found.kind === 'scored') {
                if (hasContextParam()) {
                    const parts = state.bridgeSpans.map(sp => {
                        const v = (s.spanScores || {})[String(sp)];
                        return `${sp}mm:${v != null ? v : '-'}`;
                    });
                    html += `<div class="tt-scores">${parts.join(' &middot; ')}</div>`;
                } else {
                    html += `<div class="tt-scores">Score: ${s.score} / 10</div>`;
                }
            } else if (s.predictedMean != null) {
                html += `<div class="tt-scores" style="color:#7dd3fc;">GP Pred: ${Number(s.predictedMean).toFixed(2)} &plusmn; ${Number(s.predictedStd).toFixed(2)}</div>`;
            } else {
                html += `<div class="tt-scores tt-sub">Unscored specimen</div>`;
            }
        }

        tt.innerHTML = html;
        tt.style.display = 'block';
        const stageW = stage.clientWidth;
        const stageH = stage.clientHeight;
        const ttW = tt.offsetWidth || 180;
        const ttH = tt.offsetHeight || 90;
        let left = mouseX + 14;
        let top = mouseY - 12;
        if (left + ttW > stageW - 6) left = Math.max(6, mouseX - ttW - 14);
        if (top + ttH > stageH - 6) top = Math.max(6, stageH - ttH - 6);
        if (top < 6) top = 6;
        tt.style.left = `${left}px`;
        tt.style.top = `${top}px`;
    }

    function runBoOp(command, payload, onResult) {
        const eng = window.BayesianEngine;
        if (eng) {
            let res = null;
            if (command === 'bo_init_doe') res = eng.initDoe(payload);
            else if (command === 'bo_fit_and_suggest') res = eng.fitAndSuggest(payload);
            else if (command === 'bo_predict_grid') res = eng.predictGrid(payload);
            else if (command === 'bo_derive_bridge_tiers') res = eng.deriveBridgeTiers(payload);
            if (res && onResult) onResult(res);
            return;
        }
        callCpp(command, payload, onResult);
    }

    function requestGPGrids(obs, anchor, fittedModel) {
        const cube = state.cube;
        const pairs = [];
        const pairKeys = [];
        if (cube.xIdx >= 0 && cube.yIdx >= 0 && cube.xIdx !== cube.yIdx) {
            pairs.push([cube.xIdx, cube.yIdx]); pairKeys.push('xy');
        }
        if (cube.xIdx >= 0 && cube.zIdx >= 0 && cube.xIdx !== cube.zIdx) {
            pairs.push([cube.xIdx, cube.zIdx]); pairKeys.push('xz');
        }
        if (cube.yIdx >= 0 && cube.zIdx >= 0 && cube.yIdx !== cube.zIdx) {
            pairs.push([cube.yIdx, cube.zIdx]); pairKeys.push('yz');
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

        cube.grids = { xy: null, xz: null, yz: null };
        if (obs.length < 2) {
            for (let k = 0; k < pairs.length; k++) drawEmptyHeatmap(`cv-${k}`, 'Score >= 2 obs');
            renderCube3D();
            return;
        }

        const gridAnchor = anchor.slice();
        const ctxIdx = state.params.findIndex(p => p.isContext);
        if (ctxIdx >= 0) {
            if (cube.spanFilter && cube.spanFilter !== 'avg' && cube.spanFilter !== 'avg_active') {
                const spVal = parseFloat(cube.spanFilter);
                if (isFinite(spVal)) gridAnchor[ctxIdx] = spVal;
            } else {
                const pool = (cube.spanFilter === 'avg_active' && activeBridgeSpans().length > 0)
                    ? activeBridgeSpans()
                    : state.bridgeSpans;
                if (pool.length > 0)
                    gridAnchor[ctxIdx] = pool[Math.floor(pool.length / 2)];
            }
        }

        pairs.forEach(([xi, yi], k) => {
            const pKey = pairKeys[k];
            runBoOp('bo_predict_grid', {
                params: state.params,
                observations: obs,
                xAxis: xi,
                yAxis: yi,
                anchor: gridAnchor,
                resolution: 22,
                canvasId: `cv-${k}`,
                model: fittedModel || null
            }, (gRes) => {
                cube.grids[pKey] = gRes.grid;
                drawHeatmapGrid(`cv-${k}`, gRes.grid, xi, yi, obs);
            });
        });
        renderCube3D();
    }

    function refreshCppModelAndHeatmaps() {
        syncCubeControls();
        renderBridgeSpanControls();
        const obs = collectObservations();
        const isCtx = hasContextParam();
        const totalSlots = isCtx
            ? state.samples.reduce((sum, s) => sum + ((Array.isArray(s.spans) && s.spans.length > 0) ? s.spans.length : state.bridgeSpans.length), 0)
            : state.samples.length;
        document.getElementById('kpi-scored').textContent = `${obs.length} / ${totalSlots}`;
        const activeSpans = activeBridgeSpans();
        const suggestBtn = document.getElementById('btn-suggest-bo');
        const noActiveSpans = isCtx && activeSpans.length === 0;
        suggestBtn.disabled = obs.length < 2 || noActiveSpans;
        suggestBtn.title = noActiveSpans
            ? 'All bridge spans are finalized/excluded. Re-enable a span or click Derive Optimal Tiers.'
            : '';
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

        const anchor = (bestObs && bestObs.x) ? bestObs.x.slice() : state.params.map(p => 0.5 * (p.min + p.max));
        renderCube3D();

        if (obs.length < 2) {
            state.lastFit = null;
            document.getElementById('kpi-noise').textContent = '—';
            document.getElementById('kpi-opt').textContent = '—';
            document.getElementById('ard-badge').textContent = 'Awaiting scores';
            document.getElementById('ard-ells').textContent = '';
            requestGPGrids(obs, anchor);
            return;
        }

        const activeForFit = activeBridgeSpans();
        const fixedContexts = hasContextParam()
            ? (activeForFit.length > 0 ? activeForFit : state.bridgeSpans).map(sp => [sp])
            : [];
        runBoOp('bo_fit_and_suggest', {
            params: state.params,
            observations: obs,
            batchSize: 0,
            fixedContexts: fixedContexts,
            nozzleDiameter: state.nozzleDiameter,
            tunableKeys: state.tunableKeys
        }, (res) => {
            state.lastFit = res;
            if (!res.fitted) {
                renderCube3D();
                return;
            }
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

            requestGPGrids(obs, anchor, res._model);
            renderCube3D();
        });
    }

    function renderBatchSetsBar(isContextual) {
        const bar = document.getElementById('batch-sets-bar');
        if (!bar) return;
        bar.innerHTML = '';
        if (state.samples.length === 0 || !window.StudioHistory) {
            bar.style.display = 'none';
            return;
        }
        const batches = window.StudioHistory.summarizeBatches(state.samples, isContextual);
        if (batches.length === 0) {
            bar.style.display = 'none';
            return;
        }
        bar.style.display = 'flex';
        const lbl = document.createElement('span');
        lbl.className = 'batch-sets-label';
        lbl.textContent = 'Batch sets:';
        bar.appendChild(lbl);

        for (const info of batches) {
            const chip = document.createElement('span');
            chip.className = 'batch-chip';
            const srcTxt = info.source ? ` ${info.source}` : '';
            chip.innerHTML = `<b>B${info.batch}</b><span class="batch-chip-meta">${srcTxt} · ${info.scoredCount}/${info.count}</span><button type="button" class="batch-chip-del" data-batch="${info.batch}" title="Delete Batch ${info.batch} (${info.count} specimens)">&times;</button>`;
            chip.querySelector('.batch-chip-del').addEventListener('click', () => {
                recordUndo(`Delete Batch ${info.batch} (${info.count} specimens)`);
                state.samples = window.StudioHistory.removeBatch(state.samples, info.batch);
                saveSession();
                renderTableAndMap();
                setStatus(`Deleted Batch ${info.batch} (${info.count} specimens). Press Ctrl+Z or Undo to restore.`);
            });
            bar.appendChild(chip);
        }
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
        renderBatchSetsBar(isContextual);

        const hdrRow = document.createElement('tr');
        let hdrHtml = '<th>#</th><th>Batch</th>';
        for (const t of tune) hdrHtml += `<th>${t.p.label}</th>`;
        if (isContextual) {
            for (const sp of state.bridgeSpans) {
                const fin = isSpanExcluded(sp);
                hdrHtml += fin
                    ? `<th class="span-th-finalized" title="${sp} mm finalized/excluded from future batches">${sp}mm<span class="span-done-tag">&#10003;</span></th>`
                    : `<th>${sp}mm</th>`;
            }
        } else {
            hdrHtml += '<th>GP Pred</th><th>Score (1-10)</th>';
        }
        hdrHtml += '<th class="row-del-col" title="Delete specimen"></th>';
        hdrRow.innerHTML = hdrHtml;
        thead.appendChild(hdrRow);

        const colCount = 3 + tune.length + (isContextual ? state.bridgeSpans.length : 2);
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
                const printedSpans = (Array.isArray(s.spans) && s.spans.length > 0) ? s.spans : null;
                for (const sp of state.bridgeSpans) {
                    const v = map[String(sp)];
                    const wasPrinted = !printedSpans || printedSpans.some(p => Number(p) === Number(sp));
                    if (!wasPrinted && v == null) {
                        rowHtml += `<td><span class="span-cell-excluded" title="${sp} mm was finalized/excluded when Batch ${s.batch || 1} was printed">&mdash;</span></td>`;
                    } else {
                    rowHtml += `<td><input type="number" class="score-input compact ctx-score" min="1" max="10" step="0.5" placeholder="-" value="${v != null ? v : ''}" data-id="${s.id}" data-span="${sp}" /></td>`;
                    }
                }
            } else {
                const gpText = s.predictedMean != null ? `${Number(s.predictedMean).toFixed(2)} ±${Number(s.predictedStd).toFixed(2)}` : '—';
                rowHtml += `<td style="color:var(--muted);">${gpText}</td>`;
                rowHtml += `<td><input type="number" class="score-input single-score" min="1" max="10" step="0.5" placeholder="1-10" value="${s.score != null ? s.score : ''}" data-id="${s.id}" /></td>`;
            }
            rowHtml += `<td class="row-del-col"><button type="button" class="row-del-btn" data-id="${s.id}" title="Delete specimen #${s.id}">&times;</button></td>`;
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

        tbody.querySelectorAll('button.row-del-btn').forEach(btn => {
            btn.addEventListener('click', e => {
                const id = parseInt(e.currentTarget.dataset.id, 10);
                recordUndo(`Delete specimen #${id}`);
                state.samples = window.StudioHistory
                    ? window.StudioHistory.removeSampleById(state.samples, id)
                    : state.samples.filter(x => x.id !== id);
                saveSession();
                renderTableAndMap();
                setStatus(`Deleted specimen #${id}. Press Ctrl+Z or Undo to restore.`);
            });
        });

        tbody.querySelectorAll('input.single-score').forEach(inp => {
            inp.addEventListener('change', e => {
                const id = parseInt(e.target.dataset.id, 10);
                const sample = state.samples.find(x => x.id === id);
                if (!sample) return;
                const raw = e.target.value.trim();
                const nextVal = raw === '' ? null : (isFinite(parseFloat(raw)) ? Math.max(1, Math.min(10, parseFloat(raw))) : null);
                if (sample.score === nextVal) return;
                recordUndo(`Score #${id} = ${nextVal != null ? nextVal : 'cleared'}`);
                sample.score = nextVal;
                if (sample.score != null) e.target.value = sample.score;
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
                const prevVal = sample.spanScores[sp];
                const nextVal = raw === '' ? undefined : (isFinite(parseFloat(raw)) ? Math.max(1, Math.min(10, parseFloat(raw))) : prevVal);
                if (prevVal === nextVal) return;
                recordUndo(`Score #${id} (${sp}mm) = ${nextVal != null ? nextVal : 'cleared'}`);
                if (nextVal === undefined) delete sample.spanScores[sp];
                else {
                    sample.spanScores[sp] = nextVal;
                    e.target.value = nextVal;
                }
                const newlyFin = applyAutoFinalize(true);
                saveSession();
                if (newlyFin.length > 0) {
                    renderTableAndMap();
                } else {
                refreshCppModelAndHeatmaps();
                }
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

    function sendSpecimensToPlate(samples, clearPlate, overrideSpans) {
        state.tileSize = Math.max(14, Math.min(50, parseFloat(document.getElementById('tile-size').value) || 24));
        state.tileHeight = Math.max(1.2, Math.min(6.0, parseFloat(document.getElementById('tile-height').value) || 2.0));
        state.bridgeWidth = Math.max(3, Math.min(20, parseFloat(document.getElementById('bridge-width-input').value) || 6));
        parseSpansInput();

        const spansToPrint = (Array.isArray(overrideSpans) && overrideSpans.length > 0)
            ? overrideSpans.slice()
            : activeBridgeSpans();
        if (state.specimenType === 'multi_span_bridge' && spansToPrint.length === 0) {
            setStatus('All bridge spans are finalized/excluded. Re-enable at least one span checkbox to generate coupons, or click Derive Optimal Tiers.');
            return;
        }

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
            bridgeSpans: spansToPrint,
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
            state.excludedSpans = [];
            state.spanManualOverride = {};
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
        recordUndo(`Switch template to ${e.target.value}`);
        applyTemplate(e.target.value, true);
        saveSession();
    });

    document.getElementById('specimen-select').addEventListener('change', e => {
        recordUndo(`Change specimen to ${e.target.value}`);
        state.specimenType = e.target.value;
        updateSpecimenVisibility();
        saveSession();
    });

    document.getElementById('param-search').addEventListener('input', e => {
        renderPickerResults(e.target.value);
    });

    document.getElementById('bridge-spans-input').addEventListener('change', () => {
        recordUndo('Edit bridge spans');
        parseSpansInput();
        renderTableAndMap();
        saveSession();
    });

    const autoFinEl = document.getElementById('bridge-auto-finalize');
    if (autoFinEl) {
        autoFinEl.addEventListener('change', () => {
            state.autoFinalizeEnabled = !!autoFinEl.checked;
            if (state.autoFinalizeEnabled) applyAutoFinalize(true);
            saveSession();
            renderBridgeSpanControls();
            renderTableAndMap();
        });
    }

    const finThrEl = document.getElementById('bridge-finalize-threshold');
    if (finThrEl) {
        finThrEl.addEventListener('change', () => {
            const v = parseFloat(finThrEl.value);
            state.finalizeThreshold = isFinite(v) ? Math.max(5.0, Math.min(10.0, v)) : 9.0;
            finThrEl.value = state.finalizeThreshold.toFixed(1);
            if (state.autoFinalizeEnabled) applyAutoFinalize(true);
            saveSession();
            renderBridgeSpanControls();
            renderTableAndMap();
        });
    }

    const finMetBtn = document.getElementById('btn-finalize-met');
    if (finMetBtn) {
        finMetBtn.addEventListener('click', () => {
            const thr = Number(state.finalizeThreshold || 9.0);
            const best = spanBestScores();
            const met = [];
            for (const sp of state.bridgeSpans) {
                const key = String(sp);
                if (best[key] !== null && best[key] >= thr) {
                    delete state.spanManualOverride[key];
                    met.push(Number(sp));
                }
            }
            if (met.length === 0) {
                setStatus(`No bridge spans have reached score ≥ ${thr.toFixed(1)} yet.`);
                return;
            }
            recordUndo(`Finalize met spans (${met.join(', ')} mm)`);
            const exSet = new Set(state.excludedSpans.map(v => Number(v)));
            for (const sp of met) exSet.add(sp);
            state.excludedSpans = state.bridgeSpans.filter(sp => exSet.has(Number(sp)));
            const rem = activeBridgeSpans();
            setStatus(rem.length > 0
                ? `Finalized ${met.map(v => v + ' mm').join(', ')} (≥ ${thr.toFixed(1)}). Active spans: ${rem.join(', ')} mm.`
                : `Finalized ${met.map(v => v + ' mm').join(', ')} — all spans finalized! Ready to Derive Optimal Tiers.`);
            saveSession();
            renderBridgeSpanControls();
            renderTableAndMap();
        });
    }

    const enableAllSpansBtn = document.getElementById('btn-spans-enable-all');
    if (enableAllSpansBtn) {
        enableAllSpansBtn.addEventListener('click', () => {
            recordUndo('Re-enable all bridge spans');
            const thr = Number(state.finalizeThreshold || 9.0);
            const best = spanBestScores();
            state.excludedSpans = [];
            state.spanManualOverride = {};
            for (const sp of state.bridgeSpans) {
                const key = String(sp);
                if (best[key] !== null && best[key] >= thr)
                    state.spanManualOverride[key] = true;
            }
            saveSession();
            renderBridgeSpanControls();
            renderTableAndMap();
            setStatus(`Re-enabled all bridge spans (${state.bridgeSpans.join(', ')} mm).`);
        });
    }

    document.getElementById('bo-exploration').addEventListener('input', e => {
        document.getElementById('bo-exp-label').textContent = parseFloat(e.target.value).toFixed(2);
    });

    document.getElementById('btn-gen-doe').addEventListener('click', () => {
        const nPts = Math.max(4, Math.min(32, parseInt(document.getElementById('doe-count').value, 10) || 13));
        parseSpansInput();
        const activeSpans = activeBridgeSpans();
        if (state.specimenType === 'multi_span_bridge' && activeSpans.length === 0) {
            setStatus('All bridge spans are finalized/excluded. Check at least one span length before generating Batch 1.');
            return;
        }
        runBoOp('bo_init_doe', {
            params: state.params,
            nPoints: nPts,
            seed: 42
        }, (res) => {
            const pts = res.points || [];
            recordUndo(`Generate Initial Batch (${pts.length} pts)`);
            const dTune = tunableParams().length;
            const srcLabel = (dTune === 3 && pts.length === 13) ? 'BB' : (dTune === 2 && pts.length === 9 ? 'CCD' : 'DoE');
            state.samples = pts.map((x, idx) => ({
                id: idx + 1,
                batch: 1,
                source: srcLabel,
                x: x,
                score: null,
                spanScores: {},
                spans: (state.specimenType === 'multi_span_bridge' || hasContextParam()) ? activeSpans.slice() : undefined
            }));
            saveSession();
            renderTableAndMap();
            sendSpecimensToPlate(state.samples, true, activeSpans);
        });
    });

    document.getElementById('btn-suggest-bo').addEventListener('click', () => {
        const obs = collectObservations();
        if (obs.length < 2) {
            setStatus('Score at least 2 observations before requesting a Bayesian batch.');
            return;
        }
        const activeSpans = activeBridgeSpans();
        if ((hasContextParam() || state.specimenType === 'multi_span_bridge') && activeSpans.length === 0) {
            setStatus('All bridge spans are finalized/excluded. Click Derive Optimal Tiers or re-enable a span checkbox.');
            return;
        }
        const batchSize = parseInt(document.getElementById('bo-batch-size').value, 10) || 4;
        const exploration = parseFloat(document.getElementById('bo-exploration').value);
        const acquisition = document.getElementById('bo-acq').value || 'ei';
        const autoExpandEl = document.getElementById('bo-auto-expand');
        const autoExpandBounds = autoExpandEl ? !!autoExpandEl.checked : true;
        const fixedContexts = hasContextParam() ? activeSpans.map(sp => [sp]) : [];

        runBoOp('bo_fit_and_suggest', {
            params: state.params,
            observations: obs,
            batchSize: batchSize,
            acquisition: acquisition,
            exploration: exploration,
            autoExpandBounds: autoExpandBounds,
            fixedContexts: fixedContexts,
            seed: 100 + state.samples.length * 13,
            nozzleDiameter: state.nozzleDiameter,
            tunableKeys: state.tunableKeys
        }, (res) => {
            const suggs = res.suggestions || [];
            if (suggs.length === 0) return;
            const nextBatch = state.samples.reduce((m, s) => Math.max(m, s.batch || 1), 1) + 1;
            recordUndo(`Suggest Batch ${nextBatch} (${suggs.length} pts)`);

            const expansions = Array.isArray(res.boundExpansions) ? res.boundExpansions : [];
            if (expansions.length > 0 && Array.isArray(res.adaptedParams)) {
                const notes = [];
                for (const exp of expansions) {
                    const p = state.params[exp.paramIndex];
                    if (!p) continue;
                    p.min = roundTo(exp.newMin, 4);
                    p.max = roundTo(exp.newMax, 4);
                    p._expanded = true;
                    notes.push(`${p.label}: [${roundTo(exp.oldMin, 3)}..${roundTo(exp.oldMax, 3)}] -> [${roundTo(exp.newMin, 3)}..${roundTo(exp.newMax, 3)}]`);
                }
                renderParamList();
                if (notes.length > 0)
                    setStatus(`Auto-expanded search bounds: ${notes.join('; ')}`);
            }

            let nextId = state.samples.reduce((m, s) => Math.max(m, s.id || 0), 0) + 1;
            const added = suggs.map(s => ({
                id: nextId++,
                batch: nextBatch,
                source: 'BO',
                x: s.x,
                predictedMean: s.mean,
                predictedStd: s.std,
                score: null,
                spanScores: {},
                spans: (state.specimenType === 'multi_span_bridge' || hasContextParam()) ? activeSpans.slice() : undefined
            }));
            state.samples = state.samples.concat(added);
            saveSession();
            renderTableAndMap();
            sendSpecimensToPlate(added, true, activeSpans);
        });
    });

    document.getElementById('btn-derive-tiers').addEventListener('click', () => {
        const obs = collectObservations();
        const sortedSpans = (state.bridgeSpans || [5, 15, 30, 50]).slice().sort((a, b) => a - b);
        const curveSpans = [];
        for (let i = 0; i < sortedSpans.length; i++) {
            curveSpans.push(sortedSpans[i]);
            if (i + 1 < sortedSpans.length && (sortedSpans[i + 1] - sortedSpans[i]) >= 6)
                curveSpans.push(roundTo(0.5 * (sortedSpans[i] + sortedSpans[i + 1]), 1));
        }
        runBoOp('bo_derive_bridge_tiers', {
            params: state.params,
            observations: obs,
            shortSpan: sortedSpans[0] || 5.0,
            mediumSpan: sortedSpans[Math.floor(sortedSpans.length / 2)] || 15.0,
            longSpan: sortedSpans[sortedSpans.length - 1] || 50.0,
            curveSpans: curveSpans
        }, (res) => {
            state.derivedTiers = res;
            const fmt = (t) => {
                const v = t.values || {};
                return `Speed ${v.bridge_speed ?? '—'} mm/s, Flow ${v.bridge_flow != null ? Number(v.bridge_flow).toFixed(2) : '—'}, Dens ${v.bridge_density ?? '—'}%, Fan ${v.bridge_fan_speed ?? '—'}% (pred ${Number(t.mean).toFixed(1)})`;
            };
            const knots = Array.isArray(res.curveKnots) && res.curveKnots.length > 0 ? res.curveKnots : null;
            if (knots) {
                document.getElementById('derived-tiers-summary').innerHTML = knots
                    .map(k => `<b>${k.span} mm:</b> ${fmt(k)}`)
                    .join('<br>');
            } else {
                document.getElementById('derived-tiers-summary').innerHTML =
                    `<b>Short (4 mm):</b> ${fmt(res.shortTier)}<br>` +
                    `<b>Medium (12 mm):</b> ${fmt(res.mediumTier)}<br>` +
                    `<b>Long (35 mm):</b> ${fmt(res.longTier)}`;
            }
            document.getElementById('btn-apply-tiers').disabled = false;
            setStatus(`Derived smooth ${knots ? knots.length + '-knot ' : ''}bridge span curve from Contextual GP.`);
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
            longValues: state.derivedTiers.longTier.values,
            curveKnots: state.derivedTiers.curveKnots || [],
            interpolate: true
        });
    });

    document.getElementById('btn-reprint-batch').addEventListener('click', () => {
        if (state.samples.length === 0) return;
        const maxBatch = state.samples.reduce((m, s) => Math.max(m, s.batch || 1), 1);
        const latest = state.samples.filter(s => (s.batch || 1) === maxBatch);
        const batchSpans = (latest.length > 0 && Array.isArray(latest[0].spans) && latest[0].spans.length > 0)
            ? latest[0].spans
            : activeBridgeSpans();
        sendSpecimensToPlate(latest, true, batchSpans);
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
        if (state.samples.length === 0 && !state.loadedSetId) return;
        recordUndo('Reset Session');
        state.samples = [];
        state.excludedSpans = [];
        state.spanManualOverride = {};
        state.derivedTiers = null;
        state.loadedSetId = null;
        state.loadedSetMeta = null;
        document.getElementById('derived-tiers-summary').textContent = 'Score at least 2 multi-span coupons, then click Derive.';
        document.getElementById('btn-apply-tiers').disabled = true;
        renderBridgeSpanControls();
        renderTableAndMap();
        renderActiveContextAndValueSets();
        saveSession();
        setStatus('Session cleared.');
    });

    document.getElementById('btn-sync-context').addEventListener('click', () => {
        sendToHost({ command: 'get_active_context' });
        setStatus('Synced active filament, process, and layer height from OrcaSlicer.');
    });

    document.getElementById('btn-save-valueset').addEventListener('click', () => {
        const ctx = state.activeContext;
        const nameEl = document.getElementById('valueset-name');
        const defaultNames = {
            top_surface: 'Top Surface',
            multi_bridge: 'Bridges',
            seams: 'Seams',
            ironing: 'Ironing',
            overhangs: 'Overhangs',
            custom: 'Custom Calibration'
        };
        let name = (nameEl && nameEl.value ? nameEl.value.trim() : '');
        if (!name) {
            name = `${defaultNames[state.templateId] || state.templateId} (${Number(ctx.layerHeight || 0.2).toFixed(2)}mm)`;
            if (nameEl) nameEl.value = name;
        }

        const obs = collectObservations();
        const bestScore = obs.length > 0 ? obs.reduce((m, o) => Math.max(m, o.y), -Infinity) : null;

        // Reuse existing id only if the loaded set matches the active filament + process + layer height.
        let saveId = 'vs_' + Date.now() + '_' + Math.random().toString(36).slice(2, 7);
        if (state.loadedSetId && state.loadedSetMeta) {
            const v = evaluateValueSetValidity(state.loadedSetMeta, ctx);
            if (v.status === 'valid' && state.loadedSetMeta.filamentName === ctx.filamentName && state.loadedSetMeta.name === name) {
                saveId = state.loadedSetId;
            }
        }

        const valueSet = {
            id: saveId,
            name: name,
            savedAt: new Date().toISOString(),
            filamentName: ctx.filamentName,
            processName: ctx.processName,
            layerHeight: ctx.layerHeight,
            nozzleDiameter: ctx.nozzleDiameter,
            templateId: state.templateId,
            specimenType: state.specimenType,
            tileSize: state.tileSize,
            tileHeight: state.tileHeight,
            bridgeSpans: state.bridgeSpans.slice(),
            excludedSpans: state.excludedSpans.slice(),
            autoFinalizeEnabled: !!state.autoFinalizeEnabled,
            finalizeThreshold: Number(state.finalizeThreshold || 9.0),
            spanManualOverride: Object.assign({}, state.spanManualOverride),
            bridgeWidth: state.bridgeWidth,
            params: state.params.map(p => {
                const copy = Object.assign({}, p);
                delete copy._expanded;
                return copy;
            }),
            samples: state.samples.map(s => Object.assign({}, s)),
            derivedTiers: state.derivedTiers || null,
            summary: {
                sampleCount: state.samples.length,
                scoredObs: obs.length,
                bestScore: bestScore
            }
        };

        state.loadedSetId = saveId;
        state.loadedSetMeta = {
            name: name,
            filamentName: ctx.filamentName,
            processName: ctx.processName,
            layerHeight: ctx.layerHeight,
            nozzleDiameter: ctx.nozzleDiameter
        };
        saveSession();
        sendToHost({ command: 'save_value_set', valueSet: valueSet });
    });

    const undoBtn = document.getElementById('btn-undo');
    if (undoBtn) undoBtn.addEventListener('click', performUndo);
    const redoBtn = document.getElementById('btn-redo');
    if (redoBtn) redoBtn.addEventListener('click', performRedo);

    window.addEventListener('keydown', e => {
        const mod = e.ctrlKey || e.metaKey;
        if (!mod || e.altKey) return;
        const active = document.activeElement;
        const isTyping = active && (active.tagName === 'INPUT' || active.tagName === 'TEXTAREA' || active.isContentEditable);
        if (isTyping) return;
        const key = String(e.key || '').toLowerCase();
        if (key === 'z' && !e.shiftKey) {
            if (history && history.canUndo()) {
                e.preventDefault();
                performUndo();
            }
        } else if (key === 'y' || (key === 'z' && e.shiftKey)) {
            if (history && history.canRedo()) {
                e.preventDefault();
                performRedo();
            }
        }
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

            if (msg.activeContext && typeof msg.activeContext === 'object') {
                state.activeContext = Object.assign({}, state.activeContext, msg.activeContext);
                if (state.activeContext.nozzleDiameter)
                    state.nozzleDiameter = state.activeContext.nozzleDiameter;
            }

            if (msg.session && msg.session.version === 2 && Array.isArray(msg.session.params) && msg.session.params.length > 0) {
                state.templateId = msg.session.templateId || 'top_surface';
                state.specimenType = msg.session.specimenType || 'flat_tile';
                state.tileSize = msg.session.tileSize || 24;
                state.tileHeight = msg.session.tileHeight || 2.0;
                state.bridgeSpans = Array.isArray(msg.session.bridgeSpans) ? msg.session.bridgeSpans : [5, 15, 30, 50];
                state.excludedSpans = Array.isArray(msg.session.excludedSpans) ? msg.session.excludedSpans : [];
                state.autoFinalizeEnabled = (msg.session.autoFinalizeEnabled !== undefined) ? !!msg.session.autoFinalizeEnabled : true;
                state.finalizeThreshold = (typeof msg.session.finalizeThreshold === 'number' && isFinite(msg.session.finalizeThreshold)) ? msg.session.finalizeThreshold : 9.0;
                state.spanManualOverride = (msg.session.spanManualOverride && typeof msg.session.spanManualOverride === 'object') ? Object.assign({}, msg.session.spanManualOverride) : {};
                state.bridgeWidth = msg.session.bridgeWidth || 6;
                state.loadedSetId = msg.session.loadedSetId || null;
                state.loadedSetMeta = msg.session.loadedSetMeta || null;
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
            if (history) history.clear();
            updateHistoryButtons();
            renderActiveContextAndValueSets();
            return;
        }

        if (msg.cmd === 'active_context') {
            state.activeContext = Object.assign({}, state.activeContext, {
                filamentName: msg.filamentName || '',
                filamentIsUser: !!msg.filamentIsUser,
                processName: msg.processName || '',
                layerHeight: msg.layerHeight || 0.2,
                nozzleDiameter: msg.nozzleDiameter || state.nozzleDiameter,
                valueSets: Array.isArray(msg.valueSets) ? msg.valueSets : []
            });
            state.nozzleDiameter = state.activeContext.nozzleDiameter;
            state.hasPlateModels = !!msg.hasPlateModels;
            document.getElementById('nozzle-badge').textContent = `${state.nozzleDiameter.toFixed(2)} mm nozzle`;
            renderActiveContextAndValueSets();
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

    // 3D Cube & View Toggle Event Wiring
    (function initCubeInteractions() {
        const btn3d = document.getElementById('btn-view-3d');
        const btn2d = document.getElementById('btn-view-2d');
        const wrap3d = document.getElementById('cube-view-wrap');
        const wrap2d = document.getElementById('slices-view-wrap');

        function setVizMode(mode) {
            state.vizMode = mode;
            if (btn3d) btn3d.classList.toggle('active', mode === '3d');
            if (btn2d) btn2d.classList.toggle('active', mode === '2d');
            if (wrap3d) wrap3d.style.display = (mode === '3d') ? 'block' : 'none';
            if (wrap2d) wrap2d.style.display = (mode === '2d') ? 'grid' : 'none';
            if (mode === '3d') requestAnimationFrame(renderCube3D);
        }

        if (btn3d) btn3d.addEventListener('click', () => setVizMode('3d'));
        if (btn2d) btn2d.addEventListener('click', () => setVizMode('2d'));

        function refreshCubeGridsOnly() {
            const obs = collectObservations();
            let bestObs = null;
            for (const o of obs) if (!bestObs || o.y > bestObs.y) bestObs = o;
            const anchor = (bestObs && bestObs.x) ? bestObs.x.slice() : state.params.map(p => 0.5 * (p.min + p.max));
            requestGPGrids(obs, anchor);
            renderCube3D();
        }

        const axisHandlers = [
            ['cube-axis-x', 'xIdx'],
            ['cube-axis-y', 'yIdx'],
            ['cube-axis-z', 'zIdx']
        ];
        for (const [id, prop] of axisHandlers) {
            const el = document.getElementById(id);
            if (!el) continue;
            el.addEventListener('change', e => {
                state.cube[prop] = parseInt(e.target.value, 10);
                refreshCubeGridsOnly();
            });
        }

        const spanSel = document.getElementById('cube-span-select');
        if (spanSel) {
            spanSel.addEventListener('change', e => {
                state.cube.spanFilter = e.target.value;
                refreshCubeGridsOnly();
            });
        }

        const togglePairs = [
            ['cube-opt-walls', 'showWalls'],
            ['cube-opt-drops', 'showDrops'],
            ['cube-opt-labels', 'showLabels'],
            ['cube-opt-proposed', 'showProposed']
        ];
        for (const [id, prop] of togglePairs) {
            const el = document.getElementById(id);
            if (!el) continue;
            el.addEventListener('change', e => {
                state.cube[prop] = !!e.target.checked;
                renderCube3D();
            });
        }

        function setCam(yaw, pitch, zoom) {
            state.cube.yaw = yaw;
            state.cube.pitch = pitch;
            state.cube.zoom = zoom;
            renderCube3D();
        }
        const camButtons = [
            ['btn-cam-iso', -1.08, 0.42, 1.0],
            ['btn-cam-xy', -Math.PI / 2, 1.48, 1.0],
            ['btn-cam-xz', -Math.PI / 2, 0.04, 1.0],
            ['btn-cam-yz', 0.0, 0.04, 1.0]
        ];
        for (const [id, yaw, pitch, zoom] of camButtons) {
            const el = document.getElementById(id);
            if (el) el.addEventListener('click', () => setCam(yaw, pitch, zoom));
        }

        const cv = document.getElementById('cv-3d');
        if (cv) {
            cv.addEventListener('mousedown', e => {
                state.cube.dragging = true;
                state.cube.lastMouseX = e.clientX;
                state.cube.lastMouseY = e.clientY;
                const tt = document.getElementById('cube-tooltip');
                if (tt) tt.style.display = 'none';
            });
            window.addEventListener('mousemove', e => {
                if (!state.cube.dragging) return;
                const dx = e.clientX - state.cube.lastMouseX;
                const dy = e.clientY - state.cube.lastMouseY;
                state.cube.lastMouseX = e.clientX;
                state.cube.lastMouseY = e.clientY;
                state.cube.yaw -= dx * 0.011;
                state.cube.pitch = Math.max(-1.50, Math.min(1.50, state.cube.pitch + dy * 0.011));
                renderCube3D();
            });
            window.addEventListener('mouseup', () => {
                state.cube.dragging = false;
            });
            cv.addEventListener('mousemove', e => {
                if (state.cube.dragging) return;
                const rect = cv.getBoundingClientRect();
                updateCubeTooltip(e.clientX - rect.left, e.clientY - rect.top);
            });
            cv.addEventListener('mouseleave', () => {
                if (state.cube.hoveredKey !== null) {
                    state.cube.hoveredKey = null;
                    renderCube3D();
                }
                const tt = document.getElementById('cube-tooltip');
                if (tt) tt.style.display = 'none';
            });
            cv.addEventListener('wheel', e => {
                e.preventDefault();
                const factor = e.deltaY > 0 ? 0.92 : 1.08;
                state.cube.zoom = Math.max(0.55, Math.min(2.2, state.cube.zoom * factor));
                renderCube3D();
            }, { passive: false });
            cv.addEventListener('dblclick', () => setCam(-1.08, 0.42, 1.0));
        }

        window.addEventListener('resize', () => {
            if (state.vizMode === '3d') renderCube3D();
        });
    })();

    sendToHost({ command: 'ready' });
})();
