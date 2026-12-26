# Xbox live resize and graphics preparation

**Status (2026-12-26)** — Delivered in Xbox Dev Mode importer 1.0.15.0.
The newest gameplay log at investigation time came from importer 1.0.13.0.
Importer 1.0.14.0 was installed after that session. Selected log receipts are saved at
`out/_swap/xbox-resize-preparation-2026-12-26/importer-1.0.13.0.log`.

| Check | Baseline | Acceptance |
| --- | --- | --- |
| Xbox adaptive resize | Series X admitted a 2160p ceiling. Quality repeatedly tried 1530p from 1440p during gameplay at about 66–72 FPS. The first proposal was blocked at 803 MiB free with a 1,227 MiB estimate. The interface reached 1710p and its first 1800p trial was deferred at 1,633 MiB free. | Charge the additional D3D12 resources for the active frame against shared app headroom. Keep cadence and memory admission. Verify stable promotions and allocation outcomes at 1080p and 4K in menu and gameplay. |
| Xbox graphics preparation | Extraction and all portable recipe layers reused cached data. Processing 437 required pipeline states, with 20 already present, took 45.525 s after native content became ready. | Overlap portable pipeline creation with startup content work where possible. Verify native content and the matching pipeline generation both complete before the menu opens. Measure the wait after native readiness. |

## Implementation and validation

### Live resize, 2026-12-26

The title's earlier Xbox promotion used an estimate covering both profiles,
the resident frame, and several resolve ranges against already-free memory.
The Xbox D3D12 estimate now charges an active replacement color/depth pair,
new resolve backing, and staging. The existing 75% headroom allowance and
backend allocation checks still gate higher tiers. Host coverage exercises
the logged 1530p trial, UHD with room, and rejection with reduced headroom.
For the logged 1530p proposal with AA off, the updated estimate is about
593 MiB against about 602 MiB allowed. Actual console allocation and the
highest sustainable tier remain unverified in XBOX-RENDER-02/03.

### Graphics preparation, 2026-12-26

The portable disk data was warm. Driver-native PSO blobs are disabled on
Xbox after a Series X device failure, so each process still creates its
live pipelines. The baseline native song-loading window ran for about
133 s from entering mount state 29 to the content-ready boundary. Pipeline
creation used 45.525 s after that boundary, with 20 of 437 required states
already resident.

Xbox now starts the existing portable work on entry to the native mount
state, which follows host catalog publication. The menu waits for native
readiness and the matching successful generation. An early enqueue refusal
retries at the regular content-ready boundary. Physical overlap and the
remaining wait are tracked by XBOX-PREP-01.

### Host validation, 2026-12-26

The Windows AMD64 Release build and 14 focused CTest cases passed, including
the Xbox budget policy, preparation controller and payload, pipeline preload,
native cache, and content progress. The log checks accepted synthetic
promotion and preparation-overlap receipts and rejected an unreached tier,
a mismatched generation, a skipped run, and the observed pre-change startup.

### Xbox delivery, 2026-12-26

The Xbox UWP AMD64 Release build passed. The signed importer at
`out/xbox-dev-mode/RBBlitz.DevModeImporter.x64.appx` passed the importer asset
audit, and its executable matched the Release build. Device Portal confirmed
`RBBlitz.DevModeImporter_1.0.15.0_x64__z3p2k8zyxrehm` as installed.
XBOX-RENDER-02/03 and XBOX-PREP-01 still need physical Series X and Series S
timing, visual checks, and controller qualification. The importer was the
package mode built and deployed for this delivery.
