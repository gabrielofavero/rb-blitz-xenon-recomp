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

## January 2 Series S frame pacing

The repeated pauses reproduced before the first guest draw on a Series S
with 3840×2160 HDMI output and a 2560×1440 CoreWindow swap chain. Changing
the guest render tier did not change the swap-chain allocation. The console
used a 5120 MiB Game budget throughout the comparison.

| Importer | Presentation | Observation |
| --- | --- | --- |
| 1.0.26.0 | Three 1440p buffers | About 30 FPS in the warmed menu with 20 guest intervals of at least 250 ms in 40.9 seconds. Turning off DRED did not resolve it. |
| 1.0.27.0 | Separate paint queue | Paint allocator waits also stalled before guest output. |
| 1.0.28.0 | Waitable, three buffers | At 1440p the title averaged 30.70 FPS. Overriding just the window to 1080p stopped the repeated waits. The device still reset on entering discovery. Restoring 1440p reproduced a reset on the first paint. |
| 1.0.29.0 | Waitable, two 1440p buffers | Sustained over 120 guest FPS during discovery, with stalls on entering and leaving discovery. |
| 1.0.30.0 | Ordinary, two 1440p buffers | Both discovery V-Sync changes rebuilt identical buffers. Returning to the menu blocked DXGI Present for 2.00 seconds. |
| 1.0.31.0 | Ordinary, two 1440p buffers, reuse on V-Sync changes | One swap-chain setup through discovery, menu and song entry. Fast Boot discovery averaged 122.21 guest FPS over 60.0 seconds and the menu averaged 57.49 over 40.1 seconds. Neither window had a guest interval or present span of 250 ms or a submission fence warning. |

The Series S buffer count applies above 1080p. Frame allocators, the guest
mailbox, V-Sync choice and dynamic resolution policy are unchanged. Discovery
temporarily turns V-Sync off and restores it when the menu is usable. Both
changes previously marked a working surface outdated, which forced a resize
even though DXGI takes the sync interval at each Present. Only a V-Sync
change can reuse that connection without reallocation. Real mode changes
and size changes retain their recovery paths.

During 150.1 seconds of a DLC song, guest frames averaged 57.53 FPS with no
intervals of 250 ms or longer. Over the entire 242-second song, one 477 ms
interval coincided with the gameplay screenshot. The session completed
Results and returned to the library with 36 adaptive increases, 12 decreases,
48 retirement follow-ups and no submission fence warnings or device resets.
A 1260p trial fell to 45.85 FPS. The existing adaptive policy selected 720p
and then promoted back through 1080p.

Use XBOX-RENDER-10 with separate captures for each interval. Device Portal
screenshots coincided with 0.4–0.5 second pauses and must be taken outside
the measured interval. Opening the large library and reading new menu music
also produced isolated UI-thread stalls. The measurements establish guest
and presenter timing. HDMI cadence and the internal driver failure mechanism
remain unverified.

## Guide and fixed presets, 2027-01-02

The earlier timing windows missed a separate failure when the Xbox Guide
opened. Importer 1.0.31.0 had 141 submission waits after a controller
connected and the Guide opened. The waits continued at 720p internally.
With the controller already connected, opening the Guide again on a fresh
launch reset D3D12 with 0x887A0007. The swap chain had two 2560×1440
buffers. Changing only the backing to the native 1920×1080 CoreWindow
path survived the Guide while adaptive rendering was still active.
A 3840×2160 backing reset on the first paint. These observations isolate
the presentation configuration as a trigger, without identifying the
driver's internal cause.

Xbox now selects one internal preset for both contexts. There are no
cadence-driven promotions or downshifts. Manual changes still use the
staged resize and memory admission paths. On Series S with a UHD signal,
Performance starts at 1080p and Quality at 1440p. Performance+ remains
available at 720p for explicit selection and graphics recovery. The
Series S uses its native 1080p CoreWindow for both presets, including
cold Quality launches. Quality supersamples into those same buffers.
The HDMI signal size is independent of both. Explicit SDK window size
overrides still take precedence and can reproduce the failure.

| Importer | Test | Observation |
| --- | --- | --- |
| 1.0.32.0 | Three 1080p buffers, fixed Performance | Discovery averaged 119.55 FPS. Three Guide cycles caused one 457 ms interval at first open and no submission warnings. |
| 1.0.32.0 | Switch live to Quality, then play Lycanthrope through Results | 14,188 frames over 243.37 s. One 491 ms gap at the screenshot and one 525 ms gap at Guide entry. After returning, 180.2 s at 58.67 FPS without another interval of 250 ms or longer. |
| 1.0.33.0 | Two 1080p buffers | The first Guide opening still took 428 ms. Discovery fell to about 60 FPS, so the three-buffer path was restored at 1080p. |
| 1.0.34.0 | Three 1080p buffers with Performance selected, no overrides | Four menu and three gameplay Guide cycles. First Guide open in each group took 456 and 476 ms respectively. After the last focus return, the menu averaged 58.82 FPS over 30 s and the song 58.82 FPS over 90.1 s without a 250 ms gap or submission warning. |
| 1.0.35.0 | Cold Quality with three 1080p buffers | Started both contexts at 1440p. The menu recovered to 58.82 FPS for 40.1 s after three Guide cycles. The first opening took 467 ms. |
| 1.0.36.0 | Performance with a connected Series controller | Fast Boot averaged 119.48 FPS during a 50 s discovery sample. Three menu Guide cycles caused one 445 ms hitch. After the last return, 30 s at 58.82 FPS with no intervals of 250 ms or longer, device resets or submission warnings. |

XBOX-RENDER-11 checks the entire sampled phase and reports first-open
hitches as failures. Run it again with `--after-guide` to isolate sustained
recovery. The Portal screenshot endpoint returned 0x887A0005 during the
1.0.34.0 song. Two additional frame gaps accompanied capture retries.
The game kept submitting and presenting, with no device loss in its log.

A subsequent controller connection during the same song spent 626 ms
encoding the four Series pad mip chains on the graphics thread. A cold
launch with the controller present took 559 ms for the same operation.
Importer 1.0.36.0 prepares the Series layout on the existing font worker
and retains the encoded textures across layout switches. Selection with
the controller already present took less than 1 ms. XBOX-RENDER-12 also
covers the physical reconnect path and Controls artwork.

## Graphics preparation on 2027-01-02

Xbox Series S, Dev Mode Game, OS 10.0.26100.9691, D3D12 RTV, Ultimate
importer, fast boot, 1440p internal and the same installed DLC library.
The installed console reported a 5120 MiB app limit. The graphics-only
interval starts at the native content-ready boundary. The last column
starts at the first module log and ends at the usable-menu log. It excludes
package activation before logging.

| Process launch | Required | Generation (s) | Graphics-only wait (s) | First log to menu (s) |
| --- | ---: | ---: | ---: | ---: |
| 1.0.44.0 portable control, mount start | 437 | 44.733 | 42.510 | 59.922 |
| 1.0.45.0 six creation workers, mount fallback | 437 | 41.063 | 39.332 | 56.633 |
| 1.0.48.0 boot start, duplicate repair | 438 | 45.456 | 30.865 | 49.566 |
| 1.0.48.0 warm restart | 438 | 42.963 | 27.689 | 46.657 |
| 1.0.48.0 cold graphics cache | 437 | 45.015 | 30.082 | 49.095 |
| 1.0.48.0 restored warm restart | 438 | 43.993 | 30.177 | 48.016 |

Cold means the shader file, four portable recipe stores and ledger were
absent. The DLC caches remained warm. Restoring and verifying the original
graphics files preceded the last restart. The RTV file stayed at 31,548
bytes on the warm runs.

The generation clock can now include D3D12 startup before the first
creation worker runs. The benefit comes primarily from overlapping work.
The driver still builds live pipeline objects on each process launch.
The five-second graphics-only target remains open. This small sample
measures startup on this console, with no inference about frame pacing,
Series X, Retail or other platforms.

The portable control followed a failed persistence experiment. The driver
advertised library support (flags 0x63 and ID3D12Device1), but creating a
pipeline library returned 0x887A0005 and the device removal reason was
0x887A0020. There is no library call in the delivered importer. Native
blob extraction also remains off on Xbox.

Seeding starts after the title mounts its validated files. The host frame
loop submits preparation after renderer attachment. The guest takes over
that generation on its first connect attempt, or uses the existing mount
path if seeding ran late. Discovery's temporary VSync change affects only
presentation. Other graphics values and the content epoch still invalidate
the generation. The native content gate and full success check remain in
place. A synchronous draw can request a future entry directly or wait for
its exact state in the bounded worker queue.

In 1.0.47.0, early draws appended descriptions already present on disk.
Two restarts reported 451 then 463 required entries for 438 unique recipes.
The on-disk RTV file grew to 34,212 bytes (475 entries). The final importer
compacted this to 31,548 bytes (438 entries), preserving learned descriptions.
The title's shared recipe validator now checks physical and unique counts.
Xbox D3D12 suppresses repeated writes during preparation and after Skip.

### Acceptance

- XBOX-PREP-01 and XBOX-PREP-02 use
  `python scripts/acceptance/check_xbox_graphics_overlap.py GAME_LOG --require-boot`.
  The stricter mode checks generation adoption, the active D3D12 path and
  agreement between unique recipes, required entries and successes.
  Use `--max-wait-ms 5000` separately for the latency target.
- A temporary diagnostic input build (1.0.46.0) reached Play Current Song,
  selected no power-ups, started a DLC track and paused and resumed.
  `--require-boot --require-song` passed. First requests were ready for
  14 menu, 11 song-loading, 108 active-song and one pause pipeline through
  the logged sample. This does not establish full song or library coverage.
- A separate `--skip` run on that build reached the menu after B. The
  renderer accounted for 194 successes and 244 cancellations, with no
  unresolved work or certified readiness. The temporary diagnostic input
  path was removed before packaging 1.0.47.0 and 1.0.48.0.
- Delayed manual A, a real settings change mid-preparation, failure and
  retry, and a full song to Results remain unverified on this build.
