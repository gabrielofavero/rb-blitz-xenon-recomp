# Xbox Dev Mode startup and settings

**Status (2026-12-26)** — Delivered. The importer build and host checks passed,
and Xbox Device Portal confirmed version 1.0.14.0 installed. Console input,
startup captures, and cold/warm timing remain open.

| Step | Acceptance |
| --- | --- |
| Video Mode | Switch between Quality, Performance, and Performance+ through Video → Mode in the same process. Verify internal resolution, HDMI output, and persistence after relaunch. |
| DLC discovery | Compare two starts with an unchanged DLC library. Verify warm cache reuse on the second launch and continue discovering new or changed content. Include an external DLC folder. |
| Startup artwork | Keep the Xbox shell logo in both package modes and remove the extended full-screen artwork. Verify normal startup and first-launch setup at 1080p and 4K. |

## Validation

Build the Windows release and Xbox importer, run focused tests, audit the AppX,
and verify the installed version through Xbox Device Portal when available.
Controller navigation and startup captures require a console acceptance run.

### Startup artwork, 2026-12-26

Removed the Xbox presenter dialog and its two packaged art sizes. The AppX
still declares the existing shell logo. The updated AppX check rejects the
previous importer package because it contains the extended artwork.

### DLC baseline, 2026-12-26

Device Portal reported an 83.957 ms header scan with 1,926 reused headers and
zero header reads on importer 1.0.13.0. The running session then waited at
the catalog gate. The [DLC discovery plan](../in-progress/2026-12-26-dlc-startup-and-progress-plan.md)
tracks the distinct work before and after that gate.

### Video Mode, 2026-12-26

Xbox normal startup admits the same model-, output-, and memory-based ceiling
in each mode. Performance+ starts at the 720p tier. Selecting it returns each
active context to that tier at its normal render boundary. Quality and
Performance resume the native adaptive ladder using the already admitted
capacity. A reduced-capacity recovery session retains the reopen boundary
when returning to adaptive rendering. At the fixed 3× D3D12 draw multiplier,
the 720p tier uses 1281×720 backing pixels. Lower multipliers use 1280×720.

### Host checks, 2026-12-26

The Windows AMD64 Release build passed. All 18 focused CTest cases passed,
including the Xbox mode policy, graphics settings, DLC library and refresh,
song-management cache, menu-music cache and catalog, and startup splasher.
Synthetic log and package fixtures passed the acceptance checkers' positive
and negative cases. The documentation checker reported no new errors compared
with the starting tree.

### Xbox package and deployment, 2026-12-26

The Xbox UWP AMD64 Release build passed. MakeAppx packed the importer and
SignTool signed it at `out/xbox-dev-mode/RBBlitz.DevModeImporter.x64.appx`. The package
audit checked the launch asset inventory, the importer manifest and signature,
the absence of bundled game inputs, and the packaged executable against the
built binary. Device Portal accepted the upload and returned
`RBBlitz.DevModeImporter_1.0.14.0_x64__z3p2k8zyxrehm` as installed.
The shared checkout also contained a concurrent Ultimate HUD edit when the
Xbox menu payload compiled. The Windows `menu_payload` case passed with the
updated test fixture.

XBOX-MODE-01, XBOX-DLC-01, and XBOX-STARTUP-01 still need console input and
capture. Check Video → Mode from the main menu and Pause on Xbox Series S and
Series X, the second complete discovery with the same external and local DLC,
and the shell-to-game or shell-to-setup handoff at 1080p and 4K. The private
bundle shares the audited startup path and has no package or console receipt
for this delivery.
