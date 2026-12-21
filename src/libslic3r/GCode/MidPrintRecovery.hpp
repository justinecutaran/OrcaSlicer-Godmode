#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace Slic3r {

enum class RecoveryFirmwareProfile : int
{
    BambuA1 = 0,
    Klipper = 1,
    Marlin  = 2
};

enum class RecoveryZMode : int
{
    BareBedHome  = 0, // Home Z on an automatically verified collision-free bare spot on the bed
    TopOfPartG92 = 1  // User positions nozzle touching top of existing print -> G92 Z<resume_z>
};

struct RecoveryLayerInfo
{
    int    layer_num { 0 };            // 1-based layer index
    double z_mm { 0.0 };               // Nominal extrusion Z height on this layer
    size_t line_index_start { 0 };     // 0-based line index where layer starts
    size_t first_extrude_line { 0 };   // 0-based line index of first extruding move on this layer
    int    extrude_step_count { 0 };   // Total extruding moves in this layer
    double first_x { 0.0 };
    double first_y { 0.0 };
    // Cumulative XY bounding box of all extrusions from layer 1 through this layer:
    bool   has_bounds { false };
    double cum_min_x { 0.0 };
    double cum_max_x { 0.0 };
    double cum_min_y { 0.0 };
    double cum_max_y { 0.0 };
};

struct SafeBareBedPoint
{
    bool        found { false };
    double      x_mm { 128.0 };
    double      y_mm { 230.0 };
    std::string zone_label;
};

struct RecoveryModalState
{
    int         active_tool { 0 };
    double      nozzle_temp_c { 215.0 };
    double      bed_temp_c { 60.0 };
    int         part_fan_pwm { 0 };     // 0..255
    int         aux_fan_pwm { 0 };
    int         chamber_fan_pwm { 0 };
    bool        relative_e { true };
    double      current_e { 0.0 };
    double      entry_x { 0.0 };
    double      entry_y { 0.0 };
    double      entry_z { 0.0 };
    double      feedrate_mm_min { 3600.0 };
    std::string pa_command;             // e.g. "M900 K0.022" or "SET_PRESSURE_ADVANCE ADVANCE=0.022"
    std::string z_offset_command;       // e.g. "G29.1 Z-0.02" or "SET_GCODE_OFFSET Z=-0.02"
    std::string accel_command;          // e.g. "M204 S6000"
    std::string m73_command;
    std::string bbl_object_command;     // e.g. "M624 ..."
    std::string filament_type { "PLA" };
    size_t      resume_line_index { 0 };
};

struct RecoveryGCodeAnalysis
{
    bool                           valid { false };
    std::string                    error;
    RecoveryFirmwareProfile        detected_profile { RecoveryFirmwareProfile::BambuA1 };
    double                         bed_width_mm { 256.0 };
    double                         bed_depth_mm { 256.0 };
    double                         printable_height_mm { 256.0 };
    std::string                    printer_model;
    std::string                    filament_type { "PLA" };
    std::vector<RecoveryLayerInfo> layers;
    size_t                         total_lines { 0 };
};

struct RecoveryOptions
{
    int                     target_layer_num { 1 };   // 1-based layer to resume at
    int                     target_step_offset { 0 }; // 0 = start of layer's extrusions, >0 = Nth extruding move in layer
    RecoveryFirmwareProfile profile { RecoveryFirmwareProfile::BambuA1 };
    RecoveryZMode           z_mode { RecoveryZMode::BareBedHome };
    double                  bed_width_mm { 256.0 };
    double                  bed_depth_mm { 256.0 };
    double                  printable_height_mm { 256.0 };
    double                  z_clearance_lift_mm { 12.0 };
    double                  z_micro_nudge_mm { 0.0 }; // Optional +/- caliper fine Z adjustment
    double                  override_nozzle_temp_c { -1.0 }; // <= 0 uses reconstructed temp
    double                  override_bed_temp_c { -1.0 };    // < 0 uses reconstructed temp
    int                     override_fan_pwm { -1 };         // < 0 uses reconstructed fan PWM
    bool                    include_prime_line { true };
    double                  toolhead_clearance_mm { 36.0 };
};

struct RecoveryGenerationResult
{
    bool               ok { false };
    std::string        error;
    std::vector<std::string> warnings;
    RecoveryModalState state;
    SafeBareBedPoint   bare_bed_home;
    double             safe_lift_z_mm { 15.0 };
    std::string        preamble_preview; // Generated safe recovery header before original layer moves
    std::string        full_gcode;       // Complete ready-to-print recovery .gcode
};

// Analyzes a sliced G-code string and indexes all printable layers and cumulative part footprints.
RecoveryGCodeAnalysis analyze_gcode_for_recovery(const std::string &gcode_text);

// Finds the 1-based layer number whose nominal Z is closest to caliper_z_mm.
int snap_caliper_z_to_layer(const RecoveryGCodeAnalysis &analysis, double caliper_z_mm);

// Picks a collision-free bare-bed Z-homing coordinate outside [min_x..max_x, min_y..max_y] inflated by clearance_mm.
SafeBareBedPoint find_safe_bare_bed_home_point(
    double part_min_x, double part_max_x,
    double part_min_y, double part_max_y,
    double bed_width_mm, double bed_depth_mm,
    double clearance_mm = 36.0);

// Reconstructs exact modal printer state at (target_layer_num, target_step_offset) and generates a safe recovery G-code.
RecoveryGenerationResult generate_recovery_gcode(
    const std::string           &gcode_text,
    const RecoveryGCodeAnalysis &analysis,
    const RecoveryOptions       &options);

} // namespace Slic3r
