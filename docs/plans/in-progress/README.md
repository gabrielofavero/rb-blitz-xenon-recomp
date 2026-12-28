# In-progress plans

Plans that are actively being worked. A plan moves here from [`../todo/`](../todo/) when work starts
and leaves for [`../finished/`](../finished/) when it is delivered — one `git mv`, keeping its
`YYYY-MM-DD-` prefix.

The [Windows song-selection performance plan](2026-12-28-windows-song-selection-performance-plan.md)
tracks desktop interface cadence, archive read-ahead, preview I/O and matched Windows captures.

The [DLC startup and progress plan](2026-12-26-dlc-startup-and-progress-plan.md)
tracks the Windows baseline, a single discovery bar, and format parity for any
scanner replacement.

The [Windows integrated graphics performance plan](2026-12-25-windows-integrated-performance-plan.md)
tracks renderer comparison, equivalent-output memory work and Windows frame and audio scheduling.

The [Android and Quest performance plan](2026-12-21-android-quest-performance-plan.md) tracks
physical-device frame pacing, Vulkan queue contention, shader preparation and sustainable gameplay.

The [graphics and display settings plan](2026-12-13-graphics-display-live-apply.md) tracks
settings changes at the renderer and desktop window boundaries.

The [mobile auto-orientation plan](2026-12-05-mobile-auto-orientation-plan.md)
tracks OS window geometry, rotation through the guest and Vulkan presenter,
guest panel layout, and macOS and device qualification.

The [translation plan](2026-11-29-translation-plan.md) tracks six source catalogs,
native guest locale records, the Startup language selector, and outstanding acceptance checks.

The [Android release record](../finished/2026-11-29-android-release-plan.md) covers native
bring-up, emulator checks, physical-device acceptance, and the public ARM64 APK.

The [core game performance plan](2026-11-29-cross-platform-performance-plan.md)
tracks shared renderer and guest work and remaining platform qualification.
See the finished [Windows x64 delivery](../finished/2026-12-02-windows-performance-plan.md)
for the automatic settings and validation.

The [Apple performance plan](2026-11-26-apple-performance-plan.md) tracks
MoltenVK qualification, memory headroom and sustained frame cadence on Mac
and iPhone.

The [Xbox first-launch importer plan](2026-12-03-xbox-first-launch-importer-plan.md)
tracks the importer AppX, optional Ultimate setup, and console acceptance. The
[Xbox Dev Mode port record](../finished/2026-11-25-xbox-dev-mode-release-plan.md)
covers the x64 UWP toolchain, platform probe, and private bundled game.

The [RhythmVerse download queue plan](2026-12-03-rhythmverse-download-queue-plan.md)
covers parallel downloads, persistent history, native song refresh, and gameplay scheduling.

The [custom loading texts plan](2026-11-17-custom-loading-texts-plan.md) tracks the loading
message inventory, the guest tip chooser and selective input-specific replacements.

The [mobile adaptive render scale plan](../finished/2026-11-27-mobile-adaptive-render-scale-plan.md)
tracks iOS Render Scale modes, the native Manual confirmation and the device evidence
required before automatic tiers can change during a session.

The [ReXGlue v0.11.0 migration](../finished/2026-11-17-rexglue-v0.11-migration-plan.md) started
on 2026-11-17. Production now pins SDK commit
`a3e1d82678ca20d68d4837a8e9ee4652ff073745` with the reviewed 65-patch stack and
promoted title integration. The fresh Windows AMD64 production source-SDK
configure and release build pass with D3D12 and Vulkan enabled. Limited Windows comparisons do not establish
repeatable performance parity or an across-the-board gain. Native platform,
package and formal performance gates remain open, so the plan stays in progress.

The [resolution and scale expansion plan](../finished/2026-10-19-resolution-scale-expansion-plan.md) moved here
on 2026-11-10. Auto, fixed 16:9 presets, planner bounds and the 2560×1080 boot are recorded as done;
the former 4:3 and diagnostic-choice work is superseded. The 3840×1600 Auto path now passes a
Windows release build and focused tests; its guest visuals and scale-4/32:9 game validation remain
open for beta testers with matching displays.

The [Linux release plan](2026-11-09-linux-release-plan.md) tracks the native x86-64 build,
ELF dependency inventory, `.deb`/`.rpm` packaging, and installed play validation.

Song Load Guard **finished on 2026-10-26** and moved to
[`2026-10-13-load-guard.md`](../finished/2026-10-13-load-guard.md).
The owner confirmed fatal-load recovery, Can't Hold Us playback, 30s timeout/dialog,
restored background music and subsequent playback. The final external-restart
design supersedes same-process cancellation. Its five parts preserve the earlier
records, so these old citations still resolve:

| Old document | Now |
| --- | --- |
| `2026-10-13-load-guard-findings.md` | [`2026-10-13-load-guard.md`](../finished/2026-10-13-load-guard.md) part 1 |
| `2026-10-13-load-guard-prompts.md` | [`2026-10-13-load-guard.md`](../finished/2026-10-13-load-guard.md) part 2 |
| `2026-10-25-load-guard-runtime-findings.md` | [`2026-10-13-load-guard.md`](../finished/2026-10-13-load-guard.md) part 3 |

The RhythmVerse plan is now filed under [`finished/`](../finished/) as
[`2026-10-13-rhythmverse-store-plan.md`](../finished/2026-10-13-rhythmverse-store-plan.md) —
the RhythmVerse customs catalogue inside the retail DOWNLOAD CONTENT store (P0 → P6 → P1 → P2 → P3 →
P4 → P5 → P7 → P8). It **finished on 2026-10-22** — its acceptance harness is green in all four legs
on one build (`out/store-acceptance/p8-final/`, 69 steps, 0 failures) — and was **reopened the same
day** for the owner's pass: **§9** carries fourteen prompts, **P9-1 … P9-14**, one per adjustment
(the master switch's default and its restart prompt, the settings reorganisation, the store's labels
and footer, the LT/RT tabs on Your Songs, the boot warm-up with its offline popup, the move to the
title's own keyboard search, the two main-menu/refresh row renames of P9-12, P9-13's
charter/release-date/audio-type/download block in the details page's download box, and P9-14's
A Refresh on the download toast, landed 2026-10-24 and still owing its same-session boot). Those
prompts are owed; the records in §5 are what shipped before the pass, and the P8 close-out record still
says which rows were measured by a probe rather than by the harness.

The shader-cache program was delivered 2026-10-25 and moved to
[`../finished/2026-10-10-shader-cache-plan.md`](../finished/2026-10-10-shader-cache-plan.md).
P0-P9 implementation and packaging are complete; the unproven installed UI,
dynamic coverage and hardware gates remain explicit in
[`../../engine/shader-cache.md`](../../engine/shader-cache.md) parts 8-9 and the backlog.

The most recent plan before it,
[`2026-10-19-interface-gameplay-mapping-restructure-plan.md`](../finished/2026-10-19-interface-gameplay-mapping-restructure-plan.md) —
Interface Mapping versus always-on Gameplay Mapping, preset-aware controller defaults, inferred
Custom, the 3→1 listening countdown, row-level binding text, and new Mouse & Keyboard defaults —
was delivered on 2026-10-20: P1–P5 all landed, ending with the countdown and the live proof.

The in-game settings program outgrew the plan format and lives with its subject; its live tracker is
[`../../settings/status.md`](../../settings/status.md).

The Button Layout plan closed at the owner's request on 2026-11-06 and moved to
[`../finished/2026-10-19-button-layout-hotswap-plan.md`](../finished/2026-10-19-button-layout-hotswap-plan.md).
Its remaining UI checks are independent follow-up, with unverified routes recorded there.

See [`../README.md`](../README.md) for the status taxonomy.

Binding rows are now implemented in the guest, and the plan moved to `finished/`;
gameplay verification is deferred at the owner's request. See
[`2026-10-22-in-game-binding-rows-plan.md`](../finished/2026-10-22-in-game-binding-rows-plan.md).

The [desktop render-settings plan](../finished/2026-11-15-desktop-render-settings-plan.md)
was delivered on 2026-11-15: separate Aspect Ratio and Render Scale controls,
legacy migration, the native Release build, nine focused tests, SDK replay and a
full-song 16:10 M1 aspect gate passed. The owner stopped further launches before
authored settings save/restart was observed; the finished record keeps that exact
manual gate unverified.
