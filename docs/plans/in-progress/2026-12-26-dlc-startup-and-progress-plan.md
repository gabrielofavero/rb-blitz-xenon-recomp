# Faster DLC discovery and one progress bar

**Status (2026-12-27)** — Stage 1 recorded. Windows D3D12 and Vulkan passed
the empty, mixed, root-change, and live refresh baselines. Vulkan completed
the 1,925-package cold and warm runs. D3D12 completed a warm retry at normal
process priority. A complete cold D3D12 timing remains unavailable. Stage 2
is implemented and awaits live capture. Stage 3 overlaps native discovery
with the catalog worker and awaits matched live timings. Stages 4–6 remain
open.

## Requirements

- Reduce time from Start to the usable menu, with Xbox Dev Mode and large
  libraries as the first targets. Measure first import, unchanged relaunch, and
  incremental refresh separately.
- Use one native progress bar for the discovery attempt. Show which work is
  happening, keep the fill from moving backwards, and reach 100% only when the
  menu is usable. Apply the same behavior to Refresh Songs and the native
  discovery pass after a store install.
- Preserve every format and source layout Blitz currently accepts, including
  existing prepared content and song identities. Keep the same validation,
  hidden-song rules, scores, store status, deletion behavior, and read-only
  source handling.

## What the Xbox trace shows

The 2026-12-26 Xbox Dev Mode run published 1,926 packages after a 24.24 s
host scan. The song-management and store index started at publication. Eight
minutes and 40 seconds later, the log still showed the discovery phase and had
no native enumeration messages. Menu music also reported 1,926 metadata cache
misses. This is one in-progress observation. It bounds the pre-enumeration wait
for that run and leaves the eventual discovery duration and the relative costs
of chart reads, package opens, and storage contention unmeasured. Evidence is
in the Device Portal game log, with an excerpt at
`out/_swap/dlc-startup-2026-12-26/xbox-discovery-excerpt.log`.

- The package identity cache reuses headers. The discovery gate also waits for
  the song-management catalog, whose worker mounts packages in sequence and
  reads chart bytes for stable identities. Menu music has a separate metadata
  pass. [Discovery gate](../../../src/hooks/dlc.cpp#L1250),
  [store index](../../../src/store/store_library.cpp#L80),
  [song identities](../../../src/library/song_management_runtime.cpp#L55),
  [menu music](../../../src/hooks/shell_music.cpp#L1734).
- The native widget currently shows the host's enumeration count. When the
  guest calls `SetTotal` for mounting, it resets and fills the same widget
  again. [Progress hooks](../../../src/hooks/content_progress.cpp#L440).

## Design decisions

- **D1. Keep Blitz's format adapters and guest integration.** Adapt YARG's
  quick cache read and incremental indexing to Blitz's discovery pipeline. If
  a new scanner earns its place, limit the replacement to source walking,
  classification, and index scheduling. Use the existing adapters for package
  reads, validation, preparation, and guest registration. Keep the current
  route available during parity testing. [YARG cache handler](https://github.com/YARC-Official/YARG.Core/blob/3beb94e526558134145bcd3e409428f759001a40/YARG.Core/Song/Cache/CacheHandler.cs#L42-L175),
  [earlier format and scanner comparison](../finished/2026-10-26-extra-song-formats-plan.md#21-what-yarg-actually-reads).
- **D2. Gate native discovery on the data it uses.** Publish the validated
  source list first. Identify the smallest additional index needed to keep
  hidden songs out of the list from the first visible frame, preserve deletion
  freshness, and confirm the actual songs in newly installed packages. Let
  store ownership and the complete menu-music catalog finish in the background
  wherever those contracts allow it. Keep the existing wait for any case whose
  smaller dependency cannot yet be satisfied.
  Group Song Versions derives its index from the published artist and title
  metadata without opening source files. If publication moves after native
  discovery, measure the first grouped library frame and check that an open
  library and its selection update when a fresh catalog replaces the earlier one.
- **D3. Keep stable identities and validate reuse per source.** Persist reusable
  package and song records in a versioned index. Respect source revisions,
  active roots, preparation versions, and the platform's file metadata. A
  missing, corrupt, unsupported, or unverifiable record goes through the
  existing scanner. Keep the explicit deep-refresh path for edits that retain
  size and modification time. Publish complete generations atomically and
  discard worker results superseded by a refresh, install, delete, or root
  change.
- **D4. Render one attempt in the existing panel.** Use a stage label while
  totals are unknown. When counts are available, present one monotonic fill
  across enumeration and mounting. Keep the guest's bookkeeping working while
  preventing its phase-local resets from resetting the displayed fill. Cap
  displayed progress below 100% until the usable-menu event. Retain the
  existing cancellation, offline, and failure routes. Follow the
  [custom-dialogs skill](../../../.agents/skills/custom-dialogs/SKILL.md).

## Compatibility release gate

Use the current [DLC compatibility guide](../../user-guides/dlc-compatibility.md)
and [prior playback fixtures](../finished/2026-10-26-extra-song-formats-plan.md#11-guest-contract-evidence)
as the baseline. Exercise single-source and mixed libraries, duplicate IDs and
names, multi-song packs, and malformed neighbors. Compare the accepted and
rejected sets, guest-visible names and IDs, metadata, and preview and gameplay
behavior against the same fixtures on the existing path.
Include both editions with Group Song Versions enabled and disabled. Verify
that refresh updates the visible group and that each available version opens
its own native song ID for playback and management.

| Source family | Required parity |
| --- | --- |
| Xbox 360 | `CON`, `LIVE`, `PIRS`, and extracted `songs/` packs. Cover flat and structured roots, external Xbox storage, and the writable marketplace root. |
| PlayStation 3 | Extracted DLC and direct custom/debug and finalized `.pkg` files. Cover existing plaintext and licensed content routes with user-provided fixtures, supported MOGG versions 10, 11, 12, 13, 14, and 16, supported artwork and its existing fallback, and multi-group packs. |
| Loose PC songs | `song.ini` with `.mid`, `.midi`, or `.chart`. Preserve supported parts and all current audio codecs, preview bounds, mixed sample rates, numbered stems, backing mixes, and existing chart rejection rules. |
| PC archives | `.sng` and `.yargsong` through their respective readers, including MIDI and `.chart`, compatible audio and sidecars, and malformed archive handling. |

Fixtures may use synthetic charts and audio or authorized local inputs. Run
host coverage for each supported variant. Use representative guest playthroughs
to verify the full path from discovery to Results. A format with a missing
fixture or failed parity stays on its existing route until verified. Treat a
regression in any currently supported route as a release blocker.

## Implementation stages

### Stage 1. Capture a baseline and pin fixtures

Instrument package walking and header reads, metadata and chart work, time
waiting at the discovery gate, native enumeration, mounting, and usable menu.
Count per-source reopens and cache hits across the host consumers. On Windows
D3D12 and Vulkan, measure an empty library, a mixed library, and a large
Xbox-package library. Separate app-cache-cold from filesystem-cache-cold runs
and record how each was obtained. Include warm unchanged launches and add,
edit, remove, and root-change refreshes. Keep profiles and save data isolated.

**Exit criterion** — Keep comparable before timings, package and song counts,
fixture versions, and a breakdown of discovery time. Record any unavailable
target or fixture. Use timing variation from repeated runs to set the
performance acceptance bounds.

#### Windows baseline method

Use the x64 Release preset and the checkout's Retail game data. Launch serially
with `--gpu_backend=d3d12` or `--gpu_backend=vulkan`, explicit isolated profile,
cache, log and DLC roots, and `RBBLITZ_DLC_TIMING=1` at info level. Require the
actual device initialization receipt for the selected renderer. Use the same
windowed setup and enable DLC menu music to exercise both metadata consumers.
Use process mute and the SDL dummy audio driver.

[Run the game on an inactive Windows desktop](../../engine/diagnostics.md#at-a-glance)
at below-normal priority. Drive it through the diagnostic pad file, take
screenshots from the guest image, and use the launcher receipt to confirm the
input desktop stayed separate and the process shut down cleanly. Both initial
renderer checks reached the menu, saved guest PNGs, and exited successfully on
2026-12-26. Initial guest frames were 2560×1080. A post-enumeration capture
used the 1707×720 guest target. Keep the canceled foreground trials outside the
background benchmark comparison.

The empty control has no packages. The mixed library comes from the local
`multi-format dlc` fixture corpus and includes structured Xbox content,
extracted content, PC folders and archives, and PS3 fixtures. The large library
uses 1,925 flat Xbox package files from the local collection. Use an isolated
copy for mixed content and hard links for the large local library so scan
reports stay in the fixture roots. Never edit a linked package in place.
Pin the source inventories by sorted relative path, size, and modification
time in `out/_swap/dlc-startup-2026-12-26/windows-fixtures-finish.json`. The
continuation used the same large fixture and excluded a Windows thumbnail cache
from the mixed copy, leaving 243 mixed fixture files.
Use a short reversible drive alias for the isolated sources and profiles. A
deep scratch path yielded four prepared packages and rejected eight with
`cannot read prepared song generation`. The same fixture yielded all 12 on
the short path. Timing and format parity comparisons use the short path.

An app-cache-cold launch uses a new profile and cache. A warm launch reuses the
preceding run's profile and cache after a clean exit. Windows filesystem cache
state is uncontrolled and is a separate variable. The Start input to usable
menu interval includes input dispatch and guest finalization. Measure native
enumeration from gate release to the guest's phase handoff, and mounting from
that handoff to the guest's subphase completion. Store and menu-music worker
durations can overlap each other, guest rendering, and graphics preparation.

#### Initial background trials, 2026-12-26

| Run | Observation |
| --- | --- |
| D3D12 and Vulkan, empty app-cache-cold | Both reached the usable menu with guest PNGs and clean shutdown. The discovery attempts took 9.39 s and 3.24 s respectively. These are single-run controls. |
| D3D12, 1,925 files, app-cache-cold | The header pass took 38.03 s. The discovery gate opened at 421.08 s. The store index tried all 1,925 packages, accepted 1,744, and indexed 1,824 songs in 382.79 s. Package open and validation accounted for 319.26 s, and reading and hashing 1,825 charts accounted for 62.07 s. Menu music read 1,920 packages in its separate overlapping pass. No usable-menu event arrived within the 520 s wait. |
| D3D12, warm host cache after the cold trial | The header cache hit all 1,925 files. The store repeated its opens and chart reads in 4.82 s before Start. Native enumeration counted 3,850 successful entries in 28.8 s. The bar hit 100% and then the guest announced another total of 3,850 for mounting. After 3,440 metadata reads, just one more was logged over the next two minutes. The trial stopped before the usable-menu event. |
| Vulkan stress and the next mixed rerun | The two Vulkan stress launches did not reach the title or initialize game logging. The next D3D12 mixed launch also produced no game log before the remaining queue was stopped. Samples showed 100% workstation CPU load with the below-normal game processes receiving little CPU. These attempts provide no renderer comparison for the stress library. |

The D3D12 cold trace identifies package opening and validation in the auxiliary
store index as the largest measured part of the pre-enumeration wait. The much
shorter Windows warm index repeated the same package and chart work, so file
cache state and overlapping work can materially affect startup. The Xbox sample
still requires a same-build breakdown to quantify each factor there. The warm
D3D12 trace separately verifies the native bar reset and the long mounting pass.

The Windows release build passed. Of 16 focused CTest cases, 15 passed.
`menu_music_runtime` failed two navigation assertions and then terminated with
`std::out_of_range` with diagnostic timing unset. An isolated comparison rebuilt
the same test with the uninstrumented `shell_music.cpp` from `35383621`. Both
executables failed the same two assertions and terminated with `0xc0000409`
through the Windows test runner. The failure predates the timing changes.
`content_progress`, `refresh_discovery`, the native format tests, and the
menu-music cache, catalog, and guest tests passed. See
`out/_swap/dlc-startup-2026-12-26/menu-music-runtime-comparison.log`.

#### Repeated controls and refresh, 2026-12-26

These are seconds from discovery attempt start to usable menu. The release
executable and background launcher were the same as in the first timing pass.

| Case | D3D12 | Vulkan |
| --- | ---: | ---: |
| Empty, app-cache-cold | 3.98 | 3.28 |
| Empty, two unchanged warm attempts | 1.44–1.45 | 1.08–1.13 |
| Mixed, app-cache-cold | 43.63 | 37.46 |
| Mixed, two unchanged warm attempts | 3.09–3.25 | 3.42–3.51 |
| Change the mixed profile to an empty root | 1.62 | 1.06 |
| Live Refresh Songs after add, edit, and remove | 1.43 / 1.16 / 0.20 | 2.05 / 1.95 / 0.67 |

The mixed runs prepared 12 packages and indexed 13 songs through both renderers.
Root changes published zero packages and enumerated zero DLC entries. Both
renderers prepared the added and edited fixture, exposed two native enumeration
entries for the single package, and found the edited title in the prepared DTA.
Removal returned the package, index, and enumeration counts to zero. The two
warm control runs per renderer differed by at most 0.17 s on this workstation.
Use 0.2 s as a provisional warm-control noise band. Recheck a larger difference
with matched repeated runs before treating it as a regression.

#### Stress baseline with 1,925 packages, 2026-12-26

| Renderer and app-cache state | Discovery gate | Native enumeration | Native mounting | Discovery to usable menu |
| --- | ---: | ---: | ---: | ---: |
| Vulkan, cold | 383.01 s | 47.23 s | 250.19 s | 683.66 s |
| Vulkan, warm | <0.01 s | 44.16 s | 255.89 s | 301.11 s |
| D3D12, fresh profile after the Vulkan trials | 5.79 s | 37.54 s | Incomplete | Stopped after about 11 minutes |
| D3D12, retained host cache after the stopped trial | <0.01 s | Incomplete | — | Stopped after 180 s without native progress |
| D3D12, warm retry at normal process priority | <0.01 s | 99.16 s | 204.66 s | 310.26 s |

Vulkan opened and validated packages for 294.32 s and read and hashed 1,825
charts for 44.06 s inside the 339.72 s cold store index pass. The menu-music
catalog performed a separate, overlapping read of 1,920 packages. The store
index reproduced 1,744 accepted packages and 1,824 songs cold and warm. The
warm store index repeated the same package and chart work in 4.35 s. The
Vulkan warm gate opened immediately because the catalog was ready by Start.
Both Vulkan runs enumerated 3,850 successful entries and performed 3,490
guest metadata reads.

The continuation's fresh D3D12 profile read all 1,925 package headers and
built the same store index in 5.23 s. The trial ran after both Vulkan passes on
the same sources with uncontrolled filesystem cache state. D3D12 reached
the guest's 3,850-entry mount total. The run was stopped after 2,060 recorded
guest metadata reads with the workstation at 100% CPU during sampled intervals
and the game receiving little CPU. This supplies phase timings and a partial
mount trace. The usable-menu time for that trial is unavailable.

The normal-priority D3D12 retry used the same inactive desktop and retained
host cache. It reached the usable menu with 3,850 successful enumeration
entries and 3,490 guest metadata reads, and exited cleanly after capturing the
menu. The retry isolates its timings from the below-normal benchmark series.
Different process priorities and workstation load limit direct renderer
comparisons.

The full Vulkan cold run wrote a 16-byte version-11 guest `songcache` with no
package entries. The warm relaunch read that record, hit all 1,925 entries in
the separate host header cache, and reached native enumeration immediately.
The guest still enumerated 3,850 entries and started another mounting pass.
This reproduces the [earlier empty guest cache observation](../../tech-guides/dlc.md#44-historical-loading-pipeline-p6-2026-10-14).
Keep the tagged fixture manifests, `windows-baseline-finish.csv`, launch
receipts, filtered timings, guest cache header, and screenshots in
`out/_swap/dlc-startup-2026-12-26/`. The stage has no new player-facing
behavior to cover. Xbox phase timings and filesystem-cache-cold timings are
still needed for release qualification. Each completed stress configuration
has a single sample, so repeat matched stress runs before setting a stress
regression threshold. The warm-control bound above applies only to empty and
mixed fixtures.

### Stage 2. Unify the native progress display

Implement D4 using the current connect panel. Show a truthful initial status
for scanning or indexing, preserve the last fill during a phase without a
reliable total, and advance through both sets of measured work. Test late
enumerators, cached and empty libraries, failure, Back, and a second attempt.
This stage can proceed independently of the indexing changes once the current
screen transitions are captured.

**Exit criterion** — A cold launch and a song refresh each show one bar with
no 100%-to-0% reset. Logged progress stays monotonic within one attempt and
reaches 100% at the usable-menu event. The warm, empty, and failure paths
honor their actual completion states.

#### Implementation and console baseline, 2026-12-27

Importer 1.0.15.0 on Xbox Series X completed 3,852 native enumeration items
and reached the old bar's 100% 12 ms before the guest set a new total of 364.
Those 364 mounting increments took 87.5 s. There were no timed guest metadata
reads in that mounting pass. The earlier importer 1.0.13.0 trace also waited
45.5 s for graphics after mounting. Both logs are under
`out/_scratch/xbox-play-crash-1.0.15/` (`game.log` and `previous.log`).

The [progress model](../../../src/ui/content_progress.h) reserves 0–45% for
native enumeration, 45–90% for native mounting, and up to 99% for measured
graphics preparation. Unknown totals keep the previous fill. The connect
panel reads this state through its existing Flow and keeps the native counters
available to the guest. The panel exit distinguishes Back from a continuation
to the main menu or the store-install return destination. The usable-menu
receipt closes a successful attempt at 100%.

The Windows x64 Release build and all 14 focused CTest cases passed, including
`content_progress`, `refresh_discovery`, `menu_payload`, and `store_payload`.
The Windows payload runner passed `check-offline-records` against the local
Retail and Ultimate fixtures in `out/bug-analysis/records/` with 177 checks
per edition, covering portrait and landscape with both offline prompt modes.
Synthetic log sequences passed the progress checker and rejected decreases,
early completion, false completion on Back, and mismatched attempts. All
links in the changed documents resolve. The repository-wide documentation
check still reports 66 existing errors elsewhere.

[DLC-PROGRESS-01](../todo/2026-12-13-end-to-end-testing-plan.md#startup-and-setup-choice-coverage)
records the live cases. Capture from Start or Refresh Songs through the usable
menu, including the enumeration-to-mount handoff. Repeat on warm and empty
libraries, through Back and a second attempt, and after a store install. For a
large fixture, run `python scripts/acceptance/check_dlc_progress.py GAME_LOG --require-mount`.
Add ordered `--expect` outcomes when a log covers multiple attempts. The log
checker verifies the fill and completion boundary. Recordings verify the
single native bar, text layout, and controls.

#### Xbox warm startup, 2026-12-27

Device Portal confirmed importer 1.0.21.0 on Xbox Series X. On a warm launch,
the title reached the usable menu in 49.365 s. The last native enumeration
completed at 48.665 s after 3,852 successful entries. The subsequent 48
mounting increments took 0.642 s. The catalog completed 5.316 s before
discovery started. It reused 1,902 records across 1,926 candidate packages.
The store and menu-music workers retried the same 24 rejected paths. Their
logs identify 22 packages with executable or malformed DTA and two mapping
failures. The menu-music worker completed 7.631 s after discovery started.
The earlier 1.0.15.0 attempt took 692.483 s and included a cold catalog and
a different native mount workload. The two runs have different starting
conditions and builds.

The 1.0.21.0 attempt logged the initial unknown fill and the usable-menu
receipt at 100%. It emitted no intervening display samples, so the
`--require-mount` progress check failed. The native connect poll only
dispatched the authored poll while graphics was pending. The hook now also
dispatches it during discovery states 28 and 29. It uses the existing guest
bar, label and input routes. The native mounting and menu boundaries remain
in the game log. See the filtered evidence in
`out/_swap/dlc-startup-2026-12-26/xbox-1.0.21-warm-summary.log`.

Live presentation and refresh checks remain unverified on Xbox Dev Mode,
Windows D3D12 and Vulkan, Linux, macOS, Android, and iOS.

### Stage 3. Shorten the discovery gate

Trace the catalog consumers and implement D2. Make native discovery wait only
for source publication and the data required for that attempt. Resolve affected
hidden identities and pending install/delete receipts through targeted lookups
or a verified snapshot. Leave optional index work on the existing worker.
Measure contention from menu music and other indexing work during discovery.

**Exit criterion** — Ordinary startup can begin native enumeration while
unrelated indexing remains pending. Hidden-song visibility is correct on first
entry. Newly installed songs are confirmed only after native discovery, and
deleted or replaced sources cannot reappear through an older generation.

#### Native discovery overlap, 2026-12-27

Ordinary startup and refresh release the native enumeration gate as soon as
the validated source list is published. If the catalog is still building
when the native content manager becomes ready, the same panel continues to
poll and holds its measured fill while it shows the indexing label. This
keeps hidden songs, grouped versions, song management and store ownership
current when the menu opens. Pending install receipts and package deletion
keep the catalog check before enumeration. The install pass still takes its
candidate list before native discovery and acknowledges the captured receipts
after it advances.

The Windows x64 Release compilation commands rebuilt `content_progress` and
`refresh_discovery` in isolation. Both passed through the Windows test runner,
including the mounted-content wait, authored polling during discovery, and
install and delete receipt ordering. Another 20 focused CTest cases passed
against the configured Windows build, covering the format adapters, song
management, graphics preparation, store and menu-music catalog behavior. The
offline record checks passed with 177 assertions per edition. Both changed
hooks compiled for Xbox UWP and linked with cached inputs from importer
1.0.21.0. The production DLC hook compiled for Windows x64 Release. The full
Windows preset was interrupted after concurrent SDK changes expanded the
rebuild. Xbox packaging stopped before installation. The log checker passed
a completed overlap trace and rejected traces with missing, early or abandoned
overlap evidence.

[DLC-DISCOVERY-01](../todo/2026-12-13-end-to-end-testing-plan.md#startup-and-setup-choice-coverage)
adds a live log check for a completed attempt that started enumeration while
the catalog was pending. The remaining overlap and contention measurements
need a current cold run with the same library. First-view visibility,
grouped selection and receipt presentation need the live checks.

### Stage 4. Reuse a persistent index across consumers

#### Xbox catalog reuse, 2026-12-26

The Xbox store and song-management worker persists validated STFS package
records. The next process reuses metadata and chart-derived song identities
when path, size, and write time still match. Explicit deep refresh bypasses the
cache. Unverifiable, unsupported, and prepared inputs use the existing parser.
The menu-music catalog now gets file fingerprints through the Xbox storage
provider, including folders granted through the picker. That catalog retains
its own serialization and worker.

Device Portal logs from importer 1.0.13.0 show 1,926 reused header identities,
549.136 s for the uncached store index, and 1,926 persisted menu-music entries
with no file fingerprints. That session reached the usable menu in 715.947 s
from discovery start, including 132.332 s after the last native enumeration.
The revised catalog reports `cache_hits` and
`package_reads` before the native discovery pass. XBOX-DLC-01 tracks the new
cold and warm console measurements. Shared cross-consumer indexing and native
discovery timing remain open. The [Xbox delivery record](../finished/2026-12-26-xbox-dev-mode-startup-and-settings.md)
includes the focused tests and importer 1.0.14.0 deployment receipt.

The 1.0.21.0 warm run confirms reuse for all 1,902 accepted packages in the
configured Xbox library. Both workers retried the same 24 rejected inputs.
Retain retries for mapping and other I/O failures. A shared metadata record
needs the validated package's stream and artwork entries for menu music, and
the selected DTA and chart identity for song management. A stream-only package
can be eligible for menu music, and a valid metadata file can still fail
chart identity validation. Preserve those separate results when sharing a
package read.

Implement D3 using bounded workers and reuse the existing parser results where
their contracts agree. Share package metadata across song management, store,
and menu music. Read chart bytes only when an identity must be established or
revalidated. Prove the fingerprint and fallback on Xbox external storage,
including paths that need the platform's file provider. Measure on a large
library before changing worker defaults.

**Exit criterion** — A validated unchanged relaunch skips repeated metadata
and chart reads for unchanged packages where reliable file metadata is
available. An incremental scan reprocesses affected sources only. Cold scans
avoid duplicate host metadata passes, and stale or damaged indexes recover
through the current discovery route without affecting prepared content.

### Stage 5. Decide whether to replace the scanner front end

The 1.0.21.0 Xbox warm run spent 48.665 s of its 49.365 s discovery attempt
enumerating native content. The cached header scan had completed before
discovery started. The remaining decision needs matched cold and incremental
measurements after the catalog work.

Rebenchmark after stages 3 and 4. If source walking or classification still
accounts for a material share of time to menu, prototype a YARG-style walker
and scheduler over the existing Blitz adapters. Compare the two paths against
the parity matrix and the same timed fixtures, with particular attention to
Xbox large-library first import and mixed-format refresh. Use the existing
scanner as the baseline and fallback during evaluation.

**Exit criterion** — Adopt the replacement only if the gain exceeds run-to-run
variation on the affected targets and each route it replaces passes parity. If
the measured bottleneck is guest enumeration or mounting, retain the scanner
and use that breakdown to scope any follow-up work.

### Stage 6. Qualify and deliver

Extend the [DLC acceptance route](../../../scripts/acceptance/acceptance_dlc.ps1)
and add coverage entries under the
[E2E plan](../todo/2026-12-13-end-to-end-testing-plan.md). Cover cold and warm launch,
library refresh, install and delete, hidden songs, a representative song
through Results, and single-bar behavior. Use the Windows release preset and
the configured Xbox importer deployment, then exercise Linux, macOS, Android,
and iOS as the shared implementation reaches them. Include Retail and Ultimate
where installed. Keep live UI runs opt-in and attach screenshots from
authorized runs. List the exact targets and routes that remain unverified.

**Exit criterion** — Matched measurements show a shorter Xbox large-library
startup, and shared targets remain within the agreed baseline variation for
small and empty libraries. Every route affected by a replacement meets the
compatibility gate, the startup and refresh captures show one bar, and the
current DLC guide explains the shipped scan and cache behavior.
