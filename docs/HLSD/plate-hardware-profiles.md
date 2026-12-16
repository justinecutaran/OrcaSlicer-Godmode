# Per-Plate & Persistent Per-Bed-Type Z-Offset, Bed Temperature Schedule & Physical Plate Profiles

## Purpose

Build surfaces (Smooth High Temp PEI, Textured PEI, Cool Plate, SuperTack, BIQU CryoGrip Pro Glacier / Frostbite, G10 Garolite) have distinct first-layer Z-squish and thermal adhesion characteristics that belong to the **physical build sheet per printer** — not to individual project plates or duplicated filament profiles. This subsystem binds persistent Z-offset and thermal schedule defaults directly to `(printer, BedType)` (plus user-defined custom aftermarket plates selectable in the main Prepare sidebar `Bed type` dropdown) while retaining optional per-plate exceptions (`Objects → Plate N`).

## Configuration & Storage

### 1. Persistent Per-(Printer, BedType) Profiles (`PlateModifierHost.hpp`, `BedTypeProfilesDialog.{hpp,cpp}`)
Stored in `AppConfig` under section `"bed_type_profiles"` keyed by canonical printer model (`printer_model`, falling back to `printer_settings_id`):
- `<printer_key>::bt::<int(BedType)>` — built-in `BedType` hardware profile (`btPC`, `btEP`, `btPEI`, `btPTE`, `btPCT`, `btSuperTack`).
- `<printer_key>::custom::<plate_name>` — user-defined aftermarket plate bound to a `base_bed_type` (e.g. `CryoGrip Pro Glacier` → `btPC`).
- `<printer_key>::active_custom` — active custom plate name for the printer (cleared when a built-in `BedType` is selected).

Each `BedTypeHardwareProfile` stores:
- `z_offset_mm` (`-2.0..+2.0 mm`, default `0.0`)
- `z_offset_mode` (`Additive` = adds onto `machine_start_gcode` `G29.1 Z`; `Override` = replaces `machine_start_gcode` `G29.1 Z` with exact `z_offset_mm`)
- `bed_temp_initial_layer` (`0..150 °C`), `bed_temp_initial_layers` (`1..50` layers), `bed_temp` (`0..150 °C`), `bed_temp_delta` (`-50..+50 °C` applied when explicit temp override is `0`)

### 2. Optional Per-Plate Overrides (`PrintConfig`, `Format/bbs_3mf.cpp`)
Four `PrintConfig` options (`plate_bed_temp_initial_layer`, `plate_bed_temp_initial_layers`, `plate_bed_temp`, `plate_z_offset`) are synced between `PartPlate::config()` and `plate_host().config()` via `kPlateSyncKeys` (`GUI_ObjectSettings.cpp`, `PlateModifierHost.hpp`), explicitly reset in `TabPrintModel::update_model_config()` when absent from a plate (preventing stale UI values across new projects/plates), reflected in the `PartPlate` settings badge, and saved as optional `.3mf` plate metadata only when non-default.

## Precedence & G-Code Export Semantics (`PlateModifierHost.hpp`, `Print.hpp`, `GCode.{hpp,cpp}`)

`resolve_plate_hardware_config()` runs in `BackgroundSlicingProcess::apply()` and `PartPlate::load_gcode_from_file()` enforcing strict 3-tier precedence:
1. **Per-Plate override (`Objects → Plate N`)** (if explicitly non-default)
2. **Persistent `(printer, BedType)` or active Custom Plate profile**
3. **Filament / `machine_start_gcode` default**

- **Dependency invalidation:** Both the four `plate_*` keys and `Print::set_plate_z_offset_context()` invalidate only `psGCodeExport`, so changing a plate's Z-offset or switching between `Additive` and `Override` re-exports G-code without re-slicing geometry or supports.
- **Bambu Lab printers (`print.is_BBL_printer()`):** `resolve_bbl_g29_1_z()` evaluates `base_g29_z = parse_last_g29_1_z_offset(machine_start_gcode)` and emits `G29.1 Z<total> ; <provenance comment>` right after `machine_start_gcode` — either `base + z_offset` (`Additive`) or exact `z_offset` (`Override`). When all overrides are `0.0` and mode is `Additive`, nothing is emitted (byte-identical to stock).
- **Non-BBL printers:** `GCode::effective_z_offset()` adds resolved `plate_z_offset` to `z_offset` directly on exported Z moves.
- **UI transparency:** `evaluate_start_gcode_g29_1_z()` evaluates `machine_start_gcode` via `PlaceholderParser` for the target `BedType` so the sidebar tooltip/badge, `BedTypeProfilesDialog` live banner, and `TabPrintPlate` inheritance readout always display the exact start G-code baseline and final emitted `G29.1 Z`.
