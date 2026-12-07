// Regression & Unit Tests for Bambu Lab A1 Start Sequence Studio
// Run: node resources/web/dialog/StartSequenceStudio/start_sequence.test.js
"use strict";

const assert = require("assert");
const Presets = require("./a1_presets.js");
const Parser = require("./a1_parser.js");
const Sim = require("./a1_simulator.js");
const Linter = require("./a1_linter.js");

function evalStock(gcode) {
  return Presets.resolvePlaceholdersFallback(gcode, {
    nozzle_init: 220,
    nozzle_other: 220,
    bed_init: 65,
    chamber: 0
  }).resolved_gcode;
}

// 1. Stock A1 preset parses into expected stages and round-trips cleanly
{
  const stages = Parser.parseStages(Presets.STOCK_A1_GCODE);
  assert.ok(stages.length >= 8, "Stock A1 should parse into at least 8 stage blocks, got " + stages.length);
  const types = stages.map((s) => s.type);
  ["init", "preheat", "homing", "vibration", "ams_load", "nozzle_wipe", "bed_leveling", "flow_cal", "prime_line"].forEach((t) => {
    assert.ok(types.includes(t), "Expected stage type '" + t + "' in Stock A1 stages, got: " + JSON.stringify(types));
  });

  const roundTrip = Parser.serializeStages(stages);
  assert.strictEqual(roundTrip.trim(), Presets.STOCK_A1_GCODE.trim(), "Stock A1 should round-trip identically");
}

// 2. Toggling a stage OFF then back ON preserves exact original lines
{
  const stages = Parser.parseStages(Presets.STOCK_A1_GCODE);
  const vibIdx = stages.findIndex((s) => s.type === "vibration");
  assert.ok(vibIdx >= 0);
  const origLines = stages[vibIdx].lines.slice();

  Parser.setStageEnabled(stages[vibIdx], false);
  assert.strictEqual(stages[vibIdx].enabled, false);
  const disabledGcode = Parser.serializeStages(stages);
  assert.ok(disabledGcode.includes("; [STUDIO_DISABLED] M970.3"), "Disabled stage must serialize with STUDIO_DISABLED prefix");

  // Re-parse disabled G-code and toggle back ON
  const reparsed = Parser.parseStages(disabledGcode);
  assert.strictEqual(reparsed[vibIdx].enabled, false, "Re-parsed disabled stage must remain disabled");
  Parser.setStageEnabled(reparsed[vibIdx], true);
  assert.deepStrictEqual(reparsed[vibIdx].lines, origLines, "Re-enabling stage must restore exact original lines");
}

// 3. Reordering stages reorders serialized G-code cleanly
{
  const stages = Parser.parseStages(Presets.STOCK_A1_GCODE);
  const homeIdx = stages.findIndex((s) => s.type === "homing");
  const preheatIdx = stages.findIndex((s) => s.type === "preheat");
  assert.ok(homeIdx > preheatIdx);
  const reordered = Parser.reorderStages(stages, homeIdx, preheatIdx);
  assert.strictEqual(reordered[preheatIdx].type, "homing");
  const serialized = Parser.serializeStages(reordered);
  assert.ok(serialized.indexOf("G28 X") < serialized.indexOf("M140 S"), "Homing must now precede M140 in serialized G-code");
}

// 4. Simulator kinematics, parallel vs blocking heating, and Fast Start < Stock totalTime
{
  const stockSim = Sim.simulateGcode(evalStock(Presets.STOCK_A1_GCODE));
  const fastPreset = Presets.PRESETS.find((p) => p.id === "fast_start");
  const fastSim = Sim.simulateGcode(evalStock(fastPreset.gcode), { flags: { g29_before_print_flag: 0, extrude_cali_flag: 0, build_plate_detect_flag: 1 } });
  const fastAllOnSim = Sim.simulateGcode(evalStock(fastPreset.gcode));

  assert.ok(stockSim.totalTime > 200, "Stock A1 sequence should take > 200s, got " + stockSim.totalTime);
  assert.ok(fastAllOnSim.totalTime < stockSim.totalTime - 50,
    "Fast Start with all checkboxes (" + fastAllOnSim.totalTime.toFixed(1) + "s) should save >50s vs Stock (" + stockSim.totalTime.toFixed(1) + "s)");
  assert.ok(fastSim.totalTime < stockSim.totalTime - 120,
    "Fast Start with ABL/flow off (" + fastSim.totalTime.toFixed(1) + "s) should save >120s vs Stock (" + stockSim.totalTime.toFixed(1) + "s)");
  assert.ok(stockSim.probePoints.length >= 25, "Stock A1 G29 should emit >= 25 probe points");

  // Parallel M140 + M104 before M190 heats nozzle while bed warms up (faster than sequential M190 then M109)
  const parallelSim = Sim.simulateGcode("M140 S65\nM104 S200\nM190 S65\nM109 S200");
  const sequentialSim = Sim.simulateGcode("M190 S65\nM109 S200");
  assert.ok(parallelSim.totalTime < sequentialSim.totalTime - 40,
    "Parallel heating (" + parallelSim.totalTime.toFixed(1) + "s) must be significantly faster than sequential (" + sequentialSim.totalTime.toFixed(1) + "s)");

  // O(log N) binary-search sampling
  const mid = Sim.sampleAtTime(stockSim, stockSim.totalTime * 0.5);
  assert.ok(mid.t > 0 && mid.p.length === 3 && mid.nozzleTemp >= 24);
}

// 5. All 5 built-in presets pass the Bambu A1 Safety Linter with 0 errors and 0 warnings
{
  for (const preset of Presets.PRESETS) {
    const stages = Parser.parseStages(preset.gcode);
    const map = Parser.buildLineToStageMap(stages);
    const sim = Sim.simulateGcode(evalStock(preset.gcode), { lineToStage: map });
    const lint = Linter.lintSequence(sim);
    assert.strictEqual(lint.counts.error, 0,
      "Built-in preset '" + preset.id + "' must have 0 linter errors, got: " + JSON.stringify(lint.diagnostics));
    assert.strictEqual(lint.counts.warn, 0,
      "Built-in preset '" + preset.id + "' must have 0 linter warnings, got: " + JSON.stringify(lint.diagnostics));
    assert.ok(preset.gcode.includes("M211 X0 Y0 Z0"), preset.id + " must disable M211 soft endstops");
    assert.ok(preset.gcode.includes("M620 M"), preset.id + " must preserve AMS Lite handshake");
    assert.ok(preset.gcode.includes("G29.1 Z{-0.02}"), preset.id + " must preserve Textured PEI Z-offset");
    assert.ok(preset.gcode.includes("Y-0.500"), preset.id + " must print prime line off-bed at Y-0.5");
  }
}

// 6. Safety Linter triggers every expected error, warning, and optimization hint
{
  const badOob = Sim.simulateGcode("G28\nG1 Z10 F1200\nG1 X300 Y-20 Z-3 F6000");
  const lOob = Linter.lintSequence(badOob);
  const codesOob = lOob.diagnostics.map((d) => d.code);
  assert.ok(codesOob.includes("E_OOB_X"), "Expected E_OOB_X");
  assert.ok(codesOob.includes("E_OOB_Y"), "Expected E_OOB_Y");
  assert.ok(codesOob.includes("E_OOB_Z"), "Expected E_OOB_Z");

  const badUnhomed = Sim.simulateGcode("G90\nG1 Z1 F1200\nG1 X50 Y50 F6000");
  const lUnhomed = Linter.lintSequence(badUnhomed);
  assert.ok(lUnhomed.diagnostics.some((d) => d.code === "E_UNHOMED_LOW_Z"), "Expected E_UNHOMED_LOW_Z");
  assert.ok(lUnhomed.diagnostics.some((d) => d.code === "W_NO_HOMING"), "Expected W_NO_HOMING");

  const badCold = Sim.simulateGcode("G28\nG1 X20 Y20 Z10 F6000\nG1 E10 F300");
  const lCold = Linter.lintSequence(badCold);
  assert.ok(lCold.diagnostics.some((d) => d.code === "E_COLD_EXTRUSION"), "Expected E_COLD_EXTRUSION");

  const badHotProbe = Sim.simulateGcode("G28\nM109 S220\nG29 A X0 Y0 W256 H256");
  const lHotProbe = Linter.lintSequence(badHotProbe);
  assert.ok(lHotProbe.diagnostics.some((d) => d.code === "W_HOT_BED_PROBE"), "Expected W_HOT_BED_PROBE");

  const badWiperZ = Sim.simulateGcode("G28\nG1 Z0.2 F1200\nG1 X-36 Y20 F6000");
  const lWiperZ = Linter.lintSequence(badWiperZ);
  assert.ok(lWiperZ.diagnostics.some((d) => d.code === "W_WIPER_UNSAFE_Z"), "Expected W_WIPER_UNSAFE_Z");

  const badEndState = Sim.simulateGcode("G28\nG29.2 S0\nG91\nG1 Z5 F1200");
  const lEndState = Linter.lintSequence(badEndState);
  assert.ok(lEndState.diagnostics.some((d) => d.code === "W_LEFT_RELATIVE_XYZ"), "Expected W_LEFT_RELATIVE_XYZ");
  assert.ok(lEndState.diagnostics.some((d) => d.code === "W_MESH_DISABLED"), "Expected W_MESH_DISABLED");

  const seqHeat = Sim.simulateGcode("G28\nM190 S65\nM109 S220");
  const lSeqHeat = Linter.lintSequence(seqHeat);
  assert.ok(lSeqHeat.diagnostics.some((d) => d.code === "I_SEQUENTIAL_HEAT"), "Expected I_SEQUENTIAL_HEAT");

  const lPhErr = Linter.lintSequence(Sim.simulateGcode("G28"), { placeholderError: "Unknown variable [bad_var]" });
  assert.ok(lPhErr.diagnostics.some((d) => d.code === "E_PLACEHOLDER_SYNTAX"), "Expected E_PLACEHOLDER_SYNTAX");

  // New real-world Bambu A1 hardware checks (M211 soft endstop clamp, wiper overspeed, cold-bed Z-home)
  const badSoftEndstop = Sim.simulateGcode("G28\nG1 Z10 F1200\nG1 X-38 Y20 F18000");
  const lSoft = Linter.lintSequence(badSoftEndstop);
  assert.ok(lSoft.diagnostics.some((d) => d.code === "E_SOFT_ENDSTOP_CLAMP"), "Expected E_SOFT_ENDSTOP_CLAMP when M211 X0 Y0 Z0 omitted");
  assert.ok(lSoft.diagnostics.some((d) => d.code === "W_WIPER_OVERSPEED"), "Expected W_WIPER_OVERSPEED when slamming wiper at F18000");

  const badColdBedHome = Sim.simulateGcode("M140 S65\nG28\nM190 S65");
  const lColdBed = Linter.lintSequence(badColdBedHome);
  assert.ok(lColdBed.diagnostics.some((d) => d.code === "W_COLD_BED_Z_HOME"), "Expected W_COLD_BED_Z_HOME when G28 runs before M190");
}

console.log("All Start Sequence Studio JS unit tests passed!");
