# Series S rendering observation

The Device Portal capture is from importer package 1.0.6.0, build
`rexglue-v0.11.0-xbox-uwp-amd64-Release@20261220_1252`. The session started at
12:05:54 and completed shutdown at 12:08:28 on 2026-12-20. The metadata
identifies Xbox Series S, D3D12 and a 5120 MiB Game memory limit. The local
capture is under `out/diagnostics/xbox-series-s/`; raw logs and configuration
remain outside source control.

## Startup and loading

There are 25 submission-fence warnings, each already waiting about one second.
Repeated trace spans reach about two seconds in startup, loading and menus;
the first guest-frame span is 5.14 seconds.
These overlapping CPU spans must not be added together as independent stalls
or interpreted as GPU execution timestamps. The content-ready graphics gate
also compiles 437 pipelines over 30.9 seconds.

The adaptive controller holds 1080p through startup and loading. The first
adaptive resize occurs at 12:07:16. The earlier freezes therefore precede
adaptive resolution changes. Fence waits establish delayed GPU queue progress;
they do not establish whether the underlying delay is shader compilation,
presentation scheduling or another driver operation. A matched warm launch and
recording are still needed. No speculative fence or renderer change is included.

## Gameplay resolution

Quality starts at 1920x1080, with a configured Series S ceiling of 2560x1440.
The HDMI output is 3840x2160. The internal ceiling comes from
`XboxRenderPolicy`; it is not a measurement of the hardware's maximum sustainable
resolution.

The gameplay log records these successful resizes:

| Time | Internal size | Guest resize CPU time |
| --- | --- | --- |
| 12:07:46 | 2080x1170 | 7.35 ms |
| 12:07:51 | 2240x1260 | 23.22 ms |
| 12:07:55 | 2400x1350 | 36.75 ms |
| 12:08:00 | 2560x1440 | 44.99 ms |

Later sampling at 1440p reports 58.84 guest FPS and UI-present FPS. Resize
costs exclude subsequent backend resource creation; active-song frame spans
reach roughly 250–280 ms. The log alone cannot confirm which frames were
visually corrupt or whether corruption persists after a resize.

Quality's adaptive target is 30 FPS. The independent FPS Limit is 60 in this
session, so rendering above 30 FPS is expected. Performance uses a 60 FPS
adaptive target, also respecting any lower selected FPS Limit. Both retain
dynamic resolution and their existing resolution ranges.

## Default and coverage

The shared mode default is Performance. An existing Quality value explicitly
marked with automatic provenance migrates to Performance. Manual choices and
values without automatic provenance remain intact. The captured console profile
has automatic Quality provenance. Desktop keeps its separate resolution controls.

Host regression checks cover fresh defaults, migration, preservation of manual
choices, unrelated FPS/overlay preferences and persistence. The
[adaptive video inventory](../../scripts/acceptance/adaptive_video_coverage.json)
records ADAPTIVE-01/02 and XBOX-RENDER-01/02, including missing device adapters
and visual evidence. Startup stalls and graphical corruption remain open;
neither is claimed fixed by changing the default.

## Validation

- Windows AMD64 Release and Xbox UWP AMD64 Release builds passed. Windows was
  configured in the Visual Studio x64 developer environment to keep CMake's
  resource-compiler rule consistent with the installed Windows SDK compiler.
- Eight focused CTests passed in 34.09 seconds: `settings_screen`,
  `settings_store`, `settings_migration`, `settings_service`,
  `mobile_render_scale_policy`, `settings_graphics`, `settings_hot_apply` and
  `settings_bridge_service`. Mode-cycle fixtures now start by leaving the
  Performance default. The strategy-count fixture was also corrected to match
  the existing 50 hot settings; no application strategy changed.
- Importer packaging, content audit and signing passed. The executable inside
  `out/xbox-dev-mode/RBBlitz.DevModeImporter.x64.appx` matches the current Xbox
  build byte for byte. Build, test and packaging logs are in the local capture
  directory. The first failed test receipt is retained separately.
- ADAPTIVE-01/02 and XBOX-RENDER-01/02 device journeys remain unverified. The
  package was not deployed at initial delivery and no game UI was driven then. Linux, macOS, iOS and
  Android native builds were not run on this Windows host; their release
  defaults and migration are covered by the host settings fixtures.

## Deployment follow-up

A later authorized Device Portal launch failed with `0x80070002` before game
logging began. The x64 VCLibs framework `14.0.33519.0` was installed. The
package initially reported zero deployment bytes and no install location.

An in-place reinstall of the signed importer, certificate and x64 framework
returned successful installation status. The deployment record then reported
203198464 bytes. No uninstall or app-data deletion was performed during this
investigation. A subsequent launch returned `0x80270300`; the captured Xbox
dialog said the installation was not ready to start. The package later
disappeared from the installed-package list. The cause of that disappearance
is not established; further installation mutations are paused pending
confirmation that no concurrent deployment or uninstall is running.

Receipts and screenshots are under `out/diagnostics/xbox-series-s/boot-failure/`.
ADAPTIVE-01 remains blocked before the game's settings or renderer initialize.
That attempt did not pass console boot acceptance.

A subsequent requested reinstall uploaded the same signed importer, certificate
and framework through Device Portal. Installation returned success and launch
returned HTTP 200. The running `rb_blitz.exe` displayed its Xbox App Mode warning,
confirming that activation and the executable now work. Dev Home must classify
the package as Game before the game can proceed. Imported content and the full
menu/song journey remain unverified after this reinstall.

The deployment-size metadata still showed zero immediately before that successful
launch, so a zero-byte record alone is not conclusive evidence of missing files.
The latest receipts use the `reinstalled-` prefix and the screenshot is
`reinstalled-launch-screen.png` in the same local evidence directory.
