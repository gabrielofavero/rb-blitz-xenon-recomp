# Documentation

Where everything lives, and where to start. Reorganized 2026-10-14: the flat pile of top-level docs
became topic folders, and the sixteen `in-game-settings-*.md` records were consolidated into six
documents under [`settings/`](settings).

## Layout

| Folder | What lives there |
| --- | --- |
| [`user-guides/`](user-guides) | Player guides for using Blitz and adding songs. |
| [`tech-guides/`](tech-guides) | Build, packaging, asset extraction, DLC internals, toolchain and Ultimate compatibility. |
| [`reference/`](reference) | Standing records: open issues and accepted limitations, the guest image's symbols, and the RB3/RB3DX mining notes. |
| [`engine/`](engine) | How the recompiled guest actually behaves — per-subsystem studies plus the standing diagnostics harness. Start at [`engine/README.md`](engine/README.md). |
| [`settings/`](settings) | The in-game settings / Help & Options program: plan, frozen contracts, architecture, surfaces, graphics, and the live status. Start at [`settings/status.md`](settings/status.md). |
| [`plans/`](plans) | Dated work plans, filed by status (`todo/`, `in-progress/`, `finished/`, `cancelled/`). See [`plans/README.md`](plans/README.md). |
| [`history/`](history) | The append-only bring-up log ([`history/bringup-log.md`](history/bringup-log.md), indexed by [`history/README.md`](history/README.md)). |
| [`rythmverse-responses/`](rythmverse-responses) | Raw RhythmVerse API captures (JSON fixtures) consumed by the store plan. |

## Start here

| If you want to… | Read |
| --- | --- |
| build a private iPhone/iPad IPA | [`installer/ios/README.md`](../installer/ios/README.md) and [iOS plan](plans/finished/2026-11-16-ios-cli-installer-plan.md) |
| build or qualify an Android APK | [Android build and acceptance](../installer/android/README.md) |
| build or boot on Windows, Linux, macOS, or iOS; capture a log | [`guides/build-and-run.md`](tech-guides/build-and-run.md) |
| use the dev scripts and desktop mobile preview | [`scripts/dev/README.md`](../scripts/dev/README.md) |
| know what is broken on purpose vs by accident | [`reference/known-issues.md`](reference/known-issues.md) |
| know what is being worked on right now | [`settings/status.md`](settings/status.md), [native-aspect resolutions](plans/finished/2026-11-18-native-aspect-resolution-policy.md), and [`plans/todo/`](plans/todo) |
| understand a menu, a toggle, or the HUD | [`engine/`](engine) |
| work on the settings screen, the store, or a resolution | [`settings/`](settings) |
| ship a build | [`guides/distributable.md`](tech-guides/distributable.md) |
| know why the toolchain is pinned | [`guides/toolchain.md`](tech-guides/toolchain.md) |
| find a platform optimization and its validation evidence | [Platform-specific optimizations](performance/platform-optimizations.md) |

## Conventions

- **Plans are dated.** A plan is `YYYY-MM-DD-<name>.md`, using the date the document itself states,
  otherwise the date it was first added. It lives in `plans/todo/` until work starts, then
  `plans/in-progress/`, then `plans/finished/` — or `plans/cancelled/` if it was abandoned.
  Moving a plan is one `git mv`; the date prefix stays.
- **Merged documents list their sources.** When several records are consolidated into one, the new
  document carries a `## Sources` table naming the originals, and each consolidated part keeps the
  original document's section numbers so existing citations still resolve.
- **Docs are a lab notebook.** Measurements carry dates and the evidence path they came from
  (`out/_swap/...`), and anything unproven says so.
- **No machine paths in tracked files.** Use `<checkout>`, `<home>`, or a neutral example such as
  `D:\Songs`. Build output (`out/`, `installer/out/`) and dumped game data (`game/`) are local.

### Project change rules

Keep four layers separate: read-only, fingerprinted local `game/` input; the vendored SDK;
regenerated code; and project code containing Blitz-specific manifests, hooks, patches
and diagnostics. Generic Xbox 360 behavior fixes belong in [the SDK](../rexglue-sdk/README.md).
Prefer a corrected boundary or hint,
then an existing SDK implementation, a whole-function hook, a named data/code
patch, a mid-ASM hook, and finally a downstream SDK change. Record the guest address,
observed failure, intended behavior and evidence for each hook or patch.

Record chronology in [`history/bringup-log.md`](history/bringup-log.md), standing
limits in [`reference/known-issues.md`](reference/known-issues.md), proved symbols
in [`reference/symbols.md`](reference/symbols.md), and cross-project findings in
[`reference/rb3-references.md`](reference/rb3-references.md). Correct the record
that made a claim when a measurement disproves it. Online services remain a
permanent non-goal; installed Ultimate payload compatibility is required.

## Changing these docs

The workflow is a skill: [`.github/skills/documentation/SKILL.md`](../.github/skills/documentation/SKILL.md)
(also `/documentation`). It covers where a document belongs, what each kind must contain, and how to
move, merge, split or retire one — including the script that re-points the references in code
comments. Verify a change with:

```powershell
python .github/skills/documentation/scripts/check_docs.py
```

It checks broken links, stale `docs/...` mentions, plan naming and placement, machine paths, line
endings and orphaned documents. Auditing without editing is the read-only `docs-auditor` agent
(roster: [`../.github/agents/README.md`](../.github/agents/README.md)).

## Index

### Current settings delivery

[Mobile auto-orientation plan](plans/finished/2026-12-05-mobile-auto-orientation-plan.md) covers live
iOS and Android rotation, gameplay and interface layout, and resize memory validation.

[Portrait gameplay rendering and recovery dialogs](plans/finished/2026-11-26-portrait-gameplay-rendering.md)
records narrow gameplay targets, matching culling/touch mapping and the readable modal recovery action.

[Interface rendering memory](plans/finished/2026-11-26-interface-render-memory.md)
records compact scaled-resolve backing, authored portrait targets and allocation recovery.

[Native render scale and pointer controls](plans/finished/2026-11-26-native-render-scale.md) records native pixel semantics, device quality tiers and startup allocation.

[Portrait screen coverage](plans/finished/2026-11-23-portrait-screen-coverage-plan.md)
maps existing adaptations, missing screens, conditional routes, and remaining acceptance.

[Portrait UI alignment](plans/finished/2026-11-19-portrait-ui-alignment.md) tracks
footer styling, title placement, calibration presentation and preset hover.

[Feature-focused settings and restore profiles](settings/menu.md#current-organization-2026-11-17)
documents the menu reorganization and Recommended/Vanilla profiles; validation is
in the [settings status](settings/status.md#feature-focused-settings-and-restore-profiles-2026-11-17).

### Guides

| Document | What it is |
| --- | --- |
| [`guides/build-and-run.md`](tech-guides/build-and-run.md) | Dependency setup, toolchain prerequisites, configure/build/rebuild, the game-data and toolchain gates, running the title, the two graphics backends, capturing a log. |
| [`guides/toolchain.md`](tech-guides/toolchain.md) | The frozen toolchain record: why it is frozen, what the check does, what it covers and what it does not. |
| [`guides/distributable.md`](tech-guides/distributable.md) | What the distributable payload is, what must never ship, and the audit that proves it. |
| [`guides/assets.md`](tech-guides/assets.md) | What the title ships, how to extract it, where assets land, and the MILO/DTB/texture format notes. |
| [`user-guides/dlc-compatibility.md`](user-guides/dlc-compatibility.md) | How to add each supported DLC format and organize RAP files. |
| [`tech-guides/dlc.md`](tech-guides/dlc.md) | How the guest discovers DLC, where packages go, the library enumeration cache, and what a large library costs a boot. |
| [`guides/ultimate-compat.md`](tech-guides/ultimate-compat.md) | Vanilla vs Rock Band Blitz Ultimate: the content-variant policy, install route, and the 12-byte executable delta. |

### Reference

| Document | What it is |
| --- | --- |
| [`reference/known-issues.md`](reference/known-issues.md) | Open issues and limitations accepted by design. |
| [`reference/symbols.md`](reference/symbols.md) | The guest image inventory: identity, sections, imports, named symbols, jump tables, exception handling. |
| [`reference/rb3-references.md`](reference/rb3-references.md) | Mining the RB3/RB3DX projects: how hooking works in this SDK, the `[[midasm_hook]]` route, the port catalogue, and the borrowing rules. |

### Engine

See [`engine/README.md`](engine/README.md) for the per-document summary.

| Document | What it is |
| --- | --- |
| [`engine/main-menu.md`](engine/main-menu.md) | The main menu: its option list, file, loader, label, offline prompts, refresh row, and background music. |
| [`engine/toggles.md`](engine/toggles.md) | Every enhancement toggle: what it does, its faithful (off) behaviour, and where it is implemented. |
| [`engine/input-flow.md`](engine/input-flow.md) | Native menu mouse and wheel navigation (R6): the retail path, the remap, and the checks. |
| [`engine/loading-cancel.md`](engine/loading-cancel.md) | Why a song load that never finishes cannot be cancelled yet, and what was measured trying. |
| [`engine/diagnostics.md`](engine/diagnostics.md) | The two standing instruments: the runtime probe overlay and the UI-state observer. |
| [`engine/shader-cache.md`](engine/shader-cache.md) | Shader source resolution, pipeline catalogues, native caches, the post-A preparation gate, and the developer Shader Run workflow. |
| [`engine/messages.md`](engine/messages.md) | The retail Messages screen: its record, the `InboxProvider`/`InboxMessage` objects and addresses, the empty-state tokens, the bottom-bar inline help, and the row-icon set with converted PNGs. |

### Settings

| Document | What it is |
| --- | --- |
| [`settings/status.md`](settings/status.md) | **The live record**: what ships, the owner punch list, every open item by package, the black-startup post-mortem, the earlier handover. |
| [`settings/plan.md`](settings/plan.md) | The master plan: requirements, the merged menu's row-by-row specification, storage and precedence, the package sequence. |
| [`settings/contracts.md`](settings/contracts.md) | The frozen contracts (P0): identifier/value/descriptor shapes, state model, file shapes, migration, file ownership, Controller Settings dev gate. |
| [`settings/architecture.md`](settings/architecture.md) | How it is built: the guest bridge, the panel/list API, storage and service, boot wiring, the Ultimate provider adapter, hot apply and restart. |
| [`settings/menu.md`](settings/menu.md) | The surfaces: the merged Help & Options screen, menu compatibility (hide list, pool, rename), Controller Settings, and the installer's folder pages. |
| [`settings/graphics.md`](settings/graphics.md) | Resolution and graphics: what the title can actually render, the capability/policy rules, and what a non-16:9 frame costs. |

The layout rules for a settings row or page — which control a setting gets, the six-visible-rows page
budget, and the row-text budget — are a skill:
[`.github/skills/in-game-settings/SKILL.md`](../.github/skills/in-game-settings/SKILL.md) (also
`/in-game-settings`).

### Plans

#### Public test program · Planning, 2027-01-02

| Plan | Deliverable |
| --- | --- |
| [Public test readiness](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-1-public-test-readiness.md) | Start here. Evidence rules, the GTX 970 reference PC, acceptance budgets and the public test decision. |
| [Engine boundaries and rollback](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-2-engine-boundaries.md) | SDK maintenance, graphics policy ownership, allocation recovery and rollback tests. |
| [Rhythm, audio and frame delivery](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-3-rhythm-and-frame-delivery.md) | Frame stalls, audio continuity, input timing, library previews and first-note reliability. |
| [Renderer replacement trial](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-4-renderer-replacement-trial.md) | Profile one costly operation group and prove parity and whole-frame savings before adoption. |
| [Device efficiency and recovery](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md) | Independent integrated GPU, Xbox, iOS, Android and Quest qualification. |

#### Platform and feature records

The [Xbox Dev Mode port record](plans/finished/2026-11-25-xbox-dev-mode-release-plan.md)
covers the UWP probe, runtime port, private bundle, DLC storage, and native
compilation research. The [first-launch importer plan](plans/finished/2026-12-03-xbox-first-launch-importer-plan.md)
tracks the separate importer AppX, first-run setup, and hardware acceptance.

The [iOS importer plan](plans/finished/2026-11-16-ios-importer-plan.md) tracks
the separate first-launch Files importer, optional Ultimate setup and asset-free
IPA build; the original bundled-assets route remains available.

| Document | Status |
| --- | --- |
| [Xbox live resize and graphics preparation](plans/finished/2026-12-26-xbox-resize-and-preparation.md) | Delivered. Importer 1.0.15.0 installed. Console promotion, overlap, and post-content timings remain open. |
| [Xbox render memory and adaptive resize](plans/finished/2026-12-27-xbox-render-memory-and-resize.md) | Code and host validation complete. Xbox crash, resize cadence, and sustained resolution remain to be verified on hardware. |
| [Xbox Results recovery, resize cadence, and 4K headroom](plans/cancelled/2026-12-27-xbox-results-and-4k-headroom.md) | Cancelled 2027-01-02. Measurements retained for [device qualification](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md). |
| [Xbox Dev Mode startup and settings](plans/finished/2026-12-26-xbox-dev-mode-startup-and-settings.md) | Delivered. Importer 1.0.14.0 installed. Console mode switching, DLC timings, and startup appearance remain open. |
| [Live Achievements & Unlocks](plans/finished/2026-12-13-live-achievements-and-unlocks.md) | Delivered. Same-session settings in Retail and Ultimate, Windows release and 19 focused host suites. Game acceptance remains open. |
| [Gameplay settings without a game restart](plans/finished/2026-12-13-gameplay-settings-live-apply.md) | Delivered. Timing, camera, track and scenery settings apply on the next song or retry. Windows Release and focused suites passed. |
| [Graphics and display settings without a game restart](plans/finished/2026-12-13-graphics-display-live-apply.md) | Historical. Renderer options, Force 16:9 and desktop orientation. |
| [Windows song-selection performance](plans/finished/2026-12-28-windows-song-selection-performance-plan.md) | Historical. Desktop cadence safeguard, archive read-ahead and matched library captures. |
| [DLC startup and progress](plans/finished/2026-12-26-dlc-startup-and-progress-plan.md) | Historical. Faster discovery, one native progress bar, and format parity for any scanner replacement. |
| [End-to-end testing](plans/todo/2026-12-13-end-to-end-testing-plan.md) | Planning. Automated full-song, settings, and input coverage for every target, with opt-in execution. |
| [Portable desktop packages](plans/todo/2026-12-28-portable-builds-and-auto-update-plan.md) | Planning. Windows ZIP, Linux tarball, macOS DMG, portable data, first-launch import, and Advanced recovery. |
| [Windows x64 performance](plans/finished/2026-12-02-windows-performance-plan.md) | Delivered. Automatic upload cache and stencil settings, matched D3D12 and Vulkan measurements, rollback, and Retail validation. |
| [Windows integrated graphics performance](plans/cancelled/2026-12-25-windows-integrated-performance-plan.md) | Cancelled 2027-01-02. Measurements retained for [device qualification](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md). |
| [Core game performance](plans/finished/2026-11-29-cross-platform-performance-plan.md) | Shared Vulkan/D3D12 refactors, renderer experiments, and remaining platform qualification. |
| [RhythmVerse download queue](plans/finished/2026-12-03-rhythmverse-download-queue-plan.md) | Planned concurrent downloads, persistent queue and history, deferred song refresh, and gameplay scheduling. |
| [Mobile installer parity](plans/finished/2026-12-04-mobile-installer-parity-plan.md) | Mobile Ultimate menus, Android setup, and launcher recovery. Device acceptance is pending. |
| [Mobile performance modes](plans/finished/2026-12-04-mobile-performance-modes-plan.md) | Live iOS and Android rendering targets, performance overlay, and launcher recovery. Device acceptance is pending. |
| [iOS adaptive resize admission](plans/finished/2026-12-04-ios-adaptive-resize-admission-plan.md) | Vulkan memory accounting, promotion cadence and thermal settling. Signed-device acceptance is pending. |
| [Android and Quest performance](plans/cancelled/2026-12-21-android-quest-performance-plan.md) | Cancelled 2027-01-02. Measurements retained for [device qualification](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md). |
| [Android release](plans/finished/2026-11-29-android-release-plan.md) | Native runtime, first-launch asset import, emulator testing, and signed ARM64 APK qualification. |
| [Android runtime optimization](plans/finished/2026-12-12-android-runtime-optimization-plan.md) | On-demand Vulkan resolve storage, cached startup work, fewer GPU copies, and Android audio and scheduling. The ARM64 importer APK is available for device testing. |
| [Ultimate and recomp translations](plans/finished/2026-11-29-translation-plan.md) | Six catalogs, automatic system language, the Startup selector, and the remaining coverage and acceptance checks. |
| [`plans/finished/2026-11-28-shader-run-plan.md`](plans/finished/2026-11-28-shader-run-plan.md) | Windows shader discovery pilot, deterministic Point Doubler, and verified Vulkan startup replay. |
| [`plans/finished/2026-11-27-mobile-adaptive-render-scale-plan.md`](plans/finished/2026-11-27-mobile-adaptive-render-scale-plan.md) | iOS Render Scale modes, Manual confirmation, frame capture and device rollout gates. |
| [Apple performance](plans/finished/2026-11-26-apple-performance-plan.md) | MoltenVK upload, attachment and frame-cadence measurements on macOS and iOS. |
| [iOS and iPadOS performance and thermal optimization](plans/cancelled/2026-12-26-ios-performance-thermal-plan.md) | Cancelled 2027-01-02. Measurements retained for [device qualification](plans/todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md). |
| [Mobile workload optimizations](plans/finished/2026-12-15-mobile-workload-plan.md) | Equivalent-output Vulkan, ARM64 guest, shader and audio work on iOS and Android. |
| [`plans/in-progress/2026-11-17-rexglue-v0.11-migration-plan.md`](plans/finished/2026-11-17-rexglue-v0.11-migration-plan.md) | In progress: production adopts ReXGlue v0.11.0 at `a3e1d826` with 65 patches and promoted title integration. Production rebuild is pending; native platform/package and formal performance gates remain open. Limited Windows comparisons establish no universal gain or regression. |
| [Custom loading texts](plans/in-progress/2026-11-17-custom-loading-texts-plan.md) | In progress. Loading-message inventory and guest tip selection, followed by selective JSON replacements with inline action images and live input variants. |
| [`plans/finished/2026-11-15-rexglue-patch-refactoring-plan.md`](plans/finished/2026-11-15-rexglue-patch-refactoring-plan.md) | Delivered 2026-11-17: 87 to 71 SDK patches, confirmed unused-code retirement, seven byte-equivalent consolidation families, shared replay engine and push/PR CI. Release build and 31 affected suites pass; native platform/UI gates remain unverified. |
| [`plans/finished/2026-11-15-desktop-render-settings-plan.md`](plans/finished/2026-11-15-desktop-render-settings-plan.md) | Delivered 2026-11-15: separate Aspect Ratio and Render Scale, legacy migration, bounded automatic recommendation and aspect-correct native-scale M1 gameplay. Release build, nine tests and SDK replay pass; authored settings save/restart remains unverified after the owner stopped launches. |
| [`plans/in-progress/2026-10-26-in-game-song-management-plan.md`](plans/finished/2026-10-26-in-game-song-management-plan.md) | Landscape My Songs and RhythmVerse management, hidden-song visibility, exact package deletion, DLC dates and load recovery. |
| [`plans/todo/2026-10-31-engine-compatibility-closeout-plan.md`](plans/todo/2026-10-31-engine-compatibility-closeout-plan.md) | Planning only: scripted Ultimate acceptance, shader release evidence, compile-trace counts and selective engine knowledge porting. |
| [`plans/todo/2026-10-31-content-and-music-closeout-plan.md`](plans/todo/2026-10-31-content-and-music-closeout-plan.md) | Planning only: DLC list, same-session store refresh, Search header and menu-music routes. |
| [`plans/todo/2026-10-31-runtime-ui-acceptance-plan.md`](plans/todo/2026-10-31-runtime-ui-acceptance-plan.md) | Planning only: HUD, settings restart/recovery, Load Guard and live input acceptance. |
| [`plans/finished/2026-10-26-extra-song-formats-plan.md`](plans/finished/2026-10-26-extra-song-formats-plan.md) | Delivered 2026-11-29. Automatic discovery and playback for compatible PC folders and archives, extracted PS3 DLC, and custom and licensed PS3 PKGs. The plan records the Windows retest and remaining coverage. |
| [`plans/finished/2026-10-29-ui-pixel-imperfections-investigation-plan.md`](plans/finished/2026-10-29-ui-pixel-imperfections-investigation-plan.md) | Delivered 2026-11-29. Scaled resolve fill preserves the interior tile samples in menu text and stars. Windows D3D12 and Vulkan capture matrices passed. |
| [`plans/finished/2026-11-02-icon-rendering-quality-investigation-plan.md`](plans/finished/2026-11-02-icon-rendering-quality-investigation-plan.md) | Finished investigation: refined BC3, premultiplied mips, a shared private 1024 atlas and modest guest icon sizing improve captured keycaps while preserving the current style. The owner's full visual target remains unmet; the plan records the technical ceiling and rejected variants. |
| [`plans/finished/2026-09-27-launcher-plan.md`](plans/finished/2026-09-27-launcher-plan.md) | Controller Settings' own plan; 27 prompts built, with the residual hand-check list. |
| [`plans/finished/2026-10-03-customization-plan.md`](plans/finished/2026-10-03-customization-plan.md) | The guest-side enhancement research plan that produced `engine/` and the toggle registry. |
| [`plans/finished/2026-10-09-save-persistence-findings.md`](plans/finished/2026-10-09-save-persistence-findings.md) | Why offline saves did not persist, the fix, and the evidence. |
| [`plans/cancelled/2026-10-10-song-cache-plan.md`](plans/cancelled/2026-10-10-song-cache-plan.md) | Historical cache and refresh plan; the persisted host cache was retired after matched measurements, while scan threads and native Refresh Songs remain. |
| [`plans/finished/2026-10-13-rhythmverse-store-plan.md`](plans/finished/2026-10-13-rhythmverse-store-plan.md) | The RhythmVerse customs catalogue inside the retail DOWNLOAD CONTENT screens: the API client and link/byte policy (P0), the settings rows plus the in-process snapshot (P6), the *RhythmVerse Customs* entry (P1), the fetch seam decided by measurement (P2), the catalogue with album art, the difficulty meter and the Downloaded matcher (P3), Search (P4), the download pipeline (P5), chunking/page cache/backoff and the store's own sentences (P7), and the acceptance harness (P8). **Finished 2026-10-22** - all four legs green on one build (`out/store-acceptance/p8-final/`, 69 steps, 0 failures), the run also finding and closing two defects - and **reopened the same day** for the owner's pass: §9 carries fourteen prompts (P9-1 … P9-14) over the switch's default and restart prompt, the settings reorganisation, the store's labels and footer, the Your Songs tabs, the boot warm-up, the title's own keyboard search, the P9-12 row renames, P9-13's charter/release-date/audio-type/download block in the details page's download box, P9-6's modal download popup (which replaced the caption strip's progress line) and P9-14's A Refresh on that popup's outcome toast (landed 2026-10-24: the installed toast runs the main menu's own refresh and discovery pass; the same-session song list is the boot it still owes). Audio preview is a measured non-feature (the API supplies no asset). |
| [`plans/finished/2026-10-14-controller-settings-rename.md`](plans/finished/2026-10-14-controller-settings-rename.md) | The launcher → Controller Settings rename: the decisions, the compatibility names that were kept, and the three collisions the pass created. |
| [`plans/finished/2026-10-14-installed-game-fix-prompts.md`](plans/finished/2026-10-14-installed-game-fix-prompts.md) | The installed-game review's prompts, each closed with its own record. **P1–P8 are done** (P1–P4 2026-10-14, P6 with its final installed pass, P5's correction and P7/P8 2026-10-15); the coverage §3 still does not claim is named in the plan's own records. |
| [`plans/finished/2026-10-14-play-current-song.md`](plans/finished/2026-10-14-play-current-song.md) | The main menu's *Play Current Song* entry (and the revived *DLC Menu Songs* row): the press **works end to end since 2026-10-15** (the lookup handed `SongMgr` a String where it reads a Symbol; measured press → loading screen → gameplay), with the title's own-list fault tracked separately. |
| [`plans/finished/2026-10-15-release-model.md`](plans/finished/2026-10-15-release-model.md) | The release model: one file per release — the setup executable, built from the checkout by `installer\build.ps1`, versioned by `[installer] version`, and what replaced D19's update check. |
| [`plans/finished/2026-10-15-native-discovery-bar.md`](plans/finished/2026-10-15-native-discovery-bar.md) | The discovery bar returns to the title's own drawing (owner request): the P6 overlay is retired, the host pushes the aggregate counts into the engine's own bar, and the in-game evidence. |
| [`plans/finished/2026-10-17-gameplay-input-mapping-plan.md`](plans/finished/2026-10-17-gameplay-input-mapping-plan.md) | General vs Gameplay Mapping, the in-game **Controls** menu, and the retirement of the external Controller Settings executable. **Finished 2026-10-19:** P0-P4 and P7-P8 landed (§10-§16, §18-§19), P5/P6 were cancelled by the 2026-10-18 change of course, and `rb_blitz.exe` is now the only program the build and the installer produce. |
| [`plans/finished/2026-10-19-interface-gameplay-mapping-restructure-plan.md`](plans/finished/2026-10-19-interface-gameplay-mapping-restructure-plan.md) | Interface Mapping versus always-on Gameplay Mapping: preset-aware controller defaults, inferred Custom, the 3→1 listening countdown, row-level binding text, and new Mouse & Keyboard defaults. **Finished 2026-10-20:** P1–P5 all landed — the two page trees (P3/P4), always-on routing with the preset fallback (P2), runtime row text (P1), and the countdown that replaced hold-to-cancel (P5). |
| [plans/finished/2026-10-10-shader-cache-plan.md](plans/finished/2026-10-10-shader-cache-plan.md) | Shader preparation P0-P9 delivered 2026-10-25: local extraction, four recipe catalogues, post-A guest loading gate, native persistence, invalidation and audited packaging. [Evidence and release limits](engine/shader-cache.md) parts 8-9: 209 locators, 421/219/423/228 recipes; dynamic combinations still miss, installed UI and other hardware remain unproven. |
| [`plans/finished/2026-10-13-load-guard.md`](plans/finished/2026-10-13-load-guard.md) | Song Load Guard delivered 2026-10-26: external fatal-load and timeout restart, native reason-specific dialogs, hot Off/30s/60s setting and the independent MIDI overflow fix. Twelve affected test suites pass; the owner confirmed crash recovery, Can't Hold Us playback, 30s timeout/dialog, background music and subsequent playback. Same-process cancellation was superseded by the owner's restart choice; coverage limits remain explicit. |
| [`plans/in-progress/2026-10-19-resolution-scale-expansion-plan.md`](plans/finished/2026-10-19-resolution-scale-expansion-plan.md) | In progress: Auto and fixed 16:9 presets, planner bounds and a 2560×1080 boot are done. 4:3 Auto has been built and awaits visual acceptance; 1024×768, 3840×1600 and scale-4/32:9 remain gated by guest visuals. |
| [`plans/finished/2026-10-19-button-layout-hotswap-plan.md`](plans/finished/2026-10-19-button-layout-hotswap-plan.md) | Controller Layout delivered with ten authored choices, v2 source images and built-in keyboard/mouse art. Closed at the owner's request on 2026-11-06; remaining live hint and controller-source checks are listed as independent follow-up, and physical extra-button acceptance is not testable with the available Xbox controller. |
| [`plans/finished/2026-10-22-background-music-navigator-plan.md`](plans/finished/2026-10-22-background-music-navigator-plan.md) | Delivered 2026-10-26: the main menu's background music navigator, with a default-on setting, configurable next/previous/pause controls, the unchanged retail A/B footer, a clickable player with local covers, and Play Current Song following the navigated song. The owner confirmed the full feature works after an earlier RB Next crash; §22 records the acceptance and unmeasured cases. |
| [`plans/finished/2026-10-22-in-game-binding-rows-plan.md`](plans/finished/2026-10-22-in-game-binding-rows-plan.md) | Replace the Interface Mapping overlay with guest-drawn rows fed from host text: a `read_file` text op on the settings bridge, index dispatch on the list, page-entry refresh, and the retirement of `DrawBindingRows`. Implemented 2026-10-25; gameplay verification deferred at the owner's request. |
| [`plans/finished/2026-10-23-messages-and-update-feed-plan.md`](plans/finished/2026-10-23-messages-and-update-feed-plan.md) | Messages feed and Update Game implementation delivered 2026-11-06: bundled/cache/online sources, guest text and built-in icons, fixed Releases browser action, and audited setup payload. Owner UI matrix and public release/Pages delivery remain outstanding; custom files use the built-in fallback. |
| [`plans/finished/2026-10-24-settings-hot-apply-plan.md`](plans/finished/2026-10-24-settings-hot-apply-plan.md) | Closed 2026-11-10 with 10 immediate, 2 menu-return, 2 next-song and 34 restart strategies. Window Mode, Timer, Personal Best, Download Content and Play Current Song have measured boundaries; unproven conversions retain documented restart gates and visual limits. |
| [`plans/finished/2026-10-25-framerate-expansion-plan.md`](plans/finished/2026-10-25-framerate-expansion-plan.md) | Live 30, recommended 60, 120 and Unlocked limits, Xbox uncapped measurements, and remaining high-rate verification. |
| [`plans/finished/2026-10-26-offline-powerups-restoration-plan.md`](plans/finished/2026-10-26-offline-powerups-restoration-plan.md) | Delivered 2026-11-28. Free offline powerups on full retail through the restart-gated Unlock Powerups setting and native equipment handoff. Windows release and 18 focused tests passed. Runtime acceptance is open. |

### History

| Document | What it is |
| --- | --- |
| [`history/bringup-log.md`](history/bringup-log.md) | The append-only bring-up log, from the first codegen run to the boot phases, blockers and toolchain notes. |
| [`history/README.md`](history/README.md) | Its index (phase list, and which section answers which question). |

## Known stale references

Some comments and older plans cite documents that were never added to this repo (they come from an
earlier tree): `docs/engine/content-flow.md`, `docs/engine/asset-model.md`,
`docs/engine/resolution-flow.md`, `docs/engine/ui-layout.md`, `docs/engine/ingame-layout.md`,
`docs/native/*`, `docs/plans/vr-port-plan.md`, `docs/plans/av-settings-plan.md`,
`docs/plans/button-mapping-plan.md`. Treat those names
as a plan that was proposed but never written, not as a broken link to chase.
