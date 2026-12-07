// Bambu Lab A1 Start Sequence Studio — Bidirectional G-Code <-> Stage Block Parser & Serializer
// Lossless two-way sync: preserves comments, placeholders, and disabled blocks via `; [STUDIO_DISABLED] `.
(function (root) {
  "use strict";

  const DISABLED_PREFIX = "; [STUDIO_DISABLED] ";
  const DISABLED_PREFIX_TRIMMED = "; [STUDIO_DISABLED]";

  const STAGE_META = {
    init:         { label: "Machine Init",        color: "#64748b", icon: "⚙" },
    preheat:      { label: "Preheat",             color: "#f97316", icon: "🔥" },
    homing:       { label: "Homing (G28)",        color: "#38bdf8", icon: "⌂" },
    vibration:    { label: "Vibration Check",     color: "#a855f7", icon: "〰" },
    ams_load:     { label: "AMS Lite Load",       color: "#ec4899", icon: "⇄" },
    purge:        { label: "Purge Wiper",         color: "#d946ef", icon: "●" },
    nozzle_wipe:  { label: "Rear Nozzle Wipe",    color: "#eab308", icon: "≋" },
    bed_leveling: { label: "Bed Leveling (G29)",  color: "#3b82f6", icon: "⊞" },
    flow_cal:     { label: "Flow Calibration",    color: "#14b8a6", icon: "≈" },
    prime_line:   { label: "Prime Line",          color: "#22c55e", icon: "━" },
    custom:       { label: "Custom Block",        color: "#94a3b8", icon: "✎" }
  };

  function stripComment(line) {
    const idx = line.indexOf(";");
    return (idx >= 0 ? line.slice(0, idx) : line).trim();
  }

  function isDisabledLine(line) {
    return line.startsWith(DISABLED_PREFIX) || line === DISABLED_PREFIX_TRIMMED;
  }

  function unwrapDisabledLine(line) {
    if (line.startsWith(DISABLED_PREFIX)) return line.slice(DISABLED_PREFIX.length);
    if (line === DISABLED_PREFIX_TRIMMED) return "";
    return line;
  }

  function wrapDisabledLine(line) {
    return line.length === 0 ? DISABLED_PREFIX_TRIMMED : DISABLED_PREFIX + line;
  }

  function isHeaderComment(rawLine) {
    const t = rawLine.trim();
    return /^;={3,}/.test(t) || /^;\s*-{4,}/.test(t) || /^;\s*\[STAGE[:\]]/i.test(t);
  }

  function extractHeaderTitle(rawLine) {
    const t = rawLine.trim();
    const cleaned = t
      .replace(/^;+\s*/, "")
      .replace(/^=+\s*/, "")
      .replace(/\s*=+$/, "")
      .replace(/^-+\s*/, "")
      .replace(/\s*-+$/, "")
      .trim();
    return cleaned || "";
  }

  function classifyBlock(lines, headerTitle) {
    const titleLow = (headerTitle || "").toLowerCase();
    const activeLines = lines.map(unwrapDisabledLine);
    const codeLines = activeLines.map(stripComment).filter(Boolean);
    const joined = codeLines.join("\n").toUpperCase();

    // Title & distinctive Bambu A1 command heuristics in priority order
    if (/auto\s*extrude\s*cali|flow\s*(dyn|cal|k-?factor)/.test(titleLow) || /\bM983(?:\.[34])?\b|\bM984\b/.test(joined)) {
      return "flow_cal";
    }
    if (/mech\s*mode|vibrat|reson|cog\s*noise/.test(titleLow) || /\bM970(?:\.[23])?\b|\bM974\b|MECH_MODE_FAST_CHECK/.test(joined)) {
      return "vibration";
    }
    if (/\bwipe\b|brush|scrub|clean\s*nozzle|steel\s*tab/.test(titleLow)) {
      return "nozzle_wipe";
    }
    if (/bed\s*level|mesh|\babl\b/.test(titleLow) || /\bG29\b(?!\.[124])/.test(joined)) {
      return "bed_leveling";
    }
    if (/prime|load\s*line|intro\s*line|purge\s*line/.test(titleLow)) {
      return "prime_line";
    }
    if (/purge|poop|flush|wiper/.test(titleLow) && !/\bams\b/.test(titleLow)) {
      return "purge";
    }
    if (/\bams\b|filament\s*load|cutter|prepare\s*print\s*temp/.test(titleLow) || /\bM620\b|\bM621\b/.test(joined)) {
      return "ams_load";
    }
    if (/\bG28\b/.test(joined) && !/\bG29\b(?!\.[124])/.test(joined) && !/purge|wipe|prime/.test(titleLow)) {
      return "homing";
    }
    if (/preheat|start\s*to\s*heat|heatbed|warm/.test(titleLow)) {
      return "preheat";
    }
    if (/\bM975\b|\bM982\.2\b/.test(joined) && !/init|reset|finalize|offset|light|sensor/.test(titleLow)) {
      return "vibration";
    }

    // Coordinate heuristics when headers are absent
    const hasNegX = /X\s*-\d/.test(joined);
    const hasPosE = /E\s*(?:\d|\.\d)/.test(joined);
    const hasRearY = /Y\s*(?:25[5-9]|26\d)/.test(joined);
    const hasFrontY = /Y\s*(?:-0\.5|[0-9](?:\.\d+)?|1[0-5](?:\.\d+)?)\b/.test(joined);

    if (hasNegX && hasPosE) return "purge";
    if (hasRearY && !hasPosE) return "nozzle_wipe";
    if (hasFrontY && hasPosE && /\bG[01]\b/.test(joined)) return "prime_line";

    if (/init|start|machine|reset|offset|finalize/.test(titleLow) && !hasPosE && !/\bG28\b/.test(joined)) return "init";

    // Pure heating block (M104/M109/M140/M190 without motion)
    if (codeLines.length > 0 && codeLines.every(function (l) { return /^(?:M104|M109|M140|M190|M1002|G4)\b/i.test(l); })) {
      if (/\b(?:M104|M109|M140|M190)\b/.test(joined)) return "preheat";
    }
    // Pure mesh toggle block
    if (codeLines.length > 0 && codeLines.every(function (l) { return /^(?:G29\.2|M1002)\b/i.test(l); })) {
      return "bed_leveling";
    }
    // Pure init block
    if (codeLines.length > 0 && codeLines.every(function (l) { return /^(?:G90|G91|M82|M83|G21|M220|M221|M1002|G29\.[124]|G392|M9833\.2|M960|M106|M975|M1007|M211|T1000)\b/i.test(l); })) {
      return "init";
    }

    return "custom";
  }

  function extractStageParams(type, rawLines) {
    const lines = rawLines.map(unwrapDisabledLine);
    const params = {};

    if (type === "preheat") {
      let nozzleTemp = null, bedTemp = null, parallel = false, waitBed = false, waitNozzle = false;
      for (const l of lines) {
        const c = stripComment(l);
        const m104 = c.match(/^M104\b.*\bS([^\s;]+)/i);
        const m109 = c.match(/^M109\b.*\bS([^\s;]+)/i);
        const m140 = c.match(/^M140\b.*\bS([^\s;]+)/i);
        const m190 = c.match(/^M190\b.*\bS([^\s;]+)/i);
        if (m104) { nozzleTemp = m104[1]; parallel = true; }
        if (m109) { nozzleTemp = m109[1]; waitNozzle = true; }
        if (m140) { bedTemp = m140[1]; }
        if (m190) { bedTemp = m190[1]; waitBed = true; }
      }
      params.nozzleTemp = nozzleTemp !== null ? nozzleTemp : "140";
      params.bedTemp = bedTemp !== null ? bedTemp : "[bed_temperature_initial_layer_single]";
      params.waitBed = waitBed;
      params.waitNozzle = waitNozzle;
      params.parallel = parallel;
    } else if (type === "purge") {
      let extrudeLen = 0, flicks = 0, purgeTemp = "[nozzle_temperature_initial_layer]";
      let lastX = null;
      for (const l of lines) {
        const c = stripComment(l);
        const eM = c.match(/^G1\b.*\bE(\d+(?:\.\d+)?)/i);
        if (eM && !c.match(/\bE-/i)) extrudeLen += parseFloat(eM[1]);
        const tM = c.match(/^M10[49]\b.*\bS([^\s;]+)/i);
        if (tM) purgeTemp = tM[1];
        const xM = c.match(/^G[01]\b.*\bX(-?\d+(?:\.\d+)?)/i);
        if (xM) {
          const xVal = parseFloat(xM[1]);
          if (lastX !== null && Math.abs(xVal - lastX) >= 10 && xVal <= -10 && lastX <= -10) {
            flicks++;
          }
          lastX = xVal;
        }
      }
      params.extrudeLen = Math.round(extrudeLen * 10) / 10 || 18;
      params.flickCount = Math.max(0, Math.round(flicks / 2));
      params.purgeTemp = purgeTemp;
    } else if (type === "nozzle_wipe") {
      let wipeTemp = "140", passes = 0;
      for (const l of lines) {
        const c = stripComment(l);
        const tM = c.match(/^M10[49]\b.*\bS([^\s;]+)/i);
        if (tM) wipeTemp = tM[1];
        if (/^G1\b.*\bX\d+.*\bY2(?:5[6-9]|6\d)/i.test(c)) passes++;
      }
      params.wipeTemp = wipeTemp;
      params.passes = Math.max(1, passes);
    } else if (type === "bed_leveling") {
      const joined = lines.map(stripComment).join("\n").toUpperCase();
      params.mode = /\bG29\b(?!\.2)/.test(joined) ? "full_abl" : "load_mesh";
    } else if (type === "flow_cal") {
      const joined = lines.map(stripComment).join("\n").toUpperCase();
      params.enabledCmd = /\bM983\.3\b/.test(joined);
    } else if (type === "prime_line") {
      let startX = 18, endX = 180, lineY = 3, extrudeLen = 16;
      let sawStart = false;
      for (const l of lines) {
        const c = stripComment(l);
        const mX = c.match(/^G[01]\b.*\bX(\d+(?:\.\d+)?)/i);
        const mY = c.match(/\bY(\d+(?:\.\d+)?)/i);
        const mE = c.match(/\bE(\d+(?:\.\d+)?)/i);
        if (mX && mY && !mE && !sawStart) {
          startX = parseFloat(mX[1]);
          lineY = parseFloat(mY[1]);
          sawStart = true;
        } else if (mX && mE && !c.match(/\bE-/i)) {
          endX = parseFloat(mX[1]);
          extrudeLen = parseFloat(mE[1]);
          break;
        }
      }
      params.startX = startX;
      params.endX = endX;
      params.lineY = lineY;
      params.extrudeLen = extrudeLen;
    }

    return params;
  }

  function applyStageParams(stage, newParams) {
    const wasDisabled = !stage.enabled;
    let lines = stage.lines.map(unwrapDisabledLine);
    const headerLine = (lines.length > 0 && isHeaderComment(lines[0])) ? lines[0] : null;

    if (stage.type === "preheat") {
      const out = [];
      if (headerLine) out.push(headerLine);
      if (newParams.bedTemp) out.push("M140 S" + newParams.bedTemp);
      if (newParams.nozzleTemp) out.push("M104 S" + newParams.nozzleTemp);
      if (newParams.waitBed && newParams.bedTemp) out.push("M190 S" + newParams.bedTemp);
      if (newParams.waitNozzle && newParams.nozzleTemp) out.push("M109 S" + newParams.nozzleTemp);
      lines = out;
    } else if (stage.type === "purge") {
      const out = [];
      if (headerLine) out.push(headerLine);
      out.push("M1002 gcode_claim_action : 6");
      out.push("G1 X-36 Y20 Z12 F12000");
      out.push("M109 S" + (newParams.purgeTemp || "[nozzle_temperature_initial_layer]"));
      const eLen = Math.max(0, Number(newParams.extrudeLen) || 0);
      if (eLen > 0) {
        out.push("G1 E" + eLen + " F240");
        out.push("G1 E-1.2 F1800");
        out.push("G4 P1000");
      }
      const flicks = Math.max(0, Math.min(8, Math.round(Number(newParams.flickCount) || 0)));
      for (let i = 0; i < flicks; i++) {
        out.push("G1 X-18 F18000");
        out.push("G1 X-38 F18000");
      }
      if (flicks > 0) out.push("G1 X-18 F18000");
      lines = out;
    } else if (stage.type === "nozzle_wipe") {
      const out = [];
      if (headerLine) out.push(headerLine);
      const wTemp = newParams.wipeTemp || "140";
      const passes = Math.max(1, Math.min(10, Math.round(Number(newParams.passes) || 3)));
      out.push("M1002 gcode_claim_action : 14");
      out.push("M104 S" + wTemp);
      out.push("G1 X110 Y260 Z5 F12000");
      out.push("G1 Z1.0 F1200");
      out.push("M109 S" + wTemp);
      for (let i = 0; i < passes; i++) {
        const x = (i % 2 === 0) ? 145 : 110;
        const y = 260 + (i % 3);
        out.push("G1 X" + x + " Y" + y + " F6000");
      }
      out.push("G1 Z8 F1200");
      lines = out;
    } else if (stage.type === "bed_leveling") {
      const out = [];
      if (headerLine) out.push(headerLine);
      if (newParams.mode === "load_mesh") {
        out.push("; Skip probing and load stored A1 bed mesh");
        out.push("G29.2 S1");
      } else {
        out.push("M1002 gcode_claim_action : 1");
        out.push("G29 A X0 Y0 W256 H256");
        out.push("G29.2 S1");
        out.push("G1 Z10 F1200");
      }
      lines = out;
    } else if (stage.type === "prime_line") {
      const out = [];
      if (headerLine) out.push(headerLine);
      const sx = Math.max(2, Math.min(250, Number(newParams.startX) || 18));
      const ex = Math.max(2, Math.min(250, Number(newParams.endX) || 160));
      const ly = Math.max(1, Math.min(250, Number(newParams.lineY) || 3));
      const el = Math.max(1, Math.min(60, Number(newParams.extrudeLen) || 14));
      out.push("M1002 gcode_claim_action : 0");
      out.push("G90");
      out.push("M83");
      out.push("G1 X" + sx + " Y" + ly + " Z3 F12000");
      out.push("M109 S[nozzle_temperature_initial_layer]");
      out.push("G1 Z0.28 F1200");
      out.push("G1 X" + ex + " Y" + ly + " E" + el + " F1800");
      out.push("G1 E-0.3 F1800");
      out.push("G1 Z2 F3000");
      out.push("G92 E0");
      lines = out;
    }

    stage.lines = wasDisabled ? lines.map(wrapDisabledLine) : lines;
    stage.params = extractStageParams(stage.type, stage.lines);
    return stage;
  }

  function parseStages(rawGcode) {
    const normalized = String(rawGcode || "").replace(/\r\n/g, "\n").replace(/\r/g, "\n");
    const allLines = normalized.split("\n");
    const rawBlocks = [];
    let current = null;

    function flushCurrent() {
      if (current && current.lines.length > 0) {
        // Trim trailing blank lines into trailingBlankCount so round-trip stays clean
        let trailingBlanks = 0;
        while (current.lines.length > 0 && current.lines[current.lines.length - 1].trim() === "") {
          current.lines.pop();
          trailingBlanks++;
        }
        if (current.lines.length > 0) {
          current.trailingBlanks = trailingBlanks;
          rawBlocks.push(current);
        }
      }
      current = null;
    }

    let leadingBlanks = 0;
    for (let i = 0; i < allLines.length; i++) {
      const line = allLines[i];
      const unwrapped = unwrapDisabledLine(line);

      if (!current && line.trim() === "") {
        leadingBlanks++;
        continue;
      }

      if (isHeaderComment(unwrapped)) {
        // Keep consecutive `;=====` banner lines together if current block only has header comments so far
        if (current && current.lines.every(function (l) { return isHeaderComment(unwrapDisabledLine(l)); })) {
          current.lines.push(line);
        } else {
          flushCurrent();
          current = { startLine: i + 1, lines: [line], trailingBlanks: 0 };
        }
      } else {
        if (!current) {
          current = { startLine: i + 1, lines: [line], trailingBlanks: 0 };
        } else {
          // If there are no header comments at all, split on blank lines when block already has commands
          if (line.trim() === "" && !isHeaderComment(unwrapDisabledLine(current.lines[0]))) {
            current.lines.push(line);
            flushCurrent();
          } else {
            current.lines.push(line);
          }
        }
      }
    }
    flushCurrent();

    const stages = rawBlocks.map(function (blk, idx) {
      // A block is disabled if ALL non-empty lines have the DISABLED_PREFIX
      const nonEmpty = blk.lines.filter(function (l) { return l.trim() !== ""; });
      const disabled = nonEmpty.length > 0 && nonEmpty.every(isDisabledLine);
      const unwrappedFirst = unwrapDisabledLine(blk.lines[0] || "");
      let headerTitle = "";
      for (let k = 0; k < blk.lines.length; k++) {
        const u = unwrapDisabledLine(blk.lines[k]);
        if (isHeaderComment(u)) {
          const t = extractHeaderTitle(u);
          if (t && !/^machine\s*:/i.test(t)) {
            headerTitle = t;
            break;
          }
          if (!headerTitle && t) headerTitle = t;
        } else {
          break;
        }
      }
      const type = classifyBlock(blk.lines, headerTitle);
      const meta = STAGE_META[type] || STAGE_META.custom;
      const title = headerTitle || meta.label;
      return {
        id: "stage_" + (idx + 1),
        type: type,
        title: title,
        enabled: !disabled,
        startLine: blk.startLine,
        lines: blk.lines.slice(),
        trailingBlanks: blk.trailingBlanks,
        params: extractStageParams(type, blk.lines)
      };
    });

    if (stages.length > 0) {
      stages[0].leadingBlanks = leadingBlanks;
    }

    return stages;
  }

  function setStageEnabled(stage, enabled) {
    if (stage.enabled === !!enabled) return stage;
    if (enabled) {
      stage.lines = stage.lines.map(unwrapDisabledLine);
    } else {
      stage.lines = stage.lines.map(wrapDisabledLine);
    }
    stage.enabled = !!enabled;
    return stage;
  }

  function serializeStages(stages) {
    const out = [];
    for (let i = 0; i < stages.length; i++) {
      const st = stages[i];
      if (i === 0 && st.leadingBlanks > 0) {
        for (let b = 0; b < st.leadingBlanks; b++) out.push("");
      }
      for (let j = 0; j < st.lines.length; j++) {
        out.push(st.lines[j]);
      }
      if (i < stages.length - 1) {
        const blanks = typeof st.trailingBlanks === "number" ? Math.max(1, st.trailingBlanks) : 1;
        for (let b = 0; b < blanks; b++) out.push("");
      } else if (st.trailingBlanks > 0) {
        for (let b = 0; b < st.trailingBlanks; b++) out.push("");
      }
    }
    return out.join("\n");
  }

  function reorderStages(stages, fromIndex, toIndex) {
    if (fromIndex === toIndex || fromIndex < 0 || toIndex < 0 || fromIndex >= stages.length || toIndex >= stages.length) {
      return stages;
    }
    const copy = stages.slice();
    const moved = copy.splice(fromIndex, 1)[0];
    copy.splice(toIndex, 0, moved);
    return copy;
  }

  // Map every 1-based line number of serialized G-code back to its stageId.
  function buildLineToStageMap(stages) {
    const map = {};
    let lineNo = 1;
    for (let i = 0; i < stages.length; i++) {
      const st = stages[i];
      if (i === 0 && st.leadingBlanks > 0) lineNo += st.leadingBlanks;
      st.startLine = lineNo;
      for (let j = 0; j < st.lines.length; j++) {
        map[lineNo] = st.id;
        lineNo++;
      }
      st.endLine = lineNo - 1;
      if (i < stages.length - 1) {
        lineNo += typeof st.trailingBlanks === "number" ? Math.max(1, st.trailingBlanks) : 1;
      } else if (st.trailingBlanks > 0) {
        lineNo += st.trailingBlanks;
      }
    }
    return map;
  }

  const api = {
    DISABLED_PREFIX: DISABLED_PREFIX,
    STAGE_META: STAGE_META,
    parseStages: parseStages,
    serializeStages: serializeStages,
    setStageEnabled: setStageEnabled,
    reorderStages: reorderStages,
    applyStageParams: applyStageParams,
    extractStageParams: extractStageParams,
    buildLineToStageMap: buildLineToStageMap,
    stripComment: stripComment
  };

  root.A1Parser = api;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = api;
  }
})(typeof window !== "undefined" ? window : globalThis);
