# Beginner’s Guide to Bayesian Calibration in OrcaSlicer Godmode

*A practical, zero-jargon handbook for calibrating 3D printing settings (with a full step-by-step walkthrough for bridges) using the **Universal Bayesian Parameter Studio**.*

---

## Table of Contents

1. [What Is Bayesian Calibration? (Plain English)](#1-what-is-bayesian-calibration-plain-english)
2. [Opening the Studio & Choosing a Template](#2-opening-the-studio--choosing-a-template)
3. [Choosing a Specimen Type](#3-choosing-a-specimen-type)
4. [Step-by-Step: Calibrating Bridges from Scratch](#4-step-by-step-calibrating-bridges-from-scratch)
5. [How to Speed Up Calibration Prints (Without Ruining the Data)](#5-how-to-speed-up-calibration-prints-without-ruining-the-data)
6. [How to Score Printed Bridges (1–10 Rubric)](#6-how-to-score-printed-bridges-110-rubric)
7. [Running Round 2+ & Reading the Studio Dashboard](#7-running-round-2--reading-the-studio-dashboard)
8. [Applying Your Winning Settings](#8-applying-your-winning-settings)
9. [Troubleshooting & Diagnostic Checklist](#9-troubleshooting--diagnostic-checklist)
10. [Saving, Backing Up, and Reloading Sessions Later](#10-saving-backing-up-and-reloading-sessions-later)
11. [Real Worked Example: Going from `1/10` to `9/10` on 50 mm Bridges](#11-real-worked-example-going-from-110-to-910-on-50-mm-bridges)

---

## 1. What Is Bayesian Calibration? (Plain English)

Traditional 3D printer calibration tests **one setting at a time** (a speed tower, then a flow test, then a fan test). The problem is that settings **interact**:
- A fast bridge speed might fail at `1.05` flow, yet print cleanly at `0.80` flow and `100%` fan.
- A recipe that looks great on a `5 mm` bridge can collapse on a `30 mm` or `50 mm` bridge.

The **Universal Bayesian Parameter Studio** tests multiple parameters **at the same time** across a single build plate:

1. **Batch 1 (Initial DoE — Design of Experiments):** Places a small, well-spread set of test coupons on your plate, each with its own automatic per-object slicer overrides.
2. **You print and score them (`1` = worst → `10` = best).**
3. **The C++ Gaussian Process (`ARD Matérn-5/2 GP`) fits a 3D/4D response map** of your printer + filament and figures out which parameters actually drive print quality.
4. **Batch 2+ (Bayesian Optimization):** Instead of guessing blindly, the optimizer proposes a small follow-up plate (`3–6` coupons) targeting the highest-potential region (and any uncertain spots).
5. **1-Click Apply:** Writes your winning settings straight into your active Process / Filament preset.

Usually **2–3 short plates** is enough to beat hours of manual trial-and-error.

---

## 2. Opening the Studio & Choosing a Template

- **Menu:** **Calibration → Top Surface Optimizer (Box-Behnken + Bayesian)**
- **SpeedDial:** `calib_top_surface_optimizer`

The Studio opens **modelessly**, meaning you can leave it open side-by-side with OrcaSlicer while you slice, inspect Preview, and print.

### Built-In Templates (Top-Right Dropdown)

| Template | What It Tunes | Best For |
|---|---|---|
| **Top Surface Quality** | `top_surface_line_width`, `top_solid_infill_flow_ratio`, `top_surface_speed` | Smooth, gap-free top layers |
| **Multi-Length Bridges (Contextual BO)** | `bridge_speed`, `bridge_flow`, `bridge_density`, `bridge_fan_speed` + span length (`bridge_span_mm`) | Clean, sag-free bridges across short, medium, and long gaps |
| **Ironing** | `ironing_flow`, `ironing_speed`, `ironing_spacing` | Glass-smooth ironed tops |
| **Overhangs** | `overhang_3_4_speed`, `overhang_4_4_speed`, `overhang_fan_speed` | Steep overhangs |
| **Custom** | Any **1–8** `PrintConfig` settings you search & pick | Literally any other parameter combo |

---

## 3. Choosing a Specimen Type

Under **1. Design Space → Specimen**, you can pick what gets placed on the plate:

- **Flat Tile (with embossed ID):** Fast flat squares for top surface / ironing tests.
- **Multi-Span Bridge Coupon *(Recommended for bridges)*:** Built-in bridge comb with:
  - An **embossed ID number on the left tab** (no paper map needed to tell coupons apart!).
  - Clean, wide spans arranged **left → right** in exact order (e.g. `5, 15, 30, 50 mm`).
  - Independent per-object bridge fan, speed, flow, and density overrides.
- **Clone Selected Model on Plate:** Clones a model already sitting on your plate with per-object overrides so you can tune directly on a real part or custom test model.
  - **Important:** Place and **select** your model on the build plate *before* clicking **Generate** or **Suggest**.
  - **Labeling tip:** Because custom models don't have embossed IDs, take a screenshot of the plate layout or jot down the bed grid positions (`#1`, `#2`, …) before removing parts from the build plate!

> **Never mix different models in one session:** If you switch from your own test model to the built-in **Multi-Span Bridge Coupon** (or change filament/nozzle/layer height), click **Reset** first so old scores don't confuse the GP.

---

## 4. Step-by-Step: Calibrating Bridges from Scratch

### Step 1 — Prep Your Active Presets
Before opening the Studio, select the exact **Printer**, **Filament**, and **Process** preset you want to calibrate:
- Use the **exact nozzle diameter and layer height** you normally print with (layer height strongly affects bridge sag).
- Make sure your nozzle/bed temperatures are already dialed in.

### Step 2 — Select Template & Set Good Starting Ranges
1. Select **Multi-Length Bridges (Contextual BO)**.
2. Set **Specimen** to **Multi-Span Bridge Coupon**.
3. Set **Spans (mm)** to `5, 15, 30, 50` and **Width** to `6` or `8` mm (`6 mm` prints faster; `8 mm` makes the underside very easy to inspect).
4. Set clean starting ranges in **1. Design Space**:

| Parameter | Good PLA Starting Range | Notes |
|---|---|---|
| **Bridge speed (mm/s)** | `10` – `40` | Slow (`5–15 mm/s`) often wins on long spans; you can widen down to `5` in Round 2 if slow wins |
| **Bridge flow** | `0.75` – `1.05` | Avoid starting above `1.10` — high bridge flow causes heavy droop (`1/10`) |
| **Bridge density (%)** | `90` – `115` | Packs strands looser (`90%`) or tighter (`115%+`, Godmode supports up to `150%`) |
| **Bridge fan (%)** | `70` – `100` | For PLA; for PETG/ASA try `20` – `80` |

### Step 3 — Generate Batch 1 & Run the 10-Second Preview Check
1. Set **Initial DoE points** to **`6`** (`6` coupons × `4` spans = `24` data points on one fast plate).
2. Click **Generate Initial Batch on Plate**.
   - OrcaSlicer automatically enforces per-object `wall_loops = 1`, both narrow-bridge-to-solid thresholds (`min_external_bridge_sliver_width` / `min_internal_bridge_sliver_width`) `= 0`, and `enable_support = false` on bridge batches, and mirrors `bridge_speed`, `bridge_flow`, `bridge_density`, and `bridge_fan_speed` onto each coupon.
3. Click **Slice plate**, then check **Preview** before printing:
   - **Line Type:** Confirm there are **no supports** under the spans and you see **teal `Bridge` lines** spanning from pillar to pillar (not just dark-blue overhang walls).
   - **Fan Speed:** Confirm the coupons show **different fan colors** on the bridge layer.
   - **Speed:** Confirm the coupons show **different bridge speeds**.
4. Print the plate!

---

## 5. How to Speed Up Calibration Prints (Without Ruining the Data)

You only care about how the **bridge layer** prints — the base, pillars, and top deck do not need to look pretty.

### Safe Speedups (Won’t Change Bridge Results)
- **Speed tab:**
  - Outer wall: `200–250 mm/s`
  - Inner wall / Sparse infill / Internal solid infill: `300 mm/s`
  - Top surface: `200–250 mm/s`
  - Initial layer / Initial layer infill: `60–80 mm/s` / `150 mm/s`
  - Travel: `500–700 mm/s`
- **Strength tab:**
  - Top shell layers: `2`
  - Bottom shell layers: `2`
  - Sparse infill: `10%` (`Rectilinear` or `Aligned Rectilinear`)
  - Ironing: `No ironing`
- **Filament → Cooling *(the hidden bottleneck!)*:**
  - Short pillar layers often trigger minimum-layer-time slowdown and throttle your `250 mm/s` walls down to `20–30 mm/s`.
  - Temporarily raise **Min print speed** to `60–80 mm/s` (or lower **Layer time** to `2–3 s`). Your bridge layer is already slow (`5–20 mm/s`), so it won't hurt bridge cooling.

### Two Rules to Remember
1. **Never change `Layer height`** during calibration — keep it at your real printing layer height.
2. **Revert these temporary speed/cooling tweaks** before saving your final Process / Filament presets!

---

## 6. How to Score Printed Bridges (1–10 Rubric)

Hold each coupon **upside down** with the **embossed ID tab on the left** — the spans run **left → right** matching the table columns (`5 mm`, `15 mm`, `30 mm`, `50 mm`).

Score **each span individually** from **`1` (worst) to `10` (best)** — higher is always better:

| Score | What the Underside Looks Like |
|---:|---|
| **10** | Dead flat, tight parallel strands, looks almost like a solid bottom surface |
| **8–9** | Flat and clean, tiny cosmetic roughness or one slightly looser edge strand |
| **6–7** | Mild sag or light fuzz/unevenness, still fully usable |
| **4–5** | Clear droop (`~0.5–1 mm`), visible gaps, or messy separating strands |
| **2–3** | Heavy loops hanging down, very rough underside |
| **1** | Collapsed, broken strands, or melted blob |

### Two Scoring Tips That Make the Optimizer Much Smarter
1. **Be consistent, not harsh:** Use the same mental ruler across every coupon.
2. **Spread scores across spans when they actually differ:** Don't type the same number across all 4 spans unless they genuinely look identical. Entering e.g. `8 / 6 / 4 / 2` tells the Contextual GP how quality drops with span length so it can optimize short, medium, and long bridges properly.

### What If Your Custom Model Has Different Span Lengths?
If you used **Clone Selected Model** with a model whose gaps are e.g. `5, 10, 15, 20, 25 mm` instead of `5, 15, 30, 50 mm`:
1. Temporarily switch **Specimen** to **Multi-Span Bridge Coupon** (this only reveals the **Spans (mm)** box — it does **not** clear your samples).
2. Type `5, 10, 15, 20, 25` into **Spans (mm)**.
3. Switch **Specimen** back to **Clone Selected Model**.
4. **Do NOT click Generate, Reset, or change templates** — your table columns now match your physical model!

---

## 7. Running Round 2+ & Reading the Studio Dashboard

As you enter scores, the right side of the Studio updates live:
- **Best Measured:** Highest score you've recorded so far.
- **GP Predicted Optimum:** The parameter combo the GP currently believes is best (and its predicted score).
- **Top driver / ARD `ℓ` values:** Shown above the 3 contour heatmaps. **Smaller length scale (`ℓ`) = stronger impact** on quality.

### Requesting the Next Bayesian Batch
Under **3. C++ Bayesian Optimization**:
- **Acquisition:** Keep on **`Expected Improvement`** (great default).
- **Next batch size:** **`4`** (or **`6`** for faster coverage).
- **Exploit ↔ Explore slider:**
  - `0.10` — Tight local refinement around your current best recipe.
  - `0.15 – 0.20` — Balanced default (refines winner + explores promising edges).
  - `0.35 – 0.50` — Broad exploration if you haven't found a good region yet.
- Click **Suggest & Place Next Bayesian Batch**, slice, print, and score the new embossed IDs.

### What If the Optimizer Hits a Wall or Proposes Duplicate Coupons?
This is a **huge clue**, not a failure! For example:
- If your best coupon is sitting right on the **Bridge flow min (`1.00`)** and the optimizer proposes several coupons all at `flow = 1.00`, it is telling you: *"I want even lower flow, but you won't let me go below `1.00`!"*
- Same if your best coupon is pinned on **Bridge speed min (`10`)** or **Bridge density max (`115%`)**.

**How to fix it without losing your data:**
1. Edit **only** that min or max box in **1. Design Space** (for example, lower flow min `1.00 → 0.85` or `0.75 → 0.65`, lower speed min `10 → 5`, or raise density max `115 → 135`).
2. **Do NOT click Reset or Generate Initial Batch** — all your scored rows stay intact.
3. Click **Suggest & Place Next Bayesian Batch** again.

### Is It OK to Skip an Unprinted / Duplicate Batch?
**Yes!** The optimizer **only trains on rows that have scores entered**. If you clicked Suggest before widening a bound and ended up with an unprinted batch (like `#14–#17`), just leave those boxes blank, don't print them, and only print/score the new batch.

### When Should You Stop?
Stop when either:
- You hit **`9/10` or `10/10`** across the spans you care about, **or**
- Multiple coupons around the **GP Predicted Optimum** all tie at the same plateau score and the GP predicts no higher score anywhere inside your ranges (at that point either lock it in, or start a fresh Stage 2 session with widened bounds).

---

## 8. Applying Your Winning Settings

You have two apply buttons — pick the one that fits your scores:

### Option A: **Apply Best to Preset** (Top-Right Green Button)
Use this when **one single recipe** scored great across every span (for example, `9 / 9 / 9 / 9` across `5–50 mm`), or when all spans scored identically:
1. Click **Apply Best to Preset** — writes your winning `bridge_speed`, `bridge_flow`, `bridge_density`, and filament `overhang_fan_speed`.
2. Revert any temporary calibration speed/cooling tweaks, then click **Save** on your Process & Filament presets.

### Option B: **Derive Optimal Tiers → Apply All 3 Bridge Tiers** (Left Card)
Use this when short, medium, and long spans clearly want **different** settings (e.g., fast `25 mm/s` works on `5 mm` spans, while `30–50 mm` spans need `5–10 mm/s` and lower flow):
1. Click **Derive Optimal Tiers** — queries the GP separately at **Short (`4 mm`)**, **Medium (`12 mm`)**, and **Long (`35 mm`)**.
   - *(Note: only use this if your test actually printed long spans around `30–50 mm`; if your model only went up to `25 mm`, the `35 mm` long tier is extrapolating.)*
2. Click **Apply All 3 Bridge Tiers** — automatically enables **Quality → Bridging → Enable length-tiered bridges** (`Short ≤ 5 mm`, `Medium ≤ 20 mm`, `Long > 20 mm`) and fills all three tiers.
3. Revert temporary speed/cooling tweaks and click **Save** on your Process preset.

---

## 9. Troubleshooting & Diagnostic Checklist

Every one of these came directly from real live calibration runs:

### 1. "Why are my narrow bridges dark blue instead of teal in Preview?"
- **Dark blue** = **Overhang wall** (`erOverhangPerimeter`).
- **Teal / light blue** = **Bridge** (`erBridgeInfill`).
- In OrcaSlicer, unsupported **walls/perimeters** over air are always Overhang walls; only the **interior** inside the walls becomes Bridge infill. If a bridge bar is thin and has `2–3` wall loops, the walls eat the entire width and leave **zero teal bridge lines**, so `bridge_flow`, `bridge_density`, and tiered `bridge_fan_speed` never fire on that bar.
- **Built-in protection:** OrcaSlicer Godmode automatically forces `wall_loops = 1`, both narrow-bridge-to-solid thresholds `= 0`, and `enable_support = false` per object on Bayesian bridge batches. If a custom model's bars are still too narrow for even 1 wall + 1 bridge line, use the built-in **Multi-Span Bridge Coupon** (`6–8 mm` wide).

### 2. "Why are there small gaps / missing bridge lines inside narrow fingers?"
- With `wall_loops = 1`, bridge line packing is discrete: if the leftover interior pocket is e.g. `1.6×` one bridge line width, Orca places 1 full line and leaves the leftover sliver empty.
- **OrcaSlicer never runs gap fill on bridges**, so tiny leftover gaps on very narrow fingers are normal geometry packing — not a broken override. Focus on the wider teal spans when diagnosing settings.

### 3. "Why is my printer screen showing the fan speed jumping around mid-coupon?"
- **Usually completely normal!** Even on a single coupon on the bridge layer, OrcaSlicer commands different fan speeds for different features:
  - **Teal `Bridge`** → that coupon's per-object Bayesian bridge fan (`40%`, `70%`, `100%`, etc.).
  - **Dark-blue `Overhang wall`** → your filament's global `overhang_fan_speed` (often `90–100%` on every coupon).
  - **`Internal Bridge`** → your filament's `internal_bridge_fan_speed` (or overhang fan).
  - **Normal walls / solid** → your filament's layer cooling (`fan_min_speed`, e.g. `60%`).
- Always verify in **Preview → Fan Speed** (hovering/looking specifically at the teal bridge lines) rather than judging from a quick glance at the printer LCD while it's printing a wall or pillar.

### 4. "When should I cancel a calibration print?"
- **Cancel early** if you discover in Preview (or live) that fan/speed/flow didn't actually vary across coupons, or that supports accidentally generated under the bridges.
- **Why:** Scoring a misconfigured print feeds **false labels** into the GP (e.g., crediting `40%` fan when the printer really ran `100%`), which sends Batch 2 in the wrong direction.

### 5. "Keep your Studio table in sync with what is physically printing!"
- **Never click Generate Initial Batch or Reset** after slicing a plate that is currently printing — doing so replaces the session table on disk with new random parameters that won't match the plastic on your build plate!
- If you want to close OrcaSlicer while a plate prints, click **Export JSON** first as a snapshot of that exact batch.

---

## 10. Saving, Backing Up, and Reloading Sessions Later

- **Automatic save:** Every change and score is auto-saved to:
  ```
  %APPDATA%\OrcaSlicer\top_surface_optimizer_session.json
  ```
  *(On Windows: `C:\Users\<YourName>\AppData\Roaming\OrcaSlicer\top_surface_optimizer_session.json`)*
  As long as you don't click **Reset** or change templates, closing and reopening OrcaSlicer brings your exact session right back.

- **Archiving a finished calibration:** Click **Export JSON** in the top bar and rename the file something memorable (e.g., `PLA_Basic_Black_0.4mm_bridges.json`).

- **Reloading a saved JSON later:**
  1. Close the Studio window (or OrcaSlicer).
  2. Copy your archived `.json` file over `%APPDATA%\OrcaSlicer\top_surface_optimizer_session.json`.
  3. Reopen **Calibration → Top Surface Optimizer (Box-Behnken + Bayesian)** — all your past samples, scores, heatmaps, and bounds come right back so you can inspect them or run another round.

---

## 11. Real Worked Example: Going from `1/10` to `9/10` on 50 mm Bridges

Here is an actual calibration progression on a **Bambu Lab A1 (0.4 mm nozzle, PLA)** showing how Bayesian calibration converges fast when you read the clues:

### Stage 1 — Broad Sweep (Custom Bridge Model, `5–25 mm` spans)
- **Initial ranges:** Speed `5–20 mm/s`, Flow `1.0–1.5`, Density `100–110%`, Fan `40–100%`.
- **Result:** Every high-flow coupon (`1.3–1.5`) scored **`1/10`**. Best was `#1` (`10 mm/s · 1.07 flow · 105% · 80% fan`) at **`6/10`**.
- **Clue:** Round 2 pinned straight against the flow floor (`1.00`) → lowered flow min to `0.85` → `#22/#23/#25` (`10 mm/s · 0.88–0.97 flow · 105% · 80% fan`) jumped to **`7/10`** across every span.

### Stage 2 — Fresh Zoomed-In Run (Built-In Multi-Span Bridge Coupon, `5, 15, 30, 50 mm`)
- **Reset** session and switched to the built-in **Multi-Span Bridge Coupon** with focused ranges: Speed `10–40 mm/s`, Flow `0.75–1.05`, Density `90–115%`, Fan `70–100%`.
- **Batch 1 (6 coupons = 24 span scores):**
  - `#3` (`10 mm/s · 0.87 flow · 105% · 100% fan`) led on short/medium spans: **`7 / 5 / 3 / 2`**.
  - `#1` (`0.79` flow) and `#4` (`0.75` flow) beat `#3` on `30 mm` (**`4`**).
  - Fast speeds (`25–30 mm/s`) dropped hard.
  - **Clue:** Best speed was pinned at the floor (`10`), best 30 mm flow was pinned at the floor (`0.75`), and no coupon had combined slow speed + low flow + `100%` fan + high density yet.
- **Batch 2 (widened speed min `10 → 5` and flow min `0.75 → 0.65`, kept all 24 scores, 6 new coupons):**
  - **`#7`** (`5 mm/s · 0.81 flow · 115% density · 100% fan`) jumped straight to **`9 / 9 / 9 / 9`** across **5 mm, 15 mm, 30 mm, AND 50 mm**!

### Key Takeaway
Notice why Stage 2 worked so well: **we let the data tell us which range wall to open next** (`flow` lower, `speed` slower, `fan` higher, `density` tighter) — turning a `2/10` `50 mm` bridge into a `9/10` in just **two 6-coupon plates**.
