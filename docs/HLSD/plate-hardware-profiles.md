# Per-Plate Bed Temperature Schedule, Z-Compensation & Physical Plate Presets

## Purpose

Build surfaces (Textured PEI, Smooth PEI, BIQU CryoGrip Glacier/Frostbite, G10, etc.) have distinct thermal adhesion and first-layer squish characteristics that belong to the physical plate rather than the filament or printer profile. This subsystem attaches thermal schedule and Z-compensation overrides directly to each plate, backed by reusable physical plate presets, without duplicating filament or printer profiles.

## Configuration & Storage

Four `PrintConfig` options live in `PrintConfigDef` and are synced between a `PartPlate`'s hidden host config and the plate's `Print` config via `PlateModifierHost::kPlateSyncKeys`:

| Key | Type | Range | Default | Meaning |
|---|---|---|---|---|
| `plate_bed_temp_initial_layer` | `coInt` | `0..150` | `0` | Initial-layer bed temp override (`°C`); `0` inherits filament. |
| `plate_bed_temp_initial_layers` | `coInt` | `1..50` | `1` | Number of consecutive initial layers to hold the initial bed temperature before emitting `M140 S<normal>`. |
| `plate_bed_temp` | `coInt` | `0..150` | `0` | Subsequent-layer bed temp override (`°C`); `0` inherits filament. |
| `plate_z_offset` | `coFloat` | `-2.0..2.0` | `0.0` | Per-plate Z-offset compensation (`mm`). |

- **Dependency invalidation (`Print.cpp`):** All four keys belong solely to `steps_gcode` (`psGCodeExport`), so editing them re-exports G-code without re-slicing geometry or supports.
- **`.3mf` persistence (`Format/bbs_3mf.cpp`):** Saved as optional plate metadata attributes (`plate_bed_temp_initial_layer`, `plate_bed_temp_initial_layers`, `plate_bed_temp`, `plate_z_offset`) only when non-default, preserving 100% backward compatibility with stock `.3mf` files.
- **Physical Plate Presets (`PlateModifierHost.hpp`, `Tab.cpp`):** `PlateHardwarePreset` defines built-in presets (`Stock / Inherit Filament`, `Textured PEI`, `CryoGrip Pro Glacier`, `CryoGrip Frostbite`, `Smooth PEI / High Temp`) and locale-independent pipe-delimited serialization for user presets stored in `AppConfig` under the `"plate_hardware_presets"` section.

## G-Code Export Semantics (`GCode.{hpp,cpp}`)

### Bed Temperature Schedule
- `GCode::get_bed_temperature(extruder_id, is_first_layer)` returns `plate_bed_temp_initial_layer` (when `> 0` and first layer) or `plate_bed_temp` (when `> 0` and subsequent layer), falling back to the active filament's bed-type temperature when `0`.
- `GCode::do_export()` overrides the placeholder parser's `bed_temperature_initial_layer`, `first_layer_bed_temperature`, `bed_temperature`, and `bed_temperature_initial_layer_single` variables when the corresponding plate override is `> 0`, ensuring `machine_start_gcode` heats directly to the plate's target.
- When `plate_bed_temp_initial_layers <= 1`, the stock layer-2 transition inside `m_second_layer_things_done` runs unchanged. When `plate_bed_temp_initial_layers > 1`, `m_bed_temp_layer_counter` tracks printed layers and emits `M140 S<normal>` once on layer `N + 1` (resetting per object in `ByObject` sequential prints).

### Z-Compensation Composition
- **Bambu Lab printers (`print.is_BBL_printer()`):** Because Bambu start G-code routinely sets `G29.1 Z<base>` based on the selected `curr_bed_type`, simply shifting coordinates or prepending `G29.1` would be overwritten or inconsistent with firmware homing. Instead, `parse_last_g29_1_z_offset()` scans the evaluated `machine_start_gcode` for the last active `G29.1 Z<val>` (ignoring comments), adds `plate_z_offset`, and emits `G29.1 Z<total> ; plate Z compensation (<+/-delta> mm)` immediately after `machine_start_gcode`.
- **Non-BBL printers:** `GCode::effective_z_offset()` adds `plate_z_offset` to `z_offset`, applying the shift directly to exported Z coordinates while leaving all output byte-identical when `plate_z_offset == 0.0`.
