# Mobile auto-orientation

**Status** — Planning, 2026-12-05. Runtime implementation and device acceptance are pending.

## 1. Expected behavior

- On iOS and Android, follow the orientation the OS applies to the game window. Support upright portrait and both landscape directions, respect the system rotation lock, and rotate while a song, menu, pause panel or dialog is already open.
- Remove the Interface and Gameplay orientation selectors from mobile settings. A saved orientation from an older build must have no effect on mobile startup, rotation or graphics recovery.
- Portrait to landscape must render the newly visible scene at the new width. Landscape to portrait must use a compact primary frame with matching camera culling, viewport and scissor. Interactive UI stays inside the safe area while the scene and modal dimming cover the drawable.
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
- If SDK changes are needed, inspect the owning patch and its corrections first. The existing scopes include Vulkan attachment retirement in 0128, iOS mailbox retirement in 0130, iOS memory receipts in 0132, and overlay paint fences in 0133. Update the owner for the same responsibility. Document platform, architecture and backend scope and replay the full active stack for SDK changes. [Patch ledger](../../../patches/README.md)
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
