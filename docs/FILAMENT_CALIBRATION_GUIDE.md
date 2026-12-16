# Complete Filament Calibration Guide — OrcaSlicer Godmode

*An end-to-end calibration playbook combining the **5-step core extrusion workflow** (inspired by Factorian Designs' Filament Calibration Masterclass) with **OrcaSlicer Godmode's advanced follow-up calibrations**, including material recipes (Bambu PET-CF, PLA, PETG, ABS/ASA) and Bambu Lab A1 safety notes.*

---

## Table of Contents

1. [Before You Start (Prep Checklist)](#1-before-you-start-prep-checklist)
2. [Step 0 — First-Layer Z-Offset Calibration (Per Build Plate)](#2-step-0--first-layer-z-offset-calibration-per-build-plate)
3. [Phase 1 — Core Extrusion Calibration (5 Steps in Order)](#3-phase-1--core-extrusion-calibration-5-steps-in-order)
   - [Step 1: Nozzle Temperature (Temp Tower)](#step-1-nozzle-temperature-temp-tower)
   - [Step 2: Max Volumetric Speed (MVS)](#step-2-max-volumetric-speed-mvs)
   - [Step 3: Pressure Advance (PA Pattern)](#step-3-pressure-advance-pa-pattern)
   - [Step 4: Flow Ratio (YOLO Pass)](#step-4-flow-ratio-yolo-pass)
   - [Step 5: Retraction Distance](#step-5-retraction-distance)
4. [Phase 2 — OrcaSlicer Godmode Follow-Up Calibrations](#4-phase-2--orcaslicer-godmode-follow-up-calibrations)
   - [Step 6: Separate X & Y (+ Z) Shrinkage Compensation](#step-6-separate-x--y--z-shrinkage-compensation)
   - [Step 7: Multi-Length Bridges (Universal Bayesian Studio + 3 Length Tiers)](#step-7-multi-length-bridges-universal-bayesian-studio--3-length-tiers)
   - [Step 8: Top Surface Quality (Universal Bayesian Studio)](#step-8-top-surface-quality-universal-bayesian-studio)
   - [Step 9: Profiled Multi-Layer & Hole-Separated Elephant's Foot](#step-9-profiled-multi-layer--hole-separated-elephants-foot)
   - [Step 10: Optional Situational Tuning (Curved Overhangs / Threads & Per-Plate Thermal Schedules)](#step-10-optional-situational-tuning-curved-overhangs--threads--per-plate-thermal-schedules)
5. [Material Starting Ranges (Including Bambu PET-CF)](#5-material-starting-ranges-including-bambu-pet-cf)
6. [Bambu Lab A1 Safety & Firmware Notes](#6-bambu-lab-a1-safety--firmware-notes)
   - [Warning: `M1005` Skew Compensation vs. Slicer Shrinkage Compensation](#warning-m1005-skew-compensation-vs-slicer-shrinkage-compensation)
   - [Why Stock Adaptive Pressure Advance Causes Artifacts on Bambu Printers](#why-stock-adaptive-pressure-advance-causes-artifacts-on-bambu-printers)

---

## 1. Before You Start (Prep Checklist)

1. **Dry your filament first.** Moisture causes micro-pitting, stringing, and rough top surfaces that look identical to bad retraction or flow settings. Especially critical for **PET-CF, PETG, PA-CF, and TPU**.
2. **Start from the closest brand/generic preset** for your exact printer and nozzle diameter (e.g., `Bambu PET-CF` on a `0.4 mm` or `0.6 mm` hardened steel nozzle).
3. **Disable printer-side automatic flow/PA calibration** when printing PA and Flow test plates so firmware auto-calibration does not override your test G-code.
4. **Never save a calibration project's temporary overrides into your real preset:** After reading each test result, open a **fresh blank project** (discarding the calibration project), enter the new value into your saved filament preset, and save.
5. **Follow the order strictly.** Temperature affects Max Volumetric Speed; MVS determines your real outer-wall speed for Pressure Advance; PA affects corners during Flow Ratio; Flow affects Retraction; and none of the Phase 2 Godmode tests invalidate Phase 1.

---

## 2. Step 0 — First-Layer Z-Offset Calibration (Per Build Plate)

Calibrate Z-offset **once per physical build plate** (Textured PEI, Smooth High Temp, CryoGrip, etc.) before judging adhesion or running Flow/PA tests.

### Quick 1-Layer Square Test
1. **Clean the plate first:** Wash with warm water + plain dish soap (removes oils/residue better than IPA alone). For **Bambu PET-CF on Smooth PEI / High Temp Plate**, apply a thin, even coat of liquid glue / glue stick (improves adhesion *and* prevents PET-CF from bonding permanently to the PEI sheet).
2. **Verify a clean nozzle tip before homing:** Carbon-fiber and PET filaments love to ooze a tiny hardened nub on the nozzle tip. If the printer probes `G29` with plastic on the nozzle, your entire `Z = 0` gets shifted **up** by `+0.10 to +0.30 mm` regardless of your `G29.1` offset.
3. **Spawn a 1-layer test patch:** Right-click plate → **Add Primitive → Cube** → unlock uniform scale → set size **`60 × 60 × 0.20 mm`** (match your `Initial layer height`).
4. **Adjust using Godmode's `Plate Settings → Plate Z-offset compensation` (`plate_z_offset`):**
   - **Important:** On Bambu printers, `plate_z_offset` **adds onto** any `G29.1 Z...` already inside `machine_start_gcode` (do not double-apply both without accounting for the sum).
   - Change in small **`0.01–0.02 mm`** steps (`-` moves nozzle **closer** to the bed; `+` moves nozzle **further** away).
   - Re-slicing after changing `plate_z_offset` is instant (G-code export only).

### Reading Your First-Layer Patch
| Symptom | Diagnosis | Fix |
|---|---|---|
| Round, separated lines with visible gaps between strands; sheet peels apart like noodles when flexed | **Too High (not enough squish)** | Lower Z by `-0.02 mm` steps |
| Smooth, fused single sheet; lines touch cleanly with zero gaps and zero raised ridges; doesn't split when bent | **Dialed In (Target)** | Save into **Plate Settings → Physical Plate Preset** |
| Rough/wavy ripples, tiger-striping, translucent thin spots, raised ridges between passes, or nozzle dragging/ripping lines off the bed | **Too Low (over-squished)** | Raise Z by `+0.02 mm` steps *(Note: stiff CF filaments like PET-CF tear/peel easily when over-squished!)* |

---

## 3. Phase 1 — Core Extrusion Calibration (5 Steps in Order)

### Step 1: Nozzle Temperature (Temp Tower)
- **Menu:** `Calibration → Temperature`
- **What to inspect:**
  - Wall finish, overhangs, small detail cones, and stringing.
  - Don't obsess over bridging on the temp tower—you will tune bridging separately in **Step 7** with much better precision.
- **Rule of thumb:** Among temperatures with clean walls, minimal stringing, and solid overhangs, **pick the higher end** of the clean range. Higher temperature gives stronger layer adhesion and higher Max Volumetric Speed.
- **Save:** Open a fresh project → `Filament Settings → Nozzle temperature` → save as a dedicated preset (e.g., `Bambu PET-CF - Calibrated 0.4`).

### Step 2: Max Volumetric Speed (MVS)
- **Menu:** `Calibration → Max Flowrate`
- **What to inspect:**
  - Look along the front wall and the rounded corners for the **first layer** showing extrusion defects, gaps, roughness, or a sudden change in sheen/matte finish (material degradation).
  - Measure height from the bottom to the first defect with calipers.
  - In OrcaSlicer **Preview → Flow**, drag the layer slider to that height and read the volumetric flow (`mm³/s`).
- **Safety margin:** Subtract **10–20%** from the failure point so real prints never starve or under-extrude.
- **Save:** Fresh project → `Filament Settings → Max volumetric speed`.

### Step 3: Pressure Advance (PA Pattern)
- **Menu:** `Calibration → Pressure Advance → PA Pattern` (preferred over PA Line, which depends on first-layer squish, and PA Tower).
- **Critical speed/accel rule:**
  - Enter your **actual** outer-wall speed and outer-wall acceleration.
  - If your filament has a low MVS (like PET-CF or TPU), verify what outer-wall speed your printer actually reaches: slice a large cube with your calibrated MVS, switch Preview to **Speed**, and read the outer-wall speed. Use *that* speed in the PA Pattern dialog—not an unachievable nominal speed.
  - Turn **off** automatic flow-dynamics/PA calibration before sending to the printer.
- **What to inspect:** Pick the line with the **sharpest corner** that has **no gaps and no bulging** (interpolating halfway between two lines is fine).
- **Save:** Fresh project → `Filament Settings → Enable pressure advance` + `Pressure advance` value.
  - *Bambu Lab note:* Leave **Adaptive Pressure Advance** disabled on stock Bambu firmware (see [Section 6](#why-stock-adaptive-pressure-advance-causes-artifacts-on-bambu-printers)).

### Step 4: Flow Ratio (YOLO Pass)
- **Menu:** `Calibration → Flow Rate → YOLO (Recommended)` (or `YOLO (Perfectionist)` for finer steps).
- **Avoid caliper single-wall cube flow tests** — they confound layer wobble and seam bulge with extrusion volume.
- **What to inspect:** Examine the center of each top-surface patch under angled light and by feel:
  - Positive patches with raised ridges/rough edges = over-extrusion.
  - Negative patches with hairline gaps between lines = under-extrusion.
  - Pick the **smoothest patch with zero gaps** (a subtle perimeter ring is normal).
- **Calculate & save:** `New Flow Ratio = Current Flow Ratio + Selected Offset` (e.g., `0.98 + (-0.025) = 0.955`). Enter in `Filament Settings → Flow ratio` in a fresh project.

### Step 5: Retraction Distance
- **Menu:** `Calibration → Retraction Test`
- **What to inspect:** Find the **lowest height** where stringing and oozing blobs disappear **and** the side seam stays clean. Never set retraction to `0`, and avoid overly high retraction (excess retraction pulls air into the melt zone and creates tiny pits on outer walls that mimic wet filament).
- **Read value:** In Preview, enable the G-code viewer, scrub the vertical slider to the winning height, and read the retraction length emitted at that height.
- **Save:** Fresh project → `Filament Settings → Setting Overrides → Length`.

---

## 4. Phase 2 — OrcaSlicer Godmode Follow-Up Calibrations

Phase 1 nails core extrusion, but leaves dimensional accuracy, multi-length bridging, matte top-surface optimization, and mechanical first-layer tolerances untouched. Run these in order for functional and engineering filaments.

### Step 6: Separate X & Y (+ Z) Shrinkage Compensation
**Why:** Fiber-filled filaments (like PET-CF) and belt-driven axes often exhibit slightly different dimensional error on X vs. Y. Fixing scale before printing functional parts ensures bearing bores, heat-set inserts, and mating holes fit on the first try.

- **Where:**
  - **Material shrinkage:** `Filament Settings → Shrinkage (X)` (`filament_shrinkage_compensation_x`), `Shrinkage (Y)` (`filament_shrinkage_compensation_y`), and `Shrinkage (Z)` (`filament_shrinkage_compensation_z`).
  - **Machine-wide axis error (optional):** `Printer Settings → X-axis shrinkage compensation` (`printer_shrinkage_compensation_x`) and `Y-axis shrinkage compensation` (`printer_shrinkage_compensation_y`).
- **Keep `Shrinkage (XY)` at `100%`** when using separate X and Y compensation so you don't double-apply scaling.
- **Exact formula (important — do not invert):**
  \[\text{Entered Value (\%)} = \frac{\text{Measured Dimension}}{\text{Nominal Dimension}} \times 100\]
  - Example: A `100.00 mm` calibration bar measures **`99.82 mm`** on X → enter **`99.82%`** in `Shrinkage (X)`.
  - Internally, OrcaSlicer multiplies coordinates by `100.0 / value` (`100.0 / 99.82 = 1.001803`), scaling the sliced toolpath **up** by `+0.18%`.
- **Completely safe on Bambu Lab printers:** This scales toolpath coordinates purely inside the slicer—it never emits `M1005` or modifies printer EEPROM.

---

### Step 7: Multi-Length Bridges (Universal Bayesian Studio + 3 Length Tiers)
**Why:** A single bridge profile forces a bad compromise between short `5 mm` gaps and long `30–50 mm` spans—especially for low-fan engineering filaments like PET-CF.

- **Where:** **Calibration → Top Surface Optimizer (Box-Behnken + Bayesian)** (opens the **Universal Bayesian Parameter Studio**).
- **Template:** `Multi-Length Bridges (Contextual BO)`
- **Specimen:** `Multi-Span Bridge Coupon` (default spans: `5, 15, 30, 50 mm`, width `6–8 mm`).
- **Process:**
  1. Set material-appropriate starting ranges (see [Section 5](#5-material-starting-ranges-including-bambu-pet-cf)).
  2. Set **Initial DoE points** = `6` → click **Generate Initial Batch on Plate**.
  3. Verify in **Preview → Line Type** (teal `Bridge` spans, no supports) and **Preview → Fan Speed / Speed** (coupons vary).
  4. Print, flip coupons upside down with the embossed ID tab on the left, and score each span `1–10`.
  5. Run **Batch 2** (`4–6` coupons via **Suggest & Place Next Bayesian Batch**), widening any parameter bound that your best coupon hits.
  6. Apply:
     - If short/medium/long spans want different recipes → click **Derive Optimal Tiers → Apply All 3 Bridge Tiers** (automatically enables `Quality → Bridging → Enable length-tiered bridges`).
     - If one recipe scored `9–10` across all spans → click **Apply Best to Preset**.
- **Recommended Godmode pairings (`Quality → Bridging`):**
  - Enable **`Always print bridges together`** (`bridge_print_together`) so bridges print monotonically without interleaving infill or extra retractions.
  - Set **`Bridge tier fan pre-spin`** (`bridge_fan_prespin_ms`, e.g. `250–400 ms`) so the part-cooling fan ramps up *before* crossing the bridge span.

*(Full walkthrough & scoring rubric: [`docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md`](BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md))*

---

### Step 8: Top Surface Quality (Universal Bayesian Studio)
**Why:** Global Flow Ratio (Step 4) gets bulk extrusion right, but surface sheen and micro-ridging depend on the 3-way interaction of **`top_surface_line_width`**, **`top_solid_infill_flow_ratio`**, and **`top_surface_speed`**.

- **Where:** **Calibration → Top Surface Optimizer (Box-Behnken + Bayesian)** → **`Top Surface Quality`** (`Flat Tile`, 13-tile Box-Behnken Round 1).
- **For CF-filled filaments (PET-CF, PLA-CF, PA-CF):** Run **Top Surface Quality** rather than Ironing (carbon fibers tend to snag and roughen under an ironing pass). Pair with **`Strength → Top surface pattern → Conformal Monotonic`** for clean, seam-free finishes on mechanical brackets and plates with holes.
- **For smooth non-CF filaments (PLA, PETG, ABS/ASA):** Optionally follow up with the **`Ironing`** Bayesian template (`ironing_flow`, `ironing_speed`, `ironing_spacing`), plus Godmode's **`Ironing elephant foot compensation`** and **`Ignore individual thin tops`** (`ironing_ignore_thin_tops`).

---

### Step 9: Profiled Multi-Layer & Hole-Separated Elephant's Foot
**Why:** High bed temperatures (`80–100 °C` for PET-CF / ABS / ASA) cause 2–4 layers of thermal base squish. Rigid engineering filaments do not flex around undersized first-layer bolt holes or oversized mating edges.

- **Where:** `Quality → Precision`
- **Recommended workflow:**
  1. Print a small test block with both an outer calibrated edge and real bolt holes (e.g., `3.2 mm`, `4.2 mm`, `5.2 mm` bores).
  2. Set **`Elephant foot compensation height`** to **`0.4 – 0.8 mm`** (2–4 layers) with **`Elephant foot taper profile`** = **`linear`** or **`quadratic`** instead of a harsh 1-layer step.
  3. Enable **`Separate outer contour and hole compensation`** (`elefant_foot_separate_contour_hole`) and tune **`Elephant foot hole compensation`** independently so screw holes drop in cleanly without over-shrinking outer walls.
  4. Godmode preserves uncompensated `lslices` internally, so upper layers never falsely trigger overhang detection above the taper.

---

### Step 10: Optional Situational Tuning (Curved Overhangs / Threads & Per-Plate Thermal Schedules)
- **Internal threads, bores & curved overhangs:**
  - Enable **`Quality → Overhangs → Enable geometry-aware overhangs`** (`enable_geometry_overhangs`) and **`Quality → Walls and surfaces → Enable geometry-aware outer walls`** (`enable_outer_wall_geometry`).
  - Keep **`Force Inner/Outer on concave overhangs`** enabled, slow down `overhang_concave_speed` (e.g. `10–15 mm/s`), and bump `overhang_concave_flow` slightly (`~1.05`) so stiff strands weld instead of bowstringing across female threads.
  - To tune steep overhangs directly on your actual geometry, open the Bayesian Studio → **`Overhangs`** template → **`Clone Selected Model on Plate`**.
- **Aftermarket build plates (CryoGrip, Smooth PEI, Engineering Plate):**
  - Instead of cloning your calibrated filament preset per build plate, configure **`Plate Settings → Plate Hardware & Thermal Overrides`** (`plate_bed_temp_initial_layer`, `plate_bed_temp_initial_layers` = `3–5` layers to lock corners down, `plate_bed_temp`, and `plate_z_offset`) and save reusable **Physical Plate Presets**.

---

## 5. Material Starting Ranges (Including Bambu PET-CF)

### Recommended Bayesian Bridge Starting Ranges
| Material | Bridge Speed (`mm/s`) | Bridge Flow | Bridge Density (`%`) | Bridge Fan (`%`) | Notes |
|---|---|---|---|---|---|
| **Bambu PET-CF** | `10 – 35` | `0.75 – 1.00` | `90 – 120` | `20 – 70` | Keep normal layer cooling low (`0–30%`) for Z-strength; use `bridge_fan_prespin_ms = 250–400 ms`. |
| **PLA / PLA+** | `10 – 40` | `0.75 – 1.05` | `90 – 115` | `70 – 100` | Slow (`5–15 mm/s`) + high fan often wins on `30–50 mm` spans. |
| **PETG** | `10 – 35` | `0.75 – 1.00` | `90 – 115` | `30 – 80` | Avoid `>1.05` flow; sticky melt droops fast when over-extruded. |
| **ABS / ASA** | `15 – 40` | `0.80 – 1.00` | `90 – 115` | `20 – 60` | Too much bridge fan can crack thin adjacent walls; keep chamber warm. |

### Bambu PET-CF Extra Reminders
- **Nozzle:** Hardened steel (`0.4 mm` works with dry filament; `0.6 mm` reduces clog risk and raises MVS).
- **Drying:** Dry thoroughly (typically `80 °C` for `8–12 h` per Bambu's guidance) before running Phase 1—wet PET-CF ruins Flow, Retraction, and surface finish.
- **Bed adhesion & warping:** If printing large flat PET-CF parts, use **Multi-Layer Brim & Bonding Collar** (`brim_bonding_height = 3`, `brim_bonding_width = 3`, contour `Sloped`) or **Plate Settings** initial bed-temp hold (`3–5` layers).

---

## 6. Bambu Lab A1 Safety & Firmware Notes

### Warning: `M1005` Skew Compensation vs. Slicer Shrinkage Compensation
- **Slicer shrinkage compensation (`Shrinkage (X)` / `Shrinkage (Y)`) is 100% safe.** It scales coordinates inside OrcaSlicer and never writes to printer EEPROM or affects start/wiper coordinates.
- **Bambu firmware `M1005 X<diag1> Y<diag2>` skew compensation is CUMULATIVE (additive):**
  - If you leave `M1005 X... Y...` + `M500` in your Machine or Filament Start G-code, **every print adds another skew offset on top of the previous one**.
  - After several prints, axes can be driven beyond physical travel limits, causing the A1 toolhead/bed to slam into endstops, miss the purge wiper/scrub tab, and print severely skewed parts. Normal touchscreen factory resets may not clear it.
  - **Safe rules if you ever truly need skew compensation:**
    1. Only use it if measured diagonals on a `100 mm` square show real parallelogram skew (most A1s only need X/Y scale compensation).
    2. Use the **absolute radian form** `M1005 I<radians>` (which overwrites rather than accumulates), never persistent `M1005 X... Y...`.
    3. To clear/reset firmware skew compensation back to zero, run a one-shot G-code containing:
       ```gcode
       M1005 I0
       M500
       ```

### Why Stock Adaptive Pressure Advance Causes Artifacts on Bambu Printers
Stock OrcaSlicer **Adaptive Pressure Advance** was built for **Klipper** (v0.13+, which updates PA smoothly inside the look-ahead queue without draining motion). On stock Bambu Lab printers:
1. Bambu's Marlin-derived motion planner treats mid-print `M900` commands as a **planner sync / queue drain**, briefly stopping the toolhead when emitted mid-extrusion and leaving blobs/ripples on walls.
2. Stock `AdaptivePAProcessor` emits a new `M900 K<pa> L1000 M10` whenever predicted PA shifts by more than `0.0001` (`EPSILON`), and **"Adaptive PA for overhangs"** emits changes mid-loop on overhangs and Arachne width tapers.
3. Until a travel-boundary-gated + deadband-filtered mode is used, stick to **one calibrated single `pressure_advance` value** (from Step 3) on Bambu printers and keep your outer-wall speed/acceleration consistent.
