<div align="center">

<picture>
  <img alt="OrcaSlicer Godmode logo" src="resources/images/OrcaSlicer.png" width="15%" height="15%">
</picture>

# OrcaSlicer Godmode

**A community fork of [vanilla OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer) `v2.5.2` maintained by [Justine Cutaran (@justinecutaran)](https://github.com/justinecutaran)**

[![Based on Vanilla OrcaSlicer](https://img.shields.io/badge/Based%20on-Vanilla%20OrcaSlicer%202.5.2-009688?style=flat)](https://github.com/OrcaSlicer/OrcaSlicer)
[![License: AGPL v3](https://img.shields.io/badge/License-AGPL%20v3-blue.svg)](LICENSE.txt)
[![Features Guide (Markdown)](https://img.shields.io/badge/Guide-Markdown-1E293B?style=flat)](docs/GODMODE_FEATURES_GUIDE.md)
[![Features Guide (PDF)](https://img.shields.io/badge/Guide-PDF%20Manual-D97706?style=flat)](docs/OrcaSlicer_Godmode_Features_Guide.pdf)

</div>

> **Credit to Vanilla OrcaSlicer:**  
> **OrcaSlicer Godmode** is built directly on top of **[vanilla OrcaSlicer 2.5.2](https://github.com/OrcaSlicer/OrcaSlicer)** (`f92a7c06`). Full credit for the core slicing engine, calibration framework, user interface, printer/filament ecosystem, and open-source leadership belongs to **SoftFever**, **OrcaSlicer Pte Ltd**, and all **upstream OrcaSlicer contributors** — along with its predecessors **Bambu Studio**, **PrusaSlicer**, **SuperSlicer**, and **Slic3r**.  
> Visit the official vanilla OrcaSlicer project at **[orcaslicer.com](https://www.orcaslicer.com/)** and **[github.com/OrcaSlicer/OrcaSlicer](https://github.com/OrcaSlicer/OrcaSlicer)**.

---

## What's New in OrcaSlicer Godmode

OrcaSlicer Godmode adds **55 custom slicing, calibration, hardware, costing, and UX capabilities** on top of stock OrcaSlicer 2.5.2 while preserving **100% backward compatibility** with vanilla `.3mf` project files, profiles, and default slicing output:

- **Complete User Guide (Markdown):** [`docs/GODMODE_FEATURES_GUIDE.md`](docs/GODMODE_FEATURES_GUIDE.md)
- **Printable PDF Guide:** [`docs/OrcaSlicer_Godmode_Features_Guide.pdf`](docs/OrcaSlicer_Godmode_Features_Guide.pdf)
- **Technical Feature Index & File Map:** [`CUSTOM_FEATURES.md`](CUSTOM_FEATURES.md)
- **Bayesian Calibration Beginner Guide:** [`docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md`](docs/BAYESIAN_CALIBRATION_BEGINNER_GUIDE.md)

### Highlights

| Category | Features Included |
|---|---|
| **Workflow & Sequential Control** | **Godmode** visibility tier (`comGodmode`), per-object full Process preset override (`object_process_preset`), **Plate-Level Modifiers, Height Ranges & Full Process Overrides**, **Persistent Per-Bed-Type Z-Offset & Custom Physical Plate Profiles** (bound per printer to each Bed Type + aftermarket `CryoGrip` plates right beside the main `Bed type` dropdown, with `Additive`/`Override` live `G29.1 Z` preview, relative temp deltas, multi-layer initial bed-temp hold, and optional per-plate exceptions), **Cross-Object Modifier Drag-Copy** in Objects list, **Preserve Per-Object Overrides on Assemble**, mixed `By object` + `By layer` print sequence on the same plate, drag-and-drop print ordering (`Short -> tall`), and order-aware / `nozzle_height`-tiered per-volume clearance validation |
| **Dimensional & Surface Precision** | Multi-layer brim (`brim_height`) with optional Square/Sloped bonding collar (`brim_bonding_*`), seamless modifier outer-wall merging (`merge_outer_walls`), independent X/Y shrinkage + **Native Printer XY Skew (`printer_xy_skew_deg`)**, **Post-Annealing X/Y/Z Shrinkage & Per-Filament Standard/Annealed Contour & Hole Overrides + Per-Object `Others` Toggle**, **Radius-Dependent Small-Hole Compensation & Bolt/Bearing Clearance Studio** (`enable_small_hole_compensation` + 1-plate `M2–M8` & `608` bearing gauge block with closed-form curve fitter), **Bambu-Safe Travel-Gated & Deadband-Filtered Adaptive Pressure Advance** (`adaptive_pa_travel_only` + `adaptive_pa_min_delta`, zero mid-wall `M900` pauses & accurate slow-thread/screw PA paired with #36/#37), profiled multi-layer Elephant's Foot compensation (separate contour/hole), **Automatic Hull-Line & Cold-Weld Mitigation** (`enable_hull_line_mitigation`), **Kinematic Layer-Cooling & Off-Part Cooling Dwell** (`kinematic_layer_cooling` + `cooling_dwell_off_part`), Ironing Elephant's Foot compensation, and Ironing **`Ignore individual thin tops`** filter (`ironing_ignore_thin_tops`) |
| **Experimental Fill, Overhangs & Bridges** | 5 anti-bulge / low-heat top, bottom & ironing patterns (**Concentric Outward**, **Concentric Interleaved**, **Corner Wavefront**, **Bilateral Rectilinear**, **Conformal Monotonic**), **Geometry-Aware Overhang & Outer Wall Profiles** (`enable_geometry_overhangs` + `enable_outer_wall_geometry`: separate Straight / Convex / Concave speed, `bridge_flow`-decoupled flow, acceleration, fan speed & selective concave `Inner/Outer` wall ordering — including `0%`-overhang supported bores & internal threads), **Scanline-Partitioned Length-Tiered & Continuous Length-Interpolated Bridge Profiles** (discrete Short / Medium / Long tiers OR smooth per-strand continuous interpolation of speed, flow, variable-pitch density, acceleration & fan speed from a multi-knot Bayesian GP curve + fan pre-spin), **Always Print Bridges Together** (`bridge_print_together` Option A atomic bridge infill + non-squeezed max-line-count welded outer edges & inter-strand retraction suppression), Wave Overhangs (support-free 90° Huygens wavefronts) + 150% bridge density cap, per-island overhang wall ordering, hardened unsupported overhang deferral & split external/internal narrow bridge-to-solid thresholds |
| **Structural Infill & Spiral Vase** | **Interlocking Strength Toolpaths** (`stagger_perimeters` odd-layer `+0.5h` running-bond inner walls with `auto`/`1.00–1.08` inner-only void-fill flow & planar outer wall, `interlocking_solid` 2:1 concentric groove stagger across nozzle sizes, and `non_planar_sine_interlock` clearance-clamped Z sine wave), **Internal Truss-Wall Infill** (`truss_wall`) with continuous multi-loop rib walls, **Placed Vertical-Stability Buttress Supports** (dedicated vertical line/column gizmo with live tapered ghost, mirror-opposing toggle, 1–3 literal zero-gap connector lines & 16 configurable geometry parameters), and **Multi-Wall & Solid Continuous Fermat-Helix Spiral Vase Mode** |
| **Rafts, Supports & Travel Physics** | Engineered Anti-Warp Rafts (rounded/circular footprints, layer-1 stress relief, breakaway struts / velcro rows), Combine Overlapping Supports between objects, Dedicated Support Process Preset (non-destructive slice-time overlay with `Object > Preset > Global` precedence, collapsible Effective Support Values proof panel, incompatible/missing preset resilience, G-code header proof comments) & decoupled support acceleration/jerk/MVS/cooling bypass, **Configurable Support & Tree-Support Parameters** (14 audited support/tree tuning controls including dense base foot, Y-axis grid spacing, tree branch split ratio, interface smoothing & collision/relaxation tuning), **Bridge-Specific Support Settings** (independent bridge support pattern including zig-zag with configurable wave amplitude & parallel lines, bridge line/interface spacing, and periodic transverse support ribs across long bridges even under `bridge_no_support`), **Per-Support-Island Settings Entities & Mixed-Type Geometry Zones** (right-click or `Ctrl+click` live support islands in Prepare to create renameable Object List entities with independent fill/pattern/spacing/speed/accel/jerk/flow overrides, Support Process Presets, AND per-island support type/style mixing — e.g. Organic Tree + Normal Snug on one object — Z-gaps, interface layer counts, and `support_on_build_plate_only` via collision-free Z-aligned partitioned support generation), **Manual Support Face/Underside & Edge/Corner Selection** (one-click underside/planar face flood-fill, flat-ceiling batch select, and crease-edge/chain/loop & sharp-corner selection with live hover overlays inside `Support Painting`), **Unified Typed Support Painting & Parametric Custom Supports** (paint localized `Normal` / `Tree` zones alongside custom `Solid Line` single-pass/multi-line wavy walls, `1–6`-leg `Triangular Fin` supports, and breakaway `Wall Gusset` brackets directly in `Support Painting` with freehand `Line Stroke`, live translucent blue 3D previews, shared-seam deduplication, and full `.3mf` persistence), and Physics-Aware Travel Optimization Suite + **Bedslinger Z-Height Dynamics Taper** (`enable_z_height_dynamics` smoothstep `M201 Y` / print accel / outer-wall speed / travel accel ramp auto-scaled by each object's Y aspect ratio) |
| **Calibration, A1 Tools, Costing & UX** | **Live Rough Preview in Prepare** (instant isolated scratch overlays for Supports, Brim/Raft, and single-Z Infill cutaway with zero reslice and pickable 3D support islands), **Built-In Multi-Patch Z-Offset Calibration Test** (`Calibration → Z-Offset (Multi-Patch)`: descending `+ → -` `By object` 1-layer squares with embossed labels, `-0.20 mm` hard bed-crash floor, native Bambu `G29.1 Z` / Klipper `SET_GCODE_OFFSET` / Marlin Z-shift & 1-click apply to Bed Type Profile or Active Plate), **Dimensional Shrinkage Calibration Studio** (interactive CaliFlower 10-point XY & Skew + Dual `100 mm`/`50 mm` Z-Towers two-point slope calibration with auto-detected legacy `post_process` fold/removal, side-by-side persistent As-Printed & Annealed tables, locked Printed Baseline snapshot, and 1-click native Standard/Annealed/Printer Skew/Filament & Process Contour-Hole apply), **Bayesian Parameter Studio** (hot-reloadable ARD Matérn-5/2 GP + Analytic LogEI + Contextual BO + Kriging Believer batching & auto-expanding bounds + per-filament × process/layer-height baked calibration value sets + Sobol/CCD/Box-Behnken DoE for Top Surface, Multi-Length Bridges, Seams, Ironing, Overhangs & Custom PrintConfig parameters with Flat Tile, Multi-Span Bridge Comb & Clone Selected Model specimens), **Bambu Lab A1 Start Sequence Studio & Full 3D WebGL2 Bedslinger Simulator**, **Built-In Mid-Print Recovery Generator** (`File → Export` / `Calibration`: 1-click safe `resume_L<N>.gcode` from layer, step, or caliper Z with collision-free bare-PEI Z-homing, `G29.2 S1` / `BED_MESH_PROFILE` / `M420 S1` mesh restore, and exact modal state replay), **Effective Slice Audit & Stacked-Compensation Inspector** (1-click combined X/Y/Z scale, XY skew, `G29.1`/Bed-Type/Plate Z-offset stack & double-stacking conflict detector), **Visual Preset Diff, Auto-Snapshots & Per-Key Rollback** (automatic timestamped User preset revision history + 4-way diff & undo-safe cherry-pick rollback), **Live Object Skipping (`skip_objects`) on Bambu Lab A1 & LAN Mode** (instant local-session `.3mf` cache + FTPS port `990` SD-card extraction without port `6000` or Cloud), bundled offline **A1 / A1 Mini HMS Error Code Catalog** (5,233+ codes), currency-aware Cost Estimation + Printer Power Cost + **`Customer's Order`** quote view, **Customizable 3D CAD Viewport Navigation** (`SketchUp`, `Fusion 360`, `Blender`, `SolidWorks`, `Tinkercad`, Preview sliced-toolpath cursor pivot & zero snap-back recenter guard), **Preview Wall-to-Wall Measurement Caliper & A/B Layer/Slice Diff Overlay**, **Pre-Flight Printability & Bedslinger Failure Guard** (post-slice CoM/Y-base tip-over, tiny unbrimmed island, stacked compensation, flow-shock & vanished thin-wall badge with 1-click fixes), **Preview Weak Z-Plane & Thermal Bonding Heatmap with 1-Click Reinforcement** (3D Z-halo risk overlay for cross-section necks, cold welds, overheating & stacked seams + 1-click Height-Range Modifier reinforcement), and fast responsive Filament Dialog loading |

---

# Vanilla OrcaSlicer (Upstream)

<div align="center">

<a href="https://trendshift.io/repositories/15552" target="_blank"><img src="https://trendshift.io/api/badge/repositories/15552" alt="OrcaSlicer%2FOrcaSlicer | Trendshift" style="width: 250px; height: 55px;" width="250" height="55"/></a>

[![GitHub Repo stars](https://img.shields.io/github/stars/OrcaSlicer/OrcaSlicer)](https://github.com/OrcaSlicer/OrcaSlicer/stargazers) [![Build all](https://img.shields.io/github/actions/workflow/status/OrcaSlicer/OrcaSlicer/main_build_status.yml?label=Build%20all)](https://github.com/OrcaSlicer/OrcaSlicer/actions/workflows/build_all.yml)

OrcaSlicer: an open source Next-Gen Slicing Software for Precision 3D Prints.  
Optimize your prints with ultra-fast slicing, intelligent support generation, and seamless printer compatibility—engineered for perfection.

# Official links and community (Upstream OrcaSlicer)

#### Official Website:

<a href="https://www.orcaslicer.com/" style="font-size:2em;">OrcaSlicer.com</a>

#### Github Repository:

<a href="https://github.com/OrcaSlicer/OrcaSlicer"><img src="https://img.shields.io/badge/OrcaSlicer-181717?style=flat&logo=github&logoColor=white" width="200" alt="GitHub Logo"/> </a>

#### Follow us:

<a href="https://twitter.com/real_OrcaSlicer"><img src="https://img.shields.io/badge/real__OrcaSlicer-000000?style=flat&logo=x&logoColor=white" width="200" alt="X Logo"/> </a>  
<a href="https://www.youtube.com/@OfficialOrcaSlicer"><img src="https://img.shields.io/badge/OfficialOrcaSlicer-FF0000?style=flat&logo=youtube&logoColor=white" width="200" alt="YouTube Logo"/> </a>

#### Join our Discord community:

<a href="https://discord.gg/P4VE9UY9gJ"><img src="https://img.shields.io/badge/-Discord-5865F2?style=flat&logo=discord&logoColor=fff" width="200" alt="discord logo"/> </a>

<table border="2" style="border-color: #ffa500; background-color:rgb(232, 220, 180); color: #856404;">
<tr>
<td>
<strong>⚠️ CAUTION:</strong><br>
Several clickbait and malicious websites, such as <b>orca-slicer[.]com</b> and <b>orcaslicer[.]net</b>, are pretending to be the official OrcaSlicer site. These sites may redirect you to dangerous downloads or contain misleading information.<br>
<b>Our only official website is <a href="https://www.orcaslicer.com/">www.orcaslicer.com</a>.</b><br><br>
If you come across any of these in search results, please <b>report them</b> as unsafe or phishing to help keep the community secure with:<br>
 - <a href="https://safebrowsing.google.com/safebrowsing/report_phish/">Google Safe Browsing</a><br>
 - <a href="https://www.microsoft.com/en-us/wdsi/support/report-unsafe-site">Microsoft Security Intelligence</a><br>
 - <a href="https://ipthreat.net/tools/reportphishing">IPThreat</a>
</td>
</tr>
</table>

</div>

# Main features

- **[Advanced Calibration Tools](https://www.orcaslicer.com/wiki/calibration_guide)**  
  Comprehensive suite: temperature towers, flow rate, retraction & more for optimal performance.
- **[Precise Wall](https://www.orcaslicer.com/wiki/quality_settings_precision#precise-wall) and [Seam Control](https://www.orcaslicer.com/wiki/quality_settings_seam)**  
  Adjust outer wall spacing and apply scarf seams to enhance print accuracy.
- **[Sandwich Mode](https://www.orcaslicer.com/wiki/quality_settings_wall_and_surfaces#innerouterinner) and [Polyholes](https://www.orcaslicer.com/wiki/quality_settings_precision#polyholes) Support**  
  Use varied infill [patterns](https://www.orcaslicer.com/wiki/strength_settings_patterns) and accurate hole shapes for improved clarity.
- **[Overhang](https://www.orcaslicer.com/wiki/quality_settings_overhangs) and [Support Optimization](https://www.orcaslicer.com/wiki#support-settings)**  
  Modify geometry for printable overhangs with precise support placement.
- **[Granular Controls and Customization](https://www.orcaslicer.com/wiki#process-settings)**  
  Fine-tune print speed, layer height, pressure, and temperature with precision.
- **Network Printer Support**  
  Seamless integration with Klipper, PrusaLink, and OctoPrint for remote control.
- **[Mouse Ear Brims](https://www.orcaslicer.com/wiki/others_settings_brim) & [Adaptive Bed Mesh](https://www.orcaslicer.com/wiki/printer_basic_information_adaptive_bed_mesh)**  
  Automatic brims and adaptive mesh calibration ensure consistent adhesion.
- **User-Friendly Interface**  
  Intuitive drag-and-drop design with pre-made profiles for popular printers.
- **[Open-Source](https://github.com/OrcaSlicer/OrcaSlicer) & [Community Driven](https://discord.gg/P4VE9UY9gJ)**  
  Regular updates fueled by continuous community contributions.
- **Wide Printer Compatibility**  
  Supports a broad range of printers: Bambu Lab, Prusa, Creality, Voron, and more.
- **[Belt Printer Support](https://www.orcaslicer.com/wiki/belt_printing)**  
  Slice for belt / conveyor (infinite-Z) printers, with belt-aware supports and a tilted-bed preview. Contributed by [Joseph Robertson (@HarrierPigeon)](https://github.com/HarrierPigeon).
- **[IDEX/IQEX Parallel Printing Support](https://www.orcaslicer.com/wiki/idex_iqex_parallel_printing)**  
  Print copies or mirror images of a part on every carriage of an IDEX or IQEX printer at once, with the mode chosen per plate and nozzle clearance zones shown on the bed. Contributed by [Clifford (@cgarwood82)](https://github.com/cgarwood82).
- Additional features can be found in the [change notes](https://github.com/OrcaSlicer/OrcaSlicer/releases/).

# Wiki

The [wiki](https://www.orcaslicer.com/wiki) aims to provide a detailed explanation of the slicer settings, including how to maximize their use and how to calibrate and set up your printer.

- **[Access the wiki here](https://www.orcaslicer.com/wiki)**
- **[Contribute to the wiki](https://www.orcaslicer.com/wiki/how_to_wiki)**

# Download

## Stable Release

📥 **[Download the Latest Stable Release](https://github.com/OrcaSlicer/OrcaSlicer/releases/latest)**  
Visit our GitHub Releases page for the latest stable version of OrcaSlicer, recommended for most users.  
Windows and macOS release and nightly builds are code signed.

## Nightly Builds

🌙 **[Download the Latest Nightly Build](https://github.com/OrcaSlicer/OrcaSlicer/releases/tag/nightly-builds)**  
Explore the latest developments in OrcaSlicer with our nightly builds. Feedback on these versions is highly appreciated.

# How to install

## Windows

Download the **Windows Installer exe** for your preferred version from the [releases page](https://github.com/OrcaSlicer/OrcaSlicer/releases). Both `x64` and `arm64` installers are published — pick the one matching your CPU.

- *For convenience there is also a portable build available.*
    <details>
    <summary>Troubleshooting</summary>

  - *If you have troubles to run the build, you might need to install following runtimes:*
  - [MicrosoftEdgeWebView2RuntimeInstallerX64](https://github.com/OrcaSlicer/OrcaSlicer/releases/download/v1.0.10-sf2/MicrosoftEdgeWebView2RuntimeInstallerX64.exe)
    - [Details of this runtime](https://aka.ms/webview2)
    - [Alternative Download Link Hosted by Microsoft](https://go.microsoft.com/fwlink/p/?LinkId=2124703)
  - [vcredist2019_x64](https://github.com/OrcaSlicer/OrcaSlicer/releases/download/v1.0.10-sf2/vcredist2019_x64.exe)
    - [Alternative Download Link Hosted by Microsoft](https://aka.ms/vs/17/release/vc_redist.x64.exe)
    - This file may already be available on your computer if you've installed visual studio.  Check the following location: `%VCINSTALLDIR%Redist\MSVC\v142`
    </details>

### Microsoft Store

Install from the [Microsoft Store](https://apps.microsoft.com/detail/9mv6gl23xm59) when you prefer a Store-signed package (helps on Windows 11 Smart App Control).

### Windows Package Manager

```shell
winget install --id=SoftFever.OrcaSlicer -e
```

## Mac

1. Download the universal DMG, which runs on both Apple Silicon and Intel Macs.
2. Drag OrcaSlicer.app to Application folder.
3. *If you want to run a build from a PR, you also need to follow the instructions below:*

    <details>
    <summary>Quarantine</summary>

    - Option 1 (You only need to do this once. After that the app can be opened normally.):
      - Step 1: Hold _cmd_ and right click the app, from the context menu choose **Open**.
      - Step 2: A warning window will pop up, click _Open_

    - Option 2:
      Execute this command in terminal:

      ```shell
      xattr -dr com.apple.quarantine /Applications/OrcaSlicer.app
      ```

    - Option 3:
        - Step 1: open the app, a warning window will pop up  
            ![mac_cant_open](./SoftFever_doc/mac_cant_open.png)
        - Step 2: in `System Settings` -> `Privacy & Security`, click `Open Anyway`:  
            ![mac_security_setting](./SoftFever_doc/mac_security_setting.png)
    </details>

### Homebrew Cask

```shell
brew install --cask orcaslicer
```

The [Homebrew cask](https://formulae.brew.sh/cask/orcaslicer) installs the official macOS DMG from [GitHub Releases](https://github.com/OrcaSlicer/OrcaSlicer/releases).

## Linux

### Flathub (Recommended)

OrcaSlicer is available through FlatHub:

<a href='https://flathub.org/apps/com.orcaslicer.OrcaSlicer'><img width='240' alt='Download on Flathub' src='https://dl.flathub.org/assets/badges/flathub-badge-en.png'/></a>

Install from the command line:

```shell
flatpak install flathub com.orcaslicer.OrcaSlicer
flatpak run com.orcaslicer.OrcaSlicer
```

It can also be installed through graphical software managers (KDE Discover, GNOME Software, etc.) when Flathub is enabled. Search for **OrcaSlicer** in your software center.

### AppImage

AppImages are published for both **x86_64** and **aarch64** (ARM64). Pick the file matching your CPU — the ARM64 build has `aarch64` in its name (e.g. `OrcaSlicer_Linux_AppImage_Ubuntu2404_aarch64_*.AppImage`).

 1. Download App image from the [releases page](https://github.com/OrcaSlicer/OrcaSlicer/releases).
 2. Double click the downloaded file to run it.

 3. If you run into trouble executing it, try this command in the terminal:
    `chmod +x /path_to_appimage/OrcaSlicer_Linux.AppImage`

# How to Compile

All updated build instructions for Windows, macOS, and Linux are now available on the official [OrcaSlicer Wiki - How to build](https://www.orcaslicer.com/wiki/how_to_build) page.

Please refer to the wiki to ensure you're following the latest and most accurate steps for your platform.

# Klipper Note

If you're running Klipper, it's recommended to add the following configuration to your `printer.cfg` file.

```gcode
# Enable object exclusion
[exclude_object]

# Enable arcs support
[gcode_arcs]
resolution: 0.1
```

# Supports

**OrcaSlicer** is an open-source project, and we're deeply grateful to all our sponsors and backers.  
Their generous support helps fund filaments and other essential 3D printing materials for the project.  
Thank you! :)

## Sponsors

<table>
<tr>
<td>
<a href="https://qidi3d.com/" style="display:inline-block; border-radius:8px; background:#fff;">
  <img src="SoftFever_doc\sponsor_logos\QIDI.png" alt="QIDI" width="100" height="100">
</a>
</td>
<td>
<a href="https://bigtree-tech.com/" style="display:inline-block; border-radius:8px; background:#222;">
    <img src="SoftFever_doc\sponsor_logos\BigTreeTech.png" alt="BIGTREE TECH" width="100" height="100">
</a>
</td>
</tr>
</table>

## Backers:

**Ko-fi supporters** ☕: [Backers list](https://github.com/user-attachments/files/16147016/Supporters_638561417699952499.csv)

## Support the project

<a href="https://github.com/sponsors/SoftFever"><img src="https://img.shields.io/badge/GitHub%20Sponsors-30363D?style=flat&logo=GitHub-Sponsors&logoColor=EA4AAA" height="50"></a>  
<a href="https://ko-fi.com/G2G5IP3CP"><img src="https://img.shields.io/badge/Support_me_on_Ko--fi-FF5E5B?style=flat&logo=ko-fi&logoColor=white" height="50"></a>  
<a href="https://paypal.me/softfever3d"><img src="https://img.shields.io/badge/PayPal-003087?style=flat&logo=paypal&logoColor=fff" height="50"></a>

## Some Background

Open-source slicing has always been built on a tradition of collaboration and attribution. [Slic3r](https://github.com/Slic3r/Slic3r), created by Alessandro Ranellucci and the RepRap community, laid the foundation. [PrusaSlicer](https://github.com/prusa3d/PrusaSlicer) by Prusa Research built on Slic3r and acknowledged that heritage. [Bambu Studio](https://github.com/bambulab/BambuStudio) in turn forked from PrusaSlicer, and [SuperSlicer](https://github.com/supermerill/SuperSlicer) by @supermerill extended PrusaSlicer with community-driven enhancements. Each project carried the work of its predecessors forward, crediting those who came before.

OrcaSlicer began in that same spirit, drawing from BambuStudio, PrusaSlicer, and ideas inspired by CuraSlicer and SuperSlicer. But it has since grown far beyond its origins. Through relentless innovation — introducing advanced calibration tools, precise wall and seam control, tree supports, adaptive slicing, and hundreds of other features — OrcaSlicer has become the most widely used and actively developed open-source slicer in the 3D printing community. Many of its innovations have been adopted by other slicers, making it a driving force for the entire industry.

The OrcaSlicer logo was designed by community member [Justin Levine](https://github.com/jal-co).

# License

- **OrcaSlicer** is licensed under the GNU Affero General Public License, version 3.
- The **GNU Affero General Public License**, version 3 ensures that if you use any part of this software in any way (even behind a web server), your software must be released under the same license.
- OrcaSlicer includes a **pressure advance calibration pattern test** adapted from Andrew Ellis' generator, which is licensed under GNU General Public License, version 3. Ellis' generator is itself adapted from a generator developed by Sineos for Marlin, which is licensed under GNU General Public License, version 3.
- The **Bambu networking plugin** is based on non-free libraries from BambuLab. It is optional to the OrcaSlicer and provides extended functionalities for Bambulab printer users.
