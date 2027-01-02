# End-to-end testing

**Status (2026-12-13)** — Planning. The repository review rule is documented. The
shared runner, coverage inventory, and platform adapters still need implementation
and qualification.

## Requirements

- Drive the real game automatically from launch through the title, menus, gameplay,
  Results, return to menu, and clean exit. Complete a named song on every supported
  native architecture and renderer. For platforms with multiple supported input
  types, complete the primary route with the platform's default input and prove
  navigation and gameplay with every other supported input path.
- Exercise every player-facing setting through its actual UI. Verify availability,
  changes, effective behavior, and persistence for each applicable target and game
  variant. Cover setup, content, save, and recovery paths that can prevent play.
- Keep a shared baseline and explicit platform cases. A passing desktop leg or
  emulator result covers only the configuration named in its receipt.
- Keep live execution opt-in. Review E2E coverage for every feature and bugfix, as
  required by the [repository instructions](../../../AGENTS.md).

## Starting point

- Windows already has song, settings/controls, save, persistence, recovery, DLC,
  Ultimate, and store routes in [the acceptance scripts](../../../scripts/acceptance).
  Some fixtures, waits, and assertions depend on a particular build layout or
  diagnostic format. Use the [historical Windows matrix](../../../post-smoke-ui-matrix.md)
  to identify the useful routes and their known limits, then qualify them against
  the current binaries. Use the [runtime UI acceptance backlog](../cancelled/2026-10-31-runtime-ui-acceptance-plan.md)
  to seed cases for the unresolved settings and controls checks.
- The [Windows settings coverage inventory](../../../scripts/acceptance/live_achievements_coverage.json)
  defines `GAME-01` through `GAME-08` for changing Gameplay settings and consuming the
  saved values through the next song or pause retry in the same process.
- The same inventory defines `DISPLAY-01` through `DISPLAY-06` for renderer receipts,
  the Native 2x restart boundary, display proportions, and independent desktop orientations.
- The [song versions coverage inventory](../../../scripts/acceptance/song_versions_coverage.json)
  defines `LIBRARY-VERSIONS-01` through `LIBRARY-VERSIONS-04` for the grouped
  library, both version picker actions, the setting, and search. The Windows route
  can run against two staged versions on an inactive desktop.
- The [Windows diagnostics](../../engine/diagnostics.md) provide UI observation,
  screenshots, and guest trace events. The [shader route](../../../scripts/shaders/shader_run_route.ps1)
  already pairs native navigation with song checkpoints and can inform the shared
  runner. Its diagnostic pad path exercises a different input layer from an OS
  keyboard, controller, or touchscreen.
- The [build and run guide](../../tech-guides/build-and-run.md) lists the native
  targets. The [iOS guide](../../../installer/ios/README.md),
  [Android guide](../../../installer/android/README.md), and
  [Xbox guide](../../../installer/xbox/README.md) describe their setup and device
  routes. Those routes and the Windows scripts provide starting points for the
  cross-platform harness.

### Startup and setup choice coverage

| Case | Scenario | Applicable targets | Automation and qualification |
| --- | --- | --- | --- |
| STARTUP-01 | Open Help & Options → Game → Startup → Game Version and return to the root. | All platforms, Retail and Ultimate | `acceptance_controls.ps1` (Windows Retail keyboard/mouse); Ultimate and other platform adapters pending. |
| STARTUP-02 | Repeat the Startup route from a paused song. | All platforms, Retail and Ultimate | `acceptance_controls_in_song.ps1` (Windows Retail keyboard/mouse); Ultimate and other platform adapters pending. |
| WIN-DEV-DLC-01 | Launch from the development helper in borderless mode with an explicit DLC directory containing spaces. Verify the argument reaches the game intact and open a song from that directory. | Windows development launcher, Retail and Ultimate | `tests/dev_windows_tests.ps1` verifies launcher argument translation. In-game verification uses the Windows DLC library route. |
| XBOX-STARTUP-01 | Cold-launch from Dev Home. Check that the shell logo leads into regular startup without the extended artwork. For a fresh importer, verify that setup remains reachable with a controller. | Xbox Dev Mode, importer and private bundle, 1080p and 4K | `check_xbox_startup_artwork.py APPX --log GAME_LOG` checks the package and the native title receipt. Shell appearance and importer navigation require a console capture. |
| XBOX-DLC-01 | Start with an uncached, known-good STFS fixture. Return to Dev Home, fully quit, and start again with the same files and profile. Verify that the warm catalog skips package reads and the menu shows the same songs. Repeat with an external folder, then add, replace, or remove a package and verify discovery reflects the change. | Xbox Dev Mode, configured internal and external DLC, Retail and Ultimate | `check_xbox_warm_dlc.py COLD_LOG WARM_LOG` checks catalog reuse and usable-menu receipts for the unchanged fixture. Add `--menu-music` with DLC menu music enabled after the cold catalog has finished saving. Change cases and presentation require console input and capture. |
| XBOX-DLC-03 | Use a two-pass STFS fixture with over 2,000 packages. Start with empty identity and song catalogs, relaunch unchanged, then compare the default scanner. Check both handles to end of enumeration, catalog counts, menu availability and playback. Inspect failed mappings and validation errors separately. | Xbox Dev Mode, Retail and Ultimate, internal and picked external storage | Run `check_xbox_warm_dlc.py COLD_LOG WARM_LOG --require-parallel-reads --check-aggregate --expected-retries N`. Verify rejected packages against the fixture. Keep saved games, menu music and guest songcache unchanged. |
| XBOX-DLC-02 | Pair cold starts before and after the catalog reader change with the same large regular-file STFS fixture and settings. Compare time to menu, the wait after native mounting, and the catalog's indexed and rejected counts. Relaunch the updated build with the saved catalog and confirm reuse and the same songs. Include a profile with hidden songs and Group Song Versions enabled. | Xbox Dev Mode, internal and external storage, Retail and Ultimate | Run `check_xbox_warm_dlc.py COLD_LOG WARM_LOG --require-parallel-reads` on the updated logs. The checker verifies the reader bound, cold save, and warm reuse. Use `--expected-retries` when the fixture has known rejections. Physical console comparison and first-view captures are pending. |
| DLC-CACHE-01 | Start with an uncached, known-good regular-file STFS fixture and fully relaunch with the same profile and files. Verify the same songs and zero package rereads. Replace a package while keeping its size and modification time, use Refresh Songs, and verify that Your Songs contains the replacement and still does after relaunch. Repeat with a damaged catalog. | Windows D3D12 and Vulkan, Linux, macOS, Android, and iOS where the DLC path supplies regular-file metadata. Include Retail and Ultimate. | The [catalog reuse checker](../../../scripts/acceptance/check_xbox_warm_dlc.py) verifies cold and warm catalog receipts. The opt-in [song recovery checker](../../../scripts/acceptance/check_dlc_song_recovery.py) checks `same-stamp-refresh` logs for a warm start, a guest metadata reread during refresh, and return to song selection. Verify the visible replacement with a guest capture. |
| DLC-CACHE-02 | Pair startup logs from the same large STFS library and profile that includes a known set of rejected packages. Verify the cold catalog saves its accepted entries and the warm relaunch reuses those entries while retrying the rejections. Record catalog wait after native mounting. | Windows D3D12 and Vulkan, Xbox Dev Mode | `acceptance_dlc.ps1 -ColdCatalogLog COLD_LOG -WarmCatalogLog WARM_LOG -ExpectedCatalogRetries N` checks the expected count from the pinned fixture. Add `-RequireMenuMusicReuse -ExpectedMusicRetries N` for the independent menu-music result. Pass only the cold log to verify the initial save while the warm capture is pending. |
| DLC-CACHE-03 | Open Refresh Songs while an incremental store-install scan is in flight. Change an existing regular package while preserving size and modification time. Confirm that the deep refresh completes before native enumeration, the changed song is visible, and the pending install is acknowledged after discovery. Repeat with an incremental scan waiting for publication. | Windows D3D12 and Vulkan, Xbox Dev Mode, Linux, macOS, Android and iOS | `refresh_state` and `refresh_discovery` cover the queued deep scan and the incremental store intent. A controlled live install and same-stamp replacement are required for route qualification. |
| DLC-SHARED-01 | With DLC menu music on and both catalogs cold, start discovery with a large STFS library. Confirm the background music pass reuses completed store inspections. Exercise stream-only and chart-rejected packages separately and verify eligible music still plays through the demand route. | Windows D3D12 and Vulkan, Xbox Dev Mode with internal and external storage, then other platforms with verified regular-file metadata. | Set `RBBLITZ_DLC_TIMING=1` and use [the catalog checker](../../../scripts/acceptance/check_xbox_warm_dlc.py) with `--menu-music --require-shared-music` on a paired known-good fixture. Verify eligibility edge cases, early playback, and the refresh race with separate fixture runs. |
| DLC-PROGRESS-01 | Capture cold and warm starts, an empty library, Refresh Songs, and the native discovery pass after a store install. Include a large library with native mounting, Back followed by a second attempt, and a graphics preparation failure with Retry or Ignore. Check each stage label, the single nondecreasing fill, and the first usable destination. | Xbox Dev Mode, Windows D3D12 and Vulkan, Linux, macOS, Android, and iOS. Include Retail and Ultimate where installed and portrait where supported. | [Discovery progress log checker](../../../scripts/acceptance/check_dlc_progress.py) verifies attempt order, hold or increase while pending, and the usable-menu boundary. Use `--require-mount` for the large-library run and `--expect menu abandoned menu` for a completed startup followed by Back during refresh and a successful retry. The [PowerShell acceptance route](../../../scripts/acceptance/acceptance_dlc.ps1) accepts an existing log via `-ProgressLog`. Guest recordings are required for presentation. |
| DLC-MUSIC-01 | Cold-launch with Library background music and a large fixture containing visible and hidden DLC. Keep the hidden-song profile and clear the isolated DLC catalogs. Verify a visible DLC track advances while mounting is still in progress, Next reaches another eligible track, and hidden tracks stay out of the rotation. Verify the installed fixture is available in Your Songs after loading. | Windows D3D12 and Vulkan, Xbox Dev Mode, Linux, macOS, Android, and iOS. Include Retail and Ultimate where installed. | [Discovery progress log checker](../../../scripts/acceptance/check_dlc_progress.py) with `--require-mount --require-early-dlc-music` checks that playback advances before guest mounting and the music catalog finish. `menu_music_cold_hidden_songs` checks hidden and unverified candidates, including a previously cached visible song. Navigation and Your Songs require a live session. |
| DLC-DISCOVERY-01 | Start from a cold catalog with a large library. Verify that native enumeration can start while the catalog is pending. Check the first library view with a hidden song and Group Song Versions enabled and disabled. Repeat with Refresh Songs and with pending install or delete receipts. | Xbox Dev Mode, Windows D3D12 and Vulkan, Linux, macOS, Android, and iOS. Include Retail and Ultimate where installed. | `check_dlc_progress.py GAME_LOG --require-catalog-overlap` checks a completed ordinary attempt with a pending catalog at enumeration start. `refresh_discovery` exercises the native poll, menu boundary, and receipt ordering. Verify first library contents, selection, and receipt presentation live. |
| XBOX-PREP-01 | Fully quit after a successful preparation and relaunch with the same graphics settings and DLC. With a large library, verify portable pipeline creation overlaps native song loading. Check that the menu opens after both are ready. Repeat with a short native load to measure how much pipeline work remains visible. | Xbox Dev Mode Game mode, Series X and Series S, Retail and Ultimate | `check_xbox_graphics_overlap.py GAME_LOG` checks matching generation start and release and reports the time after native readiness. Presentation, input, and full cold/warm timings require console qualification. |
| XBOX-PREP-02 | Fully quit and relaunch. Check that boot preparation survives the discovery VSync change. Enter a song immediately, pause and resume. Repeat with delayed A and with Skip. Verify no missing startup draws or early release. | Xbox Series S and X importer, Retail and Ultimate | Run `check_xbox_graphics_overlap.py GAME_LOG --require-boot --require-song` on the normal path. Track the five-second target separately with `--max-wait-ms 5000`. Use `--skip` on a separate mid-creation Skip run. After a normal relaunch, compare unique recipe count, required count and file size across two boots. A draw before enqueue must not append the same recipe again. |
| SETUP-01 | Choose Ultimate in setup, boot Ultimate on the first launch, switch to Retail in Game Version, and retain that choice on a subsequent update. Repeat with Retail setup. | Windows x86-64 and ARM64 | Installer helper tests cover the persisted game version and legacy install manifest. Packaged wizard and live launch/update coverage require a qualified installer and game fixture. |

## Test design

### D1. Drive player-facing routes

Define shared scenarios as ordered inputs and observable checkpoints. Give each
platform adapter responsibility for deployment or launch, native input, app and
device lifecycle controls, screen capture, logs, and teardown. Reuse existing
Windows drivers where they meet the same contract. Select the running window,
app, or device explicitly before sending input.

Wait for state changes with bounded deadlines. Use screen recognition or available
accessibility labels, plus read-only signals such as named song state, input source,
guest song clock, and effective settings. Corroborate internal state with the
visible screen or user-facing output at important transitions. Use timed input
relative to the song clock for fixed note or power-up actions. Direct guest calls,
prewritten settings, and diagnostic pad injection may assist fixture setup or
diagnostics. Credit input coverage only when the action traverses the corresponding
production input path.

### D2. Track coverage by behavior and configuration

Add a versioned inventory alongside the acceptance scripts with stable case IDs,
expected behavior, fixtures, required capabilities, platform/backend/variant
applicability, and the input path each case proves. Generate a coverage report
from that inventory and run receipts. Expand the platform release matrix from
supported presets and package routes. Run the full settings inventory across
each applicable capability profile, with explicit cases for backend-, device-,
or variant-specific choices. Require a named reason for hardware-dependent
exclusions and track missing rigs or adapters as blocked coverage.

| Shared journey | Required proof |
| --- | --- |
| Launch and onboarding | Fresh and warm launch reach the expected title/menu. Each supported installer/importer route handles a valid import, cancellation, invalid input and retry, and relaunch with the installed content. Exercise existing-install upgrades with retained saves and settings. |
| Full song | Navigate to a pinned local song by identity, start it through the regular flow, verify audio output and advancing gameplay, perform timed actions with observable lane or score changes, pause and resume, reach Results for that song, return to the menu, and exit cleanly. Use a real audio output observation or platform loopback where available and record its scope. |
| Input | For every supported source, enter the title/menu, move and confirm selection, go back, navigate a modal where supported, and exercise gameplay actions. Cover source switching and prompts, remapping, reset, calibration, hold/release, and disconnect/reconnect where applicable. |
| Content | Search and sort the song list, import local DLC, refresh, and play a known added song. Exercise Retail and installed Ultimate, including an Ultimate song/payload lookup. Cover supported store browse/search, download-to-library, failure/retry, and offline behavior against controlled fixtures. |
| Save and recovery | Verify Results and local score/save after relaunch, settings and bindings across restart, launcher recovery/reset, and supported load-failure recovery back to a usable menu. |
| Settings and display | Run the settings inventory below. Include changes that affect gameplay, rendering, sound, input, or content visibility, and verify the relevant effect in the owning screen or subsystem. |

Mobile Results layout coverage is pending the device adapter and a pinned
song fixture for each title length. On iOS and Android with dynamic aspect
ratio, finish songs whose portrait title and artist wrap to three lines and
to more than three lines. Compare frames over the scroll interval to verify
that three lines stay fully visible and stationary and that longer text
scrolls. Rotate on Results and verify the native footer in landscape with
touch and a controller. Exercise Continue and Save Screenshot where offered.

| Case | Route and expected evidence | Targets and status |
| --- | --- | --- |
| PORTRAIT-FINALE-01 | Finish the same five-lane song twice with Score Goals on and Song Progress Bar off. Activate Blitz for the final notes on one run. Capture the settled finish view before Results, then retry and check the return to gameplay framing. Repeat with Song Progress Bar on in Ultimate and check the row alignment. | [Portrait finale coverage](../../../scripts/acceptance/portrait_finale_coverage.json) includes a capture checker for tall phones. Live input and capture adapters are pending. |
| FINALE-BACKGROUND-01 | Capture consecutive frames through the score animation before Results, including an adaptive tier change near the finale. Check that the venue stays behind the HUD and that a texture allocation retry can recover without publishing an incomplete frame. Repeat with a fixed tier and in both iOS orientations. | Xbox D3D12, iOS MoltenVK, and Windows D3D12 and Vulkan. The [finale coverage record](../../../scripts/acceptance/portrait_finale_coverage.json) includes the frame-sequence checker. |
| CALIBRATION-PROMPT-01 | Start the audio and video calibration timers, capture the center button cue through its pressed fade, and retry each step. | [Calibration prompt coverage](../../../scripts/acceptance/calibration_coverage.json) includes an Xbox Series A capture checker and native record checks. Post-fix live captures are pending. |
| XBOX-RENDER-02 | Play consecutive songs in Quality and Performance with a warmed library. For a promotion deferred by app headroom, check that unused resolve or attachment memory is reclaimed and the next admitted tier publishes within the 75% budget. Check steady gameplay and visuals through the resize, pause, and Results. Exercise 2160p on Series X when cadence and headroom permit. | Xbox Dev Mode, Series X and Series S. Run `check_d3d12_resize.py GAME_LOG --xbox-reclaim-context gameplay`. Run again with `interface` for the corresponding menu route. Physical console runs and synchronized captures are pending. |
| XBOX-RENDER-03 | Switch to Quality in a large warmed library. On Series X compare with the historical 1980p to 2070p trial that exceeded the merged scaled-resolve quota in importer 1.0.17.0. Verify a smaller resolve allocation succeeds and the menu keeps presenting. Pair the log with a capture to check for visual corruption, then qualify song entry, Results, and a second song. | Xbox Dev Mode, Series X and Series S. [Adaptive video coverage](../../../scripts/acceptance/adaptive_video_coverage.json) has the focused log checker. Physical console runs and synchronized captures are pending. |
| XBOX-RENDER-06 | Warm the library in Performance with native AA and play two songs through Results in one process. On Series X, compare with the historical in-song 1440p to 1530p promotion that followed MSAA allocation failures in importer 1.0.20.0. On Series S, use an admitted in-song tier within its model ceiling. Match the complete published frame to that tier and inspect consecutive HDMI frames around the transition. | Xbox Dev Mode, Series X and Series S. Run [the song-entry checker](../../../scripts/acceptance/check_xbox_song_entry.py) with `--menu-height` and `--gameplay-height` for the expected tiers. Physical runs and HDMI captures are pending. |
| XBOX-RENDER-07 | Play two songs through stable Results with native AA and Xbox Series controller glyphs. Check both in-song resize directions, the transition into Results, and a live resize in the song library after Results. Verify native attachment reuse from preflight, adjacent menu downshifts, uninterrupted HDMI frames, and sustained 2160p menu publication with sampled headroom on Series X when admitted. | Xbox Dev Mode, Series X and Series S. [Adaptive video coverage](../../../scripts/acceptance/adaptive_video_coverage.json) lists the Results, resize, and sustained-tier log checks. Pair the logs with HDMI capture. |
| XBOX-RENDER-08 | Under constrained headroom, retry the same rejected candidate during a song or in the library. Check that each rejection creates no output images or attachments and shares the first reclaim request. Let an admitted resize commit and compare guest and HDMI cadence. | Xbox Dev Mode, Series X and Series S. Run `check_d3d12_resize.py GAME.1.LOG GAME.LOG --xbox-preflight-reclaim`. Importer 1.0.25.0 passed the zero-allocation portion. Live reclaim reuse, cadence, and publication after retry remain pending. |
| XBOX-RENDER-09 | Warm the library at an interface tier above the gameplay profile, then start the first song. Check reclamation during loading, the published gameplay extent, and first-second frame intervals. Compare loading and frame times against the same song and profiles on the baseline. | Xbox Dev Mode, Series X and Series S. Run `check_d3d12_resize.py GAME.1.LOG GAME.LOG --xbox-song-entry --frame-timing GUEST_CSV --max-frame-ms FRAME_BUDGET_MS` and pair with HDMI capture. The baseline peaked at 335 ms on Series X. The updated console route is pending. |
| XBOX-RENDER-10 | Hold title and menu for at least 30 seconds each, repeat with Fast Boot, then play through Results. Verify discovery V-Sync changes reuse the buffers. | Series S uses three buffers at 1080p and two above 1080p. Series X uses three. Run `check_xbox_frame_pacing.py GAME.LOG` with the appropriate phase. |
| XBOX-MODE-01 | Verify the [model choices](../../../installer/xbox/README.md#video-presets), label, caption and active height in Video from the menu and Pause. Cycle distinct heights, relaunch with a manual choice and restore 720p through the importer. | All Xbox models, including 1080p and UHD signals. Use the [video inventory](../../../scripts/acceptance/adaptive_video_coverage.json) and fixed-height pacing checks. |
| XBOX-RENDER-11 | Open and close the Guide three times in a warm menu. Remain focused for 50 seconds. Repeat during gameplay and at 1440p. Verify the selected resolution holds and check for black frames on HDMI. | Series S and X Dev Mode. Run `check_xbox_frame_pacing.py GAME.LOG --phase menu --fixed-height 1080 --guide-cycles 3`. Also use `--after-guide` to measure sustained recovery separately from first-open hitches. Adjust height and phase for each leg. |
| XBOX-RENDER-12 | Connect a Series pad at launch and while playing, then change layouts and return to Series. Inspect Controls artwork and verify that installing the cached mip chains fits within one 60 Hz frame. | Series S and X Dev Mode. Add `--series-pad` to the menu and gameplay pacing checks. |
| D3D12-ADAPTIVE-01 | Enter a pinned song from an adaptive library, allow an in-song tier change, pause, resume, and return from Results. Check the staged commit, the first complete resized image, and guest and display cadence around the transition. | Windows AMD64 and ARM64, Xbox Series S and Series X. The [adaptive video coverage](../../../scripts/acceptance/adaptive_video_coverage.json) lists the opt-in log and frame-timing checks. |
| STFS-PLAYBACK-01 | Play two locally mounted STFS songs through Results, including a restart or seek. Compare cold and warm runs with tracing and frame timing, then repeat at a fixed tier to isolate storage from resize work. Check read-ahead hits, audio continuity, and frame cadence. | Xbox Dev Mode Series X and Series S and Windows AMD64 and ARM64 with both renderers. Use [the STFS I/O checker](../../../scripts/acceptance/check_stfs_gameplay_io.py) with the rotated logs in chronological order. Qualification on the updated binaries is pending. |
| DLC-REPLACE-01 | Warm the guest song cache with a flat STFS package. Replace that package under the same filename with an updated chart path and relaunch. Select the replacement and play through Results. Repeat after applying Refresh Songs in a warm session. | All targets that mount flat STFS, Retail and Ultimate. Use `check_dlc_song_recovery.py GAME_LOG replacement` for the Emptiness Machine regression and confirm the selected song in the capture. |
| DLC-ERROR-01 | Select a disposable DLC fixture with a missing chart. Capture the error screen and confirm that the underlying menu and its button hints do not bleed through. Press Continue and open the song list again. | All targets, Retail and Ultimate. Include Fast startup in Ultimate, full startup in Retail, and portrait on mobile. Use `check_dlc_song_recovery.py GAME_LOG missing-chart` and attach the guest error and returned-menu captures. |
| DLC-LEGACY-01 | Discover a local copy of the original Re: Your Brains STFS release with its song-version `fake` field. Search for `Your Brains`, select the song, and enter gameplay. | All targets that mount STFS, Retail and Ultimate. The `song_content_safety` probe accepts an STFS path and checks mount admission before the live route. |
| DLC-DTA-01 | Upgrade an STFS library with previously rejected legacy and custom song metadata, then relaunch unchanged. Confirm both passes, full catalog reuse, a recovered song in the library and gameplay. Run negative fixtures separately to verify unsupported scripts still fail. | All targets, Retail and Ultimate. Use [the coverage entry](../../../scripts/acceptance/rb4_addons_coverage.json) and `check_xbox_warm_dlc.py UPGRADE_LOG WARM_LOG --check-aggregate --recover-dta N`. Repeat with the indexed scanner. |
| DLC-YARG-01 | Opt into indexed discovery. Verify cold and warm song counts, source-backed menu playback, index reuse and gameplay. Repeat DLC-MUSIC-01 and Refresh Songs with mixed inputs, then disable the option and verify existing songs and scores. | All targets, Retail and Ultimate. The [RB4 runner](../../../scripts/acceptance/rb4_addons_coverage.json) covers Windows cold and warm launches with --yarg-scan. Other platforms, mixed sources and rollback require separate live checks. |
| DLC-RB4-01 | Discover an extracted PS4 addcont tree, verify all ten songs in the native library, and select a song into advancing gameplay. | All targets, Retail and Ultimate. The [RB4 add-on runner and coverage](../../../scripts/acceptance/rb4_addons_coverage.json) use copied fixtures, diagnostic pad and guest captures on an inactive Windows desktop. Other live adapters remain pending. |
| DLC-RB4-03 | Cold-launch with only extracted PS4 add-ons. Capture the advancing song scan count, verify an imported DLC stream advances in the menu, and check that loose add-on assets never reach the Xbox package music worker. | All targets, Retail and Ultimate. Use `acceptance_rb4_addons.py --startup` on Windows. For the `DLC-MUSIC-01` format matrix, repeat cold startup and Next with Xbox packages and extracted Xbox DLC, PS3 PKGs and folders, Clone Hero folders and chart archives, and a mixed library. Repeat after Refresh Songs with a newly added imported song. [RB4 add-on coverage](../../../scripts/acceptance/rb4_addons_coverage.json). |
| DLC-RB4-02 | Repeat discovery warm and through Refresh Songs; edit, add and remove disposable metadata/chart/audio-sidecar fixtures and retain song identities and scores. | All targets, Retail and Ultimate. The host import probe covers cold/warm/deep-refresh preparation; native live refresh, Results and score preservation remain pending. |
| IOS-CACHE-01 | Check fresh install and upgrade through the first menu. With the app closed, clear the test container's Library/Caches and relaunch with the same settings. Verify reuse and record both preparation times. | Physical ARM64 iPhone and iPad through MoltenVK. The [coverage entry](../../../scripts/acceptance/ios_graphics_cache_coverage.json) includes the two-session log checker. Device navigation and sandbox inspection are pending. |
| IOS-DISPLAY-01 | On a warmed game in an adaptive graphics mode, interrupt the app with a call or switch to another app. Resume, rotate through portrait and both landscape directions, then pause and resume the same song. The log must show matching guest/drawable ratios followed by presentation for both orientations. Inspect the rotating frames and check the active touch or controller targets when the new layout appears. | Physical ARM64 iPhone and iPad through MoltenVK. Use `swift scripts/acceptance/check_ios_rotation.swift GAME_LOG RECORDING --after-interruption` to validate captured evidence. Device input and capture automation are pending. |
| IOS-DISPLAY-02 | Rotate between portrait and both landscape directions during continuous use, with time for each result to settle. Capture at the device recording rate and check every encoded frame for solid magenta bands. Repeat in menus and in Pause with an adaptive mode and a user-selected fixed mode. | Physical ARM64 iPhone and iPad through MoltenVK. Use the same checker without `--after-interruption`. Keep each menu or Pause fixture in a separate log and recording. The checker is opt-in and consumes captures from a signed build. |
| IOS-DISPLAY-03 | In Quality and Performance, rotate from warmed landscape to portrait and back on the same route. Repeat in menus, gameplay and Pause at native and subnative render scales. Check that the overlay display height follows the drawable and the first matching presented render height keeps the previous render scale, within guest pixel rounding. At native scale on a 2622×1206 iPhone, both values become 2622p in portrait. Verify layout and hit regions with touch and a controller. | Physical ARM64 iPhone and iPad through MoltenVK. Use `swift scripts/acceptance/check_ios_rotation.swift GAME_LOG RECORDING --preserve-scale` on the log and recording from each run. Device input and capture automation are pending. |
| IOS-DISPLAY-04 | Cold launch directly in portrait in Quality and Performance. Keep the device upright through the first usable menu. The first presented portrait target must use the admitted startup density. At native density on a 2622×1206 iPhone, both overlay heights read 2622p before adaptive sampling changes the render height. Check the title and first menu for clipping, then enter a song and verify that adaptive scaling continues. | Physical ARM64 iPhone and iPad through MoltenVK. Use `swift scripts/acceptance/check_ios_rotation.swift GAME_LOG RECORDING --portrait-startup` with logs and video beginning at launch. Device input and capture automation are pending. |

DISPLAY-06 resizes a windowed desktop fixture from portrait to landscape,
asserting that the guest target follows the drawable and recording both views.
The former manual gameplay orientation case is retired. Qualify the automatic
route in menus, Pause and a pinned song on Windows D3D12/Vulkan, Linux and macOS.
Use explicit portrait window dimensions at launch to cover initial layout.

The [adaptive video cases](../../../scripts/acceptance/adaptive_video_coverage.json)
track fresh Performance defaults, upgrades from automatic Quality, preserved
manual choices, Xbox startup stalls and visual integrity during resolution
changes. IOS-ADAPTIVE-01 checks the return from fixed 720p to Quality and
Performance in menus and gameplay. DESKTOP-ADAPTIVE-01 covers the Auto ceilings, desktop mode selection
and the 720p-only route. OVERLAY-01 covers the shared Display route and three
telemetry lines. The Windows opt-in settings runner has mode, floor and
overlay cases. Full cadence and visual verification requires a pinned game
fixture and device input/capture adapters on the remaining targets.

WINDOWS-MENU-IO-01 compares matched fixed-resolution song-selection captures
with and without archive read-ahead. Use the guest and display frame tails
alongside the blocking archive, preview and artwork read counts. The
[Windows song-selection plan](../finished/2026-12-28-windows-song-selection-performance-plan.md)
includes the manual route and evidence commands.

The [Android performance cases](../../../scripts/acceptance/android_performance_coverage.json)
cover matched single-queue and separate-presentation-queue gameplay, cold and warm
preparation, surface recreation, a sustained physical-device run and capability fallbacks.
Shader qualification covers signed, mixed and invalid texture-binding fallback,
pending optional variant compilation, divergent split shared-memory loads and
the generic descriptor-switch path, and audited native multimesh instancing with
full CPU snapshot validation, index bounds, matrix selection, primitive order and
software-instancing fallback, plus raw packed hardware vertex input with exact
endian/format decoding, shared-memory read dependencies and backing/pipeline fallback.
Cold and repeated same-build sessions cover optional pipeline preparation, ready
packed selection before native shader-fetch creation, required-work completion
with optional jobs pending, and late compilation without changing draw admission.
Compare audio queue starvation and effective Android worker priorities throughout
cold and warm preparation and song entry. The audited mixed cube/2D pixel shader
retains its cube path with a distinct valid unsigned 2D slot.
Verify that recent low-queue audio observations defer new speculative work and
that the combined unsigned vertex variants preserve the ordinary and packed
shader interfaces, signed/unsupported fallback and exact gameplay appearance.
The existing ADB capture/analysis path is available, while the native Android device
adapter and live display cadence qualification remain pending.

The [Windows integrated performance cases](../../../scripts/acceptance/windows_integrated_performance_coverage.json)
cover matched D3D12 and Vulkan renderer paths, native attachment backing and upload
batching, Vulkan draw-pass attribution at fixed 1080p, separate D3D12 presentation
queues, and cold/warm frame pacing and audio continuity. Owner-driven captures
remain opt-in and track Iris Xe and the ROG Ally separately.

The [song scrollbar cases](../../../scripts/acceptance/song_rail_coverage.json)
exercise narrow groups, native star and difficulty glyphs, and the Scrollbar
Shortcuts toggle with the Windows mouse driver. Capture the preview while held
and the list after release. Repeat with touch in portrait and landscape through
the iOS and Android device adapters when available.

The mobile adapter also needs an Overdrive loading-tip case. Force
`loading_tip_03`, launch with Bandmate and then with 2X, and compare the
inline artwork with the equipped icon on the same screen. Check that the
artwork fits within its line in portrait and landscape on iOS and Android.
Repeat with physical input to verify the tip switches to the bound action.

| Case | Route and expected evidence | Targets and status |
| --- | --- | --- |
| ULT-SONG-01 | With compatible Ultimate data installed, load a named song through the power-up selector, reach gameplay and named Results, and exit cleanly. Require the live HUD script installation receipt for each run. On mobile, include Eat Sleep Wake from local DLC and verify Hide HUD in both states. | The [Windows Ultimate acceptance route](../../../scripts/acceptance/acceptance_ultimate.ps1) checks the script receipt and named Results. Pending live validation on Windows x86-64. The shared guest script also runs on the other desktop targets, Xbox Dev Mode, iOS, and Android. The iOS landscape leg with a physical Bluetooth controller and adaptive resolution needs a device adapter with native controller input and a pinned DLC fixture. |
| ULT-GOLD-01 | In Ultimate, check the progressive fill and pause-menu visibility in portrait and landscape, including rotation during the fill. After partial or earned gold, check that a retry and a different song both have normal frames at two stars. | [Ultimate gold progress coverage](../../../scripts/acceptance/ultimate_gold_coverage.json) includes capture checks for both orientations and for carryover. Live qualification needs a pinned score route and platform input and capture adapters. |

### D3. Put every setting under an executable case

The Windows INPUT-01 case drives both responses to the Manual layout prompt from the menus and pause settings. Cover selection across layout families, within the same family, and reselecting the active layout when its button order differs from the setting. On physical iOS and Android, qualify Auto detection of a Switch controller, reconnect, the Confirm and Back prompts, and a pinned song with identical controller gameplay bindings in both menu button orders. Native controller and gamepad capture support are pending device adapter qualification. [Settings coverage inventory](../../../scripts/acceptance/live_achievements_coverage.json).

Build the inventory from the runtime [settings schema](../../../src/settings/schema.cpp),
the [guest settings payload](../../../src/hooks/settings_payload.cpp), the
[settings screen routes](../../../src/ui/settings_screen.cpp), and the supported
setup/launcher settings. Include native and Ultimate provider rows, the Controls
mapping and calibration surfaces, and action rows such as Reset that may lack a
persisted descriptor. Use the [settings status](../../settings/status.md) and
[hot-apply export](../../../scripts/settings/export_hot_apply_inventory.py) to
identify the intended consumer and apply boundary, then verify it in a running title.

For each applicable setting, cover the following.

1. Navigate to it from every applicable entry point, including pause settings
   where exposed. Verify default, current value, and the expected available,
   disabled, or hidden state against the target's capabilities and game variant.
2. Change both directions for toggles and exercise every selectable enum option.
   For numeric ranges, exercise the bounds, a representative interior value,
   and stepping or wrapping rules. For structured settings, cover each editable
   control plus reset and invalid or cancelled input. Exercise each action row's
   result and cancellation where available.
3. Verify the requested value and actual effect at the declared boundary
   (immediate, menu return, next song, or restart). Check the pending and
   confirmation state, cancel/timeout rollback, and any device-dependent
   fallback. For persistent settings, reopen the page and relaunch to confirm
   the effective value and the restored baseline.
4. Add an inventory check that can run without driving the UI. Compare the
   schema and exposed routes with the coverage manifest for missing or stale
   IDs, missing choices or availability cases, and incorrect apply boundaries.
   Include a runtime check for visible rows that the static inventory missed.

### Platform matrix

Every row runs the shared baseline on the listed configurations. The native
input columns identify the paths each adapter must qualify. Verify any
capability-dependent path against the target's current feature set before
marking it required or inapplicable. Use the [input flow](../../engine/input-flow.md)
for routing and precedence.

| Target | Required configurations | Native input and platform cases |
| --- | --- | --- |
| Windows | Native x86-64 and ARM64, D3D12 and Vulkan | Keyboard-only, keyboard and mouse, and supported OS controller backends. Reuse the native window driver, qualify controller automation, and exercise focus, window/fullscreen changes, renderer restart, and packaged setup/import as shipped. Add multi-display and HDR cases on capable rigs. |
| Linux | Native x86-64 and ARM64, Vulkan | Keyboard, mouse, and gamepad. Qualify session-appropriate input and capture on supported X11/Wayland routes, then cover window/fullscreen, device discovery, audio output, and the applicable package/import route. |
| macOS | Native Apple Silicon and Intel, Vulkan via MoltenVK | Keyboard, mouse/trackpad, and gamepad. Qualify native event automation, then cover app packaging, focus/fullscreen, Retina input and presentation coordinates, display changes, and audio device changes. |
| iOS / iPadOS | Physical ARM64 iPhone and iPad, Vulkan via MoltenVK | Touch and supported external gamepads. Qualify UI automation for the Files importer, multitouch and gameplay gestures, safe areas, supported interface/gameplay orientations, background/foreground and audio interruption, and adaptive and fixed graphics modes. Use the importer IPA for launch qualification and cover the private bundled route when explicitly selected. |
| Android | Physical ARM64 Adreno and Mali, oldest supported and current OS, 4 KiB and 16 KiB pages, phone and tablet, plus x86-64 emulator, all using system Vulkan | Touch and supported external gamepads. Qualify ADB/device UI automation for document selection, Android Back, and text entry. Cover multitouch, orientation, audio focus, activity recreation and surface loss, background/resume, process death, Advanced recovery, and signed APK update with retained data. Use physical devices for hardware-specific graphics and Bluetooth controller assertions. |
| Xbox Dev Mode | Physical Xbox Series X and Series S with x64 UWP and D3D12 | Qualify controller automation through the normal device path or controlled hardware input. Use Device Portal for deployment, logs, and files. Cover App-mode guidance, Game-mode launch, importer staging and resume, reboot/relaunch and retained data, controller reconnect, console display/overscan, and fixed presets. Add a private-bundle leg when that package is in scope. |

Use separate input-path cases for supported desktop window-system or controller
backends even when their game-level routes are shared. Run touch taps, swipes,
holds, and simultaneous contacts where gameplay uses them. A full-song case
uses one primary source per matrix row and an explicit route uses each additional
source through both menus and gameplay. Require physical-device evidence for
device-specific assertions such as real controller reconnect, display changes,
and touch timing. During adapter qualification, verify which native input and
capture facilities are viable on signed iOS builds, individual Linux sessions,
and Xbox Dev Mode before selecting the final implementation.

Keep target-specific device requirements aligned with the
[Android release record](../finished/2026-11-29-android-release-plan.md) and the
[Xbox importer record](../finished/2026-12-03-xbox-first-launch-importer-plan.md).

### D4. Keep runs reproducible and isolated

Use private, fingerprinted retail content and a versioned fixture manifest for
the song ID, chart, inputs, DLC, and optional Ultimate. Store fixture assets
outside source control. Give each run isolated saves, profiles, caches, and
download roots, or a dedicated test installation on devices. Seed fixtures
before launch and exercise edits through the UI. Use deterministic service
fixtures for required store and download checks. A live-service check can be
dispatched separately.

Record build and package digests, target and hardware, OS and graphics backend,
variant, input source, fixtures, ordered checkpoints, timeouts, logs, and
screenshots. Keep evidence under a local or access-controlled run directory.
Retain the first failure even after a diagnostic retry. Report failed assertions,
infrastructure failures, blocked prerequisites, and capability exclusions
explicitly. Release qualification requires a pass on every applicable required
case, including a named Results and clean-exit receipt for every target. A crash,
hang, or forced teardown fails the corresponding lifecycle assertion.

### D5. Run on demand

Provide one cross-platform command that can list cases, validate coverage
without launching, or run a selected target, path, and case. Support a short
smoke selection and the full release matrix from the same inventory. Add a
manually dispatched workflow on controlled runners once target adapters are
qualified. Build using the normal target commands or use a verified matching
candidate artifact. Keep device-driving jobs out of default CTest, push builds,
and ordinary PR checks. Follow the repository's authorization and screenshot
requirements when running a live UI test.

## Implementation sequence

| Step | Work | Exit evidence |
| --- | --- | --- |
| 1 | Inventory the shipped target, package, capability, setting, and input routes. Map them to existing acceptance cases and identify device or adapter gaps. | Validated manifest of required scenarios and applicable configurations, with named gaps and no unowned setting categories. |
| 2 | Build the runner, fixture checks, receipts, and Windows x86-64 adapter. Port the existing full-song, controls, readback, and clean-launch/exit flows first. | Current D3D12 and Vulkan builds each reach named Results and clean exit. An intentionally wrong checkpoint fails with screenshots and logs. |
| 3 | Implement settings, input, content, and recovery scenarios and the static inventory check. Prove the shared contract on Windows, including Retail and Ultimate and a current packaged run. | Every applicable setting and input path is mapped to passing cases or an explicit blocker. The inventory check rejects a missing setting case, and the runner detects a deliberately mismatched expected effect. |
| 4 | Add native desktop, mobile, and Xbox adapters. Bring each one up with a full song and add its target-specific cases as the adapter qualifies. | Each target has its own song, settings, input, and lifecycle evidence. Physical-device cases name the device and exercised capabilities. |
| 5 | Add manual release dispatch, publish the run commands, and qualify a candidate. Record timings, repeatability, and any remaining infrastructure gaps. | The candidate report resolves every required matrix entry to a passing receipt. Routine build and CTest workflows remain unchanged. |

## Open implementation questions

- Which test rigs can provide each supported architecture, graphics capability,
  and device class, including Windows ARM64, Intel macOS, Linux ARM64, both
  Android GPU families, and the supported Xbox consoles?
- Which signed-device automation, controller rigs, and audio capture paths
  deliver repeatable assertions on iOS, Android, and Xbox?
- Which song IDs, charts, and licensed local content can seed repeatable Retail,
  DLC, and Ultimate runs? Measure case durations and timing tolerances against
  those fixtures during adapter qualification.
