# Universal Contextual Bayesian Optimizer — High Level Design

## Purpose and scope

Manual 1D calibration towers cannot capture multi-parameter interactions (such as
line width × flow ratio × speed, or bridge speed × flow × density × fan across
different span lengths). `Slic3r::BayesianOptimizer` provides a self-contained,
Eigen3-backed N-dimensional mixed-type Contextual Bayesian Optimization engine in
`libslic3r`, paired with `ConfigParamBridge` and the modeless **Universal Bayesian
Parameter Studio** (`TopSurfaceOptimizerDialog`) in `slic3r::GUI`.

## Core engine (`src/libslic3r/BayesianOptimizer.hpp/.cpp`)

`BayesianOptimizer` depends only on `Eigen/Dense` and supports arbitrary parameter
schemas defined via `std::vector<BoParamSpec>`:

- **Mixed parameter types:** `Continuous`, `Integer` (with optional `step`
  quantization), and `Categorical` (integer-indexed categories with Hamming-style
  kernel distance).
- **Context axes (`is_context = true`):** Observed environmental variables such as
  `bridge_span_mm` that enter the Gaussian Process kernel jointly with tunable
  parameters `(x, c)` without being directly selected as plate-level overrides.
- **Dimension-adaptive Initial Design of Experiments (`generate_initial_design`):**
  - `D_tune == 1`: stratified uniform grid.
  - `D_tune == 2` (`n == 9`): Central Composite Design (CCD).
  - `D_tune == 3` (`n == 13`): exact 3-factor Box-Behnken Design (preserving the
    original 13-tile Top Surface workflow).
  - All other `(D_tune, n)`: deterministic Sobol low-discrepancy sequence.
- **ARD Matérn-5/2 Gaussian Process (`fit` / `predict`):**
  - Fits per-dimension length scales `ell[d]` (Automatic Relevance Determination,
    bounded in `[0.05, 2.5]` with a weakly-informative Log-Normal MAP prior),
    signal variance `sigma_f`, and observation noise `sigma_n` by maximizing MAP log
    marginal likelihood, down-weighting insensitive parameters without collapsing
    tuning dimensions to flat planes when a context axis dominates total variance.
  - Uses automatic Cholesky jitter escalation (`factorize_with_jitter`) with a
    deterministic isotropic fallback so collinear or duplicate samples never fail.
- **Scalable batch acquisition (`suggest_batch`):**
  - Evaluates Expected Improvement (`EI`, anchored on a noisy-BO plug-in posterior
    mean incumbent `mu*` per context and a per-slot exploration ramp) or Upper
    Confidence Bound (`UCB`) over a global Sobol candidate set plus multi-start
    local refinement around top candidates.
  - Uses Kriging Believer fantasization (keeping the real observed incumbent pinned
    across fantasy updates) plus both a stage-aware historical spacing floor and a
    wider intra-batch separation floor (`>= 0.22`, down-weighting 2-level toggles)
    to propose genuinely distinct parallel batches for single-plate printing.
  - When context dimensions are present (`fixed_contexts`), aggregates acquisition
    across all target contexts so the next batch targets whichever spans remain
    uncertain or underperforming.
- **Per-context optimal extraction (`optimize_for_context`):**
  - Solves `argmax_x mu(x, context_vals)` for any requested context value (e.g.,
    deriving optimal Short, Medium, and Long bridge tier parameters from one shared
    multi-span GP model).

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
hosts `resources/web/dialog/TopSurfaceOptimizer/` and routes all DoE, GP fitting,
2D contour grid evaluation, bridge-tier derivation, plate generation, and preset
writes to the C++ backend:

- **5 Built-in Templates:**
  1. `Top Surface` (3-factor Box-Behnken + ARD GP; backward compatible with legacy
     saved sessions in `data_dir()/top_surface_optimizer_session.json`)
  2. `Multi-Length Bridges` (Contextual BO over span lengths `5, 15, 30, 50 mm` →
     1-click derive & apply Short / Medium / Long tiers to `enable_length_tiered_bridges`)
  3. `Ironing` (`ironing_flow`, `ironing_speed`, `ironing_spacing`)
  4. `Overhangs` (`overhang_3_4_speed`, `overhang_4_4_speed`, `overhang_fan_speed`)
  5. `Custom` (pick any 1–8 `PrintConfig` parameters from the live searchable catalog)
- **3 Specimen Generators (`Plater::calib_bayesian_batch`):**
  - `FlatTile` — parametric flat calibration tile grid with per-object overrides.
  - `MultiSpanBridgeCoupon` — parametric multi-span bridge comb (pillars + bridges
    across configured span lengths) with per-object overrides.
  - `CloneSelectedModel` — clones the currently selected part on the build plate
    into a grid with per-object overrides so real part geometry can be tuned directly.
- **Bridge specimen hardening:** When the Multi-Length Bridges template, a
  `MultiSpanBridgeCoupon`, or any `bridge_*` / `overhang_fan_speed` override is
  active, `calib_bayesian_batch` forces per-object `wall_loops = 1`,
  `min_external_bridge_sliver_width = 0`, `min_internal_bridge_sliver_width = 0`, and `enable_support = false`, then mirrors
  `bridge_speed` / `bridge_flow` / `bridge_density` / `bridge_fan_speed` into the
  per-object Short/Medium/Long length-tiered bridge fields. This keeps teal Bridge
  infill on narrow spans and gives each specimen an independent fan/speed/flow/
  density combo even when cloning a user model.
