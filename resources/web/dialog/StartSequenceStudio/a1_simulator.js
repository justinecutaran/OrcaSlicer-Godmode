// Bambu Lab A1 Start Sequence Studio — Deterministic Kinematics, Thermal & Macro Timing Engine
// Models real Bambu Lab A1 bedslinger kinematics, M211 soft endstops, M109 H-ceiling cooldowns,
// G2/G3 steel-tab scrub arcs, G380 probe taps, M970/M974 resonance checks, M983/M984 flow cal,
// and Bambu M1002/M622/M623 flag blocks.
(function (root) {
  "use strict";

  const AMBIENT_TEMP = 24.0;
  const NOZZLE_HEAT_RATE = 2.8;        // degC/s
  const NOZZLE_COOL_RATE = 1.0;        // degC/s (fan <= 50%)
  const NOZZLE_COOL_FAN_RATE = 2.2;    // degC/s (fan > 50%)
  const BED_HEAT_RATE = 0.7;           // degC/s
  const BED_COOL_RATE = 0.15;          // degC/s

  function advanceTemp(curr, target, dt, heatRate, coolRate) {
    if (dt <= 0) return curr;
    if (target > curr) {
      return Math.min(target, curr + heatRate * dt);
    }
    if (target < curr) {
      return Math.max(target, curr - coolRate * dt);
    }
    return curr;
  }

  function timeToReachTemp(curr, target, heatRate, coolRate, waitBothDirections) {
    if (target > curr) {
      return (target - curr) / heatRate;
    }
    if (waitBothDirections && target < curr) {
      return (curr - target) / coolRate;
    }
    return 0;
  }

  function parseParams(tokens) {
    const out = {};
    for (let i = 1; i < tokens.length; i++) {
      const tok = tokens[i];
      if (!tok || tok.length < 1) continue;
      const letter = tok[0].toUpperCase();
      const rest = tok.slice(1);
      if (rest.length > 0) {
        const val = parseFloat(rest);
        if (!Number.isNaN(val)) {
          out[letter] = val;
        }
        out[letter + "_raw"] = rest;
      } else {
        out[letter + "_flag"] = true;
      }
    }
    return out;
  }

  function classifyMoveType(p0, p1, eDelta) {
    const inPurgeX = p0[0] < -10 || p1[0] < -10;
    const inBrushY = p0[1] >= 254 || p1[1] >= 254;
    if (inPurgeX && (eDelta > 0.01 || Math.abs(p1[0] - p0[0]) > 5)) {
      return "purge";
    }
    if (inBrushY && p1[2] <= 5.0 && eDelta <= 0.01) {
      return "wipe_scrub";
    }
    if (eDelta > 0.01) {
      return "extrude_prime";
    }
    return "travel";
  }

  function simulateGcode(resolvedGcode, options) {
    const opts = options || {};
    const printer = Object.assign({ bed_x: 256, bed_y: 256, max_z: 256 }, opts.printer || {});
    const lineToStage = opts.lineToStage || {};
    const flags = Object.assign({
      g29_before_print_flag: 1,
      extrude_cali_flag: 1,
      build_plate_detect_flag: 1
    }, opts.flags || {});

    const lines = String(resolvedGcode || "").replace(/\r\n/g, "\n").replace(/\r/g, "\n").split("\n");
    const segments = [];
    const stageDurations = {};
    const probePoints = [];
    const thermalEvents = [];

    let x = 0, y = 0, z = 10, e = 0;
    let feedrate = 6000; // mm/min
    let relXYZ = false;
    let relE = true; // Bambu default M83
    let nozzleTemp = AMBIENT_TEMP;
    let nozzleTarget = AMBIENT_TEMP;
    let bedTemp = AMBIENT_TEMP;
    let bedTarget = AMBIENT_TEMP;
    let fanPct = 0;
    let homed = { x: false, y: false, z: false };
    let softEndstops = { x: true, y: true, z: true };
    const softEndstopStack = [];
    let meshActive = true;
    let t = 0;
    let segId = 0;
    let everHomed = false;
    let bedHeatedWait = false;
    let sawAmsHandshake = false;
    let currentJudgeFlag = null;
    let skipDepth = 0;

    function pushSegment(type, lineNumber, stageId, p0, p1, duration, eDelta, rawLine, extra) {
      const dt = Math.max(0, duration);
      const coolNozzleRate = fanPct > 50 ? NOZZLE_COOL_FAN_RATE : NOZZLE_COOL_RATE;
      const n0 = nozzleTemp;
      const b0 = bedTemp;
      nozzleTemp = advanceTemp(nozzleTemp, nozzleTarget, dt, NOZZLE_HEAT_RATE, coolNozzleRate);
      bedTemp = advanceTemp(bedTemp, bedTarget, dt, BED_HEAT_RATE, BED_COOL_RATE);

      const seg = Object.assign({
        id: segId++,
        lineNumber: lineNumber,
        stageId: stageId || null,
        type: type,
        tStart: t,
        tEnd: t + dt,
        p0: [p0[0], p0[1], p0[2]],
        p1: [p1[0], p1[1], p1[2]],
        eDelta: eDelta || 0,
        feedrate: feedrate,
        nozzleTemp0: n0,
        nozzleTemp1: nozzleTemp,
        nozzleTarget: nozzleTarget,
        bedTemp0: b0,
        bedTemp1: bedTemp,
        bedTarget: bedTarget,
        fanPct: fanPct,
        homed: { x: homed.x, y: homed.y, z: homed.z },
        softEndstops: { x: softEndstops.x, y: softEndstops.y, z: softEndstops.z },
        bedHeatedWait: bedHeatedWait,
        meshActive: meshActive,
        rawLine: rawLine
      }, extra || {});

      segments.push(seg);
      t += dt;
      if (stageId) {
        stageDurations[stageId] = (stageDurations[stageId] || 0) + dt;
      }
      return seg;
    }

    for (let idx = 0; idx < lines.length; idx++) {
      const lineNumber = idx + 1;
      const rawLine = lines[idx];
      const stageId = lineToStage[lineNumber] || null;
      const semi = rawLine.indexOf(";");
      const code = (semi >= 0 ? rawLine.slice(0, semi) : rawLine).trim();
      if (!code) continue;

      const tokens = code.split(/\s+/);
      const cmd = tokens[0].toUpperCase();
      const P = parseParams(tokens);

      // Bambu flag conditionals (M1002 judge_flag <name> + M622 S/J<0|1> ... M623)
      if (cmd === "M1002") {
        const mJudge = code.match(/judge_flag\s+(\S+)/i);
        if (mJudge) {
          currentJudgeFlag = mJudge[1];
        }
        continue;
      }
      if (cmd === "M622") {
        const want = P.S !== undefined ? P.S : (P.J !== undefined ? P.J : 1);
        const flagVal = currentJudgeFlag && Object.prototype.hasOwnProperty.call(flags, currentJudgeFlag)
          ? flags[currentJudgeFlag]
          : 1;
        if (skipDepth > 0 || (want === 0 ? flagVal !== 0 : flagVal === 0)) {
          skipDepth++;
        }
        continue;
      }
      if (cmd === "M623") {
        if (skipDepth > 0) skipDepth--;
        continue;
      }
      if (skipDepth > 0) continue;

      if (cmd === "G90") {
        relXYZ = false;
      } else if (cmd === "G91") {
        relXYZ = true;
      } else if (cmd === "M82") {
        relE = false;
      } else if (cmd === "M83") {
        relE = true;
      } else if (cmd === "G92") {
        if (P.X !== undefined) x = P.X;
        if (P.Y !== undefined) y = P.Y;
        if (P.Z !== undefined) z = P.Z;
        if (P.E !== undefined) e = P.E;
      } else if (cmd === "M211") {
        // Bambu A1 soft endstop control: M211 S (push), M211 R (pop), M211 X0 Y0 Z0 / X1 Y1 Z1
        if (P.S_flag) {
          softEndstopStack.push({ x: softEndstops.x, y: softEndstops.y, z: softEndstops.z });
        } else if (P.R_flag) {
          if (softEndstopStack.length > 0) softEndstops = softEndstopStack.pop();
        } else {
          if (P.X !== undefined) softEndstops.x = P.X !== 0;
          if (P.Y !== undefined) softEndstops.y = P.Y !== 0;
          if (P.Z !== undefined) softEndstops.z = P.Z !== 0;
          if (P.S !== undefined) {
            const on = P.S !== 0;
            softEndstops = { x: on, y: on, z: on };
          }
        }
      } else if (cmd === "M104") {
        if (P.S !== undefined) {
          nozzleTarget = Math.max(AMBIENT_TEMP, P.S);
          thermalEvents.push({ cmd: "M104", target: nozzleTarget, lineNumber: lineNumber, stageId: stageId, t: t });
        }
      } else if (cmd === "M140") {
        if (P.S !== undefined) {
          bedTarget = Math.max(AMBIENT_TEMP, P.S);
          thermalEvents.push({ cmd: "M140", target: bedTarget, lineNumber: lineNumber, stageId: stageId, t: t });
        }
      } else if (cmd === "M109") {
        const coolRate = fanPct > 50 ? NOZZLE_COOL_FAN_RATE : NOZZLE_COOL_RATE;
        // Bambu A1 supports M109 S<min> H<max> (wait until temp is within [S, H], e.g. M109 S25 H140)
        if (P.H !== undefined && P.S !== undefined) {
          const minT = Math.max(AMBIENT_TEMP, P.S);
          const maxT = Math.max(AMBIENT_TEMP, P.H);
          thermalEvents.push({ cmd: "M109", target: maxT, lineNumber: lineNumber, stageId: stageId, t: t, prevTemp: nozzleTemp });
          if (nozzleTemp > maxT) {
            nozzleTarget = Math.min(nozzleTarget, maxT);
            const dt = (nozzleTemp - maxT) / coolRate;
            if (dt > 0.05) {
              pushSegment("heat", lineNumber, stageId, [x, y, z], [x, y, z], dt, 0, rawLine, { heatKind: "nozzle" });
            }
          } else if (nozzleTemp < minT) {
            nozzleTarget = Math.max(nozzleTarget, minT);
            const dt = (minT - nozzleTemp) / NOZZLE_HEAT_RATE;
            if (dt > 0.05) {
              pushSegment("heat", lineNumber, stageId, [x, y, z], [x, y, z], dt, 0, rawLine, { heatKind: "nozzle" });
            }
          }
        } else {
          const target = P.S !== undefined ? P.S : (P.R !== undefined ? P.R : nozzleTarget);
          const waitCool = P.R !== undefined || target < nozzleTemp;
          nozzleTarget = Math.max(AMBIENT_TEMP, target);
          thermalEvents.push({ cmd: "M109", target: nozzleTarget, lineNumber: lineNumber, stageId: stageId, t: t, prevTemp: nozzleTemp });
          const dt = timeToReachTemp(nozzleTemp, nozzleTarget, NOZZLE_HEAT_RATE, coolRate, waitCool);
          if (dt > 0.05) {
            pushSegment("heat", lineNumber, stageId, [x, y, z], [x, y, z], dt, 0, rawLine, { heatKind: "nozzle" });
          }
        }
      } else if (cmd === "M190") {
        const target = P.S !== undefined ? P.S : (P.R !== undefined ? P.R : bedTarget);
        const waitCool = P.R !== undefined;
        bedTarget = Math.max(AMBIENT_TEMP, target);
        bedHeatedWait = true;
        thermalEvents.push({ cmd: "M190", target: bedTarget, lineNumber: lineNumber, stageId: stageId, t: t, prevTemp: bedTemp });
        const dt = timeToReachTemp(bedTemp, bedTarget, BED_HEAT_RATE, BED_COOL_RATE, waitCool);
        if (dt > 0.05) {
          pushSegment("heat", lineNumber, stageId, [x, y, z], [x, y, z], dt, 0, rawLine, { heatKind: "bed" });
        }
      } else if (cmd === "M106") {
        const pIdx = P.P !== undefined ? P.P : 1;
        if (pIdx === 1 || P.P === undefined) {
          const sVal = P.S !== undefined ? P.S : 255;
          fanPct = Math.max(0, Math.min(100, Math.round((sVal / 255) * 100)));
        }
      } else if (cmd === "M107") {
        fanPct = 0;
      } else if (cmd === "M1006") {
        // Bambu startup melody chime (~0.6s per note cluster)
        if (P.W_flag) {
          pushSegment("dwell", lineNumber, stageId, [x, y, z], [x, y, z], 3.5, 0, rawLine);
        }
      } else if (cmd === "M400") {
        let dt = 0;
        if (P.S !== undefined) dt = P.S;
        else if (P.P !== undefined) dt = P.P / 1000.0;
        if (dt > 0.01) {
          pushSegment("dwell", lineNumber, stageId, [x, y, z], [x, y, z], dt, 0, rawLine);
        }
      } else if (cmd === "G4") {
        let dt = 0;
        if (P.P !== undefined) dt = P.P / 1000.0;
        else if (P.S !== undefined) dt = P.S;
        if (dt > 0) {
          pushSegment("dwell", lineNumber, stageId, [x, y, z], [x, y, z], dt, 0, rawLine);
        }
      } else if (cmd === "G380") {
        // Bambu Z-touch / force-sensor probe move
        const nz = P.Z !== undefined ? (relXYZ ? Math.max(0, z + P.Z) : Math.max(0, P.Z)) : Math.max(0, z - 2);
        pushSegment("probe", lineNumber, stageId, [x, y, z], [x, y, nz], 0.45, 0, rawLine, { isTouch: true });
        z = nz;
      } else if (cmd === "G39.4") {
        // Build plate detection scan
        pushSegment("dwell", lineNumber, stageId, [x, y, z], [x, y, z], 2.0, 0, rawLine);
      } else if (cmd === "G28") {
        const hasAxis = (P.X !== undefined || P.Y !== undefined || P.Z !== undefined) ||
                        tokens.some(function (tk) { return /^[XYZ]$/i.test(tk); });
        const homeX = !hasAxis || P.X !== undefined || tokens.some(function (tk) { return tk.toUpperCase() === "X"; });
        const homeY = !hasAxis || P.Y !== undefined || tokens.some(function (tk) { return tk.toUpperCase() === "Y"; });
        const homeZ = !hasAxis || P.Z !== undefined || tokens.some(function (tk) { return tk.toUpperCase() === "Z"; });

        everHomed = true;
        const zSafe = Math.max(z, 10);
        if (zSafe > z) {
          pushSegment("home", lineNumber, stageId, [x, y, z], [x, y, zSafe], 1.0, 0, rawLine);
          z = zSafe;
        }
        if (homeX) {
          pushSegment("home", lineNumber, stageId, [x, y, z], [-45, y, z], 2.5, 0, rawLine);
          x = -45;
          homed.x = true;
        }
        if (homeY) {
          pushSegment("home", lineNumber, stageId, [x, y, z], [x, 0, z], 2.4, 0, rawLine);
          y = 0;
          homed.y = true;
        }
        if (homeZ) {
          const cx = printer.bed_x * 0.5;
          const cy = printer.bed_y * 0.5;
          pushSegment("home", lineNumber, stageId, [x, y, z], [cx, cy, z], 2.0, 0, rawLine, { isZHome: true });
          pushSegment("probe", lineNumber, stageId, [cx, cy, z], [cx, cy, 0], 1.4, 0, rawLine, { isZHome: true });
          probePoints.push({ x: cx, y: cy, t: t });
          pushSegment("home", lineNumber, stageId, [cx, cy, 0], [cx, cy, 5], 1.0, 0, rawLine, { isZHome: true });
          x = cx; y = cy; z = 5;
          homed.z = true;
        }
      } else if (cmd === "G29") {
        // Multi-point animated Auto Bed Leveling grid (~75-85s realistic A1 ABL)
        const gx0 = P.X !== undefined ? Math.max(12, P.X) : 16;
        const gy0 = P.Y !== undefined ? Math.max(12, P.Y) : 16;
        const gwRaw = P.I !== undefined ? P.I : (P.W !== undefined ? P.W : printer.bed_x - 32);
        const ghRaw = P.J !== undefined ? P.J : (P.H !== undefined ? P.H : printer.bed_y - 32);
        const gw = Math.max(24, Math.min(printer.bed_x - gx0 - 12, gwRaw));
        const gh = Math.max(24, Math.min(printer.bed_y - gy0 - 12, ghRaw));
        const cols = 5, rows = 5;
        const prevZ = Math.max(z, 6);
        if (z < 6) {
          pushSegment("travel", lineNumber, stageId, [x, y, z], [x, y, 6], 0.4, 0, rawLine);
          z = 6;
        }
        for (let r = 0; r < rows; r++) {
          const py = gy0 + (gh * r) / (rows - 1);
          for (let ci = 0; ci < cols; ci++) {
            const c = (r % 2 === 0) ? ci : (cols - 1 - ci);
            const px = gx0 + (gw * c) / (cols - 1);
            pushSegment("travel", lineNumber, stageId, [x, y, z], [px, py, 6], 1.0, 0, rawLine, { isProbeTravel: true });
            pushSegment("probe", lineNumber, stageId, [px, py, 6], [px, py, 0], 1.25, 0, rawLine, { isG29: true });
            probePoints.push({ x: px, y: py, t: t });
            pushSegment("probe", lineNumber, stageId, [px, py, 0], [px, py, 6], 0.85, 0, rawLine, { isG29: true });
            x = px; y = py; z = 6;
          }
        }
        if (prevZ > z) {
          pushSegment("travel", lineNumber, stageId, [x, y, z], [x, y, prevZ], 0.4, 0, rawLine);
          z = prevZ;
        }
        meshActive = true;
      } else if (cmd === "G29.2") {
        if (P.S !== undefined) {
          meshActive = P.S > 0;
        }
      } else if (cmd === "M970.3" || cmd === "M970.2") {
        // Real Bambu A1 mech-mode fast resonance sweep (~9s per axis pass)
        pushSegment("vibe", lineNumber, stageId, [x, y, z], [x, y, z], 9.0, 0, rawLine, { vibeCmd: cmd });
      } else if (cmd === "M974") {
        pushSegment("vibe", lineNumber, stageId, [x, y, z], [x, y, z], 1.5, 0, rawLine, { vibeCmd: cmd });
      } else if (cmd === "M975") {
        // M975 S1 enables input shaping (instant firmware flag unless standalone vibration stage)
        // Small visual cue only if no M970/M974 sweep is present
      } else if (cmd === "M982.2") {
        // Cog / motor noise cancellation toggle
      } else if (cmd === "M620" || cmd === "M621" || /^T\d+$/.test(cmd)) {
        // AMS Lite filament load / cutter actuation
        if (cmd === "M620" && P.S !== undefined) {
          sawAmsHandshake = true;
          pushSegment("ams", lineNumber, stageId, [x, y, z], [-48.2, Math.min(y, 40), Math.max(z, 10)], 1.8, 0, rawLine, { cutterActive: true });
          x = -48.2; y = Math.min(y, 40); z = Math.max(z, 10);
          pushSegment("ams", lineNumber, stageId, [x, y, z], [x, y, z], 6.0, 0, rawLine, { cutterActive: true });
        } else if (cmd === "M621") {
          sawAmsHandshake = true;
          pushSegment("ams", lineNumber, stageId, [x, y, z], [x, y, z], 3.0, 0, rawLine, { cutterActive: false });
        } else if (/^T\d+$/.test(cmd) && cmd !== "T1000") {
          pushSegment("ams", lineNumber, stageId, [x, y, z], [x, y, z], 2.5, 0, rawLine, { tool: cmd });
        }
      } else if (cmd === "M983" || cmd === "M984" || cmd === "M983.3" || cmd === "M983.4") {
        // Bambu A1 eddy-current / flow dynamics extrusion calibration (~14s per command)
        if (cmd === "M983.3") {
          const yCal = 8;
          pushSegment("travel", lineNumber, stageId, [x, y, z], [22, yCal, 0.3], 1.5, 0, rawLine);
          pushSegment("extrude_prime", lineNumber, stageId, [22, yCal, 0.3], [220, yCal, 0.3], 8.5, 9.0, rawLine, { flowCal: true });
          x = 220; y = yCal; z = 0.3;
        } else {
          pushSegment("purge", lineNumber, stageId, [x, y, z], [x, y, z], 11.0, 4.0, rawLine, { flowCal: true });
        }
      } else if (cmd === "G2" || cmd === "G3") {
        // Arc move (used by Bambu A1 steel-tab nozzle scrub!)
        if (P.F !== undefined && P.F > 0) feedrate = P.F;
        const nx = P.X !== undefined ? (relXYZ ? x + P.X : P.X) : x;
        const ny = P.Y !== undefined ? (relXYZ ? y + P.Y : P.Y) : y;
        const nz = P.Z !== undefined ? (relXYZ ? z + P.Z : P.Z) : z;
        const dist = Math.max(1.5, Math.hypot(nx - x, ny - y) * 1.57);
        const speedMmS = Math.max(5.0, feedrate / 60.0);
        const mType = classifyMoveType([x, y, z], [nx, ny, nz], 0);
        pushSegment(mType, lineNumber, stageId, [x, y, z], [nx, ny, nz], Math.max(0.08, dist / speedMmS), 0, rawLine);
        x = nx; y = ny; z = nz;
      } else if (cmd === "G0" || cmd === "G1") {
        if (P.F !== undefined && P.F > 0) feedrate = P.F;
        const nx = P.X !== undefined ? (relXYZ ? x + P.X : P.X) : x;
        const ny = P.Y !== undefined ? (relXYZ ? y + P.Y : P.Y) : y;
        const nz = P.Z !== undefined ? (relXYZ ? z + P.Z : P.Z) : z;
        let eDelta = 0;
        if (P.E !== undefined) {
          if (relE) {
            eDelta = P.E;
            e += P.E;
          } else {
            eDelta = P.E - e;
            e = P.E;
          }
        }
        const distXYZ = Math.hypot(nx - x, ny - y, nz - z);
        const speedMmS = Math.max(1.0, feedrate / 60.0);
        let dt = 0;
        if (distXYZ > 1e-5) {
          const accelOverhead = Math.min(0.16, distXYZ > 0 ? 0.03 + (speedMmS / 1200.0) : 0);
          dt = distXYZ / speedMmS + accelOverhead;
        } else if (Math.abs(eDelta) > 1e-5) {
          dt = Math.abs(eDelta) / speedMmS;
        }

        if (dt > 0 || distXYZ > 1e-5 || Math.abs(eDelta) > 1e-5) {
          const mType = classifyMoveType([x, y, z], [nx, ny, nz], eDelta);
          pushSegment(mType, lineNumber, stageId, [x, y, z], [nx, ny, nz], Math.max(dt, 0.02), eDelta, rawLine);
          x = nx; y = ny; z = nz;
        }
      }
    }

    return {
      segments: segments,
      totalTime: t,
      stageDurations: stageDurations,
      probePoints: probePoints,
      thermalEvents: thermalEvents,
      endState: {
        p: [x, y, z],
        e: e,
        nozzleTemp: nozzleTemp,
        nozzleTarget: nozzleTarget,
        bedTemp: bedTemp,
        bedTarget: bedTarget,
        fanPct: fanPct,
        relXYZ: relXYZ,
        relE: relE,
        homed: homed,
        everHomed: everHomed,
        meshActive: meshActive,
        softEndstops: softEndstops,
        bedHeatedWait: bedHeatedWait,
        sawAmsHandshake: sawAmsHandshake
      }
    };
  }

  // O(log N) binary search sampling at arbitrary playback time `t`.
  function sampleAtTime(sim, timeSec) {
    const segs = sim.segments;
    if (!segs || segs.length === 0) {
      return {
        t: 0,
        segmentIndex: -1,
        segment: null,
        p: [0, 0, 10],
        eCumulative: 0,
        nozzleTemp: AMBIENT_TEMP,
        nozzleTarget: AMBIENT_TEMP,
        bedTemp: AMBIENT_TEMP,
        bedTarget: AMBIENT_TEMP,
        fanPct: 0,
        type: "idle",
        lineNumber: 1,
        stageId: null,
        progress: 0
      };
    }

    const tClamped = Math.max(0, Math.min(sim.totalTime, timeSec));
    let lo = 0, hi = segs.length - 1;
    while (lo < hi) {
      const mid = (lo + hi) >> 1;
      if (segs[mid].tEnd < tClamped) lo = mid + 1;
      else hi = mid;
    }

    const seg = segs[lo];
    const span = seg.tEnd - seg.tStart;
    const u = span > 1e-6 ? Math.max(0, Math.min(1, (tClamped - seg.tStart) / span)) : 1;

    const px = seg.p0[0] + (seg.p1[0] - seg.p0[0]) * u;
    const py = seg.p0[1] + (seg.p1[1] - seg.p0[1]) * u;
    const pz = seg.p0[2] + (seg.p1[2] - seg.p0[2]) * u;
    const nTemp = seg.nozzleTemp0 + (seg.nozzleTemp1 - seg.nozzleTemp0) * u;
    const bTemp = seg.bedTemp0 + (seg.bedTemp1 - seg.bedTemp0) * u;

    return {
      t: tClamped,
      segmentIndex: lo,
      segment: seg,
      p: [px, py, pz],
      nozzleTemp: nTemp,
      nozzleTarget: seg.nozzleTarget,
      bedTemp: bTemp,
      bedTarget: seg.bedTarget,
      fanPct: seg.fanPct,
      type: seg.type,
      lineNumber: seg.lineNumber,
      stageId: seg.stageId,
      u: u,
      progress: sim.totalTime > 0 ? tClamped / sim.totalTime : 0
    };
  }

  const api = {
    AMBIENT_TEMP: AMBIENT_TEMP,
    simulateGcode: simulateGcode,
    sampleAtTime: sampleAtTime
  };

  root.A1Simulator = api;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = api;
  }
})(typeof window !== "undefined" ? window : globalThis);
