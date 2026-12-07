// Bambu Lab A1 Start Sequence Studio — Hardware-Aware Crash & Safety Linter
// Validates Bambu Lab A1 physical envelope, M211 soft endstops, wiper approach speed,
// no-ooze probing, warm-bed Z-homing, cold extrusion, and AMS Lite handshake.
(function (root) {
  "use strict";

  const ENVELOPE_DEFAULT = {
    minX: -48.5, maxX: 256.5,
    minY: -6.5,  maxY: 266.5,
    minZ: -0.5,  maxZ: 256.5
  };

  function isOverRearSteelTab(x, y) {
    return x >= 110.0 && x <= 148.0 && y >= 257.0 && y <= 265.0;
  }

  function lintSequence(sim, options) {
    const opts = options || {};
    const printer = opts.printer || {};
    const bedX = printer.bed_x || 256;
    const bedY = printer.bed_y || 256;
    const env = {
      minX: ENVELOPE_DEFAULT.minX,
      maxX: bedX + 0.5,
      minY: ENVELOPE_DEFAULT.minY,
      maxY: bedY + 10.5,
      minZ: ENVELOPE_DEFAULT.minZ,
      maxZ: (printer.max_z ? printer.max_z + 0.5 : ENVELOPE_DEFAULT.maxZ)
    };

    const diagnostics = [];
    const errorSegIds = new Set();
    const seenKeys = new Set();

    function pushDiag(severity, code, lineNumber, stageId, t, message, fixHint, segId) {
      const dedupeKey = code + ":" + lineNumber;
      if (seenKeys.has(dedupeKey)) return;
      seenKeys.add(dedupeKey);
      diagnostics.push({
        severity: severity,
        code: code,
        lineNumber: lineNumber || 1,
        stageId: stageId || null,
        t: typeof t === "number" ? t : 0,
        message: message,
        fixHint: fixHint || ""
      });
      if (severity === "error" && segId !== undefined && segId !== null) {
        errorSegIds.add(segId);
      }
    }

    // 4. Placeholder syntax error reported by OrcaSlicer C++ PlaceholderParser
    if (opts.placeholderError && String(opts.placeholderError).trim().length > 0) {
      pushDiag(
        "error",
        "E_PLACEHOLDER_SYNTAX",
        1,
        null,
        0,
        "Placeholder syntax error: " + String(opts.placeholderError).trim(),
        "Check [variable] names and {if ...} ... {endif} syntax in your G-code."
      );
    }

    const segs = (sim && sim.segments) ? sim.segments : [];
    let reportedHotProbe = false;
    let reportedSoftEndstopClamp = false;
    let reportedWiperOverspeed = false;
    let lastZHomeSeg = null;

    for (let i = 0; i < segs.length; i++) {
      const seg = segs[i];
      const p1 = seg.p1;
      const isMotion = seg.type === "travel" || seg.type === "extrude_prime" || seg.type === "purge" || seg.type === "wipe_scrub";

      if ((seg.type === "probe" && seg.isG29) || seg.isZHome) {
        lastZHomeSeg = seg;
      }

      // 1. Out-of-bounds envelope checks
      if (isMotion) {
        if (p1[0] < env.minX || p1[0] > env.maxX) {
          pushDiag(
            "error",
            "E_OOB_X",
            seg.lineNumber,
            seg.stageId,
            seg.tStart,
            "X=" + p1[0].toFixed(1) + " mm is outside Bambu A1 safe X range [" + env.minX + ", " + env.maxX + "] mm.",
            "Keep X between -48.2 mm (purge wiper) and " + Math.floor(env.maxX) + " mm.",
            seg.id
          );
        }
        if (p1[1] < env.minY || p1[1] > env.maxY) {
          pushDiag(
            "error",
            "E_OOB_Y",
            seg.lineNumber,
            seg.stageId,
            seg.tStart,
            "Y=" + p1[1].toFixed(1) + " mm is outside Bambu A1 safe Y range [" + env.minY + ", " + env.maxY + "] mm.",
            "Keep Y between -6 mm and " + Math.floor(env.maxY) + " mm (rear brush/steel tab zone).",
            seg.id
          );
        }
        // Allow Z down to -1.5 mm specifically over the rear steel scrub tab (stock A1 uses Z-1.01 at X128 Y261)
        const minAllowedZ = isOverRearSteelTab(p1[0], p1[1]) ? -1.5 : env.minZ;
        if (p1[2] < minAllowedZ || p1[2] > env.maxZ) {
          pushDiag(
            "error",
            "E_OOB_Z",
            seg.lineNumber,
            seg.stageId,
            seg.tStart,
            "Z=" + p1[2].toFixed(1) + " mm is outside Bambu A1 safe Z range [" + minAllowedZ + ", " + env.maxZ + "] mm.",
            "Keep Z >= 0 mm over the build plate (only Z-1.01 is valid over the rear steel tab X112..144 Y261).",
            seg.id
          );
        }

        // 1b. Soft endstop clamping check (M211 X0 Y0 Z0 MUST be active before moving outside 0..256!)
        const se = seg.softEndstops;
        if (se && !reportedSoftEndstopClamp) {
          const movedX = Math.abs(p1[0] - seg.p0[0]) > 0.05;
          const movedY = Math.abs(p1[1] - seg.p0[1]) > 0.05;
          const outsideX = se.x && movedX && (p1[0] < -0.5 || p1[0] > bedX + 0.5);
          const outsideY = se.y && movedY && (p1[1] < -0.5 || p1[1] > bedY + 0.5);
          if (outsideX || outsideY) {
            reportedSoftEndstopClamp = true;
            pushDiag(
              "error",
              "E_SOFT_ENDSTOP_CLAMP",
              seg.lineNumber,
              seg.stageId,
              seg.tStart,
              "Move to (" + p1[0].toFixed(1) + ", " + p1[1].toFixed(1) + ") exceeds [0.." + bedX + "] while M211 soft endstops are still ON — A1 firmware will clamp this onto the build plate!",
              "Add `M211 X0 Y0 Z0` before entering the negative-X purge wiper, rear brush/tab (Y>256), or off-bed front prime line (Y-0.5).",
              seg.id
            );
          }
        }
      }

      // 2. Unhomed low-Z XY move (bed collision risk)
      // Note: stock Bambu A1 performs `G28 X` -> `G0 X128` -> `G0 Y254` at Z>=5 before `G28 Z`;
      // only flag when Z < 5.0 while moving XY before Z is homed.
      if (isMotion && !seg.homed.z) {
        const movedXY = Math.hypot(p1[0] - seg.p0[0], p1[1] - seg.p0[1]) > 0.5;
        if (movedXY && Math.min(seg.p0[2], p1[2]) < 5.0) {
          pushDiag(
            "error",
            "E_UNHOMED_LOW_Z",
            seg.lineNumber,
            seg.stageId,
            seg.tStart,
            "XY move at low Z (" + Math.min(seg.p0[2], p1[2]).toFixed(1) + " mm) before Z-axis homing (G28)!",
            "Home Z (`G28`) before low-Z XY moves, or lift Z >= 5 mm first.",
            seg.id
          );
        }
      }

      // 3. Cold extrusion
      if (seg.eDelta > 0.2 && seg.nozzleTemp0 < 170.0) {
        // Ignore the tiny stock pre-Z-home filament tension check (`M17 E0.3` / `G1 E10 F1200` before `G28 Z`)
        const isTensionCheck = !seg.homed.z && seg.feedrate >= 1000 && seg.eDelta <= 10.5;
        if (!isTensionCheck) {
          pushDiag(
            "error",
            "E_COLD_EXTRUSION",
            seg.lineNumber,
            seg.stageId,
            seg.tStart,
            "Extrusion of " + seg.eDelta.toFixed(1) + " mm while nozzle is only " + Math.round(seg.nozzleTemp0) + "°C (< 170°C).",
            "Insert M109 S[nozzle_temperature_initial_layer] before extruding filament.",
            seg.id
          );
        }
      }

      // 5. Hot bed probing during G29
      if (seg.type === "probe" && seg.isG29 && !reportedHotProbe && seg.nozzleTemp0 > 155.0) {
        reportedHotProbe = true;
        pushDiag(
          "warn",
          "W_HOT_BED_PROBE",
          seg.lineNumber,
          seg.stageId,
          seg.tStart,
          "G29 Auto Bed Leveling started at " + Math.round(seg.nozzleTemp0) + "°C (> 155°C) — risk of PEI dimpling or ooze dots.",
          "Cool nozzle to <= 140°C (`M109 S25 H140` or `M109 S140`) before running G29."
        );
      }

      // 6. Entering negative-X wiper zone with unsafe Z
      if (isMotion && p1[0] < -10.0 && seg.p0[0] >= -10.0) {
        if (p1[2] < 0.5 || p1[2] > 60.0) {
          pushDiag(
            "warn",
            "W_WIPER_UNSAFE_Z",
            seg.lineNumber,
            seg.stageId,
            seg.tStart,
            "Entering left purge wiper zone (X=" + p1[0].toFixed(1) + ") at Z=" + p1[2].toFixed(1) + " mm (safe approach is 0.5..60 mm).",
            "Position Z around 5–15 mm before entering the left purge wiper."
          );
        }
      }

      // 6b. Slamming into the spring-loaded purge wiper / cutter lever at excessive speed
      if (isMotion && !reportedWiperOverspeed && p1[0] <= -35.0 && p1[0] < seg.p0[0] && seg.feedrate > 6000) {
        reportedWiperOverspeed = true;
        pushDiag(
          "warn",
          "W_WIPER_OVERSPEED",
          seg.lineNumber,
          seg.stageId,
          seg.tStart,
          "Moving into A1 spring wiper/cutter stop (X=" + p1[0].toFixed(1) + ") at F" + Math.round(seg.feedrate) + " — stock A1 limits approach to F3000 (50 mm/s).",
          "Slow the approach into X-48.2 to `G1 X-48.2 F3000` (fast flick outward to X-28.5 is fine)."
        );
      }
    }

    const end = sim && sim.endState ? sim.endState : null;
    if (end) {
      const lastSeg = segs.length > 0 ? segs[segs.length - 1] : null;
      const lastLine = lastSeg ? lastSeg.lineNumber : 1;
      const lastStage = lastSeg ? lastSeg.stageId : null;
      const lastT = sim.totalTime || 0;

      // 7. Sequence ends in G91 (relative XYZ)
      if (end.relXYZ) {
        pushDiag(
          "warn",
          "W_LEFT_RELATIVE_XYZ",
          lastLine,
          lastStage,
          lastT,
          "Start sequence ends in G91 (relative XYZ positioning) — first layer coordinates may crash!",
          "Add G90 at the end of your start G-code."
        );
      }

      // 8. Sequence ends with bed mesh disabled
      if (!end.meshActive) {
        pushDiag(
          "warn",
          "W_MESH_DISABLED",
          lastLine,
          lastStage,
          lastT,
          "Start sequence ends with Auto Bed Leveling mesh disabled (G29.2 S0).",
          "Add G29.2 S1 (or run G29) before starting the first layer."
        );
      }

      // 9. Sequence never executes G28
      if (!end.everHomed && segs.length > 0) {
        pushDiag(
          "warn",
          "W_NO_HOMING",
          1,
          segs[0].stageId,
          0,
          "Start sequence never executes G28 homing.",
          "Include a Homing (G28) stage so the printer knows its origin."
        );
      }

      // 9b. Final Z-home / ABL executed on a cold bed (before M190)
      if (lastZHomeSeg && !lastZHomeSeg.bedHeatedWait && end.bedTarget >= 40) {
        pushDiag(
          "warn",
          "W_COLD_BED_Z_HOME",
          lastZHomeSeg.lineNumber,
          lastZHomeSeg.stageId,
          lastZHomeSeg.tStart,
          "Final Z-home / ABL ran before M190 waited for full bed temperature — thermal bed expansion can shift first-layer Z-offset.",
          "Place `M190 S[bed_temperature_initial_layer_single]` before final `G29` or `G28 Z`."
        );
      }

      // 9c. Info: Missing AMS Lite M620/M621 handshake
      if (!end.sawAmsHandshake && segs.length > 5) {
        pushDiag(
          "info",
          "I_NO_AMS_HANDSHAKE",
          1,
          segs[0].stageId,
          0,
          "No AMS Lite load handshake (`M620`/`M621`) found — printers equipped with AMS Lite will not load the selected spool.",
          "Include an AMS Lite Load block (`M620 M`, `M620 S[initial_no_support_extruder]A`, `T[...]`, `M621`) for AMS Lite compatibility."
        );
      }
    }

    // 10. Info: sequential heating optimization hint (M190 followed by M109 from ambient without M104)
    const events = (sim && sim.thermalEvents) ? sim.thermalEvents : [];
    let sawM104BeforeM190 = false;
    let sawM190 = false;
    for (let i = 0; i < events.length; i++) {
      const ev = events[i];
      if (ev.cmd === "M104" && ev.target >= 100 && !sawM190) {
        sawM104BeforeM190 = true;
      } else if (ev.cmd === "M190" && ev.target >= 40) {
        sawM190 = true;
      } else if (ev.cmd === "M109" && sawM190 && !sawM104BeforeM190 && ev.prevTemp < 60 && ev.target >= 160) {
        pushDiag(
          "info",
          "I_SEQUENTIAL_HEAT",
          ev.lineNumber,
          ev.stageId,
          ev.t,
          "Nozzle heats sequentially from ambient after M190 bed wait. Adding M104 S140 before M190 heats in parallel and saves ~40 seconds.",
          "Place M104 S140 right next to M140 so the nozzle preheats to no-ooze temp while the bed warms up."
        );
        break;
      }
    }

    const counts = { error: 0, warn: 0, info: 0 };
    for (const d of diagnostics) {
      if (counts[d.severity] !== undefined) counts[d.severity]++;
    }

    return {
      diagnostics: diagnostics,
      errorSegIds: errorSegIds,
      counts: counts
    };
  }

  const api = {
    ENVELOPE_DEFAULT: ENVELOPE_DEFAULT,
    lintSequence: lintSequence
  };

  root.A1Linter = api;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = api;
  }
})(typeof window !== "undefined" ? window : globalThis);
