# Universal Contextual Bayesian Optimizer — High Level Design

## Purpose and scope

Manual 1D calibration towers cannot capture multi-parameter interactions (such as
line width × flow ratio × speed, seam scarf length × flow × speed, or bridge
speed × flow × density × fan across different span lengths). The **Universal
Bayesian Parameter Studio** (`TopSurfaceOptimizerDialog`) pairs a hot-reloadable,
zero-dependency JavaScript optimization engine
(`resources/web/dialog/TopSurfaceOptimizer/bayesian_engine.js`) with native C++
host services (`TopSurfaceOptimizerDialog`, `ConfigParamBridge`, and
`Plater::calib_bayesian_batch`) in `slic3r::GUI` / `libslic3r`.

## Architecture: decoupled JS math engine + C++ host

The four pure JSON-in / JSON-out optimization operations (`bo_init_doe`,
`bo_fit_and_suggest`, `bo_predict_grid`, `bo_derive_bridge_tiers`) execute
directly inside the WebView2 Studio UI via `BayesianEngine` (`bayesian_engine.js`,
UMD module runnable in both browser WebView2 and Node.js). `build/src/Release/resources`
is junctioned to `resources/`, so optimizer tuning and regression tests run in
milliseconds via Node without rebuilding `orca-slicer.exe`.

OrcaSlicer C++ retains host responsibilities:
- Discovering live tunable `PrintConfig` metadata (`ConfigParamBridge`)
- Spawning labeled calibration plates with per-object overrides (`Plater::calib_bayesian_batch`)
- Applying winning parameters or multi-knot bridge curves to active Process / Filament presets
- Persisting sessions and per-filament baked calibration value sets (`filament_bayesian_sets`)

`Slic3r::BayesianOptimizer` (`src/libslic3r/BayesianOptimizer.hpp/.cpp`) remains
available in `libslic3r` as a compiled C++/Eigen3 engine and IPC fallback.

## Core engine (`resources/web/dialog/TopSurfaceOptimizer/bayesian_engine.js`)

`BayesianEngine` supports arbitrary mixed-type parameter schemas:

- **Mixed parameter types:** `continuous`, `integer` (with optional `step`
  quantization), and `categorical` (integer-indexed categories with Hamming-style
  kernel distance).
- **Context axes (`isContext = true`):** Observed environmental variables such as
  `bridge_span_mm` that enter the Gaussian Process kernel jointly with tunable
  parameters `(x, c)` without being directly selected as plate-level overrides.
- **Unclamped historical normalization:** `normalizeSingle()` intentionally avoids
  clamping historical observations to `[0, 1]` when bounds are adjusted so out-of-bounds
  measurements retain true relative kernel distances instead of piling onto `0`/`1` walls.
- **Dimension-adaptive Initial Design of Experiments (`generateInitialDesign`):**
  - `D_tune == 1`: stratified uniform grid.
  - `D_tune == 2` (`n == 9`): Central Composite Design (CCD).
  - `D_tune == 3` (`n == 13`): exact 3-factor Box-Behnken Design.
  - All other `(D_tune, n)`: deterministic Cranley-Patterson shifted Joe-Kuo Sobol
    sequence (dims 1–16, Halton prime fallback beyond 16).
- **ARD Matérn-5/2 Gaussian Process (`fit` / `predict`):**
  - Fits per-dimension length scales `ell[d] ∈ [0.05, 3.0]`, signal standard
    deviation `sigma_f ∈ [0.15, 3.0]`, and observation noise `sigma_n ∈ [0.01, 0.85]`
    by maximizing MAP log marginal likelihood via multi-start projected Adam with
    exact analytical gradients.
  - Applies calibrated literature MAP priors (Hvarfner et al., ICML 2024; BoTorch
    0.12+ `SingleTaskGP`): dimension-scaled lengthscale prior
    `log(ell_d) ~ Normal(log(0.65) + 0.5 * log(D), 0.85^2)`, observation noise
    prior `log(sigma_n) ~ Normal(-2.0, 0.60^2)`, and outputscale prior
    `log(sigma_f) ~ Normal(0.0, 0.50^2)` so small human-scored plates (`n = 6..15`)
    cannot inflate `sigma_n → 1.0` and flatten real peaks.
  - Uses automatic Cholesky jitter escalation (`1e-6 .. 1e-2`) with a deterministic
    isotropic fallback so collinear or replicate samples never fail.
  - Reuses the fitted model directly across all three `22×22` slice heatmaps in
    `predictGrid()`, avoiding redundant refits on UI updates.
- **Numerically stable Analytic `LogEI` & Kriging Believer batching (`suggestBatch`):**
  - Implements the 3-branch stable `log_h(z) = log(phi(z) + z * Phi(z))`
    (Ament et al., NeurIPS 2023) using rational Chebyshev `erfcx`, `log1mexp`, and
    the asymptotic negative-tail expansion (`z <= -25`) so `LogEI` never underflows
    to `0.0` in negative-`z` regions.
  - Anchors EI on noisy-BO plug-in posterior mean incumbents (`mu*` globally, or
    per-context `mu*_c`), maps the UI exploration slider `[0, 1]` to standardized
    `xi ∈ [0.0, 0.12]`, and pins Slot 0 to `xi = 0.0` (pure `LogEI`) with a smooth
    ramp across slots `1..q-1`.
  - Decouples historical deduplication (`0.05` RMS, preventing near-clones without
    blacking out Box-Behnken ridges) from intra-batch separation (`0.16` RMS,
    down-weighting 2-level discrete toggles to `0.08` so fan-only flips cannot pass
    as distinct coupons).
  - Drives parallel batch diversity via **Kriging Believer** using crisp fantasy
    observation variance (`min(sigma_n^2, 0.05^2)`) on pending rows while preserving
    real training noise on observed rows; in multi-context mode, evaluates all
    context fantasy means before mutating the fantasy state.
  - Seeds acquisition search with 1,536 Sobol points plus the current GP posterior
    mean optimum (`optimizeForContext`), top observed winners, and local axial /
    diagonal perturbations (`±0.05, ±0.12, ±0.22`), followed by multi-start
    coordinate + pairwise diagonal refinement.
- **Evidence-driven adaptive bounds (`adaptBounds` / `computeHardBoundsForSpecs`):**
  - Expands a bound by `+25%` of span (clamped by `PrintConfig` min/max metadata
    and physical domain caps) strictly when measured top-quartile observations press
    within `8%` of that edge and outperform the interior mean.
- **Per-context optimal extraction & bridge-tier curve (`optimizeForContext`, `deriveBridgeTiers`):**
  - Solves `argmax_x mu(x, context_vals)` over the full historical observation
    envelope (with integer step GCD recovery) so tightening bounds on a later span
    never clips proven earlier-span winners.

## Generic PrintConfig bridge (`src/libslic3r/ConfigParamBridge.hpp/.cpp`)

`ConfigParamBridge` eliminates per-feature config boilerplate:
- `apply_bo_value_to_config(cfg, key, num_val, str_val)` looks up
  `print_config_def.get(key)`, clamps numeric values to `[min, max]`, and writes
  the proper `ConfigOption` (`coFloat`, `coPercent`, `coFloatOrPercent`,
  `coFloats`, `coFloatsNullable`, `coFloatsOrPercents`, `coInt`, `coInts`,
  `coBool`, `coBools`, `coEnum`) without throwing on unknown keys.
- `list_tunable_print_config_keys(current_cfg)` exports searchable JSON metadata
  (`key`, `label`, `category`, `type`, `min`, `max`, `unit`, `current_value`,
  `scope`, `categories`) so the UI can tune any process, object, or filament
  setting.

## Parameter Studio GUI & specimen spawning

`TopSurfaceOptimizerDialog` (`src/slic3r/GUI/TopSurfaceOptimizerDialog.hpp/.cpp`)
hosts `resources/web/dialog/TopSurfaceOptimizer/`:

- **6 Built-in Templates:**
  1. `Top Surface` (3-factor Box-Behnken + ARD GP; backward compatible with legacy
     saved sessions in `data_dir()/top_surface_optimizer_session.json`)
  2. `Multi-Length Bridges` (Contextual BO over span lengths `5, 15, 30, 50 mm` →
     1-click derive & apply Short / Medium / Long tiers and smooth multi-knot curves
     to `enable_length_tiered_bridges` / `bridge_length_curve`)
  3. `Seams & Scarf Joint` (`seam_gap`, `seam_slope_min_length`, `seam_slope_steps`, `outer_wall_speed`)
  4. `Ironing` (`ironing_flow`, `ironing_speed`, `ironing_spacing`)
  5. `Overhangs` (`overhang_3_4_speed`, `overhang_4_4_speed`, `overhang_fan_speed`)
  6. `Custom` (pick any 1–8 `PrintConfig` parameters from the live searchable catalog)
- **3 Specimen Generators (`Plater::calib_bayesian_batch`):**
  - `FlatTile` — parametric flat calibration tile grid with per-object overrides.
  - `MultiSpanBridgeCoupon` — parametric multi-span bridge comb (pillars + bridges
    across configured span lengths) with per-object overrides.
  - `CloneSelectedModel` — clones the currently selected part on the build plate
    into a grid with per-object overrides so real part geometry can be tuned directly.
- **Bridge specimen hardening:** When the Multi-Length Bridges template, a
  `MultiSpanBridgeCoupon`, or any `bridge_*` / `overhang_fan_speed` override is
  active, `calib_bayesian_batch` forces per-object `wall_loops = 1`,
  `min_external_bridge_sliver_width = 0`, `min_internal_bridge_sliver_width = 0`,
  and `enable_support = false`, then mirrors `bridge_speed` / `bridge_flow` /
  `bridge_density` / `bridge_fan_speed` into the per-object Short/Medium/Long
  length-tiered bridge fields.
