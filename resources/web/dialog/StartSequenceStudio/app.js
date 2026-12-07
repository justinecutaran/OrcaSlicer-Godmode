// Bambu Lab A1 Start Sequence Studio — Interactive Controller, Thermal Graph & C++ Bridge
(function () {
  "use strict";

  const Presets = window.A1Presets;
  const Parser = window.A1Parser;
  const Sim = window.A1Simulator;
  const Linter = window.A1Linter;
  const Scene3D = window.A1Scene3D;

  const state = {
    rawGcode: Presets.STOCK_A1_GCODE,
    resolvedGcode: "",
    placeholderError: "",
    printer: { model: "Bambu Lab A1", bed_x: 256, bed_y: 256, max_z: 256, is_a1: true },
    temps: { nozzle_init: 220, nozzle_other: 220, bed_init: 65, chamber: 0 },
    stages: [],
    lineToStage: {},
    sim: null,
    lint: { diagnostics: [], errorSegIds: new Set(), counts: { error: 0, warn: 0, info: 0 } },
    stockBaselineTime: 0,
    expandedStageIds: new Set(),
    selectedStageId: null,
    playing: false,
    playTime: 0,
    speed: 15,
    loop: false,
    evalSeq: 0,
    evalTimer: null
  };

  let scene3d = null;
  let lastFrameMs = performance.now();

  // C++ Host Bridge (OrcaSlicer WebViewHostDialog via window.wx.postMessage)
  function hasNativeHost() {
    return typeof window.wx !== "undefined" && typeof window.wx.postMessage === "function";
  }

  function postToHost(obj) {
    if (hasNativeHost()) {
      window.wx.postMessage(JSON.stringify(obj));
    }
  }

  function formatDuration(sec) {
    const s = Math.max(0, Math.round(sec || 0));
    const m = Math.floor(s / 60);
    const r = s % 60;
    return m + ":" + (r < 10 ? "0" : "") + r;
  }

  function computeStockBaseline() {
    const res = Presets.resolvePlaceholdersFallback(Presets.STOCK_A1_GCODE, state.temps);
    const sim = Sim.simulateGcode(res.resolved_gcode, { printer: state.printer });
    state.stockBaselineTime = sim.totalTime;
  }

  function requestEvaluateGcode(rawGcode) {
    if (hasNativeHost()) {
      postToHost({ cmd: "evaluate_gcode", raw_gcode: rawGcode, seq: ++state.evalSeq });
    } else {
      const res = Presets.resolvePlaceholdersFallback(rawGcode, state.temps);
      applyEvaluatedGcode(res.resolved_gcode, res.error);
    }
  }

  function applyEvaluatedGcode(resolvedGcode, errMsg) {
    state.resolvedGcode = resolvedGcode;
    state.placeholderError = errMsg || "";
    const statusEl = document.getElementById("placeholderStatus");
    if (statusEl) {
      statusEl.textContent = state.placeholderError ? ("Placeholder Error: " + state.placeholderError) : "Placeholders resolved OK";
      statusEl.style.color = state.placeholderError ? "var(--danger)" : "var(--ok)";
    }
    rebuildSimulation();
  }

  function rebuildFromRaw(rawGcode, keepCursor) {
    state.rawGcode = rawGcode;
    state.stages = Parser.parseStages(rawGcode);
    state.lineToStage = Parser.buildLineToStageMap(state.stages);
    if (!keepCursor) {
      const ed = document.getElementById("rawEditor");
      if (ed && ed.value !== rawGcode) ed.value = rawGcode;
    }
    renderStages();
    renderRawGutter();
    requestEvaluateGcode(rawGcode);
  }

  function rebuildFromStages() {
    state.rawGcode = Parser.serializeStages(state.stages);
    state.lineToStage = Parser.buildLineToStageMap(state.stages);
    const ed = document.getElementById("rawEditor");
    if (ed) ed.value = state.rawGcode;
    renderStages();
    renderRawGutter();
    requestEvaluateGcode(state.rawGcode);
  }

  function rebuildSimulation() {
    state.sim = Sim.simulateGcode(state.resolvedGcode, {
      printer: state.printer,
      lineToStage: state.lineToStage
    });
    state.lint = Linter.lintSequence(state.sim, {
      printer: state.printer,
      placeholderError: state.placeholderError
    });
    if (state.playTime > state.sim.totalTime) {
      state.playTime = 0;
    }
    if (scene3d) {
      scene3d.setPrinter(state.printer);
      scene3d.setSimulation(state.sim, state.lint.errorSegIds);
    }
    renderStageDurationsAndDots();
    renderTimeComparison();
    renderSafetyPill();
    renderStageTrack();
    renderLinterList();
    renderResolvedViewer();
    renderRawGutter();
    updateAtCurrentTime(0);
    drawThermalGraph();
  }

  function renderTimeComparison() {
    const pill = document.getElementById("timeComparePill");
    if (!pill || !state.sim) return;
    const base = state.stockBaselineTime || state.sim.totalTime;
    const cur = state.sim.totalTime;
    const diff = cur - base;
    const sign = diff <= 0 ? "-" : "+";
    const diffStr = sign + formatDuration(Math.abs(diff));
    pill.textContent = "Stock: " + formatDuration(base) + " → Current: " + formatDuration(cur) + "  [" + diffStr + "]";
  }

  function renderSafetyPill() {
    const pill = document.getElementById("safetyPill");
    if (!pill) return;
    const c = state.lint.counts;
    pill.textContent = c.error + " Error" + (c.error === 1 ? "" : "s") + " · " + c.warn + " Warning" + (c.warn === 1 ? "" : "s");
    pill.className = "pill " + (c.error > 0 ? "pill-err" : (c.warn > 0 ? "pill-warn" : "pill-ok"));
  }

  function buildStageParamUI(stage) {
    const body = document.createElement("div");
    body.className = "stage-body" + (state.expandedStageIds.has(stage.id) ? "" : " hidden");
    const p = stage.params || {};

    function addInput(label, key, type, val, full) {
      const f = document.createElement("div");
      f.className = "param-field" + (full ? " full" : "");
      const lbl = document.createElement("label");
      lbl.textContent = label;
      const inp = document.createElement("input");
      inp.type = type || "text";
      inp.value = val !== undefined ? val : "";
      inp.addEventListener("change", function () {
        const next = Object.assign({}, stage.params);
        next[key] = type === "number" ? parseFloat(inp.value) : inp.value;
        Parser.applyStageParams(stage, next);
        rebuildFromStages();
      });
      f.appendChild(lbl);
      f.appendChild(inp);
      body.appendChild(f);
    }

    function addCheck(label, key, checked) {
      const wrap = document.createElement("label");
      wrap.className = "param-check";
      const cb = document.createElement("input");
      cb.type = "checkbox";
      cb.checked = !!checked;
      cb.addEventListener("change", function () {
        const next = Object.assign({}, stage.params);
        next[key] = cb.checked;
        Parser.applyStageParams(stage, next);
        rebuildFromStages();
      });
      wrap.appendChild(cb);
      wrap.appendChild(document.createTextNode(label));
      body.appendChild(wrap);
    }

    if (stage.type === "preheat") {
      addInput("Nozzle Temp (°C or [var])", "nozzleTemp", "text", p.nozzleTemp);
      addInput("Bed Temp (°C or [var])", "bedTemp", "text", p.bedTemp);
      addCheck("Wait Bed (M190)", "waitBed", p.waitBed);
      addCheck("Wait Nozzle (M109)", "waitNozzle", p.waitNozzle);
    } else if (stage.type === "purge") {
      addInput("Purge Temp", "purgeTemp", "text", p.purgeTemp, true);
      addInput("Extrude Length (mm)", "extrudeLen", "number", p.extrudeLen);
      addInput("Wiper Flicks", "flickCount", "number", p.flickCount);
    } else if (stage.type === "nozzle_wipe") {
      addInput("Wipe Temp (°C)", "wipeTemp", "text", p.wipeTemp);
      addInput("Brush Passes", "passes", "number", p.passes);
    } else if (stage.type === "bed_leveling") {
      const f = document.createElement("div");
      f.className = "param-field full";
      const lbl = document.createElement("label");
      lbl.textContent = "Bed Leveling Mode";
      const sel = document.createElement("select");
      sel.innerHTML = '<option value="full_abl">Full Auto Bed Leveling (G29)</option><option value="load_mesh">Skip Probe & Load Saved Mesh (G29.2 S1)</option>';
      sel.value = p.mode || "full_abl";
      sel.addEventListener("change", function () {
        Parser.applyStageParams(stage, { mode: sel.value });
        rebuildFromStages();
      });
      f.appendChild(lbl);
      f.appendChild(sel);
      body.appendChild(f);
    } else if (stage.type === "prime_line") {
      addInput("Start X (mm)", "startX", "number", p.startX);
      addInput("End X (mm)", "endX", "number", p.endX);
      addInput("Line Y (mm)", "lineY", "number", p.lineY);
      addInput("Extrude (mm)", "extrudeLen", "number", p.extrudeLen);
    } else {
      const note = document.createElement("div");
      note.className = "param-field full";
      note.innerHTML = '<label>Raw Block Lines (' + stage.lines.length + ') — edit in Raw G-Code tab</label>';
      body.appendChild(note);
    }

    return body;
  }

  let dragSrcIdx = -1;

  function renderStages() {
    const list = document.getElementById("stageList");
    if (!list) return;
    list.innerHTML = "";

    state.stages.forEach(function (st, idx) {
      const meta = Parser.STAGE_META[st.type] || Parser.STAGE_META.custom;
      const card = document.createElement("div");
      card.className = "stage-card" + (st.enabled ? "" : " disabled");
      card.dataset.stageId = st.id;
      card.style.borderLeftColor = meta.color;
      card.draggable = true;

      card.addEventListener("dragstart", function (e) {
        dragSrcIdx = idx;
        e.dataTransfer.effectAllowed = "move";
      });
      card.addEventListener("dragover", function (e) {
        e.preventDefault();
        card.classList.add("drag-over");
      });
      card.addEventListener("dragleave", function () { card.classList.remove("drag-over"); });
      card.addEventListener("drop", function (e) {
        e.preventDefault();
        card.classList.remove("drag-over");
        if (dragSrcIdx >= 0 && dragSrcIdx !== idx) {
          state.stages = Parser.reorderStages(state.stages, dragSrcIdx, idx);
          rebuildFromStages();
        }
        dragSrcIdx = -1;
      });

      const head = document.createElement("div");
      head.className = "stage-card-head";

      const grip = document.createElement("span");
      grip.className = "stage-grip";
      grip.textContent = "⋮⋮";

      const sw = document.createElement("label");
      sw.className = "sw";
      const cb = document.createElement("input");
      cb.type = "checkbox";
      cb.checked = st.enabled;
      cb.addEventListener("change", function () {
        Parser.setStageEnabled(st, cb.checked);
        rebuildFromStages();
      });
      const slider = document.createElement("span");
      slider.className = "sw-slider";
      sw.appendChild(cb);
      sw.appendChild(slider);

      const title = document.createElement("span");
      title.className = "stage-title";
      title.textContent = meta.icon + " " + st.title;
      title.addEventListener("click", function () {
        jumpToStage(st.id);
      });

      const dot = document.createElement("span");
      dot.className = "lint-dot";
      dot.style.display = "none";
      dot.dataset.dotStage = st.id;

      const dur = document.createElement("span");
      dur.className = "stage-dur";
      dur.dataset.durStage = st.id;
      dur.textContent = st.enabled ? "0:00" : "OFF";

      const expBtn = document.createElement("button");
      expBtn.className = "stage-expand-btn";
      expBtn.textContent = state.expandedStageIds.has(st.id) ? "▾" : "▸";
      expBtn.title = "Edit stage parameters";
      expBtn.addEventListener("click", function () {
        if (state.expandedStageIds.has(st.id)) state.expandedStageIds.delete(st.id);
        else state.expandedStageIds.add(st.id);
        renderStages();
        renderStageDurationsAndDots();
      });

      const delBtn = document.createElement("button");
      delBtn.className = "stage-del-btn";
      delBtn.textContent = "×";
      delBtn.title = "Remove stage";
      delBtn.addEventListener("click", function () {
        state.stages.splice(idx, 1);
        rebuildFromStages();
      });

      head.appendChild(grip);
      head.appendChild(sw);
      head.appendChild(title);
      head.appendChild(dot);
      head.appendChild(dur);
      head.appendChild(expBtn);
      head.appendChild(delBtn);

      card.appendChild(head);
      card.appendChild(buildStageParamUI(st));
      list.appendChild(card);
    });
  }

  function renderStageDurationsAndDots() {
    const durs = (state.sim && state.sim.stageDurations) || {};
    const stageSeverity = {};
    for (const d of state.lint.diagnostics) {
      if (!d.stageId) continue;
      const cur = stageSeverity[d.stageId];
      if (d.severity === "error" || (d.severity === "warn" && cur !== "error") || !cur) {
        stageSeverity[d.stageId] = d.severity;
      }
    }
    state.stages.forEach(function (st) {
      const durEl = document.querySelector('[data-dur-stage="' + st.id + '"]');
      if (durEl) {
        durEl.textContent = st.enabled ? formatDuration(durs[st.id] || 0) : "OFF";
      }
      const dotEl = document.querySelector('[data-dot-stage="' + st.id + '"]');
      if (dotEl) {
        const sev = stageSeverity[st.id];
        if (sev) {
          dotEl.style.display = "inline-block";
          dotEl.className = "lint-dot " + (sev === "error" ? "err" : (sev === "warn" ? "warn" : "info"));
        } else {
          dotEl.style.display = "none";
        }
      }
    });
  }

  function renderStageTrack() {
    const track = document.getElementById("stageTrack");
    if (!track || !state.sim) return;
    track.innerHTML = "";
    const total = Math.max(0.01, state.sim.totalTime);
    const durs = state.sim.stageDurations || {};
    state.stages.forEach(function (st) {
      if (!st.enabled) return;
      const d = durs[st.id] || 0;
      if (d <= 0) return;
      const meta = Parser.STAGE_META[st.type] || Parser.STAGE_META.custom;
      const segEl = document.createElement("div");
      segEl.className = "stage-seg";
      segEl.style.width = ((d / total) * 100) + "%";
      segEl.style.background = meta.color;
      segEl.title = st.title + " (" + formatDuration(d) + ")";
      track.appendChild(segEl);
    });
    const ph = document.createElement("div");
    ph.id = "stagePlayhead";
    ph.className = "stage-playhead";
    track.appendChild(ph);
  }

  function renderLinterList() {
    const list = document.getElementById("linterList");
    const sum = document.getElementById("linterSummary");
    if (!list) return;
    list.innerHTML = "";
    const diags = state.lint.diagnostics;
    if (sum) sum.textContent = diags.length + " issue" + (diags.length === 1 ? "" : "s");
    if (diags.length === 0) {
      list.innerHTML = '<div class="muted-small" style="padding:8px;">All Bambu A1 hardware safety checks passed.</div>';
      return;
    }
    diags.forEach(function (d) {
      const item = document.createElement("div");
      item.className = "diag-item";
      item.innerHTML =
        '<span class="diag-badge ' + d.severity + '">' + d.code + '</span>' +
        '<div class="diag-msg"><div>L' + d.lineNumber + ': ' + escapeHtml(d.message) + '</div>' +
        (d.fixHint ? '<div class="diag-hint">' + escapeHtml(d.fixHint) + '</div>' : '') +
        '</div>';
      item.addEventListener("click", function () {
        state.playing = false;
        updatePlayButton();
        state.playTime = d.t || 0;
        updateAtCurrentTime(0);
        highlightLine(d.lineNumber);
      });
      list.appendChild(item);
    });
  }

  function escapeHtml(s) {
    return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
  }

  function renderRawGutter() {
    const gutter = document.getElementById("rawGutter");
    if (!gutter) return;
    const lines = state.rawGcode.split("\n");
    const diagByLine = {};
    for (const d of state.lint.diagnostics) {
      if (!diagByLine[d.lineNumber] || d.severity === "error") diagByLine[d.lineNumber] = d.severity;
    }
    let html = "";
    for (let i = 1; i <= lines.length; i++) {
      const cls = diagByLine[i] === "error" ? " err" : (diagByLine[i] === "warn" ? " warn" : "");
      html += '<div class="g-line' + cls + '" data-gln="' + i + '">' + i + '</div>';
    }
    gutter.innerHTML = html;
  }

  function renderResolvedViewer() {
    const el = document.getElementById("resolvedViewer");
    if (!el) return;
    const lines = state.resolvedGcode.split("\n");
    const errLines = new Set();
    for (const d of state.lint.diagnostics) {
      if (d.severity === "error") errLines.add(d.lineNumber);
    }
    let html = "";
    for (let i = 0; i < lines.length; i++) {
      const ln = i + 1;
      const raw = lines[i];
      const semi = raw.indexOf(";");
      const cmd = semi >= 0 ? raw.slice(0, semi) : raw;
      const cmt = semi >= 0 ? raw.slice(semi) : "";
      html += '<div class="ro-line' + (errLines.has(ln) ? ' err' : '') + '" data-rln="' + ln + '">' +
        '<span class="ro-ln">' + ln + '</span>' +
        '<span><span class="ro-cmd">' + escapeHtml(cmd) + '</span><span class="ro-cmt">' + escapeHtml(cmt) + '</span></span></div>';
    }
    el.innerHTML = html;
  }

  function highlightLine(lineNumber) {
    const hint = document.getElementById("rawLineHint");
    if (hint) hint.textContent = "Line " + lineNumber;
    document.querySelectorAll(".g-line.active").forEach(function (n) { n.classList.remove("active"); });
    const g = document.querySelector('.g-line[data-gln="' + lineNumber + '"]');
    if (g) g.classList.add("active");
    document.querySelectorAll(".ro-line.active").forEach(function (n) { n.classList.remove("active"); });
    const r = document.querySelector('.ro-line[data-rln="' + lineNumber + '"]');
    if (r) {
      r.classList.add("active");
    }
  }

  function jumpToStage(stageId) {
    if (!state.sim) return;
    for (let i = 0; i < state.sim.segments.length; i++) {
      if (state.sim.segments[i].stageId === stageId) {
        state.playTime = state.sim.segments[i].tStart;
        updateAtCurrentTime(0);
        return;
      }
    }
  }

  function updateAtCurrentTime(dtSec) {
    if (!state.sim) return;
    const sample = Sim.sampleAtTime(state.sim, state.playTime);
    if (scene3d) scene3d.updateState(sample, dtSec);

    const stObj = state.stages.find(function (s) { return s.id === sample.stageId; });
    document.getElementById("hudStage").textContent = stObj ? stObj.title : (sample.type.toUpperCase());
    document.getElementById("hudX").textContent = sample.p[0].toFixed(1);
    document.getElementById("hudY").textContent = sample.p[1].toFixed(1);
    document.getElementById("hudZ").textContent = sample.p[2].toFixed(2);
    document.getElementById("hudNoz").textContent = Math.round(sample.nozzleTemp) + "°C / " + Math.round(sample.nozzleTarget) + "°";
    document.getElementById("hudBed").textContent = Math.round(sample.bedTemp) + "°C / " + Math.round(sample.bedTarget) + "°";
    document.getElementById("hudFan").textContent = sample.fanPct + "%";

    const ratio = state.sim.totalTime > 0 ? (state.playTime / state.sim.totalTime) : 0;
    document.getElementById("timeSlider").value = Math.round(ratio * 1000);
    const ph = document.getElementById("stagePlayhead");
    if (ph) ph.style.left = (ratio * 100) + "%";
    document.getElementById("timeReadout").textContent = formatDuration(state.playTime) + " / " + formatDuration(state.sim.totalTime);

    document.querySelectorAll(".stage-card.active-play").forEach(function (c) { c.classList.remove("active-play"); });
    if (sample.stageId) {
      const card = document.querySelector('.stage-card[data-stage-id="' + sample.stageId + '"]');
      if (card) card.classList.add("active-play");
    }
    if (sample.lineNumber) highlightLine(sample.lineNumber);
  }

  function drawThermalGraph() {
    const canvas = document.getElementById("thermalCanvas");
    if (!canvas || !state.sim) return;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const w = Math.max(10, Math.floor(canvas.clientWidth * dpr));
    const h = Math.max(10, Math.floor(canvas.clientHeight * dpr));
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
    }
    const ctx = canvas.getContext("2d");
    ctx.clearRect(0, 0, w, h);

    const padL = 32 * dpr, padR = 10 * dpr, padT = 8 * dpr, padB = 18 * dpr;
    const gw = w - padL - padR;
    const gh = h - padT - padB;
    const total = Math.max(0.1, state.sim.totalTime);
    const maxTemp = 280;
    const maxZ = 60;

    // Grid lines
    ctx.strokeStyle = "rgba(148,163,184,0.18)";
    ctx.lineWidth = 1;
    ctx.fillStyle = "#94a3b8";
    ctx.font = (10 * dpr) + "px monospace";
    [0, 100, 200, 260].forEach(function (temp) {
      const y = padT + gh * (1 - temp / maxTemp);
      ctx.beginPath(); ctx.moveTo(padL, y); ctx.lineTo(padL + gw, y); ctx.stroke();
      ctx.fillText(temp + "°", 3 * dpr, y + 3 * dpr);
    });

    const samples = 140;
    function plotCurve(color, dashed, fn) {
      ctx.strokeStyle = color;
      ctx.lineWidth = 1.8 * dpr;
      ctx.setLineDash(dashed ? [4 * dpr, 3 * dpr] : []);
      ctx.beginPath();
      for (let i = 0; i <= samples; i++) {
        const t = (i / samples) * total;
        const s = Sim.sampleAtTime(state.sim, t);
        const x = padL + (i / samples) * gw;
        const v = Math.max(0, Math.min(1, fn(s)));
        const y = padT + gh * (1 - v);
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.stroke();
      ctx.setLineDash([]);
    }

    plotCurve("#94a3b8", true, function (s) { return s.p[2] / maxZ; });
    plotCurve("#60a5fa", false, function (s) { return s.bedTemp / maxTemp; });
    plotCurve("#fb923c", false, function (s) { return s.nozzleTemp / maxTemp; });

    // Vertical synced playhead
    const px = padL + (state.playTime / total) * gw;
    ctx.strokeStyle = "#ffffff";
    ctx.lineWidth = 1.5 * dpr;
    ctx.beginPath(); ctx.moveTo(px, padT); ctx.lineTo(px, padT + gh); ctx.stroke();
  }

  function updatePlayButton() {
    const btn = document.getElementById("btnPlayPause");
    if (btn) btn.textContent = state.playing ? "⏸" : "▶";
  }

  function animate(now) {
    const dt = Math.min(0.05, Math.max(0.001, (now - lastFrameMs) / 1000));
    lastFrameMs = now;
    if (state.playing && state.sim && state.sim.totalTime > 0) {
      state.playTime += dt * state.speed;
      if (state.playTime >= state.sim.totalTime) {
        if (state.loop) {
          state.playTime = 0;
        } else {
          state.playTime = state.sim.totalTime;
          state.playing = false;
          updatePlayButton();
        }
      }
      updateAtCurrentTime(dt);
      drawThermalGraph();
    } else if (scene3d) {
      scene3d.updateState(scene3d.state, dt);
    }
    if (scene3d) scene3d.render();
    requestAnimationFrame(animate);
  }

  // Global entry point invoked by C++ WebViewHostDialog::call_web_handler(payload, "HandleStudio")
  window.HandleStudio = function (msg) {
    if (!msg || !msg.cmd) return;
    if (msg.cmd === "init") {
      if (msg.printer) state.printer = Object.assign(state.printer, msg.printer);
      if (msg.temps) state.temps = Object.assign(state.temps, msg.temps);
      const lbl = document.getElementById("printerLabel");
      if (lbl) {
        lbl.textContent = (state.printer.model || "Printer") + " (" +
          Math.round(state.printer.bed_x) + "×" + Math.round(state.printer.bed_y) + "×" + Math.round(state.printer.max_z) + ")";
      }
      computeStockBaseline();
      const initialRaw = (msg.raw_gcode && msg.raw_gcode.trim().length > 0) ? msg.raw_gcode : Presets.STOCK_A1_GCODE;
      state.rawGcode = initialRaw;
      state.stages = Parser.parseStages(initialRaw);
      state.lineToStage = Parser.buildLineToStageMap(state.stages);
      document.getElementById("rawEditor").value = initialRaw;
      renderStages();
      if (msg.resolved_gcode !== undefined) {
        applyEvaluatedGcode(msg.resolved_gcode, msg.placeholder_error || "");
      } else {
        requestEvaluateGcode(initialRaw);
      }
    } else if (msg.cmd === "evaluated") {
      applyEvaluatedGcode(msg.resolved_gcode || "", msg.error || "");
    }
  };

  function initUI() {
    // Populate presets dropdown
    const pSel = document.getElementById("presetSelect");
    Presets.PRESETS.forEach(function (p) {
      const opt = document.createElement("option");
      opt.value = p.id;
      opt.textContent = p.name;
      pSel.appendChild(opt);
    });
    pSel.addEventListener("change", function () {
      const found = Presets.PRESETS.find(function (p) { return p.id === pSel.value; });
      if (found) {
        state.playTime = 0;
        rebuildFromRaw(found.gcode, false);
      }
    });

    // Populate "+ Add Stage" dropdown
    const aSel = document.getElementById("addStageType");
    Object.keys(Presets.STAGE_TEMPLATES).forEach(function (k) {
      const opt = document.createElement("option");
      opt.value = k;
      opt.textContent = Presets.STAGE_TEMPLATES[k].title;
      aSel.appendChild(opt);
    });
    document.getElementById("btnAddStage").addEventListener("click", function () {
      const tpl = Presets.STAGE_TEMPLATES[aSel.value] || Presets.STAGE_TEMPLATES.custom;
      const parsed = Parser.parseStages(tpl.gcode);
      if (parsed.length > 0) {
        parsed[0].id = "stage_" + (Date.now() % 100000);
        state.stages.push(parsed[0]);
        state.expandedStageIds.add(parsed[0].id);
        rebuildFromStages();
      }
    });

    // Mode tabs
    document.querySelectorAll(".tab-btn").forEach(function (btn) {
      btn.addEventListener("click", function () {
        document.querySelectorAll(".tab-btn").forEach(function (b) { b.classList.remove("active"); });
        document.querySelectorAll(".tab-panel").forEach(function (p) { p.classList.remove("active"); });
        btn.classList.add("active");
        const target = btn.dataset.tab === "stages" ? "tabStages" : (btn.dataset.tab === "raw" ? "tabRaw" : "tabResolved");
        document.getElementById(target).classList.add("active");
      });
    });

    // Raw G-code editor debounced live sync (250ms) + gutter scroll sync
    const rawEd = document.getElementById("rawEditor");
    const gutter = document.getElementById("rawGutter");
    rawEd.addEventListener("scroll", function () { gutter.scrollTop = rawEd.scrollTop; });
    rawEd.addEventListener("input", function () {
      clearTimeout(state.evalTimer);
      state.evalTimer = setTimeout(function () {
        rebuildFromRaw(rawEd.value, true);
      }, 250);
    });

    // Resizable sidebar
    const resizer = document.getElementById("paneResizer");
    const leftPane = document.getElementById("leftPane");
    let resizing = false;
    resizer.addEventListener("pointerdown", function (e) {
      resizing = true;
      resizer.setPointerCapture(e.pointerId);
    });
    resizer.addEventListener("pointermove", function (e) {
      if (!resizing) return;
      const w = Math.max(280, Math.min(650, e.clientX));
      leftPane.style.width = w + "px";
      drawThermalGraph();
    });
    resizer.addEventListener("pointerup", function () { resizing = false; });

    // 3D Scene
    scene3d = new Scene3D(document.getElementById("sceneCanvas"), { printer: state.printer });

    document.querySelectorAll("[data-cam]").forEach(function (btn) {
      btn.addEventListener("click", function () { scene3d.setCameraPreset(btn.dataset.cam); });
    });
    document.querySelectorAll("[data-layer]").forEach(function (cb) {
      cb.addEventListener("change", function () { scene3d.setLayer(cb.dataset.layer, cb.checked); });
    });

    // Transport controls
    document.getElementById("btnResetPlay").addEventListener("click", function () {
      state.playTime = 0;
      updateAtCurrentTime(0);
      drawThermalGraph();
    });
    document.getElementById("btnPlayPause").addEventListener("click", function () {
      if (state.sim && state.playTime >= state.sim.totalTime) state.playTime = 0;
      state.playing = !state.playing;
      updatePlayButton();
    });
    document.getElementById("btnStepLine").addEventListener("click", function () {
      if (!state.sim || state.sim.segments.length === 0) return;
      state.playing = false;
      updatePlayButton();
      const cur = Sim.sampleAtTime(state.sim, state.playTime);
      const nextIdx = Math.min(state.sim.segments.length - 1, (cur.segmentIndex || 0) + 1);
      state.playTime = state.sim.segments[nextIdx].tStart + 0.001;
      updateAtCurrentTime(0);
      drawThermalGraph();
    });
    document.getElementById("speedSelect").addEventListener("change", function (e) {
      state.speed = parseFloat(e.target.value) || 15;
    });
    document.getElementById("chkLoop").addEventListener("change", function (e) {
      state.loop = e.target.checked;
    });

    const slider = document.getElementById("timeSlider");
    slider.addEventListener("input", function () {
      if (!state.sim) return;
      state.playTime = (parseFloat(slider.value) / 1000) * state.sim.totalTime;
      updateAtCurrentTime(0);
      drawThermalGraph();
    });

    document.getElementById("stageTrack").addEventListener("click", function (e) {
      if (!state.sim) return;
      const rect = e.currentTarget.getBoundingClientRect();
      const frac = Math.max(0, Math.min(1, (e.clientX - rect.left) / Math.max(1, rect.width)));
      state.playTime = frac * state.sim.totalTime;
      updateAtCurrentTime(0);
      drawThermalGraph();
    });

    // Import / Export .gcode
    const fileInput = document.getElementById("fileImportInput");
    document.getElementById("btnImportGcode").addEventListener("click", function () { fileInput.click(); });
    fileInput.addEventListener("change", function () {
      const f = fileInput.files && fileInput.files[0];
      if (!f) return;
      const reader = new FileReader();
      reader.onload = function () {
        state.playTime = 0;
        rebuildFromRaw(String(reader.result || ""), false);
      };
      reader.readAsText(f);
      fileInput.value = "";
    });
    document.getElementById("btnExportGcode").addEventListener("click", function () {
      const blob = new Blob([state.rawGcode], { type: "text/plain" });
      const a = document.createElement("a");
      a.href = URL.createObjectURL(blob);
      a.download = "a1_start_sequence.gcode";
      a.click();
      setTimeout(function () { URL.revokeObjectURL(a.href); }, 1000);
    });

    // Footer actions
    document.getElementById("btnResetStock").addEventListener("click", function () {
      pSel.value = "stock_a1";
      state.playTime = 0;
      rebuildFromRaw(Presets.STOCK_A1_GCODE, false);
    });
    document.getElementById("btnCopyGcode").addEventListener("click", function () {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(state.rawGcode).catch(function () {});
      }
    });
    document.getElementById("btnCancel").addEventListener("click", function () {
      postToHost({ cmd: "close" });
    });

    const errBanner = document.getElementById("errorBanner");
    document.getElementById("btnApply").addEventListener("click", function () {
      if (state.lint.counts.error > 0) {
        document.getElementById("errorBannerText").textContent =
          "Safety Linter found " + state.lint.counts.error + " critical error(s). Review them before printing, or confirm to apply anyway.";
        errBanner.classList.remove("hidden");
        return;
      }
      postToHost({ cmd: "apply_gcode", raw_gcode: state.rawGcode });
    });
    document.getElementById("btnForceApply").addEventListener("click", function () {
      errBanner.classList.add("hidden");
      postToHost({ cmd: "apply_gcode", raw_gcode: state.rawGcode });
    });
    document.getElementById("btnDismissBanner").addEventListener("click", function () {
      errBanner.classList.add("hidden");
    });

    window.addEventListener("resize", drawThermalGraph);

    // Boot: notify C++ host if embedded, otherwise run standalone with Stock A1 sample!
    computeStockBaseline();
    if (hasNativeHost()) {
      postToHost({ cmd: "ready" });
    } else {
      rebuildFromRaw(Presets.STOCK_A1_GCODE, false);
    }

    requestAnimationFrame(animate);
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", initUI);
  } else {
    initUI();
  }
})();
