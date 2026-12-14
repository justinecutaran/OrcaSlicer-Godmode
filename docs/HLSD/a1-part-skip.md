# Live Object Skipping (`skip_objects`) on Bambu Lab A1 & LAN Mode

## Purpose

Mid-print object skipping (`{"print":{"command":"skip_objects","obj_list":[...]}}`) is supported natively by Bambu Lab A1 / A1 Mini firmware in both Cloud and LAN modes, and OrcaSlicer already embeds `M624` object markers, `Metadata/pick_<plate>.png`, and `label_object_enabled = true` in sliced Bambu `.gcode.3mf` files. This subsystem removes the X1C-only assumptions that hid or broke **Parts Skip** on A1 and LAN-mode printers.

## Capability & Plate-Index Detection

- **UI enablement (`StatusPanel.cpp`):** `PrintingTaskPanel::enable_partskip_button()` enables the Parts Skip button whenever `obj->is_support_partskip || obj->is_support_brtc` (previously gated solely on X1C's WebRTC flag `is_support_brtc`).
- **Printer capability (`DeviceManager.cpp`):** `is_support_partskip` is enabled when `fun` bit 49 is set, when the printer belongs to Bambu's A1 / A1 Mini series (`is_series_n()`, across both `parse_home_flag()` and `parse_new_print_data()`), or when `s_obj` array telemetry is reported by the printer.
- **LAN plate index (`DeviceManager.cpp`, `PartSkipArchive.hpp`):** `parse_plate_index_from_gcode_file()` extracts `plate_<N>.gcode` even when LAN telemetry reports `profile_id == "0"`.

## 3-Stage Metadata Acquisition Pipeline (`PartSkipArchive.hpp`, `PartSkipDialog.{hpp,cpp}`)

To render `SkipPartCanvas` and populate object names/IDs, `PartSkipDialog` needs `Metadata/pick_<plate>.png` and `Metadata/slice_info.config` (plus `Metadata/model_settings.config`). `DownloadPartsFile()` resolves them in three stages, using a collision-free per-task temp directory (`sanitize_cache_key()` incorporating `dev_id`, `job_id`, `subtask_name`, `m_gcode_file`, and `plate_idx` so consecutive LAN jobs with `job_id == "0"` never collide):

1. **Stage 1 — Local-Session `.3mf` Cache:** `PrintJob` and `SendJob` record `(dev_id, project_name, plate_idx, local_3mf_path)` via `record_local_sent_3mf()`. `find_matching_local_3mf()` checks that the normalized job stem matches the printer's active `subtask_name` (preventing a different open project in Plater from matching the active print) and extracts the `Metadata/*` files locally via `miniz` (`open_zip_reader()` / `extract_zip_entry_to_file()`).
2. **Stage 2 — Async FTPS Port `990` Fetch:** For A1 / LAN-mode printers with a known IP and access code, a background worker thread guarded by an atomic generation token (`m_fetch_token`) probes candidate SD-card paths built by `build_ftps_3mf_candidate_paths()` (`/cache/<subtask>.gcode.3mf`, `/<subtask>.gcode.3mf`, `/cache/<subtask>.3mf`, etc.) over `ftps://<ip>:990/` using `libcurl` (`bblp:<access_code>`, `CURLUSESSL_ALL`, self-signed certificate allowed, bounded connect/transfer timeouts), extracts the metadata via `extract_partskip_metadata_from_3mf()`, and removes the temporary archive.
3. **Stage 3 — Stock `PrinterFileSystem` Fallback:** Non-A1 / Cloud printers fall back to stock `PrinterFileSystem` (TCP port `6000` / TUTK). On A1 LAN-only printers, Stage 2 reports retry immediately upon failure instead of hanging on a closed TCP port `6000`.
