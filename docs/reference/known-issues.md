# Known issues and standing limitations

Enduring facts only. The **chronology** — what was tried, in what order, and what
the logs said — lives in [bringup-log.md](../history/bringup-log.md); this file is the index
of things that are still true and will still be true next session.

Issue IDs (`B-00N`) are allocated in `history/bringup-log.md`. A merged or disproved issue
is removed from this file, not from the log.

**Triage (2026-10-31):** remaining actions from the former backlog and the Open
section are grouped in the [engine compatibility](../plans/todo/2026-10-31-engine-compatibility-closeout-plan.md),
[content and music](../plans/todo/2026-10-31-content-and-music-closeout-plan.md),
and [runtime UI](../plans/todo/2026-10-31-runtime-ui-acceptance-plan.md)
plans. The existing [button-layout](../plans/finished/2026-10-19-button-layout-hotswap-plan.md),
[framerate](../plans/finished/2026-10-25-framerate-expansion-plan.md) and
[pixel investigation](../plans/finished/2026-10-29-ui-pixel-imperfections-investigation-plan.md)
plans retain their subjects. Rows below that say **fixed**, **closed** or
**superseded** are historical measurements, not open tasks; retained limits are
identified in their text. The Button Layout route audit was updated with a
2026-11-05 isolated D3D12 game run.

## Open

**Windows song-selection stalls (2026-12-28).** Main-archive, preview-audio and
artwork reads blocked guest frames even at 720p. The [song-selection performance plan](../plans/finished/2026-12-28-windows-song-selection-performance-plan.md)
tracks qualification of archive read-ahead and the remaining preview and pacing work.

**Mobile rotation and open panels (2026-12-05).** The guest renderer and
input follow versioned OS window geometry. The title, main menu, autosave
warning, Pause, Your Songs and Ready switch their native layouts live. Messages,
Recommended, Power-Ups, Settings, Calibration, and the main RhythmVerse routes
also switch layouts in place. The installed-song Manage dialog still uses its
startup layout. The iOS landscape admission and stale-swapchain corrections
await physical-device retesting.
See the
[mobile auto-orientation plan](../plans/in-progress/2026-12-05-mobile-auto-orientation-plan.md).

**Retail offline powerups (2026-11-28):** zero-balance selection, song launch,
Restart, Back and the Off fallback passed in a 1280×720 Windows window. Full-song
effects, score and star reload, Demo and connected baselines remain open.
Full retail portrait boot fails its existing song-panel lifecycle check because
the retail `song_select.dtb` lacks `finish_load`. See the
[runtime matrix](../plans/finished/2026-10-26-offline-powerups-restoration-plan.md#p4--runtime-acceptance-and-documentation).

**Apple memory usage (2026-11-26):** allocator slack, uncompressed shader source,
and peak-sized transient pools contribute to macOS/iOS memory pressure. SDK
patch 0098 reduces retention; the headless Apple M1 allocator comparison drops
288 MiB of retained blocks to 40 MiB under the macOS policy. The final 720p game
route peaks at 1,463 MiB, renders active gameplay and exits cleanly; frame rates
still vary below 60 fps. Matched whole-game savings and native iOS footprint remain
unverified. Patch 0099 prioritizes foreground MoltenVK compilation and establishes
native QoS for Apple preparation workers. Large MoltenVK
buffers now attempt demand-paged host import, with private fallback; a 2x2
scaled resolve describes a 2 GiB logical range. SDK 0102 replaces monolithic
scaled backing on non-sparse MoltenVK with accessed-range allocations, bounded
by per-buffer limits and peak budgets. Authored portrait Interface routes use
compact targets, now including portrait gameplay and matching camera culling.
EDRAM attachment sizing retains guest-visible address ownership; necessary effects
and historical resolved data still consume memory. There is no blanket removal
of all offscreen work or a proportional whole-process-memory saving. The initial
profile-based iOS rollout used a 720p startup while device performance was
unverified. Allocation refusal latches conservative recovery
and cannot be confirmed by later incomplete frames. High-resolution device boot,
resident footprint and sustained performance remain unverified pending the signed
install. Full live capacity growth remains unsupported. See
[render-scale policy](../settings/graphics.md) and
[implementation record](../plans/finished/2026-11-26-interface-render-memory.md).
See the [memory study](../engine/vulkan-performance.md#apple-gpu-memory-retention-2026-11-26).

**Apple FPS (2026-12-04).** On the reference M1, later low-overhead
*One Week* controls ranged from 31.57 to 40.55 distinct guest frames/s
at 1080p and 40.19 to 44.51 at 720p. Earlier captures under heavier
host load reached about 18/s and 32/s, respectively. The snapshot,
bounded render-area and compact attachment screens leave the existing
Apple renderer defaults in place. Opt-in MoltenVK transfer pitch
specialization reduced whole-frame GPU time by 10–12% across two
instrumented 1080p comparisons. Sustained 60 FPS and signed iOS runs remain
unqualified.
[Current captures](../plans/in-progress/2026-11-26-apple-performance-plan.md#8-implementation-record)

**iOS adaptive resize stability (2026-12-04):** iPhone logs recorded a
512.96 ms guest swap gap after installing a higher interface tier and falling
process memory headroom during successive thermal downshifts. Live resize
admission now uses Vulkan allocation totals, swap cadence, and GPU retirement
progress. Signed-device validation of stability, peak memory, and promotion
cadence remains open.
[Implementation and device acceptance](../plans/finished/2026-12-04-ios-adaptive-resize-admission-plan.md)
The 2026-12-05 follow-up permits Serious thermal state to adapt within cadence
and memory limits. Critical retains GPU-confirmed thermal settling.
[iPhone cadence follow-up](../plans/in-progress/2026-11-26-apple-performance-plan.md#2026-12-05--iphone-adaptive-gameplay-cadence)

The 2026-11-26 720p captures recorded 46.0 versus 43.1 guest iterations/s
with and without guest register localization. SDK 0100 and its 61 explicit
shared-register entries are integrated. Swap pressure and background load
varied across the historical runs. [Frame-rate study](../engine/vulkan-performance.md#guest-register-allocation-and-frame-rate-2026-11-26)

**Resolution aspect and song-start acceptance (2026-11-18):** the latest run still
reports unchanged proportions and crashes entering gameplay. The
[native-aspect policy](../plans/finished/2026-11-18-native-aspect-resolution-policy.md)
keeps aspect fixed until restart, exposes Force 16:9 separately, and rebinds
borrowed texture wrappers and sampler slots before releasing retired resources.
The dump identifies a corrupted UIColor child pointer; the original writer is
not captured. The rebuilt game needs repeated resolution switches followed by
song entry and pause/Help & Options confirmation. Crash-free runtime acceptance
is not established by host tests.

**Display profile acceptance (2026-11-18):** an earlier owner run confirms live
changes but reports sustained GPU fence stalls, including after restoring native.
The [performance correction](../plans/finished/2026-11-18-live-profile-performance-and-aspect-tiers.md)
addresses stale target bindings and obsolete GPU-cache retention; performance
acceptance of the rebuilt game remains unverified.

The later recording and `rb_blitz_007.log` expose a corrupted transition frame
and stale camera aspect projections. The
[transition integrity follow-up](../plans/finished/2026-11-18-resolution-transition-integrity.md)
moves profile replacement before tile capture and refreshes each camera when
the applied ratio changes. Pause retains Gameplay resolution until Help &
Options opens. These changes require owner visual confirmation; the earlier
performance measurements remain historical evidence, not a verdict on this build.

Earlier findings: the first owner run exposed a void
texture-lock status error and missing deferred SDK setting ownership. The
[live corrections](../plans/finished/2026-11-18-live-display-profile-fixes.md)
address those paths; acceptance of the rebuilt game remains unverified. Live resource
transitions and visual/touch acceptance remain owner checks. The fixed backend
multiplier can round requested dimensions by a few host pixels. Exact arbitrary
pixel dimensions and cross-platform runtime behavior are unproven. See the
[profile implementation](../settings/graphics.md#interface-and-gameplay-profiles-2026-11-18).

**iOS bring-up (2026-11-16):** the [CLI IPA builder](../../installer/ios/README.md)
retains the private bundled-assets route and adds a separate asset-free importer
IPA. Its native Files picker and optional local/GitHub Ultimate setup reuse
verified data across launches; device acceptance of the importer routes remains
unproven. The owner confirmed bundled installation and visible menu output;
memory pressure and gameplay touch acceptance remain unverified. See the
[importer plan](../plans/finished/2026-11-16-ios-importer-plan.md).
iOS offers **Ignore and Continue** when saved settings require a restart. Relaunch
Blitz manually to apply those changes. This avoids the in-process teardown hang
observed after a settings restart. Automatic load-failure relaunch
is unavailable. The signing
profile must permit extended virtual addressing. See the
[iOS plan](../plans/finished/2026-11-16-ios-cli-installer-plan.md).

**macOS installed-player acceptance (2026-11-16):** the Apple Silicon direct
builder and development `.app`/`.pkg` now build and pass native package audits.
The owner is testing installation and first launch. Unsigned first-open behavior,
updates and clean minimum-OS support remain unverified; Intel has no accepted
native package. See [the Mac installer guide](../../installer/macos/README.md)
and [release plan](../plans/finished/2026-11-09-macos-release-plan.md).
The macOS package now runs Xbox 360 import followed by optional Ultimate setup
inside installation, under the active desktop account. Successful Ultimate setup
saves its boot target without a success prompt. Headless import, settings and
package-script audits pass; the owner still needs to verify Installer's session
handoff and native picker flow. macOS 13/14 retain Apple's ten-minute install-script
limit; newer systems use the component's one-hour timeout.

**macOS gameplay acceptance remains pending (2026-11-15):** the internal M1
build boots and startup texture seams/outlines are corrected by SDK patch 0065.
The synthetic Vulkan fragment-gradient regression passes at 1×/2×/4× and retains
separate arithmetic rounding. Native display detection now resolves Auto with
the display's aspect: M1 selects 2304×1440 for its 2880×1800 screen because the
3× resolve buffer would exceed Metal's 4 GiB per-buffer limit. The title fills
the screen without bars. SDK patch 0066 avoids painting while occluded and
preserves the live swapchain on same-size focus gains; the owner confirms
the picture returns normally after switching away/back on the rebuilt game.
The startup cache hang and subsequent zero-recipe failure are corrected:
shared native loading hooks now run on Mac, and SDK patch 0067 fixes append-stream
reads and the Clang packed-record ABI. The owner confirms preparation completes;
the log records 409/409 pipelines in 59,153 ms with no failures or missing entries
(`out/macos/cache-portability-game.log`). Preparing-state Skip now follows the
main-menu continuation and passes the authored menu-routing test; two isolated
cold-cache runs also exercised live Skip through the main menu into One Week.
The initial 9–11 completed-draw/s slowdown is superseded by the
[Mac root-cause follow-up](../engine/vulkan-performance.md#root-cause-follow-up-rendering-cost-and-audio-rewind-2026-11-15):
SDK patches 0070/0071 reduce render-pass interruptions and unoptimized vertex
arithmetic, while the bounded guest audio catch-up route prevents ring replay and
backward song time. A full One Week run at the old Auto 2x path averaged 26.27
completed guest draws/s without rewinds or the prior late collapse. A final 1x
run sustained about 60 and finished the song, but the owner reported stretching:
that CLI override bypassed the 16:10 guest-size plan. The
[desktop render-settings change](../plans/finished/2026-11-15-desktop-render-settings-plan.md)
delivers separate aspect and scale controls on every desktop platform. Its
first new Auto/1x live run still showed horizontal bars and was closed before the
menu. The SDK mistook explicit height 720 for an unset default, used the Retina
logical window height and clamped it to 480, while width stayed 1152. That 2.4:1
query result defeats the intended 16:10 presentation despite correct boot cvars.
SDK patch 0072 now preserves the explicit source in the kernel and SDL dimension
predicate. The rebuilt full-song follow-up passed the 16:10 aspect check: no
bars, intact circles and no backward clock windows. Its 176 windows averaged
50.63 completed draws/s with a slowest window of 10.06/s, so frame pacing is not
proven fixed. About 12.5 GB system swap and competing processes were present;
its game footprint was 2.2 GiB. Authored settings save/restart was not observed
before the owner stopped further launches; the final UI-focused run was closed
at the offline prompt. The delivery record names the remaining manual gate.
The preserved full-song log has 167 guest intervals above 50 ms, compared with
two in the earlier native-scale 16:9 run. Queue submission and presentation
contain long CPU stalls; a sample shows Metal drawable acquisition inside the
presenter's synchronous queue submission while guest submission waits for the
same queue mutex. SDK patch 0073 defaults Mac to ordered asynchronous MoltenVK
encoding and adds separate lock/driver spans. Headless correctness checks cover
both queue modes; its gameplay pacing improvement is unverified. See the
[preserved-run investigation](../engine/vulkan-performance.md#native-scale-frame-pacing-and-queue-serialization-2026-11-15).
Heavy paging remains a practical limit: the earlier near-freeze coincided with
about 14 GB of system swap and a 4.4 GB game peak footprint; this does not isolate
one process as its cause. The vertex/fragment arithmetic GPU fixture passes on
the native Metal device. Other songs, physical input, Intel Mac and installer
acceptance remain unproven. See the
[native Mac release evidence](../plans/finished/2026-11-09-macos-release-plan.md).

**Bounce Man first-play stalls remain undiagnosed (2026-11-15):** the supplied
session has seven 791–823 ms guest submission gaps with no recorded compilation
overlap; the replay has no comparable mid-song gap. Two missing pipeline recipes
were added to startup preparation, but their worker compilation occurred during
the smooth replay. A new capture with the long D3D12 operation timing is needed.
See the [shader-cache investigation](../engine/shader-cache.md#bounce-man-first-play-stalls-2026-11-15).

**Higher framerate coverage (2026-12-03):** The uncapped Xbox Dev Mode trial
worked well in the owner's play test. It averaged 64.3 guest draws/s in
31.261 seconds of gameplay samples. Sustained 120 FPS and controlled timing
and scoring comparisons remain unmeasured across the release matrix.
Historical D3D12 desktop gameplay averaged 41 guest draws/s in a 960×540 retail
pilot. Ultimate with Disable Plots at 720×540 averaged 20.5/s at 60 Hz and
26.5/s at 120 Hz in short pilots with different cache warmth. Choose 60 FPS for
the recommended baseline.
See the [framerate expansion plan](../plans/finished/2026-10-25-framerate-expansion-plan.md)
for conditions and raw log paths.

**Xbox adaptive resize qualification (2026-12-27).** Series X importer
1.0.20.0 faulted on the GPU thread after D3D12 rejected a 236 MiB MSAA depth
allocation during a 1440p to 1530p gameplay promotion. The revised allocation
recovery and deferred guest release need full-song console verification of
crash recovery, visible cadence, and sustained resolution. See the
[Xbox render memory and resize investigation](../plans/finished/2026-12-27-xbox-render-memory-and-resize.md).

Importer 1.0.21.0 reached the Results transition but then threw
`std::bad_alloc` from the controller-font probe under D3D12 memory pressure.
The measured in-song resize commits were below 1 ms while publication took
209–248 ms. The allocation-free probe, staged output, and compact multisampled
targets require console qualification for Results, visible cadence, and
sustained 2160p. See the
[Xbox Results evidence](../plans/cancelled/2026-12-27-xbox-results-and-4k-headroom.md) and [DEVICE-02](../plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md).

Series X importer 1.0.25.0 reached Results on six songs at 1440p gameplay.
The first entry still had a 335 ms guest frame during allocation retries.
Four interface resizes published. Memory preflight refused every adaptive
gameplay resize and the higher interface tier after Results. The updated
song-entry reclaim, reuse across resize retries, and HDMI cadence remain
open on Series X and Series S.

**Messages update route (2026-11-06):** The guest-authored UPDATE GAME hint and
confirmation, dynamic version text, Later route, browser success/close and browser failure
text pass code/build and host checks, but the owner reserved the final game UI test. The
acceptance matrix in `out/messages-acceptance/summary.json` marks all ten routes unmeasured.
The public repository has no setup release yet, so the Pages publication gate cannot serve
the first feed. The automatic installer updater remains dormant; this release's action opens
GitHub Releases only.

**Portrait Messages acceptance (2026-11-25):** Native feed rows, built-in icons,
the reading panel and action footer are adapted for portrait. Host checks cover
scene generation and layout contracts; live appearance, long-feed scrolling,
selection/read state and update navigation still require verification. See
[Messages portrait presentation](../engine/messages.md#10-portrait-presentation-2026-11-25).

**Portrait Recommended acceptance (2026-11-25):** The native album carousel,
song/reason panel, category icon, compact leaderboard and five-action footer
have portrait layouts and host coverage. Live artwork/text, carousel navigation,
preview/launch/store actions and connected leaderboard/challenge routes remain
unverified. Separate challenge/full leaderboard scenes retain their existing
presentation. See [portrait Recommended page](../engine/input-flow.md#portrait-recommended-page).

**Inbox icon assets (messages M6, 2026-11-06):** `icons_unplayed_songs` has no row
material in `list_inbox.milo_xbox`, and `icon_challenge` has a row material but
no verified bitmap in the main ark. Both feed IDs draw `icon_misc`. The measured
per-row hook chooses an existing `RndMat` pointer from that scene; it has no
verified route for constructing a new material and binding a file texture.
Consequently a PNG/JPEG icon name also resolves to `icon_misc` in the guest.
The feed validator refuses custom icon names for release publication even when
the local file passes its filename and 1 MiB checks. Setup packaging can carry
valid local image files, but carrying a file is not evidence that it draws.
No owner-run custom icon screen check has been performed.

**Controller icon family switching (2026-10-28):** the raw-input tracker,
selected-layout separation and resolver snapshot pass host tests and the
release build. Owner-run D3D12 logs record alternating keyboard/controller
changes; a second run selects One Pad and confirms its magenta controller
image remains visible across three controller-to-keyboard round trips. The
100 ms debounce boundary is host-tested but unmeasured live; Vulkan has no
P4-specific run. The shared footer now resolves effective Interface Mapping,
with main-menu default/rebound/family refresh accepted by the owner on 2026-11-02;
the other guest action-hint routes now have host coverage and await live checks.
See the
[button-layout plan](../plans/finished/2026-10-19-button-layout-hotswap-plan.md) P4.

**V2 controller art and extra SDL inputs (updated 2026-11-05):** the loader accepts
ten authored controller layouts and the 94-image internal keyboard catalog;
declared-file staging and D3D12 game runs pass. A virtual SDL pad proves
`misc1` and a paddle are distinct from the old XInput aliases, and host tests
cover capture/release and unavailable buttons. The sole available Xbox controller
reports no `misc1`, `misc2`, touchpad or paddle source, so physical extra-button
acceptance is not testable on this hardware. All ten authored layouts have live
Controller Presets captures; the isolated 2026-11-05 run captured keyboard
Gameplay Mapping and a rebound tutorial note image. Real controller-source
in-song art remains unverified. See the
[button-layout plan](../plans/finished/2026-10-19-button-layout-hotswap-plan.md) P11.

**Mapping images (updated 2026-11-02):** owner screenshots accepted ordinary Interface and
Gameplay Mapping images, the eight-input Confirm row, the repaired retail-band atlas, and
both mapping surfaces in a paused song on 2026-10-31. The font has 180 image tiles; repeated
sources share one. A row with more than eight bindings now pages six images at a time inside
the guest list via Left/Right, with a page count. Host tests reach the 181st distinct source,
and the owner accepted the live fit and paging on 2026-11-02. Music Library Options'
Start/Back images and distinct media symbols were accepted on 2026-10-31. A later
retail Xbox 360 Search screenshot exposed an Xbox Series Start image; the retail
Start/Back resolver now selects the installed 360 sheet's own arrow glyphs; the
owner accepted the corrected Search hint on 2026-11-02. See the
[button-layout plan](../plans/finished/2026-10-19-button-layout-hotswap-plan.md) P9.

**Action-hint route coverage (updated 2026-11-05):** the owner accepted the shared
main-menu footer, the loading begin-song Confirm prompt and the retail 360
Start/Back images. The release build now has generated guest routes for the
rotating loading Power-up tip, splash Start, tutorial actions, calibration
Confirm, in-song Continue/Pause, Power-up descriptions, error Continue and
account-link Confirm. Host checks pass across all six locales and the four
tutorial preset tables. An isolated D3D12 run captured default and rebound
splash, menu, Song Select, loading, tutorial, audio calibration, pause,
results and store hints. Messages/Inbox and online leaderboard content were
inaccessible offline. The automatic video calibration stage, randomized
Power-up tip, Power-up Select/remedial hints and account/error prompts still
need live images; host records alone do not prove them. The
[route inventory](../engine/button-hint-inventory.md) tracks each surface.

**Input font atlas resolution and guest heap (2026-11-02):** the owner kept the
original 1024-square atlas scope: 32-pixel images in 36-pixel cells, with the
15 footer tiles in the same grid. The temporary 2048-square host composition and
the 64/96-pixel tiles were removed. The remaining crash is a guest heap
capacity/fragmentation failure, not the atlas: `rb_blitz_495.log` shows the
1,048,580-byte `rays.tex` allocation with 11.7 MB free across 1,540 blocks but a
largest block of 678 KB, and the allocator's failure path then reads guest
address 0x4 (`sub_8246FA20 + 0x5FC`, called from `RndBitmap` / `RndTex::Load`).
Two host-side remedies are in this build: the dedicated `Iconatonic` texture
identity was removed (both copied font scenes share the retail Pentatonic texture
and the override replaces only its unused bottom band), and the generated
`config/gen/mem.dtb` raises the Xbox main heap from 137,000,000 to 160,000,000
bytes - the size the PS3 branch of the same file uses - so the title creates a
larger heap at boot. `check-p10-records` parses the generated record back and
asserts 160,000,000. The first guest allocation now logs the heap's free total,
so one live boot says whether the raised definition was served. Soft keycap
rendering remains a visual limitation: the refined BC3 fit, premultiplied mips,
shared private 1024 atlas and slightly larger guest-authored icon styles improve
the captured mapping row and footer, but small-letter softness and face bands
remain. The owner chose to keep the current keycap style. The measured result and
rejected alternatives are in
[the finished icon rendering quality investigation](../plans/finished/2026-11-02-icon-rendering-quality-investigation-plan.md).
See the
[button-layout plan](../plans/finished/2026-10-19-button-layout-hotswap-plan.md) P10.

**Load Guard coverage limits (2026-10-26):** the debugger
located a signed 16-bit event-count overflow on the custom MIDI's optional
LIPSYNC1 track. The host now rejects LIPSYNC1–4 through the title's own MIDI
track-skip path, preserving playable tracks and installed packages. An external
Windows monitor also restarts fatal process exits during active song loading,
with an authored native main-menu dialog. On 2026-10-26 the owner confirmed the
injected failure restarted and Can't Hold Us played successfully afterward;
the MIDI correction is unconditional and does not require a prior crash.
Recovery's temporary DLC-menu-music disable was removed after that run: the
normal background-song setting now remains in effect. The owner then authorized
external timeout restart too: the native Off/30s/60s setting and monitor deadline
are implemented and pass host process/settings tests. The owner confirmed the
30s timeout dialog, restored background music and subsequent playback. A deadline can end
a blocked guest load; unrelated boot/gameplay/GPU stalls remain outside its scope.
It never continues a faulted guest. A 60s live run, live row application and
broader provider/hardware coverage remain unmeasured. See the
[load-guard evidence](../plans/finished/2026-10-13-load-guard.md) parts 4–5.

**Menu-music navigator remaining measurement limits (2026-10-26):** Next/Previous, persistent pad/key
bindings and title-only navigation are implemented. **Native pause/resume is enabled:**
the owner confirmed the trial works, and `rb_blitz_367.log` records a 7.285-second
frozen-cursor pause and same-stream/same-position resume. No trial flag is required;
the guest row displays the configured bindings. A separate title-only pause boot,
Windows media-key arbitration, physical-pad input and guest layout/assignment/restart
routes remain unmeasured. P3 player/artwork are implemented. The owner confirmed the **full navigator
works** after the earlier RB Next crash, including the RB handoff; individual DPI, click-through and
lifecycle-soak cases were not separately evidenced. `rb_blitz_372.log` records the historical
successor-load failure before a guest read of `0x4`; that run has no stack, and the exact cause
was not independently isolated. The bounded first-chance fault trace remains available.
All LB/RB footer prompts and spacing edits were removed at the owner's request, retaining retail
A/B. Start is consumed on the main-menu
option list when its configured pause action is available. Another Windows media application
may claim media keys. See the
[navigator plan](../plans/finished/2026-10-22-background-music-navigator-plan.md) §22.
The legacy `--background_music_nav_pause_trial` flag now only enables per-second
cursor diagnostics. A final in-flight decoder block may settle after native pause;
it is excluded from Previous's five-second playback-age counter.
Rapid Previous presses during restart were confirmed dropped as busy in the owner's next log.
The bounded command-burst fix passes host tests, including return to the boot song, but
still needs the owner's listening retest (navigator plan §15).

**Shader preparation coverage and installed acceptance (P9, 2026-10-25):**
the installer now carries an audited locator/recipe catalogue and native local
extractor. D3D12 campaign cold/warm/recovery routes passed within their declared
scope. Later Vulkan runs still found new dynamic material/vertex combinations;
there is no universal first-song/no-stutter guarantee. SDK patch 0034 removes
explicit async runtime submission waits, but visual/audio/input recovery from
a real miss remains unproven. Installed cold/warm runs and the recovery/UI
matrix are owner-driven and pending; Vulkan native reuse, alternate paths,
retail and other hardware are unproven. Non-compilation song-start stalls
remain unresolved. The presenter defect from patch 0033 was verified in-game:
1,473 helper calls / 209 ms became 1 / 108 us (P8 cold-r2).
See [shader-cache.md](../engine/shader-cache.md) parts 8-9.

**HUD placement runtime validation pending (2026-10-24):** the owner reported
16:9 anchors after hiding Song Progress Bar, lag and occasional placement flicker.
The runtime now adjusts freshly resolved WorldXfm results before drawing, with
no required-element search, per-message heap checks or writes to authored local
positions. The owner's follow-up screenshot still showed the left cluster at
the old anchor. The follow-up adds pre-draw resolution of clean anchor caches
and invalidates clean children only when the parent matrix changes; new host
fixtures cover this missed case. The current build still needs an in-song
hidden/visible comparison, startup,
pause/resume and a second-song check. See [graphics.md](../settings/graphics.md)
part 3 §9.2.7. **2026-10-25:** the personal-best comparison meter also bypassed
its named parent's draw path. Pre-draw preparation now follows the submitted
art's directory ownership and transform ancestors; host regressions cover
this route, with the next gameplay comparison pending (§9.2.8). The
2026-10-17 measurements below describe the earlier implementation.
**2026-10-25 performance regression:** the owner isolated severe Vulkan song
stutter to reanchoring: disabling it at the same 2560x1080 settings restored
healthy frame timing (29.95 ms mean, 36.64 ms worst GPU interval, no >=50 ms
interval). Pre-draw ancestry handling repeatedly forced the guest's world
evaluator/virtual update even for clean anchors. Bounded content-validated
reuse now skips unchanged repeated preparations; animation/reload regressions
and both HUD suites pass. A second correction restricts preparation to the six
named anchors and the measured comparison draw-group route, avoiding broad scene
ancestry walks. The owner confirmed smooth gameplay and correct HUD placement
on the rebuilt second correction: 29.40 ms mean / 36.22 ms worst GPU interval,
no >=50 ms interval, matching the anchoring-off comparison. The reported Vulkan
performance regression is fixed for that route; broader placement/visibility
checks above retain their own scope.
See [graphics.md](../settings/graphics.md) §9.2.9 and
`out/_swap/vulkan-gameplay-regression/`.

**Ultimate settings restart validation pending (2026-10-24):** the host adapter's
rejection of native DTA pairs is fixed; Gold Star Progress now saves and reloads in
host tests, including the installed payload. Confirming the setting through a game
restart remains pending. See [the adapter record](../settings/architecture.md) part 5 §4.

**Background music stutters under load (2026-10-24):** the owner hears breaks during
song-cache loading, RhythmVerse entry and graphics preparation. The menu now gets
six seconds of native decoded-stream capacity, audio workers get higher scheduling
priority, background preparation is bounded/below normal and SDL uses a fixed PCM
handoff. The normal output latency is unchanged. Headless correctness checks pass;
listening validation and attribution of any remaining source/device starvation are
pending. See [main-menu.md](../engine/main-menu.md) part 2 §6.

**Post-A graphics preparation UI validation pending (2026-10-24):** P6 now authors
its graphics step in the title's own loading screen and gates all identified menu
continuations on live pipeline readiness. Cold/warm responsiveness, focus changes,
mouse disabled, trial/error paths and first-song compile coverage remain unproven.
Two owner runs exposed a dot-prefixed ARK shader-name lookup failure, now fixed
in source. Failed preparation now offers in-place A Try Again (preserving DLC) or
B Ignore (normal compilation/caching without a readiness guarantee). The owner now confirms the normal flow works; the preserved run preloads 432/432
pipelines and enters the menu. P7 invalidation and P8 campaign evidence are delivered; the broader installed route matrix remains open (part 9). See [the P6 record](../engine/shader-cache.md) (part 6).


**Intermittent header overlap around RhythmVerse Search (2026-10-23):** the
owner's screenshot shows Recommended overlapping Your Songs with Recommendations
Off and RhythmVerse/Messages On. The shared background now reapplies the hidden
caption mask at entry and poll; the browser does not run the front menu's header
setup. The eight-state host check passes, but exact restoration timing and the
visual correction remain unverified in-game. See
[RhythmVerse plan P9-4](../plans/finished/2026-10-13-rhythmverse-store-plan.md)
for the follow-up record and evidence.

| Issue | What it is | Where |
| --- | --- | --- |
| **A store page pressed while the catalogue is still being fetched is answered empty, and the retail DTA turns an empty page back into the front menu (measured 2026-10-22; boot prewarm and failed-press retry measured 2026-10-23)** | The owner's "Recent does nothing": two consecutive boots pressed Recent 1.7 s / 1.1 s after the store's front menu was served and got `store_fetch: served 'dlc_store/europe/eng/recent/' … (46 byte(s))` — the empty offers page — while catalogue page 1 landed 1.0 s / 1.9 s *after* the press (`rb_blitz_233.log`, `rb_blitz_234.log`). The DTA's zero-offer arm refreshes the menu, so nothing changes on screen; the caption strip's loading sentence is the only sign. **Fixed for the normal route (P9-10 item 1):** the catalogue is warmed once per boot before the guest starts (`src/rb_blitz_app.h`, `RequestCatalogueRefresh("the boot asked")`), measured on the release build — all four pages (99 offers) by 19:52:15 while the title was still on `server_connect_screen`, and the later Recent press served **75,229 bytes** and opened the browser (`out/_swap/p910-recent2/20261022-195200`). **Historical limit, superseded 2026-10-23:** a cold page-1 fetch took ~3 s, and a press during that window could return an empty page; a failed catalogue had no popup. P9-10 items 2–3 added a failure popup, retry and recovery, measured in the 2026-10-23 loopback boot. The old empty-page observation is retained as the reason for that change. | [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) §9/P9-10 record, `src/rb_blitz_app.h`, `src/store/store_fetch.cpp` |
| **The retail store's metadata fetch is inert offline (measured 2026-10-20; the request is now issued, the cache still reads nothing)** | Entering the store and accepting its first row makes the DTA call `{store_panel request …}` and the panel shows its LOADING state, and then nothing observable happens: a `--log_level=trace --log_noisy=1` boot (`out/_swap/store-probe/20261020-142749`) carries 30 `NtCreateFile` lines for the whole run (the two ark headers + parts and a handful of special files), no `config/gen/store.dtb`, no `ui/store/**` or `dlc_store/**` path, no `XamContent*`, no `NetDll_*`/`XNet*`; the only XAM call at entry is `__imp__XamBackgroundDownloadSetMode`, a STUB, twice. The chain is mapped (`sub_827501F0` dispatch → `sub_82753010` index request → `sub_8274FB60` request builder → `sub_8235A240` file cache) and all three entries are hooked. **Corrected 2026-10-20:** the first gate run forced `0x828A3D4C`, which is not the state word (`lis -32123` is `0x8285`); with `0x82853D4C` forced to 2 the builder and the cache are reached and the measured request is `dlc_store/europe/dlc_top_xbox_eng.dta` (`rb_blitz_055.log`, 17:10:11-17:11:04; the store entry was driven by the P4 search diagnostic and the request is the retail `request_index_if_needed` path). **Delivery measured 2026-10-21**: with `store_fetch_deliver` on, a served record is inserted into the cache and the retail notification builds the panel's menu from it - the store draws the served rows (RECENT, SEARCH) and pressing one requests `dlc_store/europe/eng/recent/` (`rb_blitz_088.log`). The switch is off by default and the offers behind that page are still empty, so by default the store still browses nothing. **Offers measured 2026-10-21**: the live catalogue fills the page (page 1 = 24 eligible offers), retail's own request body delivers it, the panel's parser reads the page record, and the **browser opens** (`help_observer: screen 'store_browser_screen'`) with its details panel showing the offer's artist and genre over the retail placeholder art. **Updated 2026-10-21**: the browser's footer **no longer prints the Microsoft Points line** (the payload hides `microsoft.lbl`) and the store's heading reads **RHYTHMVERSE** (the locale entry `store` is replaced while the master switch is on) - both boot-measured in `out/_swap/p3-boot/`. Two things remain: the **list rows draw no label** - the offer provider does read all 24 titles when the offer's `type` is a DTA symbol (`store-probe: offer name exit '<title>'`), but the guest then reads address 0, so the symbol form ships behind the default-off `store_offer_type_symbol` and the rows stay blank; and **A lands on `store_info_unavailable_screen`** even with the retail `is_completely_unavailable` guard neutralised, i.e. the native offer panel reports `enum_error` for an offer that has no commerce state. **The null read has a location as of 2026-10-21 (`rb_blitz_153/161.log`)**: the new `store_trace` fault logger (a first-chance handler that logs the rip and 24 frames, resolved by `out/_swap/fault_lookup.py` against `rb_blitz.map`) puts it inside the **offer's own message handler** (`sub_82453928`: its literals are `get_data`, `has_data`, `offer_type`, `year_released`, `genre`, `is_purchased`, ...), which walks a data path in `sub_824534A8` and dereferences the answer - and the path being walked when it faults is `(rank <part>)` (`out/_swap/rb_blitz_156.log`): the details panel loops `{foreach $part (guitar drum vocals bass keys)}` and passes a **string**, while the shipped grouping asks for the symbol form (`(rank band)`). Both spellings have to answer for a retail offer; ours does not. A page with **zero** offers (boot 108, `store_catalogue_off`) goes through untouched and returns to the menu, which is the control leg for every offers question. The store's UI records also come out of the arks by offset, so a path probe cannot see them. **Closed 2026-10-21 (P3)**: decoding the walk (`sub_824534A8` -> `sub_823FAE00`) shows every path component is matched against the **first element of a pair**, so a five-part rank map cannot answer the second component of `(rank <part>)` for more than one part - the lookup returns nothing and the walk dereferences it (fresh link map, boot `rb_blitz_165.log`, rip = `sub_824534A8 +0x31d`). The offer record now carries single-component `rank_<part>` keys and the payload unrolls the panel's loop onto them (`store::UnrollOfferRanks`), `preview_audio` is written empty (its reader in `refresh_buttons` is unconditional) and `rating` is omitted so the literal `RATING_0` cannot draw. With the `type` symbol on by default and delivery on by default, the browser draws all 24 titles and A opens `store_info_screen` (`out/_swap/store-probe/20261021-190304`: `RHYTHMVERSE BUILDING A MYSTERY SARAH MCLACHLAN POP-ROCK … SELECT EXIT BACK`, zero faults, no price/Buy Now/preview UI). **Album art drawn 2026-10-21 (P3)**: the catalogue's covers are fetched on a worker, decoded with Windows Imaging Component, box-filtered to 256x256 and encoded as a platform texture with the renderer's own header (`src/assets/texture_codec.*`, `src/store/album_art_service.cpp`), served through the retail `load_art` seam and linked into the material by a payload edit (`store::LinkAlbumArt`, because the panel's own `art_loaded` message is skipped for a synchronous delivery - its wrapper's state word reads 2, not 1). Boot `out/_swap/store-probe/20261021-204913` draws Sarah McLachlan's *Surfacing* cover on the browser and on the details screen. The covers are **DXT1** (256x256, 43680 bytes with mips): **the same picture as DXT5 is drawn as garbage by this build's texture path**, even though the file is a valid BC3 - its payload decodes to the source image pixel-for-pixel offline (`store_art_dump_dir` + `python scripts/assets/hmx_tex.py export`) - while a **shipped** DXT1 texture served through the same seam draws correctly (`out/_swap/store-probe/20261021-203850`). See the format row below. **Closed 2026-10-22**: the Downloaded matcher reads a real package and a real multi-song pack (`declares 25 song(s) across 21 package(s)` with one 803 MB retail pack holding 25 songs; `declares 1 song(s)` for the CON whose `songs.dta` puts `name`/`artist` on the record rather than inside `song`), the list carries four API pages (`99 offers`, and row 70 is a page-4 offer), the meter draws the catalogue's difficulty per part (`NO PART` only where the catalogue publishes 0), and a marked offer's details page draws retail's **DOWNLOAD AGAIN** row (`out/_swap/store-probe/20261022-101027`) while an unmarked one draws Exit alone with no fault (`-100814`). **Still open**: DXT5 (loss, not a store defect), the devil icon below, the sixth pip below, and the native-property trap below. | [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) §5/P2 and P3 records, [diagnostics.md](../engine/diagnostics.md) (the store probe) |
| **A DXT5 `.png_xbox` we generate is not drawn, while the same file is a valid BC3 and retail DXT1 draws (measured 2026-10-21)** | The art worker first encoded covers as DXT5 (format word `0x1808`, 8 bits/pixel, 87328 bytes at 256x256). The retail loader accepts the header - `store-probe: art completion exit … width=256 height=256 bpp=8` - and the panel's texture is marked loaded, but the picture on screen is blocky noise with the right *shapes* and wrong colours, which is what a 16-bit word swap without its partner looks like. The file itself is correct: dumped through `store_art_dump_dir`, unswapped and decoded as BC3 it matches the downloaded cover to a mean absolute error of **0.8** per channel, and it exports through `python scripts/assets/hmx_tex.py export` as the exact artwork. Three variants of it were served and all drew wrong (5 mips, 1 mip, and mip chain reversed), and a **shipped** retail texture served through the very same seam draws correctly in both formats' neighbourhoods: DXT1 `default_album_art_keep.png_xbox` (512x512, `out/_swap/store-probe/20261021-203850`) draws as the silver ROCK BAND BLITZ cover, and the retail DXT5 `gen_list_up_keep.png_xbox` (512x32) draws as a smooth gradient. So the loss is specific to what a **generated** DXT5 goes through and is not diagnosed yet (candidates: the alpha half's byte order in the block, the `0x18` flags word, or the upload's level handling); the store ships **DXT1** covers, which need no alpha. Untested: a generated DXT5 whose payload is untouched by our swap, and a retail-sized 512x512 DXT5. | [assets.md](../tech-guides/assets.md) (platform textures), `src/assets/texture_codec.cpp`, `src/store/album_art_service.cpp` |
| **RhythmVerse search: the results are drawn, and the query is typed on the title's own keyboard (2026-10-23)** | The delivered route is measured on screen (`out/_swap/search-probe/20261022-105010`): the store's own **Search** row opens the search surface, the submit is real (`store_search: 25 record(s) answered, 15 eligible offer(s), state results (current)`) and the strip reads `15 matches for "bush". Press Search to list them.`; the same row then asks for the page the answer fills, and the retail browser lists the fifteen offers with the details band reading the selected one. Since P9-11 the field is the **title's own `VirtualKeyboard`** (`store::AddSearchKeyboard` writes `virtual_keyboard show_keyboard` and its result handler onto `store_menu_screen`), so the authored key pages are gone; the handlers, the routed `SELECT_MSG` and the panel `exit` are checked against the shipped record by `rb_blitz_store_payload_tests store-edit <store.dtb> search`, and the in-game typing was measured by the owner's boot (2026-10-23). Two limits are real: a search is **bounded to `store_search_pages` API pages** (default 4 - P7's per-action budget, which keeps walking past a page the filter emptied rather than treating it as the end), and the answer is a snapshot: after it has been listed once, pressing Search opens the keyboard again (with an empty field - the keyboard is not seeded from the session, which would need a read the one-bit channel does not have). A scripted boot reaches a request without typing by seeding the field (`store_search_seed`), which the screen's entry submits instead of drawing the keyboard. | [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) P4 and P9-11 records, [diagnostics.md](../engine/diagnostics.md) (`store_search_seed`, `store_search_pages`, `probe_search.ps1 -Query`) |
| **The store's difficulty meter has no devil and only five pips (measured 2026-10-22)** | The meter is driven by `{this set_inst_difficulty <id> <n> TRUE}`, whose asset (`ui/difficulty_meter/gen/diff_meter_all_inst.milo`) carries `diff_1.mesh` .. `diff_5.mesh` plus `icon_devil.tex`. Measured on screen against three offers with known catalogue tiers, it lights `n - 1` pips (catalogue 5/4/3/3/0 drew 4/3/2/2/`NO PART`; 4/3/1/1/3 drew 3/2/0/0/2), and a deliberate one-step shift lit **all five pips at n = 6** (`out/_swap/store-probe/20261022-083045`). The store therefore sends `tier == 0 ? 0 : min(tier + 1, 6)`: the easiest chart draws one pip, and 6 is the ceiling. Two consequences are unproven, not hidden: **no value we can send draws the devil icon** (the API's 7, an unplayable 2x-bass chart, is clamped to 6 like the rest), and **a sixth pip does not exist**, so a tier-6 chart and a tier-5 chart look the same. Retail's own path fed this call from `song_mgr rank_tier`, whose thresholds this build lacks, so its scale was never observed here. | [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) P3 close-out record, `src/store/store_metadata.cpp` (`OfferFromSong`) |
| **A served offer's `is_purchased` is answered natively, and a `get_data` on a missing key walks a null (measured 2026-10-22)** | Two traps the store's records have to respect. (1) Retail's `store_info_panel.refresh_buttons` inserts `store_download_again` under `{if_else {offer is_purchased} ...}`, and that property is answered by the offer object's **own** message handler (`sub_82453928`, whose literals are `get_data`, `has_data`, `offer_type`, `year_released`, `genre`, `is_purchased`, ...) from a commerce state a data-only custom never has - so writing `(is_purchased TRUE)` into the record changed nothing and a marked offer drew Exit alone (`out/_swap/store-probe/20261022-091435`, with the trace counting it as marked). The payload now redirects that one gate to `{offer get_data (is_purchased)}` (`store::UseDataForDownloadedRow`), the same one-component data read retail uses for `preview_audio`. (2) Because that read is unconditional, the key must exist on **every** offer: a missing one made the walk dereference null (`read of 0x00000000`, `-094505`), the same failure the two-component `(rank <part>)` read had. The record writes `(is_purchased 1)` / `(is_purchased 0)` for all offers, and an int was chosen over a symbol so the DTA's truth test cannot be a spelling question. Verified after both: marked `DOWNLOAD AGAIN` + Exit with 0 fault reads (`-101027`), unmarked Exit only (`-100814`). | [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) P3 close-out record, `src/store/store_payload.cpp`, `src/store/store_metadata.cpp` |
| **Store A Refresh needs a same-session song-list check** | The installed toast now enters the title's native discovery screen. The host's worker rescan is published before the title creates its content enumerators. The code path is in place, but an in-game check that the newly installed song appears on Your Songs in that same session remains outstanding. **B** closes the toast; the next boot scans the library. | [DLC guide](../tech-guides/dlc.md) §2.2, [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) P9-14 |
| **DLC menu music can crash the title screen after a same-stamp replacement** | Windows D3D12 Retail tried to open the old cached DLC menu stream after a package replacement that kept its path, size, and modification time. The Default soundtrack let startup complete and Refresh Songs update Your Songs. | [DLC startup and progress plan](../plans/in-progress/2026-12-26-dlc-startup-and-progress-plan.md#same-stamp-replacement-leaves-a-stale-guest-entry-2026-12-28) |
| **The in-flight menu edits cannot reach a splash record that spans two ark reads (measured 2026-10-20; the generated payload carries them)** | `menu_filter` patches `ui/splash/gen/splash.dtb` as the guest reads it, but that record is 18,059 bytes and the read delivers it in two blocks: the boot logs `an edit to a file spanning two reads (ark offset 16041952) reaches into the first 14368 byte(s), which this read does not carry and the guest has already copied; it was not delivered` — after `hid 3 row(s)` had already reported success. The visible effect was LEADERBOARDS and ACHIEVEMENTS still drawn, which pushed the RhythmVerse store row off the menu's visible page. The fix is delivery, not the edit: the R5 decision is now also baked into the record the payload generates (`ui::screen::HideMenuRows`, fed by `menu_filter::HiddenRows()`), where the record is ours and has no byte budget, and the in-flight path stays as the fallback for a boot that builds no payload. **Still true:** any *other* in-flight edit that has to grow the splash record has the same ceiling, and the digest retarget is only as good as the copy the guest reads. | [main-menu.md](../engine/main-menu.md) §7.3, [RhythmVerse store plan](../plans/finished/2026-10-13-rhythmverse-store-plan.md) §5/P2 record |
| **Historical verification 2026-10-17: six HUD elements re-anchor at 1-4 us/frame** | **Implementation superseded 2026-10-24 by WorldXfm placement (graphics.md §9.2.7); the following measurements are retained as historical evidence.** The owner's rule — a centred element stays centred; every other element keeps its pixel distance to the nearest horizontal edge — is implemented as pure arithmetic (`src/hooks/hud_layout.h`, 316 checks) and applied at runtime by [src/hooks/hud_layout_runtime.cpp](../../src/hooks/hud_layout_runtime.cpp). The scene pass resolves the live HUD scene dir (`game_screen` +0x34 → game panel, +0x34 → game `ObjectDir`, then the `PanelDir` whose `+0x64`/`+0x6C` name `track/hud.milo`) and finds the elements through that dir's own object hash (a few hundred word reads, once per song — the ±128 KiB heap sweep it used to run is now the opt-in diagnostic `hud_reanchor_scan` and never runs in a stock boot); the element's Transform is inside the same complete object as the matched `Hmx::Object` subobject (local translation at `transformable + 0x38`, cached world copy at `+0x78`), and the pass writes that pair. **Measured: the left multiplier/band-meter cluster moves from `x 577-652` to `x 256-330`** — 321 px for the intended 320 — and stays there (`hud-xfm10.log`, `hud-final3.log`, shots `shots-hud-final3/`). The HUD unit was measured at 1.125 px, so `hud_reanchor_hud_half_height` is **240** (the 180 the payload suggested was wrong). Three facts about the write are load-bearing: the draw reads the cached world copy (the local copy alone moves nothing, `hud-xfm2.log`); the dirty routine `0x821F0300` must be given the **transformable**, never the record (a group's children keep their own cached world transforms, so skipping it leaves the art where it was; passing the record faulted the guest, `hud-xfm5.log` `read of guest 0x31005A2E`); and a song loads the HUD scene more than once, so every instance is tracked ([§9.2.5](../settings/graphics.md)). **Placed, verified against the placement-disabled arm (`hud-ab-off.log` vs `hud-verify4.log`, same song slot):** `band_meter_hud` (−298.537 → −440.759), `letter_collect_hud` (−294.108 → −436.331) and `remedial_help.grp` (−289.338 → −431.560, the lane-switch prompt) travel left; `score.lbl` and `star_board` (+270 → +412.222) and `dynamic_leaderboard` (+300 → +442.222, the previous-run comparator) travel right. The capture's top-right white cluster moves +322 px for the intended +320, and the top-left cluster's bbox moves with it (graphics.md §9.2.5). Centred elements (`hud.grp`, `score.grp`, every `.lbl` carrying 0) are untouched. Earlier defects fixed on the way: the whole-heap walk that froze the song start (`fix-hud-scan.log`), the lookalike `star_board1` whose dirty call faulted (`read of guest 0x000000BD`), and the old `ScanHudDir` being called from the message seam, which stalled a whole boot (`hud-map1.log`). The 16:9 safeguard is measured twice: `BootRenderWidth()==0` returns before any read, and `HudShiftUnits(16:9)==0`; `tests/hud_layout_tests.cpp` (316 checks) pins it. **Two cost defects were measured and fixed on the way, and the second one was the lag the owner reported:** the heap sweep cost 4.08 s per scene (`hud-sweep1.log` … `hud-budget1.log`), and — after the lookup replaced it — the per-frame guards were still calling `Mapped()`, which *is* `HostPtr()` and ends in `VirtualQuery` (~1.2 ms here): twelve of those a frame cost **15.8 ms/frame with 0 writes** (`hud-phase1.log`, `hud-phase2.log`). Every per-frame page test now goes through `PageCommitted` (a bitmap read after a page's first visit): **1-4 us/frame, 0 heap queries** (`hud-verify4.log`, `hud-cost3.log`). The hook prints its own window cost under `hud_reanchor_probe`, and also when it crosses 200 us/frame. **Remaining risk:** the class→transformable table is keyed by vtable, so an element of a class it does not know is skipped rather than moved — a probe boot prints its authored x and adding the offset is one line. | [graphics.md](../settings/graphics.md) part 3 §9.2.3–§9.2.6, §9.3, §9.4 |
| **Play Current Song can still be unavailable for title music or unusable catalog data (narrowed 2026-10-15)** | Short handoffs now retain the just-heard song for up to 2 s, first startup can select the pending song, and each press snapshots one choice. Package metadata supplies the song key instead of assuming it equals the audio filename; unmatched audio is excluded when metadata is readable. Cold startup gets 8 s, running stalls 3 s, and successful starts reset failure strikes. A renamed-path package was measured reaching gameplay. Title fallback has no library song to launch, and missing/unsupported metadata can still fail guest resolution. Logs now distinguish `no-track`, `missing-name`, `missing-data` and `resolved`. | [main-menu.md](../engine/main-menu.md) §7.2, [play-current-song.md](../plans/finished/2026-10-14-play-current-song.md#2026-10-15-reducing-unavailable-presses) |
| **B-006 (class; closed 2026-09-29 - no indirect-call entry is forced any more)** | Functions reached without a `bl` discovery can follow - no PDATA entry, a hole inside a run of 8-byte adjuster thunks, or an address no byte of the image mentions - were missing from the register table and surfaced as `[FATAL] Call to invalid or unregistered function at guest address 0x…`. Patch 0005 closed the discovery causes it could reach (`bctr` is a terminator, and a segmentation a later pass refines is re-split), and its gap fill was extended on 2026-09-29 to close the one it could not: the 24-byte comparator `0x827EC038`, which it now registers from the run of words no function's **extent** claims, when the word in front of the run leaves control. Its address appears nowhere in the decrypted image - no dword equals it in either byte order, aligned or not - and no direct branch reaches it, so the "address taken in data" reading of B-011 was wrong: the guest builds it in a register. The 21 entries of that class are **gone** from [config/functions.toml](../../config/functions.toml). Measured: with the file trimmed to its 3 tail-branch entries, codegen registers all 21 addresses and the table holds 38,457 entries against 38,438 before the change (22 new, 4 absorbed - mis-split `li r3,imm; blr` epilogue fragments now interior to the function that owns them); a 40 s boot reached the title screen with no `[FATAL]` and `sub_827EC038` was called 206 times (measured with a temporary probe in its generated body), which is the call that used to trap. The three tail-branch entries stay: **one of them is still load-bearing** - with the file emptied to a comment, the Validate phase fails with `UnresolvedCall (1): 0x8243C688 from 0x8242A8DC: b 0x8243C688 from 0x8242A8DC - target not in any function`, because the instruction in front of `0x8243C688` is a `bl` and a call falls through, so the word after it is not an entry (codegen finds the other 23 of the historical 24 by itself). A newly reached UI or gameplay path can still expose a hole; the manual fix is unchanged - `[functions."0x…"]` (no `size`/`end`) + codegen + rebuild, with the address, the observed failure and the evidence recorded. | [bringup-log.md](../history/bringup-log.md) |
| **B-009 (resolved, then corrected)** | Music was silent because the `xboxkrnl` `XeKeysSetKey`/`XeKeysAesCbc` layer is a `REX_EXPORT_STUB` no-op in ReXGlue; [src/hooks/crypto.cpp](../../src/hooks/crypto.cpp) intercepts both imports and forwards to `XeCryptAesKey`/`XeCryptAesCbc`. Corrected on 2026-09-19: the guest installs with a **constant key id** (`0xE0`) and carries the MOGG version in the *buffer offset* (`&table[GetEncMethod(version) * 16]`), so the plaintext entry selected by the offset is what must land in the slot. Music plays. That selection rule is now pinned by host unit tests ([tests/crypto_keytable_tests.cpp](../../tests/crypto_keytable_tests.cpp)) that need no boot. | [bringup-log.md](../history/bringup-log.md) B-009 |
| **B-010 (fix in place; one standing limit)** | 32-bit guest texture formats (`k_32`, `k_32_32`, `k_32_32_32_32`) are not floating-point — 0.32 fixed point when `num_format = 0`, 32-bit integers when `num_format = 1` — and have no samplable host format, so without [patch 0002](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0002-32-bit-fixed-point-texture-conversion.patch) they sample `(0,0,0,0)` and make alpha-blended 3D invisible (this is what hid the note highway). The D3D12 path converts them on the CPU, with the number format the fetch constant states (the fraction is scaled to the normalized range; the integer reaches the shaders unscaled, as in the SDK's vertex fetch and memory export, and its first use per format is logged), into an upload-pool staging buffer whose page the pool grows to fit the converted texture and its mips — the previous 2 MiB ceiling (largest conversion seen: 256 KB) is gone. **Vulkan extended 2026-10-24 (visual retest pending):** the owner's first Vulkan gameplay log (`rb_blitz_310.log`) rejected `k_32_32_32_32` every frame and the highway was invisible. The same patch now maps these formats to Vulkan float images, shares the numeric conversion with D3D12, and stages base/mip data in buffers retained until the GPU submission completes. That earlier Vulkan CPU route defaulted resolve readback on so GPU-written data could reach conversion. The current Vulkan compute route (original 0022, consolidated into 0002 on 2026-11-17) reads GPU shared memory directly and does not automatically enable resolve readback. The CPU mirror can still be stale if readback is disabled; D3D12's existing escape hatch is `d3d12_readback_resolve = true`. | [bringup-log.md](../history/bringup-log.md) B-010 |
| **B-016 (fixed 2026-10-07; one standing limit)** | A title that keeps using a guest-initialised KEVENT after the object behind it is gone could have that structure resolved to a *different* object: [patch 0012](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0012-stale-native-object-handles.patch) makes the stashed-handle lookup refuse a handle that does not name an object of the type the dispatch header claims (and no longer create one in `ObDereferenceObject`, which is what left the handle dangling), so such a structure is initialised again instead. It was found as a crash — `XEvent::Set` reading `event_ = -1`, one `XEvent` being deleted while the guest's KEVENT still carried its handle and the title's enumeration handed the slot to a thread — and measured on every V-Sync-off boot, where the enumeration runs ~2.4× faster. **Still true:** a handle recycled by an object of the *same* type is still followed, because the SDK records no pointer-to-object link for structures the guest initialises itself (`guest_object()` is 0 for them), so identity beyond the type cannot be checked; that case is silent, not fatal. | [bringup-log.md](../history/bringup-log.md) B-016 |
| **B-017 (fixed 2026-10-08)** | The resolution preset ("720p"/"1080p"/"1440p"/"4k") sizes the startup window as well as the guest video mode, but the window side treated the preset's *pixel* count as a *logical* size and then multiplied it by the display scale when creating the window ([patch 0014](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0014-resolution-preset-window-pixels.patch) divides it back out). Measured on a 3840×2160 display at a 300% scale: `--resolution=1080p` windowed created a **5760×3240** window — larger than the screen — so the picture read as zoomed in and cut at the edges, while `--resolution=720p` created a 3840×2160 one and looked right. After the patch the window is the requested pixel count (1080p → 1920×1080, 720p → 1280×720) and fullscreen is still the display's own size. `window_width`/`window_height` are documented as logical and are unchanged. | [patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md) |
| **Frame pacing and input polling have four standing limits** | (1) **One long stall per song survives tracing on**: the accepted vsync-on run has a single 1174.9 ms `VdSwap` gap (263.6 ms in `XE_SWAP`), the vsync-off run 254.3 / 245.8 ms; the 2026-10-24 shader-cache trace measured the active-song distribution directly — on an empty application cache eight frames >= 50 ms (worst 306.4 ms guest / 140.6 ms GPU), four overlapping translation/pipeline creation and four with no recorded compile work; after a full restart on the learned records two (201.3 and 138.0 ms); Vulkan/retail four, the worst 420.4 / 434.6 ms overlapping 177 / 188 compile events ([shader-cache.md](../engine/shader-cache.md) part 1); no threshold asserts on the maximum, and the 250 ms poll-gap bound is the one the tail actually approaches (142.1 ms and 243.5 ms). (2) **Injected keys depend on the game window holding the foreground**: `rexglue-sdk/src/input/mnk/mnk_input_driver.cpp` builds the pad state from the window's `WM_KEYDOWN`/`WM_KEYUP` and clears it on focus loss, so a press stolen by another window never reaches the guest. The driver samples the foreground across the whole hold and repeats an unclean press, and [scripts/diagnostics/audit_pacing_input.ps1](../../scripts/diagnostics/audit_pacing_input.ps1) discards rather than asserts those, but the numbers are only as good as a machine left alone. (3) **A press shorter than a poll gap can be invisible**: of the three probes realized below 25 ms, two were seen and one fell between polls — that is how a polled pad behaves rather than a defect, and a human press is an order of magnitude longer. (4) **vsync off is host-load dependent**: the recorded run measures 68.3 fps where an earlier run of the same route (before the press-delivery change) measured 62.9 fps, so an uncapped frame rate is a property of that hour's machine as much as of the guest. | [bringup-log.md](../history/bringup-log.md) "Close-out: frame pacing and input polling", [song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §14 |
| **The acceptance harness has two standing limits** | A relative `-DlcLibrary` or `-DlcRoot` can resolve against a different directory at runtime; use an absolute path. `acceptance_song.ps1`'s `-SongName` is profile-dependent, so supply the expected name for the tested profile. The former R7 cache flag and its harness arm were retired. | [retired song-cache plan](../plans/cancelled/2026-10-10-song-cache-plan.md) §15 |
| **Mouse menus use native row hit testing (R6)** | The screenshot-based aligner and relative movement fallback were replaced. Hover selects native rows directly, and since 2026-10-19 a hovered Help & Options row publishes its caption from the engine's `SCROLL_MSG`, so the description follows the pointer without a click; in a song the pointer, clicks and wheel are off (the cursor is hidden) and return on pause, while a `[remap]` or Keyboard + Mouse table `mouse:` binding still reads the raw button mask and plays the action it names (P3, 2026-10-18). Since 2026-10-16 click delivery is gated on the pad state filter sampling the press and its release, and the guest-visible packet number is derived from the delivered state, so a click cannot be lost to a delayed input thread or to an unchanged merged device packet (the owner's hand check: powerup categories did not open on click while the controller worked). Also since 2026-10-16 the song library's scroll rail is native: the wheel scrolls the view one list row per detent (`firstShowing` counts rows, so a detent is a fixed step on any library and its share of the list shrinks as the library grows) and a rail drag or track click moves the thumb (the view moves; the hovered row follows the pointer), mapped from the thumb's own measured geometry against the provider's `NumData()` (`822DAE10`, vtable slot 10) minus the visible rows for the last page. On this surface the mouse also owns its hover: leaving a row logs `unhover`, and a click presses only a row that a fresh draw of the focused list identified — clicks on empty space and on the rail strip are swallowed — and since 2026-10-16 the unhover also lifts the highlight from that frame's draw while the list still shows the hovered row, and a mouse-applied scroll re-catches the hover to the row that lands under the pointer — with no row there (a heading, the rail, empty space) the hover stays empty (the engine's selected row, panels and D-pad anchor stay untouched; a controller press restores the highlight at once, so only a hover the mouse owns is ever lifted). Non-scrolled lists keep D-pad detent stepping. See the implementation and validation record. | [input-flow.md](../engine/input-flow.md) |
| **Booted behaviour is scripted route by route; pad and mouse input are still hand checks, and host test coverage is eight targets** | Fixes are still "verified once and forgotten" wherever proving them needs a boot. [tests/](../../tests) covers the pure host code in eight targets — `rb_blitz_crypto_keytable_tests` (the B-009 key path through [src/hooks/crypto_keytable.h](../../src/hooks/crypto_keytable.h), and since 2026-10-01 that header's two decisions: where a key comes from, and which key an AES-CBC call runs under), `rb_blitz_payload_overlay_tests`, `rb_blitz_path_policy_tests` (the writable-root override decision of [src/fs/path_policy.h](../../src/fs/path_policy.h), added 2026-09-20 after the overrides turned out to be silently discarded) and `rb_blitz_fingerprint_tests` (the parser and verdicts behind [src/util/game_fingerprint.h](../../src/util/game_fingerprint.h)), and `rb_blitz_native_mouse_tests` (native menu hit regions, pointer mapping and mouse-event boundaries in [src/input/native_menu.h](../../src/input/native_menu.h)) and `rb_blitz_dlc_layout_tests` (the DLC directory layout of [src/fs/dlc_layout.h](../../src/fs/dlc_layout.h) that [src/hooks/dlc.cpp](../../src/hooks/dlc.cpp) registers, and since 2026-10-01 the content-root registration decision itself) and `rb_blitz_ultimate_plan_tests` (the mode, payload and patch-mask decisions of [src/hooks/ultimate_plan.h](../../src/hooks/ultimate_plan.h) and the content-device slot classification [src/hooks/ultimate.cpp](../../src/hooks/ultimate.cpp) acts on, added 2026-10-01) and `rb_blitz_toolchain_tests` (the frozen-toolchain record of [src/util/toolchain_pin.h](../../src/util/toolchain_pin.h), added 2026-09-28), all under `ctest` in the configured build tree. Four scripted acceptance runs cover the offline UI route, the menu tree and storage: [scripts/acceptance/acceptance_launches.ps1](../../scripts/acceptance/acceptance_launches.ps1) stops at the title screen, [scripts/acceptance/acceptance_song.ps1](../../scripts/acceptance/acceptance_song.ps1) drives launch → a named song → results (with `-Replay` a second song, and with `-Pause` a pause taken and released mid-song), [scripts/acceptance/acceptance_screens.ps1](../../scripts/acceptance/acceptance_screens.ps1) walks the main menu and the HELP & OPTIONS submenu to every screen the song route never reaches - the career leaderboard, the inert achievements row, the four help pages, the eStore notice and the EXIT GAME dialog, which it cancels and then confirms so the **guest** ends its own process (a different shutdown from the window close: `KernelState::TerminateTitle` against `Title terminated; hard-exiting process.`) - and [scripts/acceptance/acceptance_persistence.ps1](../../scripts/acceptance/acceptance_persistence.ps1) runs the five storage cases against an isolated `--user_data_root`; a measurement pair covers the two things no route check can see — [scripts/diagnostics/measure_pacing_input.ps1](../../scripts/diagnostics/measure_pacing_input.ps1) plays one named song with timed injected presses while SDK patch 0004 traces frames and polls, and [scripts/diagnostics/audit_pacing_input.ps1](../../scripts/diagnostics/audit_pacing_input.ps1) turns the resulting ~74 MB log into a 17-check verdict (its `-SelfTest` synthesizes a good and a broken run and asserts the verdicts differ); all of them keep the screenshots and the log of every run. Every hook's decisions are host-covered now, and every screen the offline menus offer is a scripted check; what still needs a boot is the SDK call those decisions are attached to - protecting a page, registering a device, forwarding the call to the kernel - plus one stateful path/click-wait switch in [src/input/mouse_ui.cpp](../../src/input/mouse_ui.cpp) that is not a function of host data alone. Two things stay hand checks because a script cannot be the device: **pad input** — the author exercised navigation, accept/back, pause and lane controls on a real controller on 2026-09-20 — and **mouse navigation**, exercised on 2026-09-22 through a temporary `PostMessage`/OCR harness that was not kept (see [bringup-log.md](../history/bringup-log.md)); its pure halves are host-tested, the measurement itself is not. Everything the scripted routes assert is injected keys, on a machine left alone: injected keys need the game window to hold the foreground, so a run shares the machine with whatever else takes it. Two guest behaviours the routes have to work around, both measured rather than assumed: a list resets its selection to the first row whenever it is entered (which is why the screens walk clamps before every row), and the title prints a different shutdown marker for its own exit than for a closed window. | [build-and-run.md](../tech-guides/build-and-run.md) §3–§4, [rb3-references.md](rb3-references.md) §7.3 |
| **Local SDK patches are applied inside the SDK working tree** | Eighteen patches:  `rexglue-sdk/src/system/xthread.cpp` (pinned SDK `c94f5ebd`) logs the "Too few processor cores - scheduling will be wonky" warning **once per process** instead of on every thread creation and CPU migration, which flooded the log (~580 KB per boot) — [patches/rexglue-sdk/0001-xthread-log-once-core-count-warning.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0001-xthread-log-once-core-count-warning.patch); the 32-bit fixed-point texture support of B-010 — [patches/rexglue-sdk/0002-32-bit-fixed-point-texture-conversion.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0002-32-bit-fixed-point-texture-conversion.patch): `include/rex/graphics/d3d12/shared_memory.h`, `include/rex/graphics/d3d12/texture_cache.h`, `include/rex/graphics/pipeline/texture/cache.h`, `src/graphics/d3d12/texture_cache.cpp`, `src/graphics/pipeline/texture/cache.cpp`, `include/rex/ui/graphics_upload_buffer_pool.h`, `include/rex/ui/d3d12/d3d12_upload_buffer_pool.h`, `src/ui/graphics_upload_buffer_pool.cpp` and `src/ui/d3d12/d3d12_upload_buffer_pool.cpp`; and the `xboxkrnl_io.cpp` tracing gap — [patches/rexglue-sdk/0003-trace-ntwritefile-and-scatter-reads.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0003-trace-ntwritefile-and-scatter-reads.patch): `NtWriteFile_entry` and `NtReadFileScatter_entry` had no `REXKRNL_IMPORT_TRACE`/`REXKRNL_IMPORT_RESULT` call at all (unlike `NtReadFile_entry`), so a trace-level log listed every guest read and **no** guest write — indistinguishable from "the title never writes" — and the write trace is what makes the persistence evidence in [bringup-log.md](../history/bringup-log.md) possible; and the frame/poll tracing gap — [patches/rexglue-sdk/0019-trace-frame-swaps-and-input-polls.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0019-trace-frame-swaps-and-input-polls.patch): a vanilla log prints **no** fps, frame-time or poll-rate line at all, so the frame pacing and input polling claims of [bringup-log.md](../history/bringup-log.md) had no possible source; it adds `[VdSwap]` (the guest's frame submission), `[XE_SWAP]` (the packet that reached the host as a present) and `[XamInputGetState]` (one poll, with the button word the guest was handed) behind the same noisy-trace gate the other traces use; and the three codegen defects behind B-003 and the B-006 class — [patches/rexglue-sdk/0005-codegen-skip-stamp-and-gapfill-refinement.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0005-codegen-skip-stamp-and-gapfill-refinement.patch): a codegen edge that re-ran on every unchanged `ninja`, a gap-fill pass that left indirectly-reachable entries unregistered, and the `CallTarget` use-after-free that withdrawing one of those registrations exposed; and the DLC content path of [dlc.md](../tech-guides/dlc.md) — [patches/rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch): `ContentManager::ListContent`/`ResolvePackage` accepted **only a directory per content item**, so the form a console actually stores (the STFS container itself) was skipped at enumeration and unmountable if it was opened by name; upstream Xenia picks a container-backed package for a file (`ContentPackageContainer`) and a directory-backed one otherwise, and a dumped DLC folder holds containers. The patch restores that, and adds a second read-only content root so packages can be dropped next to the game data instead of in the writable per-profile root, which no write path (create, thumbnail, install, delete) can resolve into; and the Debug preset's over-strict `XamAlloc` assert — [patches/rexglue-sdk/0007-xamalloc-heap-flag-word.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0007-xamalloc-heap-flag-word.patch): `XamAlloc_entry`'s first parameter is a XAM **heap-flag word**, not an unknown (Xenia Canary's `XamAllocImpl` names it `flags`, knows bit `0x00100000`, and allocates from the system heap without acting on it, exactly as this implementation does), so `assert_true(flags == 0)` rejected in Debug a call Release completes unchecked — which is where the guest's content enumeration stopped at the first A on the title screen (B-013); and the loader bounds checks of B-014 — [patches/rexglue-sdk/0008-xex-image-bounds-checks.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0008-xex-image-bounds-checks.patch): `src/system/xex_module.cpp` checks every offset and length the XEX header supplies against the image's own length before anything reads through it, and `src/system/user_module.cpp` refuses a module shorter than a signature and names an image it cannot map, so a corrupt `default.xex` is a sentence instead of an access violation; its gap fill was extended on 2026-09-29 with B-006's last limit, the comparator `0x827EC038` - an address that appears nowhere in the image and is reached by the tail branch that ends `sub_827EBE08` - by registering the runs of words inside a code region that no function claims, and `kCodegenBehaviourVersion` goes 2 -> 3 so applying it forces exactly one regeneration). Each is described in [patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)). All of them are re-applied after a checkout by `scripts/setup/apply_sdk_patches.ps1`. The submodule therefore always reports ` M` on those files; that is expected, not drift. `.gitmodules` marks the submodule `submodule.rexglue-sdk.ignore = dirty` so the parent repository stays clean, and `scripts/setup/apply_sdk_patches.ps1` audits the SDK work tree (exit 1 on any edit the patch set does not account for) to compensate for what that hides. Upstream candidates. | [patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md) |
| **SDK symlinks are flattened — `lzxd.c` can break the build** | 16 tracked symlink entries under `rexglue-sdk/thirdparty/` (15 `libmspack/cabextract/mspack/*`, 1 o1heap `CLAUDE.md`) exist as regular files here: the machine cannot create symlinks (not elevated, Developer Mode off) and the submodule repos inherit `core.symlinks=false` from the system gitconfig. The SDK **compiles** `cabextract/mspack/lzxd.c`, so a checkout that writes link text instead of source (29 bytes vs 30,796) fails to compile. Setting `core.symlinks true` in the submodules is *not* a fix — checkout then fails outright (`Function not implemented`, exit 255, file missing). `scripts/setup/repair_flat_symlinks.ps1` re-expands the files (idempotent) and marks them `--skip-worktree`. | [bringup-log.md](../history/bringup-log.md) B-001, [patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md) |
| **4 SDK submodules are uninitialised** | `catch2`, `moltenvk`, `vulkan-loader` and `simde/test/munit` are absent. None is needed by this platform's build path: `catch2` and `simde/test/munit` are test-only (the SDK's own framework and the qemu-style tests inside simde), and `moltenvk` (the Metal-backed Vulkan) and `vulkan-loader` are Apple-only — `rexglue-sdk/thirdparty/CMakeLists.txt` asks for them under `if(APPLE)`. The Vulkan stack this tree *does* need on Windows — `glslang`, `spirv-tools`, `spirv-headers`, `vulkan-headers`, `vulkan-memory-allocator` — was initialised on 2026-10-05, when `REXGLUE_USE_VULKAN` was turned on so Controller Settings' *Renderer* row has a second choice to offer. If a configure starts asking for one: `git -C rexglue-sdk submodule update --init --recursive thirdparty/<name>`. | `git -C rexglue-sdk submodule status --recursive` |
| **Offline persistence (implemented, fixed again and verified in-game 2026-10-10)** | Controller mapping, scores and stars are serialized into the guest's Rock Central `savedata/set` request, with no local destination offline. [src/hooks/local_save.cpp](../../src/hooks/local_save.cpp) checkpoints that native payload to `<user_data_root>/<XUID>/5841122D/local_save.bin`. Restoring it once at initialization is **not** enough, which is what the first implementation did: the guest tears the player's `SaveData` down whenever it (re)loads it from Rock Central (`sub_822CB0D0` → `sub_821CA3D8`, measured at the moment the title screen is confirmed, `13:15:01`), and offline the `save_data` response that would refill the object never arrives. The result was an empty profile for the whole session — the song list showed no stars, the controller scheme read as default — and, worse, the next dirty `SaveLoadManager::Poll` overwrote the good checkpoint with an empty 24-byte payload (measured `13:08:43`, 16 minutes after the 40-byte checkpoint that held the song's score and 5 stars). Two changes: the hook now also hooks that teardown and re-applies the checkpoint right after it (`local_save: restored 40 bytes after the guest's SaveData teardown`), and the checkpoint refuses to overwrite a payload that carries scores or stars with one that carries neither. Verified in-game: score `211559` and 5 stars for *September* (DLC song id `1020013`, matching the guest's own `september.milo` read) plus the controller scheme, written `12:52:29`, survived a full process restart and were visible in the song list; overscan/bass boost are console-backed and autosave through the existing `globaloptions` path when the manager is idle after initial loading. Enabled by default; `--local_save=false` restores retail behaviour; an unreadable local save is logged, preserved and protected from overwrite for that session. All 20 host tests pass, including the new progress-vs-empty summary case. | [save-persistence-findings.md](../plans/finished/2026-10-09-save-persistence-findings.md), [bringup-log.md](../history/bringup-log.md) |
| **B-015 (measured 2026-10-04; the harness no longer gates on a pixel diff where it cannot be believed)** | A same-build screenshot diff is a floor only where two runs are showing the same screen, and on this build most of the observation harness's states are not. Measured at `-CompareScale 4` on build `caa1e18c3c6c`, one pair per state ([observing.md](../engine/diagnostics.md) carries the table): `help-options` and `exit-confirm` reproduce at **0 %** and `song-list` at 0.473 %, while the other eleven differ by **5–85 %** — the animated aurora band (`title` 0.046–18.28 % across five pairs, three of whose captures OCR'd `TO START`; `main-menu` 17.71 %; `download` 14.62 %; `leaderboards` 10.535 %; `controls` and `calibration` 5 %), a live scene behind `pause` (56.031 %), a different song in `in-song` (72.777 %, its route accepts *Random Song*), a black `boot` capture (84.972 % — the window exists before the guest has drawn), or a route that landed a screen short (`audio-video` captured the help index, `credits` the Audio/Video page). The 2.5 % title/main-menu ceilings that two earlier pairs suggested are withdrawn: they failed a run of the same build. Now enforced rather than advised: a state with no settled frame carries `Settled = $false` and gates on its OCR needle (`diff.settled`, `diff.gates_pass` say which rule ran), and a comparison against a baseline recorded at another `-CompareScale` does not gate either. Still open: the route language is taps and `wait:N` with nothing that waits for a screen to appear, so the menu chain can drift a screen and the run captures it; `song-list`'s needle has never read, both of its readings being the one-time entry tutorial that the save decides; and `in-song` writes the save it started from. **Found while verifying the gate, and fixed:** [frame_diff.ps1](../../scripts/diagnostics/frame_diff.ps1) copied each frame with `DrawImageUnscaled` into a 96 dpi scratch bitmap, which draws at an image's *physical* size, so a capture recorded at 288 dpi — the 3840×2160 game window at the desktop's 300 % scale — became a third-scale copy in the top-left corner with the rest of the frame empty. The pair it reported as 1.894 % differed by 17.768 %, and the bbox stopping at `0,0 - 1279,718` on two 3840×2160 images was the tell. Fixed by matching the scratch bitmap's resolution to the source; every floor above was measured at `-CompareScale 4` (96 dpi copies, never affected), but any earlier `frame_diff.ps1` percentage taken from a game capture was under-reported the same way. | [docs/engine/diagnostics.md (part 2, the observer)](../engine/diagnostics.md), [bringup-log.md](../history/bringup-log.md) B-015 |

| **A frozen picture on a loading or discovery screen — GPU command-processor packet desync (recovery tightened 2026-11-08)** | The picture stops on whatever screen was up — the title's A/V-settings loading screen (2026-10-13), or the Ultimate payload's "Discovering Downloadable Content" screen (2026-10-18) — and never changes again while the guest keeps running behind it. The log's last lines are an `ExecutePacketType0/3 overflow (read count …, packet count …)` followed by `**** PRIMARY RINGBUFFER: Failed to execute packet.`. Reproduced (2 of ~22 Ultimate boots, every screenshot byte-identical) and pinned on 2026-10-18: the ring's write pointer is a separate store from the packet data, so a packet header can be readable while its payload has not landed; `ExecutePrimaryBuffer` treated that as the end of the frame and returned the write index, **discarding every remaining packet including the frame's `XE_SWAP`**, so nothing was presented again. Fixed by [patches/rexglue-sdk/0018-command-processor-incomplete-packet-recovery.patch](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0018-gpu-packet-recovery.patch): an incomplete packet is retried (the worker reloads the write pointer), and only a packet still incomplete after one second without write-pointer progress — or a handler that failed after consuming payload — is skipped, bounded at 8 resyncs per boot, so the rest of the frame still runs. The earlier 64-retry count was too short: `rb_blitz_693.log` shows all 64 retries finishing in about a millisecond, then nine packet resyncs and a ring drop while the A/V-settings picture remained on screen. [Patch 0055](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0018-gpu-packet-recovery.patch) waits on the write-pointer event between retries and uses elapsed time. The release build and patch replay pass. In the owner’s next boot, `rb_blitz_694.log` reached the usable menu after 61.98 seconds with 3,554/3,554 items and no GPU packet errors; that run did not exercise the rare retry path. Measured recovery: `packet at 00000054 is incomplete (11740 byte(s) published); retrying (1 of 64)` with no `Failed to execute packet` and the picture still updating (`out/_swap/p0/hunt104006-1/{packets.txt,after.png,after-move.png}`). The 2026-10-13 run's early key-mashing is no longer a suspect: the trigger is a partially-published packet, not the input. | [2026-10-17-gameplay-input-mapping-plan.md (P0, §10.6)](../plans/finished/2026-10-17-gameplay-input-mapping-plan.md) |
| **DLC cache hits do not eliminate guest loading; the premature full bar is fixed (P6, 2026-10-14)** | The old installed build reached 100% and restored V-Sync 103.421 s before its usable menu with 1,773 packages and a partially warm guest cache. P6 counts successful items per real enumerator and restores pacing at the usable menu; **since 2026-10-15** those counts feed the **title's own** discovery bar (the host pushes them through the engine's own push; P6's overlay is retired — [native-discovery-bar.md](../plans/finished/2026-10-15-native-discovery-bar.md)). The first installed P6 comparison took 31.611 s from discovery to menu versus 117.726 s before, with 742 metadata reads still required. Host-cache hit status is now delivered through the generated English locale record; rejected split edits no longer change guest checksums. Remaining cost and repeated trials are recorded in P6, whose final installed pass measured the guest's own songcache at **0 packages** for the 1,773-package library (a 16-byte record that a 60 s settle window never saw change), so a host-cache hit proves nothing about that file; DLC song playability through the *Play Current Song* row is measured green since 2026-10-15, while the title's **own** list remains the open fault below. | [dlc.md](../tech-guides/dlc.md) §4.4, [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P6 |
| **The menu-music rotation moved no audio until 2026-10-15; the "song ended" question is answered (found and fixed 2026-10-15)** | The P5 record (2026-10-14) logged a correct-looking rotation while **the sound never changed**: `ShellMusic::Load` only stages a source and `ShellMusic::Start` returns after a fade when a stream is already playing (`0x82758BC4`), so the old next-track `Load` left the first song's stream playing; the seen-continuously P5 "wrapping at 109.6 s / 93.5 s" was two different fixture files, not one file at two lengths. The handoff now retires the finished stream through its own destructor, stages the next source and calls `Start`, with the panel's and the config's loop fields off; the end of a song is `StandardStream` state 6 (`0x823E30D8`), and a guest `Stop`/`StopStreams`/destructor on the menu music is navigation, not a song end. Measured (`out/_swap/music-fix/`, 2026-10-15): a three-song pool was held on the menu for 30 minutes — eight transitions, three full passes, no song following itself, each song ending at its own stable length (115.0/109.6/93.5 s); a one-song pool played once and fell back to the title's own track; and pressing *Play Current Song* mid-track let the game take the music down with **no** deck advance. The 2026-10-10 run's ~221 s for a 3:33 track is superseded by this measurement, not reconciled with it. | [main-menu.md](../engine/main-menu.md) part 2 ("the rotation that actually changes the song (2026-10-15)"), [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P5 |
| **The title's own song list faults on a DLC selection; the manager-name lookup read as the same fault is fixed (corrected 2026-10-15)** | Two readings. (1, **open**) The title's **own** song list: with a library mounted, `YOUR SONGS` names the DLC songs, and scrolling onto one loads its package (`Loading STFS header file: …\ACDC - High Voltage (Live)`), runs the AES path (`guest XeKeys: AES-CBC key 0xE0 …`), and ~3 s later the guest faults — `Unhandled guest access violation: read of guest 0x00000004` (`out/_swap/play-current/retail-lib-run.txt`, selection captured in `retail-lib-shots/02-selected.png`). The same route with **no** library starts the bundled *These Days* and lands on the retail first screen, so the route and a song start both work (`out/_swap/play-current/bundled/bundled.log`). A **copied** package faults the same way, so the library's symlinks are not the trigger (`realcopy-run.txt`). This contradicts [dlc.md](../tech-guides/dlc.md) §2.1's "the same packages list and play" — either that predates a regression or the owner's packages differ. Next measurement: replay the same route on the owner's library. (2, **fixed 2026-10-15**) `{song_mgr get_song_id_from_short_name <pool key>}` answered **0** at main-menu time for every name because the row's body handed `SongMgr`'s native handler (`0x8244938C`, interning its argument through `0x823F94A0`) a **String** where it reads a **Symbol**. With `Sym("…")` keys the press resolves the audible song and reaches the flow — probe answer → `loading_screen` → the game's first screen → `game_screen`, zero guest faults, the loaded song matching the audible one (`out/_swap/music-fix/final-press`, 2026-10-15) — and a press with no track published draws an explicit "The background song is not available to play." message instead of the old silent no-op. The 2026-10-14 reading of the "0" as the manager's library not carrying the name is superseded. Arms, traces and captures: [play-current-song.md](../plans/finished/2026-10-14-play-current-song.md) §Evidence. | [main-menu.md](../engine/main-menu.md) §7.2, [play-current-song.md](../plans/finished/2026-10-14-play-current-song.md) |

| **The window's fit is measured from the system DPI and the primary display's frame metrics (measured 2026-10-14)** | The boot sizes the game window from the effective render size and the display's usable area ([src/settings/window_policy.h](../../src/settings/window_policy.h), [graphics.md](../settings/graphics.md) part 3 §11). Two fit corners remain unproven: `GetDpiForSystem` and `AdjustWindowRectExForDpi(WS_OVERLAPPEDWINDOW)` use system/primary metrics rather than the created window's own border size, so a **multi-DPI** desktop or a non-primary target monitor may fit differently; no boot has been taken at 125/150/300 % or on a second display. `window_resizable=false` is verified through the window *style* (no `WS_THICKFRAME`, no `WS_MAXIMIZEBOX`), not by driving a drag. | [graphics.md](../settings/graphics.md) part 3 §11, [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P2 |
| **Auto upper shapes are gated after windowed probes (measured 2026-11-10)** | A hidden render-size override let the 2560×1080 machine boot larger virtual frames in a fitted window. 2592×1080 and 3840×1080 reached gameplay with intact HUD and full-width scene; 3456×1440 had a clean title. 3440×1440 showed a center seam at guest width 1720, while width 1728 was clean. 3840×1600 (guest height 800) and 5120×1440 (guest width 2560) duplicated/corrupted title art. 5120×2160 and 7680×2160 (scale 4) horizontally squeezed it. 3840×2160 (16:9 4K) had a clean title. All larger probes booted without an observed guest fault during their short title runs, including a 32-second 7680×2160 run; this is a boot smoke check, not long-session stability proof. Auto now gates the visibly failing paths; diagnostic probes and beta investigation remain open. Captures and logs: `out/_swap/resolution-probe-2026-11-10/`. | [resolution expansion plan](../plans/finished/2026-10-19-resolution-scale-expansion-plan.md), [graphics.md](../settings/graphics.md) part 3 §5 |

| **The installed build's identity is its file digests, not its commit (measured 2026-10-14)** | A payload snapshot now records the backends and the commit it was taken at, in `payload-manifest.toml`'s `[payload]` table, and `build.ps1` refuses to reuse a snapshot whose provenance or file digests disagree with the build tree — which is how an installed game came to offer D3D12 alone after `REXGLUE_USE_VULKAN=ON` (2026-10-13) left an older `installer/out/payload` in place. Two things that does **not** buy, both worth knowing before trusting the record: the commit is the checkout's `HEAD`, so a build from a modified working tree names a commit that is not what was compiled, and the per-file digests are what actually decide whether two snapshots are the same build; and the fatal "no `vulkan-1.dll` anywhere" branch is unreachable on a machine whose `%WINDIR%\System32` has one, so the loader search's last resort always succeeds here. `-VulkanLoaderDir` was dead until 2026-10-14 (it assigned a variable of the parameter's own name, PowerShell names being case-insensitive), so the explicit-directory refusal could not be observed either; that works now, and pointing it at an empty directory is how that branch is exercised. | [installer/README.md](../../installer/README.md) §The payload allow-list, [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P1 |

| **The restart confirmation could not be dismissed, so Help & Options could not be left (reproduced and fixed 2026-10-14)** | The owner's "navigation becomes stuck around a saving message, and Restart now can do nothing" is two defects in one flow, both measured in a driven boot (`out/_swap/p3/repro3-close/`): (1) the confirmation was entered with the generic `EnterScreen`, whose `{<screen> set back_screen {ui current_screen}}` pointed the confirmation at the **merged root it was leaving** — so its Close (`07-leave-root.png`) landed back on the root (`08-after-close.png`) and the next Cancel asked the question again (`09-close-then-back.png`); the prompt belongs to the act of leaving, so the confirmation now inherits the target the root was about to use (`RestartPrompt`). (2) a restart refused *before* the boot's handler ran left the sink's `restart.ok` at its initial `true`, and the confirmation draws its own "could not restart" text only when that bit is false — so the press was a silent no-op; every answer now resolves that bit, a missing handler is an explicit refusal, and the message is actionable ("Close this message and start the game again"). **Standing limits:** both halves are verified in the main-menu context only; the in-song twin uses the same `RestartPrompt` path but no boot has been taken from a song. A refusal because the *last commit* failed is conservative — the prompt itself only appears for values that are durably stored — and the two reasons share one message. A restart while a DLC refresh is in flight joins that worker before the handshake, bounded by the scan rather than by a timeout. | [architecture.md](../settings/architecture.md) part 6 §6.1, [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P3 |

| **No settings edit could be saved on an installed copy — the commit journal nobody could finish (measured in the installed game 2026-10-14, fixed 2026-10-15)** | Every edit answered **"SETTINGS COULD NOT BE SAVED. CHECK THAT THE SETTINGS FOLDER IS WRITABLE, THEN TRY AGAIN."**, whatever row was changed, and `settings.toml` was never touched (five edits, 22:22–22:23, mtime unchanged; `<install>\logs\rb_blitz_001.log`). Each press logged one `settings_bridge: set '<row>' -> ok (staged)` followed by `settings_bridge: commit '-' -> io error (gameplay.forceplot cannot hold that value, gameplay.which_skybox cannot hold that value)`. The chain: the payload's *boolean-with-submenu* pair (`forceplot`/`which_skybox`) was spelled as a **boolean** by the adapter's file codec while the screen, the store and the request all carry the payload's **token**, so a press on either row staged a value the encoder refused; the refusal happened on a *combined* native+provider commit, which writes `<settings>.commit-journal` before either half — so the journal survived — and `Service::Commit` runs recovery **first**, meaning a journal that could never be completed refused every later save on that installation for good. Fixed by `RowBinding::position_value` (token ⇄ position, against the payload's inventory), by **parking** an uncompletable journal (`<settings>.commit-journal.stale`; the bytes are kept) and letting the player's own save go ahead, and by a reason token (`snapshot/commit.failed/t:not_writable|provider|conflict|other`) so the page names the failure it saw instead of blaming the folder. **Standing limit:** the recovery path is proven host-side and in a driven boot with the owner's own journal seeded; the leg was not repeated through a freshly built installer. | [settings/architecture.md](../settings/architecture.md) part 3 §4, part 5 §3/§6.2, [settings/status.md](../settings/status.md) item 18, [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P7 |

| **A failed graphics boot latched invisibly: Auto never put the wide mode and a resolution change followed by Restart now booted the old size (reproduced from the installed copy's own journal; fixed 2026-10-15)** | The per-profile `settings.toml.graphics-boot.toml` journal is what recovers a boot that died before its menu frame — but it kept answering "recover" for a request that had failed **once**, however old that failure was, and it said so only in the log: the menu showed the requested value while the boot ran last-known-good. In the owner's installed copy (`<install>\logs`, kept in `out/_swap/gfx-journal/owner/`): every boot from the first launch answered `settings_boot: safe graphics selected; requested preferences are retained and editable` and ran `guest render base 1280x720` while `settings.toml` said `resolution = 'auto'` (2560x1080 on this 21:9 primary); a resolution change then **Restart now** produced a child that recovered again (`rb_blitz_005.log`); only a later launch that could not take the journal's lock skipped recovery and ran wide (`rb_blitz_006.log`). Fixed in `src/settings/graphics_boot.{h,cpp}`: the journal keys on the player's **choice** (`'auto'` is its own request, not the size it resolves to), recovers one failed boot, **retries the request exactly once** on a later boot, clears the recovery when the retry presents, and treats a clean close as no verdict (the retry is not spent). Measured with the owner's journal copied verbatim into a disposable root (`out/_swap/gfx-journal/`): retry → wide (guest 1280x540 x2, presented); Auto → wide; change + Restart now → the child boots the new size (960x540 x2 = 1920x1080); and Auto → the size it already resolves to raises no restart prompt at all (the prompt's gate compares current effective values against the boot's baseline). **Standing limits:** a request that fails twice keeps last-known-good until it changes (deliberate — no retry loop), and the recovered/latched state is still visible in the log only; the menu-facing note for `settings.graphics.recovered_from_failure` is not wired. | [graphics.md](../settings/graphics.md) §5.4, [status.md](../settings/status.md), [installed-game-fix-prompts.md](../plans/finished/2026-10-14-installed-game-fix-prompts.md) P8 |

| **The in-game Controls menu is live in the main menu and in a paused song; the physical-pad arms stay unmeasured (P7 + P8a, 2026-10-18)** | P7's tracked acceptance drove 56 steps with 0 failures in the main menu (`out/gameplay-mapping/in-game/p7-live4/`; plan §16.4), and P8a drove the in-song half for the first time (23 steps, 0 failures, `out/gameplay-mapping/in-game/p8a-in-song3/` and the final-binary re-run `p8a-in-song4/`; plan §18.4): pause → Help & Options → Controls → Input Types, a General Mapping bind page and the listening dialog's hold-to-cancel, then back to the pause panel and a resume to `game_panel` — no guest fault. P8a also closed the unusable-profile case (`out/gameplay-mapping/in-game/p8a-recovery2/` and the final-binary re-run `p8a-recovery3/`): with Keyboard and Mouse both off and no pad, the caption asks for F10, one 2 s hold reopens the keyboard through the profile, writes exactly one switch and leaves `mouse_ui_nav` alone, and a menu key then works (plan §18.3). **Still unmeasured:** (1) **a physical pad** (none on this machine): a pad capture, a pad hold as the cancel gesture, stick-direction capture, and the recovery's "a connected pad means nothing to recover" arm are unit-tested only; (2) the in-song page on the **Ultimate** payload (the route and twins are payload-independent, but only the base game was booted); (3) a recovery hold with the keyboard switch **locked** by a command line/environment value — the refusal is unit-tested and logs the reason, not shot; (4) the 20 s capture timeout, focus loss, a mouse capture and both Reset paths remain deterministic unit cases. P8b's packaging and installer work is separate and has since landed (§19 of the plan). | [2026-10-17-gameplay-input-mapping-plan.md](../plans/finished/2026-10-17-gameplay-input-mapping-plan.md) §16.5, §18, [input-flow.md](../engine/input-flow.md) § The recovery path |
| **The controller preset a song follows is the one retail's page had selected when the song started (P2, 2026-10-20)** | Gameplay Mapping has no "custom" switch any more: the Mouse & Keyboard table is always active in a song, and the Controller table acts when it has a custom row while every other action uses the sources of the selected retail preset (D3/D4). That preset is **observed from the guest**, not stored: the `NewController` hook reads the song controller's `+80` slot and publishes it (`input::ObserveControllerPreset`), so the first dispatch of a song already uses it. **Measured**: a boot in a paused song reads the live value on every Controls page (`help_overlay: settings page … live-preset=Preset 1`, `out/gameplay-mapping/in-game/p2-in-song-2026-10-20d/`), so a caption can name the selection while the page is open. **Standing limit:** before any song has started there is no controller to read, so the page can only show the last observed preset (the boot line says `controller preset=not observed yet`); a selection made on retail's preset page is therefore reflected from the next song on, which is also when retail itself applies it. The slot's meaning is the P0 measurement (`src/diag/gameplay_probe.cpp:388`); no boot has changed the preset on that page and then started a song to watch the value move. | [input-flow.md](../engine/input-flow.md) § Gameplay routing is always on, [restructure plan](../plans/finished/2026-10-19-interface-gameplay-mapping-restructure-plan.md) P2 |

## Accepted (by design, not bugs)

> **Historical items, 2026-10-19.** The bullets below that name Controller Settings describe the
> external settings application, which retired on 2026-10-19 (gameplay-mapping plan §19). They are
> kept as the record of that surface; the live input/settings limits are the two rows above and
> [`docs/settings/status.md`](../settings/status.md). An item is marked resolved where the removal
> itself answers it.

- **The store's catalogue is supplied locally by this mod from RhythmVerse; the online services
  stay out of scope** (RhythmVerse store plan P8, 2026-10-22). The retail DOWNLOAD CONTENT screens
  are retail's own, and they were already inert offline (the Open row above records that chain);
  what this project adds is a **data source** for them. The Recently Added list (the row was named
  `Recent` before P9-5) and the search come from
  RhythmVerse's gameformat-scoped `rb3xbox` routes, the offers are served through the retail
  parser (`src/store/store_serve.cpp`), and a download is a package file the host fetches, checks
  and writes into the resolved DLC root (`src/store/store_download.cpp`, `store_install.cpp`).
  That is not a restoration of Xbox LIVE, Rock Central or the marketplace: no
  `XamShowMarketplace*UI` call is reachable from the RhythmVerse path, no purchase or entitlement
  exists (the offers are free, and the price chrome is hidden in the payload), nothing is
  previewed - the API serves a YouTube *page* in both preview fields, never an audio asset
  (plan §3.3) - and no archive is extracted and no off-site link followed (§3.1). A player who
  never turns the row on makes no store request at all: the master switch is the workers' only
  input, which the acceptance harness's control leg measures against a boot log
  (`scripts/acceptance/acceptance_store.ps1`, plan §5/P8 record).

- **Gameplay Mapping has no Custom switch; an old profile's `gameplay_mapping_*` rows are inert**
  (P2 of the restructure plan, 2026-10-20). Custom is a fact about the table, not a setting: the
  Mouse & Keyboard table is always active in a song, and the Controller table acts when it has a
  binding row. The two cvars are gone from the runtime allowlist, so an existing `launcher.toml`'s
  rows are preserved byte-for-byte and decide nothing - that is the migration contract (D15), not
  an omission. A player who wants the native preset back resets the Controller table's rows
  (`Reset All`), which is what makes the table not custom again.

- **A press a gameplay table is holding cannot act as an interface binding until it is released**
  (found with P2 and completed by P3, 2026-10-20). Measured: Escape pauses from the Mouse &
  Keyboard table, the pause menu it opens is the menu context, and the same still-held Escape then
  became Interface Mapping's `Go Back` and resumed the game it had just paused.
  `CollectGameplayConsumed` keeps a per-input-thread latch of the sources an active table has
  taken, and `SourceDownThunk` refuses them; the latch ends at the physical release, not at the
  context change. P2's first version ended it per poll, and P3's in-song arm caught the hole live:
  the pause panel appeared **22 ms** after the press, with the release landing after it, and the
  song resumed (`out/gameplay-mapping/in-game/p3-in-song-2026-10-20/`; the fixed run is
  `p3-final-in-song/` in the same folder). This is deliberate and applies to every shared key
  (`Q`, `W`, `Escape`, the arrows, `Space`).

- **Interface Mapping hides seven `[remap]` targets** (P3 of the restructure plan, 2026-10-20,
  D2). The page owns the interface's nine actions (`Navigation`'s four directions, `Confirm`,
  `Go Back`, `Search`, `Shortcuts`, `Sort`) and does not draw X, the shoulders, the triggers or
  the two stick clicks. Those seven keep their compiled defaults (and a `[remap]` row for one of
  them in an existing profile still applies), and `Reset All` resets all sixteen - it is the
  table's reset, not the page's. Hiding them is the decision, not an unfinished page: a
  per-target row for every pad control was the 16-row list this page replaced.

- **The listening dialog counts 3, 2, 1 and closes itself (P5, 2026-10-20; supersedes P7's
  700 ms hold-to-cancel).** A capture waits for every input to be released before it listens, so
  the press that opened the page is not captured. It then shows a three-second countdown, and the
  first valid press is captured on its own frame - a release is not required, so a tap and a hold
  both bind. A wrong-kind press names the kind once and the count keeps running beside it; zero
  leaves the row untouched. There is no cancel gesture and no separate 20-second timeout any
  more: the countdown replaced both, which is also why Back and Escape stay assignable. The
  caption draws the remaining seconds (`Closing in 3`), and the page has no pressable Cancel row
  because a press could not reach one while the guest is handed a neutral pad. Evidence: plan P5
  record; `input_bindings` pins the countdown, the immediate capture and the wrong-kind path.
  P7's superseded wording (a hold past 700 ms cancels; twenty seconds without input closes the
  page) was measured in plan §16.4 arms 14–15 and 25–28.

- **The game window is one size, and the player cannot drag it** (owner requirement, 2026-10-14). The
  window is a picture of one render size: `SettingsBoot::ApplyWindowPolicy` writes
  `video_mode_width/height` so the presenter scales the frame into a region of the frame's own shape,
  writes `window_width`/`window_height` only when the decorated window would not fit the display's
  usable area, and asks for `window_resizable = false` ([patch 0017](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0016-desktop-display-mode.patch)).
  It is a *limit* because a player used to resizing a window cannot, and because the size is decided
  before the window exists — a resolution or display-mode change is applied on the next boot, like
  every other graphics row. It is deliberate: an arbitrary client area is a shape the render size
  cannot fill, which is exactly the distortion part 3 of [graphics.md](../settings/graphics.md)
  removed. The game's own window is unaffected — the retired settings utility built its own SDL
  window and is gone (2026-10-19).
- **Two settings files, and the game's own wins at equal rank** (Controller Settings D3). Controller Settings
  keeps `launcher.toml` where D2 puts it, and what it manages reaches the game as command-line
  flags — every row the profile moved off its compiled default is passed as `--<key>=<value>`, and
  `[remap]` is read out of the file by the game itself. The game's own `rb_blitz.toml`, next to its
  executable, is loaded after the command line at config rank, so for any row Controller Settings does not
  pass the game's file is what the game will really use. That is deliberate: an in-game change made
  through the F4 overlay's *Save to config* must not be silently undone by Controller Settings. It is a
  *limit* because it means Controller Settings' value can be right and still not be the one in effect —
  and a user who changes a display setting in-game and then sees Controller Settings' own value is not
  looking at a bug. Controller Settings' answer is to say so (B4's badge, on every tab, with the value
  the game will use and a *Copy the effective value* action that writes Controller Settings' file and
  never the game's). Ordering, once, for the record: argv → `RBBLITZ_*` → `rb_blitz.toml` → the
  Controller Settings profile's `[settings]` rows → compiled defaults, with the profile and `rb_blitz.toml` at
  the same rank and the game's file applied second. (`--dump-profile` prints every badged row, which
  is the audit for this rule without a screenshot.)
  **Measured 2026-10-05 (E3), fixed 2026-10-07:** the profile was *not* applied at all, so a game
  started **without** Controller Settings (its own shortcut, or a double-click) saw `rb_blitz.toml` and the
  compiled defaults and none of Controller Settings' rows. D3's rank 4 now exists: the game applies the
  profile's `[settings]` table at config rank before the SDK loads its own `rb_blitz.toml`
  (`src/profile/profile_apply.cpp`; `rex::cvar::SetFlagFromConfig`, SDK patch `0013`), so the rows
  reach a standalone launch too. The *limit* above still stands for a row the game's own file names:
  that file wins at equal rank, by design.
  [launcher-plan.md](../plans/finished/2026-09-27-launcher-plan.md) §11.6 records the measurement and the resolution, and
  `rb_blitz_controller_settings.exe --print-command` is still the way to see exactly what Controller Settings launch
  passes.
- **Controller Settings ships no cover art, and the installer's cover image is not committed** (Controller Settings
  D11/D15). Both are the same fact: the artwork is not ours to license, so nothing is redistributed
  with either binary. The installer's large wizard image is *generated* on the build machine by
  `installer/tools/make_art.ps1` and is never committed — the script's rule, and `build.ps1` treats a
  failed download as a warning rather than a build failure, so absence is the ordinary case. The
  Controller Settings has no cover at all yet: the General tab is a flat panel with the badge and the title, and
  drawing a ladder beside the tabs is A4, which owes the same absence-is-supported rule for its own
  art. Four images *are* committed under `assets/icon/` — `blitz.ico` (compiled into the game's exe by
  its `.rc`), `blitz-mono.ico` (Controller Settings' exe icon, the black-and-white alt), and the
  `blitz.png` / `blitz-mono.png` badges (the colour one is the wizard's) — and they are the app's own,
  which is what keeps `tracked-tree`'s "no binary artefact" claim true; see
  [distributable.md](../tech-guides/distributable.md) for the packaging rows that cover the rest.
- **Controller Settings and the game can be different builds, and only some of the seam is versioned**
  (Controller Settings D2/C3, R-skew). Installed together they always match; the skew matters when one of the
  two files is replaced by hand, or a payload is dropped over an older install. What is *safe* is
  the part that was built for it: `[remap]` rows a build does not understand are kept verbatim and
  left alone rather than half-applied (`src/profile/remap.cpp`), a profile whose `schema_version`
  is newer is refused with a reason instead of reinterpreted (`src/profile/profile.cpp`, and the
  Controller Settings then refuses to save over the file), and an `--flag` neither build knows is *logged* as an
  unclaimed cvar — the cvar registry is finalized last so that report is trustworthy
  (`patches/rexglue-sdk/0009-log-levels-table-not-cvars.patch`). What is *not* covered: a cvar that a
  newer build renamed simply stops being passed, and the log's only trace of it is that unclaimed-key
  line; and the command line is strings on both sides, so no version handshake exists beyond the
  profile's own. Evidence: `scripts/acceptance_controller_settings.ps1`'s legs prove the shared half end to end
  (a `[remap]` row written by Controller Settings is the game's `remap: 1 pad control(s) rebound by the
  Controller Settings profile` line), and `--print-command` is Controller Settings' half of the contract.
- **The General tab's two path rows are stored twice, and only one of the two stores is passed on**
  (Controller Settings B1/B4/B7; measured 2026-10-05, E3). `Save game location` and `DLC location` are written
  by the panel into `[launch] user_data_dir` / `dlc_dir`, which is also what `--dump-general`
  reports; the launch command builds `--user_data_root` / `--dlc_root` from `[settings]
  user_data_root` / `dlc_root` (`controller-settings/src/game_launch.cpp`, `RowValue`). A profile whose two
  halves were made to disagree printed `row dlc_root = (empty)` from the panel while the command line
  carried `--dlc_root="D:\…\game\dlc"`, so a folder picked in the panel is shown by the panel and
  never reaches the game. [launcher-plan.md](../plans/finished/2026-09-27-launcher-plan.md) §11.7 has the reproduction and
  the (small) fix, which belongs with the row's storage rather than with the acceptance run that
  found it. Editing `[settings]` by hand is the current way to make the DLC or save folder travel.
- **R6 mouse mode is reported in the enhancement boot log** as `mouse_ui_nav`; the old unconditional mouse-driver boot message was removed.
- **Controller Settings' declared limits, as of A1/B1/B4/A3/A2 (historical — the application retired
  2026-10-19).** (1) The badge's *Copy the effective value*
  button is reachable by mouse only: a second focusable target per row is a change to the focus
  model, and a pad binding for it belongs with A5; the row can be set to the same value by hand
  from the pad or the keyboard in the meantime. (2) Controller Settings' 200 %-DPI leg is unmeasured —
  the machine that verified A1 runs at 100 %, so DPI-aware layout is scaled but not eyeballed at
  a second step. (3) A successful pick in the folder, import and export dialogs was driven by
  hand (typing the path), not by the observation harness; the open-and-cancel half is scripted.
  (4) A save is explicit: the window size is kept on the way out (A1), and everything a row or a
  badge changed is written when *Save* is pressed, so a change can be reconsidered first — the tab
  strip says "unsaved changes" while one is pending. (5) **The bar's three actions are mouse-only on
  the keyboard**: a pad can launch (`Start`) and leave (`B`, `Back`), but *Save* has no key and the
  bar is not part of any tab's ring — putting it there is a focus-model change, and A5 is the prompt
  that owns "usable with the keyboard only". (6) **A long tooltip loses its tail**: the bar reserves
  two lines and cuts at a word with an ellipsis rather than growing, because the body was given the
  rest of the window before the bar was drawn. (7) **The pad's tuning is fixed**: an 8000 deadzone
  and a 0.45 s/0.12 s repeat, both constants rather than rows (C1 owns making them settings), and
  with two pads attached their state is merged rather than chosen between — which is D17's answer,
  and the bar's button names follow the last pad used, so the hints can change under a user holding
  two pads of different families. (8) **A pad's buttons were pressed by SDL's virtual joystick, not
  by hand**: `--test-pad` is the hook (`controller-settings/src/virtual_pad.h`), a real XInput pad was attached
  and opened throughout but never pressed, so "a hand press on real hardware" is the manual pass's
  (§6 wave 4). (9) A window that is restored or moved reads as the pointer having moved, because the
  pointer's window-relative position changes — the hints then say key names until the pad is used
  again. It is cosmetic and only visible while something resizes the window.

- **RESOLVED 2026-10-19 — the shared generated settings header is gone with the application.**
  Every build directory used to write the same generated settings header
  (`controller-settings/out/generated/settings_table.h`), so a tree configured with different backends
  overwrote the other's copy. The application and its schema target retired with P8b; nothing generates
  a shared source-tree header any more. The original item is kept as the record:
  build to regenerate decides what *every* binary offers — measured on 2026-10-05: the Release tree
  offers `Renderer = d3d12, vulkan`, and a Debug build (which had `REXGLUE_USE_VULKAN=OFF`)
  regenerating the shared file leaves the Release binary offering `d3d12` alone until it is rebuilt.
  The build does not notice, because the custom command's inputs did not change. Workaround: build the
  tree whose backends you want last, or re-run it by hand —
  `rb_blitz_embed_settings.exe --settings controller-settings/config/settings.toml --header controller-settings/out/generated/settings_table.h --backends=d3d12,vulkan`
  — and check with `--dump-layout`, which prints each enum row's choices. Making the header
  per-build-directory is a change to P0.2's contract, not a bug fix. **Mitigated 2026-10-13:** every
  Windows preset now sets `REXGLUE_USE_VULKAN=ON` (it is in `windows-base`), so the two trees offer
  the same `d3d12, vulkan` list and overwriting the shared header changes nothing; the mechanism is
  still there for any future flag that differs between trees.

- **The Renderer row is the build's; what actually renders is the machine's** (Controller Settings D18, B2/B3).
  The row's choices come from CMake (`choices_from = "gpu_backends"`), so Controller Settings can only offer
  what the binary beside it was compiled with — this Release tree offers D3D12 and Vulkan, a
  D3D12-only build offers one — and choosing one is a request the *driver* answers: the game's own
  log is where the answer appears (`DXGI adapter: AMD Radeon(TM) Graphics (vendor 0x1002, device
  0x163F)`, the D3D12 feature table, the shader and pipeline counts), not the row. So a machine whose
  driver rejects a backend fails at boot with the game's own message rather than at the row, and the
  two build trees sharing one generated settings header (the bullet above) can leave the row offering
  a backend the binary in front of you was not built with. Not a bug — enumerating a driver's
  capabilities means doing the GPU work the game does — but it is why a support report needs the
  game's log and `--dump-display` rather than a screenshot of the row.

- **The Debug preset runs the guest route, and Release is still the configuration acceptance
  runs on.** Until 2026-09-29 the Debug preset stopped at the first A on the title screen, on
  the SDK's `XamAlloc_entry` assert — a parameter the implementation never reads. It is not an
  unknown parameter: it is XAM's heap-flag word, and the call that aborted carried
  `flags=0x10000000` (heap selector 1, `HEAP_ZERO`-style bit clear), so the assert only made
  Debug refuse a call Release completes with every assert compiled out. Patch 0007 drops it
  ([bringup-log.md](../history/bringup-log.md) "The Debug preset's assert policy") and Debug now
  walks the whole offline route, launch → a song → results, in 330 s against Release's 315 s.
  Release stays the acceptance configuration: it is the shipped artefact, and the SDK's
  remaining asserts are Debug-only strictness that only a route someone walks can clear.
- Offline services stay honest `STUB`s — `XamVoiceSetMicArrayIdleUsers`,
  `XeKeysSetKey`, `XeKeysAesCbc` are **not** faked to success (B-009 is the one
  deliberate exception, and it is a real implementation, not a fake).
- 32-bit **integer** textures (`num_format = 1`) are converted to *unscaled* integer
  values, not to normalized data, and the first use of each such format is logged
  (`REXGPU_WARN`). The `num_format` bit means here what it means in the SDK's other
  consumers of a number format: in the vertex fetch (`ucode.h`, `is_normalized() {
  return num_format_all == 0; }`) and in the memory export (`SurfaceNumberFormat`
  `kUnsignedInteger`/`kSignedInteger`, which clamp a component to its integer range
  while the fractions are scaled), an integer component reaches the shader as its
  own value. Until 2026-09-30 such a texture failed to create instead — which hides
  the content rather than showing it wrongly, and was kept because no title had been
  seen using it; the log line is what keeps the decision auditable now that the data
  is converted. No run recorded here has taken that path: the fetch constants this
  title samples were `num_format = 0` (the one B-010 decoded, and every conversion the
  runs logged).
- A **corrupt settings payload is loaded as-is.** With
  `B13EBABEBABEBABE\5841122D\00000001\globaloptions\globaloptions` overwritten by
  `0xAB`, the title still reaches the offline menus, logs nothing about the
  content, and neither rejects nor rewrites the file (2026-09-20,
  `scripts/acceptance/acceptance_persistence.ps1 -Only corrupt-payload`). A corrupt content
  **header** (`…\Headers\00000001\globaloptions.header`) is treated differently:
  the title recreates the 1024-byte default payload instead of reading it. Both
  stay non-fatal and leave the other content files alone. Nothing here is a
  bring-up shortcut — it is the title's own validation, which we neither add to
  nor emulate.
- `update:\gen\patch_xbox.hdr` → `0xc000000f`: no title update in this dump, and
  request that retail Blitz makes on every boot. (With an Ultimate payload
  installed this request is re-pointed at the merged `d:` view; see
  [ultimate-compat.md](../tech-guides/ultimate-compat.md).)
- Three key/voice `STUB` warnings at boot.
- Online features (Rock Central sign-in, achievements, leaderboards, challenges, the
  online store — its `dlc_store` browse UI included — and DLC enumeration *by the
  service*) stay unavailable. That is the online half only: packages the user dumps
  load locally from the content root or from the DLC folder ([dlc.md](../tech-guides/dlc.md)). This is **permanent, not a bring-up
  shortcut**: Blitz ships its own offline mode, so restoring online behaviour was
  never required for a playable port, and unblocking it is the community mod's job
  rather than ours. Our obligation is the opposite direction — the community's
  **Rock Band Blitz Ultimate** payload must keep working by drag-and-drop. What that
  means, which hazards an Ultimate payload brings (`update:`/TU5, overlay
  fingerprinting, replaced UI data), and what we refuse to ship are in
  [ultimate-compat.md](../tech-guides/ultimate-compat.md).
- The project is **GPL-2.0-only**, deliberately not "or later": GPL-2.0 is what
  keeps us compatible with the GPL-2.0 Rock Band 3 recompilation project we adapt
  code from. Do not relicense, and do not add GPL-3.0-only or otherwise
  incompatible third-party code ([README.md](../../README.md)).
- Borrowed code must carry provenance. Anything adapted from another project
  keeps its original license, says so in a header comment, and gets a row in the
  provenance table in [rb3-references.md](rb3-references.md) §9.
- The **build** refuses a `game/` that is not the fingerprinted dump, but a
  **runtime** game-data root that differs is only logged, never fatal: an Ultimate
  payload is a supported content variant chosen at launch
  (`--game_data_root`, `--ultimate_mode`), and refusing to start would turn
  compatibility into a bug report. `-DRBBLITZ_ALLOW_MODIFIED_GAME_DATA=ON` relaxes
  the build half for the same case — [build-and-run.md](../tech-guides/build-and-run.md) §3,
  [ultimate-compat.md](../tech-guides/ultimate-compat.md).
- **A corrupt `default.xex` is refused by the loader, and the refusal says which claim does
  not fit.** B-014 was that the runtime identity check can only see an image the loader
  already accepted, so a corrupt copy was the loader's failure and the loader did not say
  so: the first 1 MiB of the recorded image (1,048,576 bytes of 9,023,488) ended the process
  with `0xC0000005`, the loader's own `Loading XEX image: game:\default.xex` as the last line
  written. The identity check stayed where it is; the loader's half is
  [patch 0008](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0008-xex-image-bounds-checks.patch). Every offset and
  length a XEX header supplies — the header size, the optional-header table, the security
  info and its page descriptors, the file format info and the block table of a
  basic-compressed image — is checked against the image's own length before anything reads
  through it, and the module loader refuses a file too short to hold a signature or to map.
  Three shapes, one line each, no identity line and a non-zero exit
  ([scripts/acceptance/acceptance_wrong_data.ps1](../../scripts/acceptance/acceptance_wrong_data.ps1)):
  `truncated` (1 MiB) → `Refusing damaged XEX image …: its block table describes 9011200
  bytes of image data, the image holds 1036288 after its 12288-byte header`; `short` (2 KiB)
  → `its header claims 12288 bytes, the image holds 2048`; `empty` → `Failed to map … (0
  bytes) for module game:\default.xex`. Two standing limits: a **normal**-compressed image
  (`compression_type = 2`, which neither this title nor the Ultimate payload's own image is)
  describes its data as a chain in which each block names the length of the next, so it
  cannot be summed before it is read and a truncated one still walks the SDK's original
  de-block loop; and a refused boot ends with exit `0xC0000374` rather than 1, because the
  only path that runs the SDK's post-`Setup` teardown is the failure path (a normal exit
  hard-exits by design) and that teardown corrupts the heap — reproducible with a failure
  patch 0008 does not touch, `--game_data_root` pointing at an empty directory, which logs
  `Entrypoint XEX not found` and exits the same way. The build gate stays the half that
  covers the build — [bringup-log.md](../history/bringup-log.md) B-014.
| **The one-file release model's standing limits (2026-10-15)** | **(1) Nothing is published yet**: the repository has no releases, so the setup executable is built by hand (`installer\build.ps1`) until the first release is cut. **(2) `.github/workflows/builds.yml` has never run**: it needs a self-hosted Windows runner with `game/default.xex`, which is deliberately not in the repository, so the tag → release path is an intention until it does. **(3) The setup executable's caption is not asserted unattended**: it asks "… is already installed. Install it again?" before it shows a page on any machine that has the game, and an answer of No ends the run, so `scripts/acceptance/acceptance_product_titles.ps1` skips it and prints that reason. **(4) The updater executable is dormant**: the single file it installs from (`update.toml`) is no longer published, because a release publishes one file, and nothing starts it since Controller Settings stopped checking for updates. | [release-model.md](../plans/finished/2026-10-15-release-model.md) |

## Shutdown packet cancellation diagnostics (2026-11-18)

Open diagnostic limitation, observed on Windows AMD64 during v0.11 acceptance:
GPU packet recovery can report failed indirect packets and primary-ring resyncs
after `title_stopping`. `WAIT_REG_MEM` returns false when the command worker is
cancelled; recovery currently treats that result as packet failure. Graphics
detach joins the worker before clearing physical-memory pointers, and title
teardown detaches graphics before releasing guest memory. The reviewed save,
persistence and backend song runs finish cleanly after this shutdown-only
pattern; they do not demonstrate a guest-memory lifetime violation.

Cancellation should propagate without consuming the malformed-packet recovery
budget or executing later packets, while preserving primary-buffer cleanup.
That correction belongs to the packet-recovery patch and is not implemented by
the title's window/music handoff changes. Errors before stopping require their
own investigation; log ordering alone is insufficient to classify them as
cancellation. Evidence and scope are recorded in the
[v0.11 migration plan](../plans/finished/2026-11-17-rexglue-v0.11-migration-plan.md).


## Startup asynchronous-pipeline guard (v0.11, 2026-11-18)

Open policy migration limitation: the legacy synchronous-startup guard inspects
`gpu.xenos.async_shader_compilation` in `BeforeGraphicsSetup`, before the v0.11
driver registers that setting. Inspection has no active value at that boundary,
so the guard does not arm. The settled caller/default asynchronous setting
remains active. Queued profile, file and CLI values still apply at registration;
this limitation does not discard explicit configuration or disable async work.

Existing r25 Windows D3D12, Vulkan and forwarding routes record async enabled,
boot, song/results and clean close. That coverage does not prove every early
title draw appears. Any required synchronous-startup correction needs an
initialized-driver/pre-launch boundary and bounded preference restoration.
It is separate from enabling performance mechanisms. Exact source lifecycle and
retained logs are recorded in `out/rexglue-migration/v011-gpu-gains-audit-r1.md`
and the [migration plan](../plans/finished/2026-11-17-rexglue-v0.11-migration-plan.md).


## v0.11 performance parity remains open (2026-11-18)

The historical first matched Windows AMD64 Vulkan pair completes Ultimate One
Week on both SDKs, but does not show a performance gain. Guest throughput is
about 55.5 iterations/s on both. The forward-enabled v0.11 build uses 14.77%
more sampled game CPU time, while non-game CPU activity also increases. The old
capture uses GDI copy presentation and the new one uses DXGI flip; per-present
frame/GPU distributions cannot establish equivalent displayed-frame behavior.
Missing display durations do not identify dropped frames. One pair cannot
establish a repeatable regression or isolate stack forwarding. Debug
logging/tracing and native driver-cache state limit that historical comparison.

The later INFO-log, trace-off Vulkan comparison uses matched FIFO presentation,
1280x720, 1x scale and native MSAA. Its one completed warm pair changes guest
throughput from 40.0347 to 54.8249 iterations/s (+36.943%), and sampled process
CPU cost from 52.53125 to 45.8125 CPU-seconds (-12.790%). Concurrent non-game CPU
activity also falls, from 11.788% to 8.479% of machine capacity. Cold seeds show
the same throughput direction, without proving warm repeatability. The two
completed normal-log D3D12 pairs show about 1-2% lower guest throughput and
opposite CPU-cost changes. These measurements establish neither a universal
regression nor an across-the-board gain. SDK presentation architectures produce
different host-row units even when PresentMon classifications match; those
rows cannot substitute for guest throughput or equivalent displayed frames.

Production adopts SDK commit `a3e1d82678ca20d68d4837a8e9ee4652ff073745` with the
reviewed 65-patch stack and promoted title integration. Production adoption is
an integration decision, not proof of performance parity. The fresh Windows AMD64 production source-SDK configure and release build
pass with D3D12 and Vulkan enabled. Formal
repeated performance, native platform and package gates remain open. Exact scope,
raw evidence and results are recorded in the
[migration plan](../plans/finished/2026-11-17-rexglue-v0.11-migration-plan.md).

## Deferred graphics-preference ownership (v0.11, 2026-11-18)

Open, source-confirmed startup defect: saved graphics preferences can be queued
before their driver-owned settings register. Registration applies the queued
title-layer values, but `SettingsBoot::WriteCvar` does not retain their accepted
intent in `applied_`. `FinishInit` can consequently classify a saved preference,
including anti-aliasing, as externally controlled and lock its settings row.
Equal saved/default values are affected because registration still records the
title layer. A correction must also distinguish that layer from a matching
value supplied by a developer file or CLI, which must retain external priority.

The correction and focused host regression remain proposals; no runtime fix or
verified UI reproduction is claimed. This ownership defect is separate from the
asynchronous-startup guard above and the shutdown packet-cancellation diagnostic
limitation. Source findings and proposal artifacts are recorded in the
[migration plan](../plans/finished/2026-11-17-rexglue-v0.11-migration-plan.md).

## Song management (2026-11-29)

Landscape management's live scene, controller and pointer focus, package
inspection, and deletion followed by in-game Refresh need owner acceptance.
A package with an active mount or open stream can refuse deletion. Prepared
packages sourced from standalone archives still have a disabled Delete action.
Portrait continues to use its existing layout, with legacy offer-only deletion
requests refused until exact source confirmation is available there.
