# Mobile auto-orientation

**Status** — In progress, 2026-12-05. Platform geometry, render handoff and
settings migration are implemented. Open-panel reflow and release acceptance remain open.

## 1. Expected behavior

- On iOS and Android, follow the orientation the OS applies to the game window. Support upright portrait and both landscape directions, respect the system rotation lock, and rotate while a song, menu, pause panel or dialog is already open.
- Remove the Interface and Gameplay orientation selectors from mobile settings. A saved orientation from an older build must have no effect on mobile startup, rotation or graphics recovery.
- Portrait to landscape must render the newly visible scene at the new width. Landscape to portrait must use a compact primary frame with matching camera culling, viewport and scissor. Interactive UI stays inside the safe area while the scene and modal dimming cover the drawable.
- Restore the original landscape interface in landscape and the touch interface in portrait. An open screen keeps its route and selection while its visual layout and hit targets change together.
- Preserve the current song, timing, score, pause state and menu position across rotation. Keep adaptive Quality and Performance, user-selected fixed Performance+, and existing refresh and frame-rate behavior.

## 2. Baseline and evidence

| Source | Observation |
| --- | --- |
| iPhone screen recording, 2026-12-05, `ScreenRecording_12-05-2026 04-34-08_1.MP4` | Gameplay switches to the portrait composition at about 00:06. The pause interval at about 00:10–00:18 shows a narrow, clipped pause frame and a reported 330 × 720 source. Gameplay resumes in portrait. |
| Follow-up `IMG_9610.PNG`, 2026-12-05 | The 2622 × 1206 landscape screenshot shows the paused scene and venue detail across the screen. The HUD reports a 1566 × 720 render source. The captures leave transition artifacts, offscreen work and memory headroom unmeasured. |
| Current mobile window policy | Boot installs an orientation hint. The presentation dialog reissues it from the active route, with a UIKit geometry request on iOS and an SDL resizable-flag toggle on Android. Window and safe-area geometry already reach the title. [Boot](../../../src/settings/boot.cpp) · [Gameplay presentation](../../../src/ui/gameplay_presentation.cpp) · [iOS display](../../../src/platform/ios_display.mm) |
| Current Pause layout | The portrait Pause and confirmation records are built under the Interface portrait flag. Render scale has a separate route decision that can retain Gameplay quality while paused. The mixed-orientation capture is consistent with layout and renderer making different decisions. [Menu payload](../../../src/settings/menu_payload.cpp) · [Render settings](../../../src/hooks/render_settings.cpp) · [Compact target policy](../../../src/settings/portrait_render_target.h) |
| Existing resize support | iOS already stages guest target replacement, accounts for live and retiring Vulkan allocations, and tracks successful resized submissions and fence retirement. The compact portrait path already updates the main camera and horizontal culling. [Resize admission](../finished/2026-12-04-ios-adaptive-resize-admission-plan.md) · [Portrait rendering](../finished/2026-11-26-portrait-gameplay-rendering.md) |

## 3. Implementation decisions

| ID | Decision |
| --- | --- |
| D1 | The mobile window reports its OS-applied orientation, logical bounds, drawable pixel extent, safe area and surface lifetime as one versioned geometry snapshot. Use OS/window callbacks on the platform UI thread. Display or sensor notifications can prompt a refresh. Render and input consume geometry associated with the same window and surface. |
| D2 | Geometry and render quality have independent inputs. Both Interface and Gameplay consume the same mobile orientation, including Pause over a song. The existing route continues to select quality and HUD behavior. A left-to-right landscape flip or an inset-only change updates layout and input without reallocating an unchanged render extent. |
| D3 | The guest render boundary, presenter and input agree on which geometry version is visible. Keep one pending target replacement and coalesce later events to the newest valid geometry. Give rotation and adaptive scaling one sequence for allocations and retirement. |
| D4 | Reuse the guest panels, existing mobile layout records and existing overlays. Relayout open panels in place where the guest supports it. For records that require replacement, prepare the appropriate variants before use and switch through a verified guest lifecycle that preserves state. |
| D5 | Retain stable settings IDs and legacy parsing for desktop and existing files. Ignore legacy orientation values in mobile policy, including on recovery or restore. Keep explicit orientation controls for desktop and its development preview. |

## 4. Implementation sequence

### 1. Publish mobile window geometry

- On iOS, allow portrait and both landscape directions on the game controller. Replace game-route calls that force UIKit geometry with observation of committed window bounds, safe area and backing extent. Audit startup/importer window ownership so its portrait request and previous-orientation restoration cannot pin the game after handoff. Verify both cold boot and resume. [iOS runtime](../../../src/platform/ios_runtime.mm) · [Startup](../../../src/platform/ios_startup.mm) · [IPA orientation declarations](../../../installer/ios/package.py)
- On Android, verify the pinned SDL Activity's requested orientation respects OS rotation and rotation lock. Replace the title's resizable-flag toggle with a stable orientation policy. Use the current Activity configuration and SDL surface resize path. Handle surface recreation or out-of-order callbacks without restarting the guest or launching another instance. Verify the setup-to-game handoff. [Android manifest](../../../installer/android/app/src/main/AndroidManifest.xml) · [Blitz Activity](../../../installer/android/app/src/main/java/org/rbblitz/android/BlitzActivity.java)
- Use the first valid geometry at boot. Defer allocation on zero-size, background or detached surfaces, and discard callbacks from earlier surface lifetimes. Preserve the last valid geometry while the OS reports an indeterminate state. Reconcile again on foregrounding.
- **Exit gate.** Logs show the same geometry for the same live window across the platform, guest and input. Duplicate events create no new allocation. Rotating between the two landscape directions moves cutout avoidance and hit regions to the correct side.

### 2. Resize the guest frame and presenter together

- Feed the actual drawable aspect and current quality selection into the guest screen planner. Derive a compact portrait target and a native-aspect landscape target at the selected scale. Account for guest alignment separately from the visible output rectangle. At the existing guest resize boundary, update the target, resolve and tile extents, layout aspect, viewport, scissor, current camera projection and horizontal culling. Preserve effects, partial and custom-target cameras, and guest-visible EDRAM data.
- Present a new geometry version once a complete frame for that version is available. Refresh HUD and pointer projection against the same source and destination rectangles. Reject late frames and stale hit regions. During a short deferral, reuse the last complete image if available, fitted without stretching and within the memory budget. If the old landscape target continues to draw during a portrait deferral, use the existing primary-pass cutoff where valid until the compact target commits. Use the normal surface lifecycle if the drawable is temporarily unavailable.
- Run orientation through the same iOS admission and settling path as adaptive resizes. Give geometry changes priority at the next safe render boundary. Loading, calibration and Pause must be able to converge even while adaptive quality sampling is gated. Include geometry version, surface lifetime and target dimensions in resize identity and check completion against the matching successful submission. Budget for the new target and overlap with live and retiring attachments, resolves, mailbox and drawable resources. Use existing measured counters and account for unavailable counters conservatively. Release superseded or partially prepared resources after safe retirement. Retry the latest request when headroom or a fence receipt changes. Resume adaptive sampling with fresh cadence evidence after the new frame and retirement settle. Preserve adaptive iOS modes through resize failure and crash recovery.
- Verify the equivalent replacement lifetime on Android Vulkan through surface recreation. Establish memory accounting and a bounded failure path there as well. If the requested geometry cannot be admitted after retirement at the existing quality policy, surface the blocker for a decision. Any proposal to constrain performance, resolution, frame rate, dynamic resolution or another feature requires approval before implementation.
- **Exit gate.** Landscape draws new scene content into the exposed sides. Portrait's primary draw, resolve and output extents match its compact frame within alignment, with no recurring landscape side-band rendering after settlement. Repeated flips reclaim retired allocations and reach a steady memory plateau. Work on any remaining crop-only startup or interface route that stays visible after rotation belongs in this gate.

### 3. Relayout the open interface and gameplay HUD

- Start with active gameplay → Pause → Help & Options or quit confirmation → Resume. Switch the Pause frame, list, footer and background scene to the same committed geometry. Preserve the selected action and modal focus. Use the existing Pause frame reference for even borders and corners, a single viewport-wide modal backdrop, and touch targets of at least 44 × 44 logical pixels. [Dialog guidance](../../../.agents/skills/custom-dialogs/SKILL.md) · [Pause scene geometry](../../../src/ui/input_font_scene.cpp)
- Trace where guest records are built, cached and instantiated before choosing the switch point. Use the same version for authored layouts, live widget transforms and hit regions. Recompute HUD, touch lanes, pause and power-up controls, safe-area anchors, and input projection. Invalidate old hit regions and consume held touches until release when the mapping changes. Preserve controller routes, song timing and menu focus.
- Apply the same behavior to title and main menus, song library and search with the keyboard open, settings, loading and ready prompts, Results, and reachable nested dialogs and overlays. Preserve scroll, selection and text. Keep settings within six entries per page, with captions and footer readable at every Settings Labels size.
- **Exit gate.** Exercise both rotation directions on every reachable interface surface in the inventory below. The interface stays readable and usable as soon as its new layout is presented. No duplicate action fires and no modal touch reaches the background.

### 4. Remove the mobile settings and verify upgrades

- Remove both rows and any empty parent page from mobile Help & Options and any mobile graphics boot flow that exposes them. Audit generated settings records, reset and restore defaults, graphics recovery, and service code that uses orientation to choose scale or aspect. Replace those mobile dependencies with current window geometry.
- Preserve old TOML keys and provenance on read or an unrelated write so copied settings still work on desktop. Cover the legacy single key and conflicting split keys, with a fresh launch, in-place upgrade and restore on both mobile platforms. Retain desktop labels and tests where still used. [Schema](../../../src/settings/schema.cpp) · [Store and migration](../../../src/settings/store.cpp) · [Graphics boot rows](../../../src/settings/graphics_boot.cpp) · [Settings UI](../../../src/ui/settings_screen.cpp)
- If SDK changes are needed, inspect the owning patch and its corrections first. The existing scopes include Vulkan attachment retirement in 0128, iOS mailbox retirement in 0130, iOS memory receipts in 0132, and overlay paint fences in 0133. Update the owner for the same responsibility. Document platform, architecture and backend scope and replay the full active stack for SDK changes. [Patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)
- **Exit gate.** Upgraded and clean mobile installs follow the OS with no orientation page. Legacy settings and the existing rotation behavior still work on desktop, with Xbox covered as a regression check.

### 5. Run the live rotation pass on macOS

- Build the current Apple Silicon release with `cmake --build --preset mac-arm64-release` and use the desktop mobile preview with its isolated profile and mouse-as-touch controls. The current preview seeds fixed orientation values. Give the rotation test an opt-in mode that publishes real desktop window and drawable changes through the shared mobile geometry path. Preserve the regular preview workflow. Provide a repeatable way to switch between exact phone and tablet aspect ratios and to supply asymmetric safe-area test values. [Desktop preview](../../../scripts/dev/README.md)
- Start with gameplay → Pause → confirmation → Resume while switching between portrait and landscape in the same process. Check the open panel and the running scene, confirm newly visible landscape content and compact portrait draw extents, and exercise rapid reversals. Run this pilot once the shared path works, then run the entire interface inventory on the Mac release build before mobile device signoff.
- Run a normal macOS desktop session as a control for window resizing, existing orientation controls and input. The mobile preview can verify shared layout, hit testing, presentation and MoltenVK rendering. Physical devices still qualify OS rotation and lock, actual cutout and keyboard insets, touch and multitouch, surface lifecycle and device memory behavior.
- **Exit gate.** Log the geometry change, guest resize and matching presentation for both directions in the same session. Complete the screen inventory for macOS, fix and rerun any shared regression, and carry device-only routes into the physical-device pass.

## 5. Interface rotation inventory

Start with the [portrait screen inventory](../finished/2026-11-23-portrait-screen-coverage-plan.md),
which enumerates 59 retail registrations plus generated and host surfaces. Reconcile it with the
current build's retail, Ultimate and platform-specific routes before testing. Track each reachable
screen, modal, generated settings page and visible transient state individually. Use the groups below
to organize the pass.

| Flow | Screens and states to exercise |
| --- | --- |
| Startup and recovery | Startup logos, autosave warning, title and Press Start, main menu, content discovery, graphics preparation, offline prompts, full error screen and popups, content refresh, autosave and exit. Include native first-run/import and handoff where available on the target platform. |
| Library and social | My Songs tabs, sorting and shortcuts, search entry and results, song management and import/delete dialogs, Messages list and reader, Recommended, song and career leaderboards, and reachable challenge or unavailable prompts. |
| RhythmVerse | Store landing, browser, filters, search, offer details and unavailable states, download queue and controls, progress and cancellation, installed/delete states, and return navigation. |
| Song and pause | Power-up categories, choices and details, difficulty where reachable, loading and Ready, gameplay HUD and touch controls, Pause, Help & Options from Pause, restart/quit confirmations, and return to the same song or library. |
| Results | Summary, career progression, leaderboards, breakdown, unlocks, submission and failure states, shared navigation, screenshot action where available, and replay or return to library. |
| Settings and help | Every generated Help & Options page from the main menu and Pause where applicable. Include graphics, audio, sliders and wheels, mapping/bind capture, presets, calibration start through success/failure, restore/reset, Keep/Revert, restart prompts, How to Play and Credits. Check all Settings Labels sizes and a long supported locale. |
| Overlays and conditional routes | Achievements and toasts, menu music player, keyboard and captions, profile, Ultimate-specific routes, and any reachable first-use, trial or other conditional prompt. Record explicit exclusions with the build and reachability evidence. |

- For each reachable item, check both orientations on entry and switch portrait → landscape → portrait while the same surface is open. Rotate during visible transitions where possible. Check layout, clipping, safe areas, footer hints, input at the new positions, return navigation, and preservation of the applicable focus, selection, scroll, text, progress or song state. Exercise available loading, empty, offline, failure and recovery states where the layout differs.
- For modals, verify backdrop coverage and equal borders, active focus, matching visual and clickable bounds, safe-area fit, and dismissal by the supported inputs. Test the keyboard while text is present and verify confirmation and cancellation. Check held input through rotation and that the background receives no modal taps.
- Record route and state, build and platform, both directions, input method, outcome and screenshot or log links. Mark each platform entry as passed, failed, blocked or out of scope with its reason. Mac coverage closes shared-path checks. The physical iOS and Android passes repeat every reachable mobile interface route, including device-only states, touch, rotation lock and both landscape directions.

## 6. Validation and delivery

| Gate | Evidence to collect |
| --- | --- |
| Automated | Extend the nearest existing geometry, `ios_resize_settling`, `mobile_render_scale_policy`, `present_resize`, `portrait_camera`, `portrait_layout`, `hud_layout_runtime`, `native_mouse`, `touch_gestures`, `menu_payload`, `settings_graphics` and `settings_migration` coverage where it misses the new behavior. Cover rapid reversals, late or mismatched frames and fence receipts, surface loss, low headroom and cleanup on allocation failure, both landscape directions, and a Pause rotation with stale touch coordinates. |
| Render coverage | Record drawable, frontbuffer, visible rectangle, primary viewport/scissor and resolve extents per geometry version. Capture the same paused venue in portrait and landscape in both directions. Confirm newly exposed content, stable projection and readable HUD. Inspect actual drawable captures for stale frames, black strips, stretching, upside-down content, and safe-area or input mismatches. |
| Live interface regression | Run the macOS mobile-preview pass, then complete the interface inventory on physical iOS and Android devices. Keep per-route evidence for each platform and retest failures after fixes. |
| Device stress | On a lower-memory iPhone and a wider cutout phone, compare a stationary baseline and 20 round trips per graphics mode across active play and Pause. Also test iPad resize/insets, rapid reversal, launch locked in each OS-supported orientation, rotate while locked, background/foreground during a resize, and rotate during an adaptive promotion or thermal downshift. On Android, qualify ARM64 Adreno and Mali devices with an emulator smoke pass for lifecycle events. |
| Memory and cadence | Record peak and settled process memory, available headroom and tracked GPU allocations, pending and retired counts, geometry-to-first-matching-frame time, guest swap p95/longest gap, and displayed cadence. Compare settled values after each round trip against the same orientation and scale. Require bounded overlap, reclaimed retired allocations, a stable plateau after warm-up, and zero allocation-related crashes, permanent resize stalls or repeated swaps caused by duplicate events. Compare timing to the same-route stationary baseline and investigate any repeatable missed beats or sustained regression before signoff. |
| Builds and artifacts | Build both iOS ARM64 release modes and replace the established IPAs in `out/ios/packages/`. Build the Android ARM64 APK and the x86-64 emulator package as available. Run the relevant regression builds for macOS and the shared desktop paths, including `cmake --build --preset win-amd64-release`. Record the result for Windows D3D12/Vulkan, Linux Vulkan, macOS MoltenVK and Xbox when shared code changes, with untested configurations called out explicitly. |

Build the current code before offering live tests. Follow the repository's UI testing authorization
and capture rules. For authorized macOS and device tests, deliver screenshots of the changed views
in both orientations alongside the build and logs. Record the machine or device, OS, build ID and
graphics mode with each capture. Keep release acceptance open until the macOS, signed iOS and
physical Android gates pass.
[Repository testing rules](../../../AGENTS.md) · [iOS packaging](../../../installer/ios/README.md) ·
[Android packaging](../../../installer/android/README.md)

## 7. Implementation record

### 2026-12-05 — Platform geometry and startup

The title uses committed UIKit and SDL geometry on iOS. The Android Activity
reports its current surface generation, display rotation and safe insets
alongside the SDL extent. The mobile title no longer forces a new orientation
on route entry. Android's Activity follows the user's rotation policy. An
unlocked OS may also report reverse portrait. The first valid drawable selects
the initial guest geometry. Zero-sized and inactive surfaces preserve the last
valid dimensions, and a newer lifetime invalidates stale callbacks and accepts
only a newly presented frame.

Host replay covered both Android landscape directions, asymmetric inset
changes, extent mismatch, stale generations and new-surface recovery. The iOS
UIKit display probe compiled for the arm64 simulator. No simulator was booted
for execution. Cold boot, background/foreground, OS rotation lock, and the
importer-to-game window or Activity handoff still require device evidence.
[Window snapshots](../../../src/platform/mobile_window_geometry.h) ·
[iOS adapter](../../../src/platform/ios_display.mm) ·
[Android adapter](../../../src/platform/android_lifecycle.cpp)

### 2026-12-05 — Guest target and Vulkan presentation

The guest frame derives its target from the drawable and the current quality
tier. The renderer keeps Pause on the existing quality route. Geometry changes
take priority over adaptive sampling and use the existing target replacement
boundary and iOS staged preparation. A same-size rotation or safe-area event
updates layout and input without rebuilding targets. The compact portrait
camera and culling use the new target width, and Vulkan uses the tagged drawable
aspect for the visible rectangle. During preparation the previous mailbox
image remains fitted to the window. An allocation refusal or missing headroom
holds the selected quality and records the reason.

The Vulkan receipt identifies the guest geometry presented at the required
drawable extent. iOS retirement checks require the matching tagged submission
and completed fences before adaptive cadence can sample afresh. The full SDK
stack, 107 patches and the nested FFmpeg patch, replayed with no outstanding
files. Host fixtures cover compact target math, duplicate events, reordered
surface and presentation events, and an iOS resize reversal that reuses
dimensions. Android admission estimates overlap from available memory and
Vulkan's existing resource retirement path. Per-allocation Android telemetry,
settled memory, paint timing, repeated flips, and actual render extents on
both devices remain open.
[Render boundary](../../../src/hooks/render_settings.cpp) ·
[Vulkan receipts](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/1359008f0bde35b95aca0ece3caa994cb2dc6911) ·
[iOS settling](../../../src/settings/ios_resize_settling.h)

### 2026-12-05 — Live interface and input

Pause and the native confirmation and retail error frames fit their live
guest groups inside the safe area. HUD anchors use the drawable's geometry.
Mouse and touch wait for matching presented geometry, clear previous hit
regions and consume held contacts through release. Host tests cover the
Pause touch boundary, HUD placement, mouse navigation and portrait transforms.

Guest archives retain their boot-selected authored variants. Panel-specific
reflow is still needed for the title and loading routes, library and search,
stock and generated settings, Results, and nested store or conditional
surfaces. The per-screen inventory in §5 remains to be reconciled and
exercised. Modal coverage, 44 × 44 logical-pixel targets, focus, scroll and text
preservation require live acceptance.
[Panel and input path](../../../src/input/native_menu.cpp) ·
[HUD anchors](../../../src/hooks/hud_layout_runtime.cpp)

### 2026-12-05 — Settings and upgrades

The mobile Display page omits the Orientation submenu and its two rows. Old
single and split values and provenance survive an unrelated write or settings
restore. Mobile recovery excludes the old values from its request identity.
iOS adaptive recovery retains its mode and budget-calculated startup tiers.
The desktop and fixed mobile preview still use their existing orientation
preferences. Settings fixtures passed for iOS and Android release policies,
clean and upgraded settings, restore and recovery, desktop profile reuse,
and Xbox visibility and profile policy. Installed upgrade and restore
remain unverified.
[Settings service](../../../src/settings/service.cpp) ·
[Settings store](../../../src/settings/store.cpp) ·
[Graphics recovery](../../../src/settings/graphics_boot.cpp)

### 2026-12-05 — macOS rotation preview

`./dev.sh run-game --mobile-rotation` uses the macOS release and an isolated
mobile profile. F7 through F10 resize the SDL window between exact phone
and tablet aspect ratios. F6 changes the side of the simulated landscape
cutout. Thirteen developer command tests passed, covering the existing fixed
preview and the isolated rotation launch. The live pilot used an isolated
Ultimate profile in Brazilian Portuguese with the fixture's fixed 720-pixel
render tier. A separate ordinary macOS session exercised window resizing.
[Preview controls](../../../scripts/dev/README.md#desktop-launch-flags)

The mobile preview rotated the same paused song between 331 × 720 portrait
and 1565 × 720 landscape guest targets, with matching geometry, presentation
and input receipts. The camera exposed more of the venue in landscape. The
test rotated the open Quit Song confirmation, moved the simulated cutout to
the other landscape edge, and held touch through the next rotation. The
confirmation stayed open until a new tap on No. Resume returned to the same
song. Separate runs exercised Help & Options from Pause, phone and tablet
aspects, and rapid reversals.

The Pause and confirmation panels kept the portrait records selected at
startup when the window returned to landscape. Their bounds and input
followed the presented geometry, but the original landscape controls did
not return. Completing D4 requires making both guest layouts available
and changing the active layout at the geometry commit while retaining
the active screen, focus and relevant route state. The full interface
inventory remains open.

Captures and geometry receipts are in
`out/_swap/mobile-auto-orientation-live/frame-final/`. Companion evidence
for Help & Options, tablet aspects and the desktop window is in
`gameplay/`, `final/` and `desktop/` under the same parent directory.

### 2026-12-05 — Validation and delivery status

- The macOS ARM64 Release build and the focused project test executables built.
  Of 24 focused fixtures, 23 passed. Direct execution from the release
  registrations bypassed the SDK's CTest discovery error in
  `native_pipeline_cache_properties.cmake` (CMP0057). The offline-powerup
  archive fixture rejected the same retail `song_select.dtb` shape on
  unmodified HEAD. See `out/_swap/mobile-auto-orientation-mac-tests.log`
  and `out/_swap/mobile-auto-orientation-offline-powerups-baseline.log`.
- After the live confirmation fix, the seven focused macOS camera, layout,
  dialog, native mouse, touch, resize and menu-payload fixtures passed. The
  installed-record sweep with the local retail archive stopped at earlier
  record and locale assertions before reaching the confirmation draw-order
  assertion. The live capture shows the frame behind the working buttons.
- The 19 iOS packaging tests, eight Android APK audit tests, and 13 developer
  command tests passed. `git diff --check` passed. The documentation checker
  reported the same 38 errors and 50 warnings as its baseline, including
  pre-existing stale references to moved plans.
- Windows Release preset invocation found no local Windows build directory.
  Windows D3D12 and Vulkan, Linux Vulkan, Xbox, and Intel macOS remain
  unqualified. The available Apple builds used CMake 3.31.6 and Ninja 1.13.2
  in place of the frozen versions. The importer configure allowed the cached
  toolchain after the frozen-toolchain check rejected it.
- The macOS gameplay, Pause, confirmation and Resume test passed for rotation,
  input and song continuity. Live switching between the portrait touch layout
  and the original landscape layout remains open across §5. The device passes
  add OS rotation lock, both cutout sides, importer handoff, and resize stress
  in Quality, Performance, and Performance+.
- The iOS ARM64 bundled and importer builds refreshed the established unsigned
  IPAs in `out/ios/packages/`. The archive digests match their audits and the
  iPhone and iPad orientation declarations cover portrait and both landscape
  directions. The Android ARM64 and x86-64 debug importer builds refreshed the
  APKs in `out/android/packages/`. Both APK signatures, 16 KiB alignment, and
  native ABI inventories verified. Build and package logs use the
  `out/_swap/mobile-auto-orientation-` prefix.
- The importer IPA was rebuilt after the macOS findings and remains a
  validation build while live layout switching is open. Physical iOS and
  Android acceptance and the Android emulator lifecycle smoke remain
  unverified.

### 2026-12-05 — iPhone rotation regression

The importer ran on an iPhone 16 Pro in Performance mode. `IMG_9622.PNG`
and `IMG_9623.PNG` show the portrait title and Your Songs interfaces in a
2622 × 1206 landscape drawable. The screen recording shows the song still
advancing inside a narrow portrait image in landscape around 00:04–00:07.
Main Menu and Your Songs show the same fit around 00:17–00:19 and
00:24–00:28. Individual frames at 00:07.835 and 00:16.562 show a large
magenta region during the drawable transition.

The app log shows completed earlier round trips, including version 17 at
1566 × 720 in landscape. It then records rejected landscape replacements
at versions 19, 21 and 24 at 1170p during gameplay and at versions 26 and
28 at 990p in the interface. These requests reached the renderer and
MoltenVK recreated the swapchain. The memory check withheld the wider
guest target. It had estimated that the wide attachments extended to the
host image height limit. Vulkan also limits each color and depth owner to
one EDRAM addressing period. The revised estimate bounds the new owners
by their EDRAM tile rows, keeps the existing app reserve and resolve cap,
and admits both recorded tier and headroom pairs in the host fixture.

The log also records `resize_gpu_pending` after a successful return to
the same portrait size. The pending retirement now follows a superseding
geometry tag at the same size and continues to require a new completed
GPU submission. The captured rollout from 720p to 1170p otherwise follows
several successive 90-pixel trials. Gameplay in landscape at 720p
delivered about 45–46 FPS against Performance's 60 FPS target in this run.

The magenta frames also occur at 00:18.81, 00:23.828 and 00:27.622–00:27.647.
On the return to portrait, the guest target already has the correct size.
The iOS MoltenVK path now rejects stale swapchain extents before acquiring
an image and reconnects using the native drawable extent. UIKit samples
keep their surface lifetime through detachment and wait for consistent
bounds during rotation without issuing redundant versions. The correction
still needs a recording from the device to establish whether it removes
the flashes.

The title and main menu now use both variants of the same native panel.
The open main menu switched between the original landscape list and the
portrait touch buttons in the Mac preview. Play Current Song stayed
selected through both landscape cutout sides and the return to portrait.
The trace recorded a frame with the previous menu layout before the
new rows settled. Input resumed with updated hit targets. Your Songs,
Pause and the remaining panels still need live variant selection.

Device logs and timestamped frame sheets are in
`out/_swap/mobile-auto-orientation-device/`. Mac menu captures are in
`out/_swap/mobile-auto-orientation-live/title-refresh/`. The normal-boot run
in `out/_swap/mobile-auto-orientation-live/start-prompt/` also switched the
Start prompt, accepted its portrait tap, and reached Pause after four live
gameplay rotations.

Both ARM64 macOS and iOS importer release targets built. The 107 SDK patches
and nested dependencies passed strict replay. The focused scale and settling
fixtures passed 417 and 26 checks, and the shared splash record fixture
passed 137. All 19 iOS package fixtures passed. The refreshed unsigned
importer IPA in `out/ios/packages/` matches its audit and the UUIDs of
the compiled executable, ReXGlue Vulkan runtime and MoltenVK. The
replacement has not yet run on a physical device.

### 2026-12-15 — Interruption and rotation follow-up

The iPhone 16 Pro log after an interruption records a 2622 × 1206 landscape
drawable while the guest remained at 332 × 720. At 681 MiB of app headroom
after drawable overlap, the existing adaptive-upgrade reserve refused the
1566 × 720 replacement. The required drawable change now uses measured
replacement cost, the percentage limit and a 128 MiB OS reserve. Adaptive
quality changes and the estimate used when allocation telemetry is missing
retain the full live-resize reserve. Foreground notifications queue a UIKit
geometry sample after SDL restores the window, even if no frame is painted.

The log also records the Metal layer briefly being reset to 1 × 1 during
swapchain replacement. The iOS MoltenVK correction applies that workaround
only to same-size replacements before assigning the final extent. It skips
presentation of a Metal texture whose dimensions differ from the Vulkan
framebuffer. The offline checker flagged 12 magenta frames in 1,154 frames of
the original recording. The iOS importer and the macOS MoltenVK library built,
and the host resize, geometry, lifecycle and drawable lifetime fixtures passed.
The signed-device reruns for both iOS display cases are pending.

### 2026-12-05 — Pause and open native screens

The gameplay Pause panel and the native Quit Song and Restart confirmation
now load scenes that contain landscape art and portrait touch geometry.
The panels refresh the existing lists when the orientation changes and
retain their selection. On Mac, Pause switched between its original wide
frame and its portrait touch buttons with Help & Options selected. The
test covered both landscape sides, then opened Quit Song, rotated while
holding a touch, canceled with No and resumed the same song.
Captures and logs are in
`out/_swap/mobile-auto-orientation-live/pause-roundtrip/`.

Your Songs keeps its active provider and selection while the title swaps the
list resource, album card, header and footer. The stock list resources stay
loaded for the life of the panel. The first style change waits for the native
list to complete a draw, which resolves a stock custom-element crash on
portrait-first entry. The Mac preview kept These Days selected through both
landscape cutout sides and the return to portrait. It displayed the landscape
side card and accepted a tap on the portrait list after the round trip.
Captures and logs are in `out/_swap/mobile-auto-orientation-live/library-ready/`.
Long-library scrolling, search, Shortcuts and the separate song-management
dialogs still need live coverage.

The autosave warning reflows its existing spinner and localized text while it
is open. On Mac the longer Portuguese warning wrapped below the spinner and
returned to its original wide layout in landscape before advancing to Start.
The loading screen now updates the native panel from the UI poll even while
Ready waits for input. The portrait-first test switched through both
landscape cutout sides and back to portrait twice. The wide tip and power-up
spacing matched direct landscape entry. The same loading session advanced
into the selected song. A landscape-first run also switched to portrait and
back before starting the song.

The live tests used the ARM64 macOS 27.2.1 Vulkan preview at a fixed 720p guest
scale with the Portuguese locale. Evidence is in
`out/_swap/mobile-auto-orientation-live/startup-final/`,
`out/_swap/mobile-auto-orientation-live/loading-dispatch-portrait/` and
`out/_swap/mobile-auto-orientation-live/loading-dispatch-wide/`. The first
Harmonix logo still appeared squeezed in portrait. The dedicated logo
playlist and the connection/preparation states need further live coverage.

The macOS ARM64 release and the iOS ARM64 importer release built. The menu
payload suite passed 5,451 checks and the mobile record suite passed 326
checks against each of the two installed source archives. The 19 iOS
packaging tests passed. The Windows release preset had no configured build
directory on this Mac. Documentation diagnostics stayed at their baseline.

The updated unsigned importer replaced the established IPA in
`out/ios/packages/`. Archive integrity, all 1,268 file hashes, and the iPhone
and iPad orientation declarations matched the audit. Its SHA-256 is
`013ad91746c833b6c3b31a536c910f8dc5a25d6d0090d4f2c6894e9897924742`.
The corresponding Mac release repeated five orientation changes with Ready
open and started the song with a simulated touch on the restored portrait
prompt. Captures are in
`out/_swap/mobile-auto-orientation-live/loading-release-touch/`.
This package still needs installation and acceptance on a physical iPhone.

### 2026-12-05 — Library tabs, settings, calibration and Power-Ups

The Mac preview reproduced open panels that kept portrait content inside a
landscape scene. The live check now includes Messages with the reader open,
the selected Recommended card, RhythmVerse through search results and the
download queue, generated settings and confirmations, and calibration inside
its wizard and manual stages. Power-Ups testing covers the category row,
the active choice list and Details. Each route keeps its existing panel and
uses the current window orientation to choose its layout.

The first Power-Ups run restored the native wide selector and description
panel. It exposed a separate portrait issue in the Overdrive choices. The
list inherits the settled translation of `sub_in.trans` from its native
entrance animation. The portrait position compensates for that translation.
The original landscape list and transition retain their authored positions.
