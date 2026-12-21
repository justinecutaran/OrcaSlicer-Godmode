# Radius-Dependent Small-Hole Compensation & Bolt/Bearing Clearance Studio

## Purpose

A single constant `xy_hole_compensation` cannot simultaneously calibrate small screw holes (`M2–M6`, `Ø1.6–6.8 mm`) and large bearing bores (`608 Ø22 mm`, `625 Ø16 mm`). Chordal polygon discretization and inward nozzle hoop drag pull small perimeters inward inversely with radius, causing `M2–M4` holes to print `0.10–0.25 mm` undersized even when large bores and outer dimensions are calibrated to `±0.01 mm`.

This subsystem adds:
1. **A radius-dependent small-hole compensation curve** applied per hole polygon during slicing (`PrintObjectSlice.cpp`), with optional per-filament standard and post-annealing overrides (`PrintApply.cpp`).
2. **A 1-plate procedural Bolt & Bearing Clearance Gauge Block** (`96 × 64 × 6 mm`, 19 features spanning `M2–M8` tap/clearance, `M3/M4` hex nut traps, and `MR105 / 625 / 608` bearing bores) and an interactive **Bolt & Bearing Clearance Studio** (`BoltBearingStudioDialog`) that solves both `xy_hole_compensation` and `small_hole_compensation_boost` in closed form via weighted least squares.

## Geometry & Curve Model (`SmallHoleCompensation.{hpp,cpp}`)

### Rotation-Invariant Effective Hole Diameter

Each 2D hole `Polygon` inside an `ExPolygon` is classified by its unscaled area \(A\) and perimeter \(P\):
- On circular and regular polygonal holes (isoperimetric quotient \(q = 4\pi A / P^2 \ge 0.75\)), effective diameter uses the hydraulic diameter \(D_h = 4A / P\), which equals exact diameter \(D\) on circles and exact across-flats width \(W\) on hexagonal nut traps and square cutouts regardless of Z rotation.
- On elongated slots (\(q \le 0.65\)), effective diameter uses exact stadium-slot width \(W_{\text{stadium}} = (P - \sqrt{\max(0, P^2 - 4\pi A)}) / \pi\), smoothly blended over \(q \in (0.65, 0.75)\). A narrow `M3` adjustment slot therefore receives `M3` clearance boost regardless of slot length or orientation.

### Taper Function & Slicing Semantics

Given `small_hole_min_diameter` \(D_{\min}\) (default `2.0 mm`) and `small_hole_max_diameter` \(D_{\max}\) (default `12.0 mm`):
\[
f(D) = \begin{cases}
1, & D \le D_{\min} \\
\left(\dfrac{D_{\max} - D}{D_{\max} - D_{\min}}\right)^2, & D_{\min} < D < D_{\max} \\
0, & D \ge D_{\max}
\end{cases}
\]
Each hole receives total radial compensation:
\[
\Delta r(D) = \text{xy\_hole\_compensation} + \text{small\_hole\_compensation\_boost} \cdot f(D)
\]
- Above \(D_{\max}\), \(f(D) = 0\) with zero slope, leaving large bearing bores (`Ø16 mm`, `Ø22 mm`) strictly governed by `xy_hole_compensation`.
- When `enable_small_hole_compensation == false` (default) and filament overrides are `nil`, slicing executes the stock code path byte-for-byte.
- Precedence per object follows **Explicit Object override > Explicit Plate override > Filament Annealed (`filament_annealed_small_hole_boost` when `use_annealed_shrinkage` is true) > Filament Standard (`filament_small_hole_boost`) > Global Process**. Setting a non-nil filament boost auto-enables `enable_small_hole_compensation` for objects using that filament unless explicitly disabled on the object.

## Curve Fitting & Calibration Studio (`BoltBearingStudioDialog`)

Given measured hole diameters \(M_i\) (or quick fit scores `Tight / Snug / Good / Loose` mapped to calibrated diameter offsets around \(D_i\)), required incremental radial shift is \(y_i = (D_i - M_i)/2\). Because \(y(D) = \Delta c_{\text{base}} + \Delta b \cdot f(D)\) is linear in \((\Delta c_{\text{base}}, \Delta b)\), `fit_small_hole_compensation_curve()` solves the \(2 \times 2\) weighted normal equations in closed form and chains the result onto `(prev_base_hole_mm, prev_boost_mm)`.
