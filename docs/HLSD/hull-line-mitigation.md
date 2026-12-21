# Automatic Hull-Line (Cross-Section Shrink-Step) & Cold-Weld Mitigation

## Purpose

When a 3D print transitions abruptly from a dense horizontal floor (`stTop` / solid deck) to thin hollow perimeter walls (the classic "Benchy hull line" and enclosure floor step), two coupled physical defects occur:
1. **Differential thermal contraction / corner bulge:** The solid deck contracts across its entire cross-section (or bulges from internal solid over-pressure), creating a visible horizontal step on the outer wall right at the floor-to-wall boundary.
2. **Cold-weld Z-delamination plane:** Because the solid floor layer takes several times longer to print than the thin wall above it, the substrate cools significantly before the first thin wall arrives — and blasting that first thin wall with `100%` part-cooling fan creates a brittle Z-axis fracture plane on PET-CF, PLA, and ABS/ASA.

## Algorithm (`src/libslic3r/HullLineMitigation.{hpp,cpp}`)

1. **Cross-Section Discontinuity Detection (`compute_hull_line_transitions`):**
   - Evaluates sliced solid cross-sectional area \(A_k = \sum \text{area}(\text{lslices}_k)\) across layers `1..N-1` (explicitly excluding `layer 0` so bed adhesion and elephant-foot compensation remain untouched).
   - Flags any step \(k \to k+1\) where \((A_k - A_{k+1}) / A_k \ge \text{hull\_line\_area\_drop\_pct}\).
   - Spreads a smooth raised-cosine weight \(w \in [0, 1]\) across `hull_line_transition_layers` centered on \(k\) (floor side) and \(k+1\) (thin-wall side).
2. **Coordinated Three-Axis Mitigation:**
   - **Floor XY Micro-Offset (`PrintObjectSlice.cpp`):** Offsets `LayerRegion::slices` outer contours by `hull_line_xy_compensation_mm * w` on floor-side transition layers while keeping `Layer::lslices` un-offset so `detect_surfaces_type()` never generates spurious top/bottom slivers.
   - **Outer-Wall Speed Blend (`GCode.cpp`):** Smoothly scales `erExternalPerimeter` speed toward `hull_line_outer_wall_speed_cap_pct` across the transition band to eliminate wall sheen steps.
   - **Cold-Weld Fan Cap (`CoolingBuffer.cpp`):** Caps `fan_speed_new` toward `hull_line_fan_cap_pct` across the transition band so the first thin-wall layers fuse strongly into the cooled floor.
   - When `enable_hull_line_mitigation == false` (default), output is 100% byte-identical to stock.
