# Pre-Flight Printability & Bedslinger Failure Guard

## Purpose

Slicing previously succeeded silently even when a plate carried severe mechanical, dimensional, or extrusion hazards on a bedslinger — such as tall narrow Y-base parts prone to bed leverage detachment, tiny unbrimmed first-layer islands, stacked legacy + native shrinkage scripts, `> 2.2x` volumetric flow steps into outer walls, or sub-line-width features dropped during slicing.

## Architecture

1. **Post-Slice Hazard Analyzer (`src/libslic3r/GCode/PreFlightGuard.{hpp,cpp}`):**
   - `evaluate_preflight_guard` runs in a single linear pass over `GCodeProcessorResult::moves` (paired with `Print` layers and `EffectiveSliceAuditReport`) at the end of `GCodeViewer::load_as_gcode`:
     - **Bedslinger Y-Axis Tip-Over & Wobble:** Computes volume-weighted extruded `CoM_Z` vs. Layer-1 Y contact footprint span (crediting attached `erSkirtBrim` / raft / support base) -> `tipover_index = CoM_Z / max(1.0, Y_span)`.
     - **Tiny Unbrimmed First-Layer Contact:** Flags tall (`>= 15 mm`) unbrimmed objects with `< 35 mm^2` or `< 5 mm` Layer-1 contact span.
     - **Stacked / Conflicting Compensations:** Surfaces `EffectiveSliceAuditReport` errors/warnings (`DOUBLE_STACK_POST_PROCESS`, `ISOTROPIC_AND_AXIS_FILAMENT_SHRINK`, `DEEP_NEGATIVE_Z_OFFSET`, etc.).
     - **Outer-Wall Volumetric Flow Shocks:** Detects abrupt `>= 2.2x` (`>= 4 mm^3/s` delta) volumetric flow transitions entering `erExternalPerimeter` across real segments (`>= 0.8 mm`, avoiding false positives on micro-wipe/scarf steps).
     - **Vanished Sub-Line-Width Features:** Scans sliced `PrintObject` layers for non-empty `lslices` (`>= 0.35 mm^2`) that produced zero perimeter/infill extrusions.

2. **Preview Status Pill & 1-Click Remediations (`GCodeViewer.{hpp,cpp}`):**
   - Displays a color-coded **Pre-Flight** pill in Preview (`All Clear` / `Warning(s)` / `Critical`) with **`Jump to Layer`** scrubbing and 1-click fixes (`Enable 6mm Brim + Z-Dynamics`, `Enable 6mm Outer Brim`, `Use Arachne + Thin Walls`, `Remove Legacy Script`, `Open Slice Audit`).
