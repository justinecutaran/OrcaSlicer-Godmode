// Bambu Lab A1 Start Sequence Studio — Authentic Stock-Derived Presets & Stage Templates
// Grounded in official Bambu Lab A1 firmware protocols, M211 soft endstops, real A1 coordinates,
// AMS Lite M620/M621 handshake, Textured PEI G29.1 Z-offset, and all OrcaSlicer checkboxes.
// Zero external dependencies; works in WebView2/WKWebView/WebKitGTK, desktop browsers, and Node.
(function (root) {
  "use strict";

  const STOCK_A1_GCODE = `;===== machine: A1 =========================
G392 S0
M9833.2

;===== start to heat heatbed & hotend =====
M1002 gcode_claim_action : 2
M1002 set_filament_type:{filament_type[initial_no_support_extruder]}
M104 S140
M140 S[bed_temperature_initial_layer_single]

;===== start printer sound =================
M17
M400 S1
M1006 S1
M1006 A0 B10 L100 C37 D10 M60 E37 F10 N60
M1006 A0 B10 L100 C41 D10 M60 E41 F10 N60
M1006 A0 B10 L100 C44 D10 M60 E44 F10 N60
M1006 W
M18

;===== reset machine status & home =========
G91
G380 S2 Z40 F1200
G380 S3 Z-15 F1200
G90
M204 S6000
M630 S0 P0
M17 X0.65 Y1.2 Z0.6 ; reset motor current to default
M960 S5 P1 ; turn on logo lamp
M220 S100 ; reset feedrate
M221 S100 ; reset flowrate
M73.2 R1.0 ; reset left time magnitude
M982.2 S1 ; turn on cog noise reduction

M1002 gcode_claim_action : 13
G28 X
G91
G1 Z5 F1200
G90
G0 X128 F30000
G0 Y254 F3000
G91
G1 Z-5 F1200
G90
M109 S25 H140 ; wait until nozzle <= 140C before probing
M17 E0.3
M83
G1 E10 F1200
G1 E-0.5 F30
M17 D
G28 Z P0 T140 ; home Z at safe no-ooze temp
M104 S{nozzle_temperature_initial_layer[initial_extruder]}

M1002 judge_flag build_plate_detect_flag
M622 S1
  G39.4
  G90
  G1 Z5 F1200
M623

;===== AMS Lite load & left purge wiper ====
M1002 gcode_claim_action : 24
M400
M211 X0 Y0 Z0 ; turn off soft endstop for negative-X wiper & rear brush
M975 S1 ; turn on input shaping / vibration suppression
G90
G1 X-28.5 F30000
G1 X-48.2 F3000 ; safe approach to spring purge wiper

M620 M ; enable AMS Lite remap
M620 S[initial_no_support_extruder]A ; switch material if AMS Lite present
    M1002 gcode_claim_action : 4
    M400
    M1002 set_filament_type:UNKNOWN
    M109 S[nozzle_temperature_initial_layer]
{if (filament_type[initial_no_support_extruder] == "PLA") && (nozzle_diameter != 0.2)}
    M104 S220
{else}
    M104 S250
{endif}
    M400
    T[initial_no_support_extruder]
    G1 X-48.2 F3000
    M400
{if (filament_type[initial_no_support_extruder] == "PLA") && (nozzle_diameter != 0.2)}
    M620.1 E F{flush_volumetric_speeds[initial_no_support_extruder]/2.4053*60} T220
    M109 S220 ; set nozzle to common flush temp
{else}
    M620.1 E F{flush_volumetric_speeds[initial_no_support_extruder]/2.4053*60} T{flush_temperatures[initial_no_support_extruder]}
    M109 S250 ; set nozzle to common flush temp
{endif}
    M106 P1 S0
    G92 E0
    G1 E50 F200 ; full 50mm flush on spool swap
    M400
    M1002 set_filament_type:{filament_type[initial_no_support_extruder]}
M621 S[initial_no_support_extruder]A

{if (filament_type[initial_no_support_extruder] == "PLA") && (nozzle_diameter != 0.2)}
    M109 S220 H300
{else}
    M109 S{flush_temperatures[initial_no_support_extruder]} H300
{endif}
G92 E0
G1 E50 F200 ; stock post-load purge
M400
M106 P1 S178
G92 E0
G1 E5 F200
M104 S{nozzle_temperature_initial_layer[initial_no_support_extruder]}
G92 E0
G1 E-0.5 F300
G1 X-28.5 F30000
G1 X-48.2 F3000
G1 X-28.5 F30000 ; wipe and shake
G1 X-48.2 F3000
G1 X-28.5 F30000 ; wipe and shake
G1 X-48.2 F3000
M400
M106 P1 S0

;===== auto extrude cali (flow dynamics) ===
M975 S1
G90
M83
T1000
G1 X-48.2 Y0 Z10 F10000
M400
M412 S1 ; turn on filament runout detection
M400 P10
M620.3 W1 ; turn on filament tangle detection
M400 S2
M1002 set_filament_type:{filament_type[initial_no_support_extruder]}

M1002 judge_flag extrude_cali_flag
M622 J1
    M1002 gcode_claim_action : 8
    M109 S{nozzle_temperature[initial_extruder]}
    G1 E10 F{outer_wall_volumetric_speed/2.4*60}
    M983 F{outer_wall_volumetric_speed/2.4} A0.3 H[nozzle_diameter] ; dynamic extrusion cal
    M106 P1 S255
    M400 S5
    G1 X-28.5 F18000
    G1 X-48.2 F3000
    G1 X-28.5 F18000
    G1 X-48.2 F3000
    M400
    M106 P1 S0
    M984 A0.1 E1 S1 F{outer_wall_volumetric_speed/2.4} H[nozzle_diameter]
    M106 P1 S178
    M400 S7
    G1 X-28.5 F18000
    G1 X-48.2 F3000
    G1 X-28.5 F12000
    G1 X-48.2 F3000
    M400
    M106 P1 S0
M623

;===== mech mode fast check ================
M104 S170 ; cool down while checking resonance
M106 S255
M1002 gcode_claim_action : 3
G1 X128 Y128 F20000
G1 Z5 F1200
M400 P200
M970.3 Q1 A5 K0 O3
M974 Q1 S2 P0
M970.2 Q1 K1 W58 Z0.1
M974 S2
M970.3 Q0 A10 K0 O1
M974 Q0 S2 P0
M970.2 Q0 K1 W78 Z0.1
M974 S2
M975 S1
G1 F30000
G1 X0 Y5
G28 X
G1 Z4 F1200

;===== wipe nozzle (steel tab + silicone) ==
M1002 gcode_claim_action : 14
M975 S1
M106 S255
M211 S ; push soft endstop status
M211 X0 Y0 Z0 ; disable soft endstops for rear brush & steel tab
M104 S170
M83
G1 E-1 F500
G90
M109 S170
G0 X108 Y-0.5 F30000
G380 S3 Z-5 F1200
G1 Z2 F1200
G1 X128 F10000
G380 S3 Z-5 F1200
G1 Z2 F1200
G1 X148 F10000
G380 S3 Z-5 F1200
G1 Z10 F1200

G0 X118 Y261 F30000
G1 Z5 F1200
M109 S{nozzle_temperature_initial_layer[initial_extruder]-50}
G28 Z P0 T300
G29.2 S0
M104 S140 ; prepare for ABL
G0 Z5 F20000
G0 X128 Y261 F20000 ; rear exposed steel scrub tab
G0 Z-1.01 F1200
G91
G2 I1 J0 X2 Y0 F2000.1
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G90
G1 Z10 F1200

; rear silicone nozzle brush (X20..65, Y260..262.5, Z1.3)
G1 Y250 F30000
G1 X55
G1 Z1.300 F1200
G1 Y262.5 F6000
G91
G1 X-35 F30000
G1 Y-0.5
G1 X45
G1 Y-0.5
G1 X-45
G1 Y-0.5
G1 X45
G1 Y-0.5
G1 X-45
G1 Y-0.5
G1 X45
G1 Z5.000 F1200
G90
G1 X30 Y250.000 F30000
G1 Z1.300 F1200
G1 Y262.5 F6000
G91
G1 X35 F30000
G1 Y-0.5
G1 X-45
G1 Y-0.5
G1 X45
G1 Y-0.5
G1 X-45
G1 Y-0.5
G1 X45
G1 Z10.000 F1200

G90
G1 Y250 F30000
G1 X138
G1 Y261
G0 Z-1.01 F1200
G91
G2 I1 J0 X2 Y0 F2000.1
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G90
M109 S140
M106 S255
M211 R ; pop soft endstop status

;===== bed leveling (G29) ==================
M1002 judge_flag g29_before_print_flag
G90
G1 Z5 F1200
G1 X0 Y0 F30000
G29.2 S1 ; enable ABL mesh
M190 S[bed_temperature_initial_layer_single] ; wait for bed temp before ABL / Z-home
M109 S140
M106 S0 ; turn off fan
M622 J1
    M1002 gcode_claim_action : 1
    G29 A1 X{first_layer_print_min[0]} Y{first_layer_print_min[1]} I{first_layer_print_size[0]} J{first_layer_print_size[1]}
    M400
    M500 ; save mesh
M623

M1002 judge_flag g29_before_print_flag
M622 J0
    M1002 gcode_claim_action : 13
    G28
M623

;===== front prime line (off-bed Y-0.5) ====
M1002 gcode_claim_action : 0
G90
G1 X108.000 Y-0.500 F30000
G1 Z0.300 F1200
M400
G2814 Z0.32
M104 S{nozzle_temperature_initial_layer[initial_extruder]}
M400
M900 S ; save Pressure Advance
M900 C ; clear PA for prime line
G90
M83
M109 S{nozzle_temperature_initial_layer[initial_extruder]}
G0 X128 E8 F{outer_wall_volumetric_speed/(24/20)*60}
G0 X133 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)/4*60}
G0 X138 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)*60}
G0 X143 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)/4*60}
G0 X148 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)*60}
G0 X153 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)/4*60}
G91
G1 X1 Z-0.300
G1 X4
G1 Z1 F1200
G90
M400
M900 R ; restore Pressure Advance
G1 Z0.2

;===== Textured PEI offset & finalize ======
{if curr_bed_type=="Textured PEI Plate"}
G29.1 Z{-0.02} ; Textured PEI Z-offset
{endif}
M960 S1 P0
M960 S2 P0
M106 S0
M106 P2 S0
M106 P3 S0
M975 S1 ; keep input shaping active
G90
M83
T1000
M211 X0 Y0 Z0
M1007 S1 ; mass estimation
G29.4`;

  // Stock-A1-derived Fast Start: keeps ALL Bambu firmware protocols, AMS Lite support,
  // M211 soft endstops, real A1 coordinates, parallel heating, Textured PEI G29.1, and all 3 slicer checkboxes.
  // Trims startup sound, mech-mode fast check, redundant wipe loops, and shortens non-swap prime to 15mm.
  const FAST_START_GCODE = `;===== machine: A1 (Fast Start - Stock-Safe) ===
G392 S0
M9833.2

;===== parallel bed & no-ooze preheat ======
M1002 gcode_claim_action : 2
M1002 set_filament_type:{filament_type[initial_no_support_extruder]}
M104 S140
M140 S[bed_temperature_initial_layer_single]

;===== reset machine status & home =========
G91
G380 S2 Z40 F1200
G380 S3 Z-15 F1200
G90
M204 S6000
M630 S0 P0
M17 X0.65 Y1.2 Z0.6
M960 S5 P1
M220 S100
M221 S100
M73.2 R1.0
M982.2 S1 ; motor noise cancellation

M1002 gcode_claim_action : 13
G28 X
G91
G1 Z5 F1200
G90
G0 X128 F30000
G0 Y254 F3000
G91
G1 Z-5 F1200
G90
M109 S25 H140 ; wait until nozzle <= 140C
M17 E0.3
M83
G1 E10 F1200
G1 E-0.5 F30
M17 D
G28 Z P0 T140
M104 S{nozzle_temperature_initial_layer[initial_extruder]}

M1002 judge_flag build_plate_detect_flag
M622 S1
  G39.4
  G90
  G1 Z5 F1200
M623

;===== AMS Lite load & trimmed purge =======
M1002 gcode_claim_action : 24
M400
M211 X0 Y0 Z0 ; disable soft endstops for real A1 wiper/brush/front-edge coords
M975 S1 ; keep input shaping / vibration suppression active
G90
G1 X-28.5 F30000
G1 X-48.2 F3000 ; stock safe speed into spring wiper

M620 M ; enable AMS Lite remap
M620 S[initial_no_support_extruder]A ; full 50mm flush only on spool switch
    M1002 gcode_claim_action : 4
    M400
    M1002 set_filament_type:UNKNOWN
    M109 S[nozzle_temperature_initial_layer]
{if (filament_type[initial_no_support_extruder] == "PLA") && (nozzle_diameter != 0.2)}
    M104 S220
{else}
    M104 S250
{endif}
    M400
    T[initial_no_support_extruder]
    G1 X-48.2 F3000
    M400
{if (filament_type[initial_no_support_extruder] == "PLA") && (nozzle_diameter != 0.2)}
    M620.1 E F{flush_volumetric_speeds[initial_no_support_extruder]/2.4053*60} T220
    M109 S220
{else}
    M620.1 E F{flush_volumetric_speeds[initial_no_support_extruder]/2.4053*60} T{flush_temperatures[initial_no_support_extruder]}
    M109 S250
{endif}
    M106 P1 S0
    G92 E0
    G1 E50 F200
    M400
    M1002 set_filament_type:{filament_type[initial_no_support_extruder]}
M621 S[initial_no_support_extruder]A

M109 S{nozzle_temperature_initial_layer[initial_no_support_extruder]}
G92 E0
G1 E15 F200 ; short 15mm prime when keeping same spool
M400
M106 P1 S178
G92 E0
G1 E-0.5 F300
G1 X-28.5 F30000
G1 X-48.2 F3000
G1 X-28.5 F30000 ; crisp wiper flick
G1 X-48.2 F3000
M400
M106 P1 S0

;===== sensors & optional flow cal =========
M975 S1
G90
M83
T1000
M412 S1 ; filament runout detection
M400 P10
M620.3 W1 ; filament tangle detection
M400 S2
M1002 set_filament_type:{filament_type[initial_no_support_extruder]}

M1002 judge_flag extrude_cali_flag
M622 J1
    M1002 gcode_claim_action : 8
    M109 S{nozzle_temperature[initial_extruder]}
    G1 E10 F{outer_wall_volumetric_speed/2.4*60}
    M983 F{outer_wall_volumetric_speed/2.4} A0.3 H[nozzle_diameter]
    M106 P1 S255
    M400 S4
    G1 X-28.5 F18000
    G1 X-48.2 F3000
    G1 X-28.5 F18000
    G1 X-48.2 F3000
    M400
    M106 P1 S0
    M984 A0.1 E1 S1 F{outer_wall_volumetric_speed/2.4} H[nozzle_diameter]
    M106 P1 S178
    M400 S4
    G1 X-28.5 F18000
    G1 X-48.2 F3000
    M400
    M106 P1 S0
M623

;===== trimmed rear steel tab & silicone wipe ===
M1002 gcode_claim_action : 14
M975 S1
M211 S ; push soft endstop state
M211 X0 Y0 Z0
M104 S140 ; start cooling toward 140C during wipe
M83
G1 E-1 F500
G90
G1 Z10 F1200
G0 X128 Y261 F20000 ; real A1 rear steel scrub tab
G0 Z-1.01 F1200
G91
G2 I1 J0 X2 Y0 F2000.1
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G90
G1 Z10 F1200

; Blast part cooling fan after steel scrub so ooze cools in parallel over silicone brush
M106 S255
G1 Y250 F30000
G1 X55
G1 Z1.300 F1200
G1 Y262.5 F6000 ; real A1 rear silicone brush (X20..65, Y260..262.5)
G91
G1 X-35 F30000
G1 Y-0.5
G1 X45
G1 Y-0.5
G1 X-45
G1 Y-0.5
G1 X45
G1 Z10.000 F1200
G90
M211 R

;===== warm-bed wait & adaptive ABL / Z-home ===
M1002 judge_flag g29_before_print_flag
G90
G1 Z5 F1200
G1 X0 Y0 F30000
G29.2 S1 ; enable ABL mesh
M190 S[bed_temperature_initial_layer_single] ; ensure full bed temp BEFORE probing/Z-home
M109 S25 H140 ; ensure nozzle <= 140C
M106 S0
M622 J1
    M1002 gcode_claim_action : 1
    G29 A1 X{first_layer_print_min[0]} Y{first_layer_print_min[1]} I{first_layer_print_size[0]} J{first_layer_print_size[1]}
    M400
    M500
M623

M1002 judge_flag g29_before_print_flag
M622 J0
    M1002 gcode_claim_action : 13
    G28 Z ; warm-bed Z-home without wasting XY re-home
M623

;===== front prime line (off-bed Y-0.5) ====
M1002 gcode_claim_action : 0
M211 X0 Y0 Z0
G90
G1 X108.000 Y-0.500 F30000
G1 Z0.300 F1200
M400
G2814 Z0.32
M104 S{nozzle_temperature_initial_layer[initial_extruder]}
M400
M900 S ; save Pressure Advance
M900 C ; clear PA for prime line
G90
M83
M109 S{nozzle_temperature_initial_layer[initial_extruder]}
G0 X128 E8 F{outer_wall_volumetric_speed/(24/20)*60}
G0 X133 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)/4*60}
G0 X138 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)*60}
G0 X143 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)/4*60}
G0 X148 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)*60}
G0 X153 E.3742 F{outer_wall_volumetric_speed/(0.3*0.5)/4*60}
G91
G1 X1 Z-0.300
G1 X4
G1 Z1 F1200
G90
M400
M900 R ; restore Pressure Advance
G1 Z0.2

;===== Textured PEI offset & finalize ======
{if curr_bed_type=="Textured PEI Plate"}
G29.1 Z{-0.02} ; Textured PEI Z-offset
{endif}
M960 S1 P0
M960 S2 P0
M106 S0
M106 P2 S0
M106 P3 S0
M975 S1
G90
M83
T1000
M211 X0 Y0 Z0
M1007 S1
G29.4`;

  // Fast + Always Fresh Adaptive Bed Mesh
  const FAST_FRESH_MESH_GCODE = FAST_START_GCODE
    .replace(";===== machine: A1 (Fast Start - Stock-Safe) ===", ";===== machine: A1 (Fast + Fresh Adaptive Mesh) ===")
    .replace(
`M622 J1
    M1002 gcode_claim_action : 1
    G29 A1 X{first_layer_print_min[0]} Y{first_layer_print_min[1]} I{first_layer_print_size[0]} J{first_layer_print_size[1]}
    M400
    M500
M623

M1002 judge_flag g29_before_print_flag
M622 J0
    M1002 gcode_claim_action : 13
    G28 Z ; warm-bed Z-home without wasting XY re-home
M623`,
`M1002 gcode_claim_action : 1
G29 A1 X{first_layer_print_min[0]} Y{first_layer_print_min[1]} I{first_layer_print_size[0]} J{first_layer_print_size[1]}
M400
M500`
    );

  // Silent / Night Start: stock-safe A1 protocols, no startup chime, motor noise cancel ON, capped quiet speeds
  const SILENT_NIGHT_GCODE = FAST_START_GCODE
    .replace(";===== machine: A1 (Fast Start - Stock-Safe) ===", ";===== machine: A1 (Silent / Night Start) ===")
    .replace(/F30000/g, "F6000")
    .replace(/F20000/g, "F6000")
    .replace(/F18000/g, "F7200")
    .replace(/M106 S255/g, "M106 S140")
    .replace(/M106 P1 S255/g, "M106 P1 S140");

  // Minimal / Re-Print (Same Spool Already Primed): keeps all safety protocols + warm Z-home + Y-0.5 prime
  const MINIMAL_REPRINT_GCODE = `;===== machine: A1 (Minimal Re-Print - Stock-Safe) ===
G392 S0
M9833.2

;===== parallel bed & no-ooze preheat ======
M1002 gcode_claim_action : 2
M1002 set_filament_type:{filament_type[initial_no_support_extruder]}
M104 S140
M140 S[bed_temperature_initial_layer_single]

;===== reset machine status & home =========
G90
M204 S6000
M17 X0.65 Y1.2 Z0.6
M220 S100
M221 S100
M982.2 S1 ; motor noise cancellation
M975 S1 ; input shaping
M1002 gcode_claim_action : 13
G28 X
G91
G1 Z5 F1200
G90
G0 X128 F30000
G0 Y254 F3000
M109 S25 H140
G28 Z P0 T140

;===== AMS Lite check (no extra purge) =====
M211 X0 Y0 Z0
G90
G1 X-28.5 F30000
G1 X-48.2 F3000
M620 M
M620 S[initial_no_support_extruder]A
    M109 S[nozzle_temperature_initial_layer]
    T[initial_no_support_extruder]
    G1 X-48.2 F3000
    G92 E0
    G1 E40 F200
M621 S[initial_no_support_extruder]A
M412 S1
M620.3 W1
G1 X-28.5 F30000
G1 X-48.2 F3000

;===== brief silicone brush wipe ===========
M1002 gcode_claim_action : 14
M104 S140
M106 S255
G90
G1 Z10 F1200
G1 X55 Y250 F30000
G1 Z1.300 F1200
G1 Y262.5 F6000
G91
G1 X-35 F24000
G1 Y-0.5
G1 X45
G1 Z10.000 F1200
G90

;===== warm-bed wait & load saved mesh =====
M190 S[bed_temperature_initial_layer_single]
M109 S25 H140
M106 S0
G29.2 S1
G28 Z

;===== front prime line (off-bed Y-0.5) ====
M1002 gcode_claim_action : 0
M211 X0 Y0 Z0
G90
G1 X108.000 Y-0.500 F30000
G1 Z0.300 F1200
M400
G2814 Z0.32
M900 S
M900 C
M83
M109 S{nozzle_temperature_initial_layer[initial_extruder]}
G0 X128 E6 F{outer_wall_volumetric_speed/(24/20)*60}
G0 X148 E1.5 F{outer_wall_volumetric_speed/(0.3*0.5)*60}
G91
G1 X2 Z-0.300
G1 Z1 F1200
G90
M400
M900 R
G1 Z0.2

;===== Textured PEI offset & finalize ======
{if curr_bed_type=="Textured PEI Plate"}
G29.1 Z{-0.02}
{endif}
M106 S0
M975 S1
G90
M83
T1000
M211 X0 Y0 Z0
M1007 S1
G29.4`;

  const PRESETS = [
    {
      id: "stock_a1",
      name: "Stock Bambu A1 (Official Reference)",
      description: "Official Bambu Lab A1 start sequence: chime, vibration check, full AMS flush, flow cal, steel+silicone wipe, adaptive ABL, Y-0.5 prime & PEI offset.",
      gcode: STOCK_A1_GCODE
    },
    {
      id: "fast_start",
      name: "Fast Start (Stock-Safe ~2.5 min)",
      description: "Stock-derived A1 fast start: preserves M211, AMS Lite, sensors, real steel/brush/wiper coords, Y-0.5 prime & PEI offset; trims chime, vibe sweep & excess wipes.",
      gcode: FAST_START_GCODE
    },
    {
      id: "fast_fresh_mesh",
      name: "Fast + Fresh Adaptive Mesh (~3.5 min)",
      description: "Stock-safe Fast Start with forced G29 A1 adaptive mesh every print.",
      gcode: FAST_FRESH_MESH_GCODE
    },
    {
      id: "silent_night",
      name: "Silent / Night Start (Stock-Safe)",
      description: "Stock-safe A1 start with no startup chime, motor noise cancel ON, quiet F6000 travels and softer fan.",
      gcode: SILENT_NIGHT_GCODE
    },
    {
      id: "minimal_reprint",
      name: "Minimal / Re-Print (Same Spool)",
      description: "Fastest stock-safe re-print when keeping the loaded spool: skips extra purge & calibrations, keeps warm-bed Z-home, saved mesh & Y-0.5 prime.",
      gcode: MINIMAL_REPRINT_GCODE
    }
  ];

  const STAGE_TEMPLATES = {
    init: {
      label: "Machine Init",
      gcode: `;===== init machine state =================
G392 S0
M9833.2
M1002 gcode_claim_action : 2
G90
M83
M204 S6000
M17 X0.65 Y1.2 Z0.6
M220 S100
M221 S100
M982.2 S1
M975 S1
M211 X0 Y0 Z0`
    },
    preheat: {
      label: "Parallel Preheat",
      gcode: `;===== parallel bed & no-ooze preheat =====
M104 S140
M140 S[bed_temperature_initial_layer_single]`
    },
    homing: {
      label: "Home All Axes (No-Ooze Z)",
      gcode: `;===== home all axes ======================
M1002 gcode_claim_action : 13
G28 X
G91
G1 Z5 F1200
G90
G0 X128 F30000
G0 Y254 F3000
M109 S25 H140
G28 Z P0 T140`
    },
    vibration: {
      label: "Mech Mode Fast Check",
      gcode: `;===== mech mode fast check ===============
M1002 gcode_claim_action : 3
G1 X128 Y128 F20000
G1 Z5 F1200
M970.3 Q1 A5 K0 O3
M974 Q1 S2 P0
M970.3 Q0 A10 K0 O1
M974 Q0 S2 P0
M975 S1
G28 X`
    },
    ams_load: {
      label: "AMS Lite Filament Load",
      gcode: `;===== AMS Lite filament load =============
M211 X0 Y0 Z0
G90
G1 X-28.5 F30000
G1 X-48.2 F3000
M620 M
M620 S[initial_no_support_extruder]A
    M109 S[nozzle_temperature_initial_layer]
    T[initial_no_support_extruder]
    G1 X-48.2 F3000
    G92 E0
    G1 E50 F200
M621 S[initial_no_support_extruder]A
M412 S1
M620.3 W1`
    },
    purge: {
      label: "Left Purge Wiper (X-48.2)",
      gcode: `;===== left purge wiper & poop flick ======
M211 X0 Y0 Z0
G90
G1 X-28.5 F30000
G1 X-48.2 F3000
M109 S[nozzle_temperature_initial_layer]
G92 E0
G1 E15 F200
M106 P1 S178
G1 E-0.5 F300
G1 X-28.5 F30000
G1 X-48.2 F3000
G1 X-28.5 F30000
G1 X-48.2 F3000
M106 P1 S0`
    },
    nozzle_wipe: {
      label: "Rear Steel Tab + Silicone Brush",
      gcode: `;===== wipe nozzle (steel + silicone) =====
M1002 gcode_claim_action : 14
M211 S
M211 X0 Y0 Z0
M104 S140
G90
G1 Z10 F1200
G0 X128 Y261 F20000
G0 Z-1.01 F1200
G91
G2 I1 J0 X2 Y0 F2000.1
G2 I-0.75 J0 X-1.5
G2 I1 J0 X2
G2 I-0.75 J0 X-1.5
G90
G1 Z10 F1200
M106 S255
G1 X55 Y250 F30000
G1 Z1.300 F1200
G1 Y262.5 F6000
G91
G1 X-35 F30000
G1 Y-0.5
G1 X45
G1 Y-0.5
G1 X-45
G1 Y-0.5
G1 X45
G1 Z10.000 F1200
G90
M211 R`
    },
    bed_leveling: {
      label: "Warm Bed + Adaptive ABL (G29 A1)",
      gcode: `;===== bed leveling (G29) =================
M190 S[bed_temperature_initial_layer_single]
M109 S25 H140
M106 S0
G29.2 S1
G29 A1 X{first_layer_print_min[0]} Y{first_layer_print_min[1]} I{first_layer_print_size[0]} J{first_layer_print_size[1]}
M400
M500`
    },
    flow_cal: {
      label: "Flow Dynamics Calibration",
      gcode: `;===== auto extrude cali ==================
M1002 gcode_claim_action : 8
M109 S{nozzle_temperature[initial_extruder]}
M983 F{outer_wall_volumetric_speed/2.4} A0.3 H[nozzle_diameter]
M984 A0.1 E1 S1 F{outer_wall_volumetric_speed/2.4} H[nozzle_diameter]`
    },
    prime_line: {
      label: "Front Prime Line (Off-Bed Y-0.5)",
      gcode: `;===== front prime line ===================
M211 X0 Y0 Z0
G90
G1 X108.000 Y-0.500 F30000
G1 Z0.300 F1200
G2814 Z0.32
M900 S
M900 C
M83
M109 S{nozzle_temperature_initial_layer[initial_extruder]}
G0 X128 E8 F{outer_wall_volumetric_speed/(24/20)*60}
G0 X153 E1.87 F{outer_wall_volumetric_speed/(0.3*0.5)*60}
G91
G1 X2 Z-0.300
G1 Z1 F1200
G90
M900 R
G1 Z0.2`
    },
    custom: {
      label: "Custom G-Code Block",
      gcode: `;===== custom stage =======================
; Add your custom G-code here`
    }
  };

  // Standalone browser placeholder expansion (when C++ PlaceholderParser is unavailable)
  function resolveSamplePlaceholders(raw, temps) {
    const t = Object.assign({
      nozzle_init: 220,
      nozzle_other: 220,
      bed_init: 65,
      chamber: 0,
      filament_type: "PLA",
      nozzle_diameter: 0.4,
      outer_wall_volumetric_speed: 12.0,
      flush_volumetric_speed: 12.0,
      flush_temp: 220,
      bed_type: "Textured PEI Plate"
    }, temps || {});

    let out = String(raw || "");

    // Handle simple {if ...} ... {else} ... {endif} blocks cleanly in standalone mode
    out = out.replace(/\{if\s+([^}]+)\}([\s\S]*?)(?:\{else\}([\s\S]*?))?\{endif\}/g, function (_, cond, yesPart, noPart) {
      const c = cond.trim();
      let truthy = true;
      if (/curr_bed_type\s*==\s*"Textured PEI Plate"/.test(c)) {
        truthy = (t.bed_type === "Textured PEI Plate");
      } else if (/filament_type.*==\s*"PLA"/.test(c)) {
        truthy = (t.filament_type === "PLA" && t.nozzle_diameter !== 0.2);
      }
      return truthy ? yesPart : (noPart || "");
    });

    // Replace brace expressions FIRST (before bracket pass, since `{var[idx]}` contains `[...]`)
    out = out.replace(/\{([^{}]+)\}/g, function (match, expr) {
      let e = expr.trim();
      if (e === "filament_type[initial_no_support_extruder]") return t.filament_type;
      if (e === "curr_bed_type") return t.bed_type;
      e = e
        .replace(/nozzle_temperature_initial_layer\[[^\]]+\]/g, String(t.nozzle_init))
        .replace(/nozzle_temperature\[[^\]]+\]/g, String(t.nozzle_other))
        .replace(/flush_volumetric_speeds\[[^\]]+\]/g, String(t.flush_volumetric_speed))
        .replace(/flush_temperatures\[[^\]]+\]/g, String(t.flush_temp))
        .replace(/first_layer_print_min\[0\]/g, "40")
        .replace(/first_layer_print_min\[1\]/g, "40")
        .replace(/first_layer_print_size\[0\]/g, "176")
        .replace(/first_layer_print_size\[1\]/g, "176")
        .replace(/outer_wall_volumetric_speed/g, String(t.outer_wall_volumetric_speed));

      // Evaluate safe pure-numeric arithmetic expressions only
      if (/^[\d.+\-*/()\s]+$/.test(e)) {
        try {
          const val = Function('"use strict"; return (' + e + ');')();
          if (typeof val === "number" && Number.isFinite(val)) {
            return String(Math.round(val * 1000) / 1000);
          }
        } catch (_) {}
      }
      return match;
    });

    // Replace bracket placeholders
    const simpleMap = {
      "nozzle_temperature_initial_layer": t.nozzle_init,
      "nozzle_temperature_initial_layer[initial_extruder]": t.nozzle_init,
      "nozzle_temperature_initial_layer[initial_no_support_extruder]": t.nozzle_init,
      "nozzle_temperature": t.nozzle_other,
      "nozzle_temperature[initial_extruder]": t.nozzle_other,
      "nozzle_temperature_initial_layer_single": t.nozzle_init,
      "bed_temperature_initial_layer_single": t.bed_init,
      "bed_temperature_initial_layer": t.bed_init,
      "bed_temperature_initial_layer[initial_extruder]": t.bed_init,
      "hot_plate_temp_initial_layer": t.bed_init,
      "textured_plate_temp_initial_layer": t.bed_init,
      "chamber_temperature": t.chamber,
      "initial_no_support_extruder": 0,
      "initial_extruder": 0,
      "nozzle_diameter": t.nozzle_diameter,
      "curr_bed_type": t.bed_type,
      "first_layer_print_min[0]": 40,
      "first_layer_print_min[1]": 40,
      "first_layer_print_size[0]": 176,
      "first_layer_print_size[1]": 176,
      "outer_wall_volumetric_speed": t.outer_wall_volumetric_speed
    };

    out = out.replace(/\[([^\]]+)\]/g, function (match, key) {
      const k = key.trim();
      if (Object.prototype.hasOwnProperty.call(simpleMap, k)) return String(simpleMap[k]);
      return match;
    });

    return out;
  }

  function resolvePlaceholdersFallback(raw, temps) {
    return {
      resolved_gcode: resolveSamplePlaceholders(raw, temps),
      error: ""
    };
  }

  const api = {
    STOCK_A1_GCODE: STOCK_A1_GCODE,
    PRESETS: PRESETS,
    STAGE_TEMPLATES: STAGE_TEMPLATES,
    resolveSamplePlaceholders: resolveSamplePlaceholders,
    resolvePlaceholdersFallback: resolvePlaceholdersFallback
  };

  root.A1Presets = api;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = api;
  }
})(typeof window !== "undefined" ? window : globalThis);
