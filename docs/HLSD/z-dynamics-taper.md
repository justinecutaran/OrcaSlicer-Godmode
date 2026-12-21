# Bedslinger Z-Height Dynamics Taper (`ZDynamicsTaper`)

## Purpose

On bedslinger printers (such as the Bambu Lab A1 and A1 Mini), the heated bed accelerates the entire printed mass back and forth along the **Y axis**. As Z height climbs on tall slender parts, flexural cantilever torque scales with \(Z^2\), causing visible Y-axis ringing, upper-layer seam/wall chatter, layer shifts, or catastrophic bed detachment — forcing users to manually stack 4–6 Height Range Modifiers on every tall part.

## Physics & Taper Curve (`src/libslic3r/GCode/ZDynamicsTaper.{hpp,cpp}`)

1. **Smoothstep \(C^1\) Height Ramp:**
   Above `z_dynamics_start_height` \(Z_{\text{start}}\) up to `z_dynamics_end_height` \(Z_{\text{end}}\), normalized progress \(u = \text{clamp}((z - Z_{\text{start,eff}}) / (Z_{\text{end}} - Z_{\text{start,eff}}), 0, 1)\) passes through \(s(u) = u^2(3 - 2u)\) so derivatives vanish at both endpoints and outer walls never exhibit discrete gloss/speed step lines.
2. **Automatic Y-Axis Aspect-Ratio Scaling (`z_dynamics_auto_aspect`):**
   For each `PrintObject`, aspect ratio along the bedslinger wobble axis is computed from its sliced geometry:
   \[
   \text{AR}_y = \frac{H_z}{W_{y,\text{layer 0}}}
   \]
   - Squat wide objects (\(\text{AR}_y \le 1.2\)) receive `0%` taper (full print speed and acceleration).
   - Slender objects (\(\text{AR}_y \ge 3.0\)) receive `100%` taper, and ultra-slender columns (\(\text{AR}_y > 3.5\)) proportionally lower \(Z_{\text{start,eff}}\) down to `12 mm` so stabilization engages before flexural whip builds up.
3. **Three Coordinated G-code Outputs (`GCode.cpp`):**
   - **Per-axis `M201 Y<accel>`** (when `emit_machine_limits_to_gcode` is enabled on Marlin/Bambu flavors, deduplicated to `>= 25 mm/s²` steps and restored automatically when switching to a squat object on the same layer): throttles heavy Y-bed acceleration while leaving lightweight X-carriage `M201 X` untouched.
   - **Print acceleration (`M204 P` / Klipper `SET_VELOCITY_LIMIT`)** scaled by `accel_mult`.
   - **External perimeter speed (`erExternalPerimeter`)** scaled by `outer_wall_speed_mult` and **travel acceleration** scaled by `travel_accel_mult`.
   - When `enable_z_height_dynamics == false` (default), G-code output is 100% byte-identical to stock.
