# Preview Weak Z-Plane & Thermal Bonding Heatmap with 1-Click Reinforcement

## Purpose

While OrcaSlicer Godmode provides **Interlocking Strength Toolpaths** (`stagger_perimeters`, `interlocking_solid`) and **Plate-Level Height Range Modifiers**, users previously had no automated Preview diagnostic to locate structural cross-section necks, thermal cold-weld delamination planes, short-layer overheating zones, or vertically stacked crack-starter seams before printing.

## Architecture

1. **Multi-Mode Z-Plane Structural & Thermal Scorer (`src/libslic3r/GCode/WeakZPlaneAnalyzer.{hpp,cpp}`):**
   - `analyze_weak_z_planes` evaluates every structural layer `l >= 2` from `GCodeProcessorResult::moves`:
     - **Cross-Section Neck (`neck_risk`):** Abrupt extrusion-area step drops (`|A[l] - A[l-1]| / max(A)`) and local `±4`-layer bottleneck contractions.
     - **Thermal Cold-Weld (`cold_weld_risk`):** Long prior-layer cooling duration (`> 18 s`) paired with high part-cooling fan (`>= 55%`), reducing inter-layer polymer chain diffusion.
     - **Short-Layer Overheating (`overheat_risk`):** Sub-`4.5 s` layer time with insufficient fan cooling.
     - **Aligned Seam Stress Stack (`seam_stack_risk`):** Vertically aligned (`<= 0.9 mm` XY) seams across `±2` consecutive layers on slender (`<= 16 mm` span or `<= 140 mm^2` area) cross-sections.
   - Contiguous elevated-risk layers (`combined_risk >= 0.38`, bridging 1-layer gaps) are clustered into ranked `WeakZBand` intervals `[z_low, z_high]` with failure-mode-specific reinforcement prescriptions.

2. **3D Halo Overlay & 1-Click Height-Range Reinforcement (`GCodeViewer.{hpp,cpp}`):**
   - Projects `Green -> Amber -> Crimson` 3D Z-slice bounding halos directly onto `ImGui::GetBackgroundDrawList()` alongside a full-height color profile bar and **`Inspect Band`** layer-slider isolation.
   - **`1-Click Reinforce Z-Band`** records an Undo snapshot (`Plater::TakeSnapshot`) and attaches a Plate-Level Height-Range Modifier (`plate->plate_host().layer_config_ranges()[{z_low, z_high}]`) configured with `+1..+2` `wall_loops`, `stagger_perimeters`, `interlocking_solid`, `seam_position = spRandom`, or `outer_wall_speed` throttling.
