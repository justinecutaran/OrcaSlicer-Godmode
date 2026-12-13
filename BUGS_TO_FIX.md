# Bugs & Improvements to Fix

## 1. Geometry-Aware Outer Wall Profiles (Concave / Convex / Straight — Independent of Overhangs)

- **Category:** Feature Enhancement / Print Quality Fix (related to Feature #36: Geometry-Aware Overhang Profiles)
- **Status:** Open

### Problem
On helical internal threads and tight circular bores, every horizontal slice contains both:
1. A downward-facing overhanging arc (`Concave overhang` active, e.g. `12 mm/s`), and
2. A supported upward-facing or vertical arc (`0%` overhang, directly above filament from the previous layer).

Because Geometry-Aware Overhang Profiles only activate above `overhang_geometry_min_overhang` (`5–100%`), the nozzle slows to `12 mm/s` on the overhanging half of the bore and then **abruptly accelerates back to full `Outer wall` speed (e.g. `200 mm/s`) mid-circle** the instant filament appears underneath.

This causes **concave bowstringing / chord-pulling even on non-overhanging (`0%` overhang) walls**:
- An abrupt `12 → 200 mm/s` jump mid-arc introduces extruder / Pressure Advance lag that briefly starves the bead right as tension spikes.
- Even on a fully supported vertical or upward-sloping concave arc of radius \(R\), radial inward filament tension (\(F \propto T / R\)) still peels the molten bead off the inner wall and pulls it across the chord at high outer-wall speeds.

### Proposed Fix
Add **Geometry-Aware Outer Wall Profiles (`Outer wall: Concave / Convex / Straight`)** that apply based on wall curvature alone (including `0%` overhang / fully supported walls):
- Classify outer wall segments (or arcs below a configurable max radius) into **Straight**, **Convex**, and **Concave** using the existing circumcircle curvature + inside/outside sign classification in `src/libslic3r/GCode/OverhangGeometry.hpp/.cpp` (using current-layer polygon/hole interior side instead of requiring `prev->lslices` overhang).
- Provide per-geometry **Outer wall** controls (e.g. speed, acceleration, optional flow / fan) for:
  - **Outer wall — Concave** (inner bores, internal threads, inside fillets — caps speed/accel so inner holes never jump to `200 mm/s` regardless of overhang)
  - **Outer wall — Convex** (outer cylinders, male threads, outside corners)
  - **Outer wall — Straight** (flat exterior walls — keeps full `200 mm/s` speed)
- Define clear precedence with Feature #36 (`Geometry-Aware Overhang Profiles`): when a segment is both a concave outer wall *and* a concave overhang, take the more conservative speed/accel (or let the overhang profile override while non-overhanging segments fall back to the concave outer wall profile instead of full `200 mm/s`).

### Key Files Likely Involved
- `src/libslic3r/GCode/OverhangGeometry.hpp/.cpp` — generalize curvature + concavity classifier to work on current-layer boundaries (no overhang required)
- `src/libslic3r/GCode/ExtrusionProcessor.hpp` & `src/libslic3r/GCode.cpp` — apply outer-wall geometry profiles on `erExternalPerimeter`
- `src/libslic3r/GCode/CoolingBuffer.cpp` — optional fan marker support if per-geometry outer-wall fan is included
- `src/libslic3r/PrintConfig.hpp/.cpp`, `src/libslic3r/Preset.cpp`, `src/libslic3r/PrintObject.cpp` — new config options (gated behind a toggle, default off for backward compatibility)
- `src/slic3r/GUI/Tab.cpp`, `src/slic3r/GUI/ConfigManipulation.cpp`, `src/slic3r/GUI/GUI_Factories.cpp` — GUI settings under **Speed** or **Quality → Wall generator / Precision**
