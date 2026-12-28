# Faster DLC discovery and one progress bar

**Status (2026-12-28)** — The latest Windows D3D12 Ultimate run reached the
menu in 330.743 s with 1,939 packages. It reused all DLC headers and the native
song cache, then spent 275.657 s waiting for its first persistent ownership
catalog after mounting. The catalog saved 1,917 accepted packages. The rebuilt
Windows release verified zero ownership and menu-music rereads on a paired
24-package relaunch and showed a single progress bar during discovery and
mounting. Xbox Series X importer 1.0.23.0 reached the menu in 49.412 s with a
warm 1,926-package library. A matched Xbox pair and a completed large-library
Windows pair remain open. The focused Windows follow-up verified that Refresh
Songs updates the guest listing for a repacked STFS file at the same path,
size, and modification time. The remaining qualification is deferred.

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

#### Windows D3D12 cold DLC run, 2026-12-28

The Ultimate desktop session used the existing profile and 1,939 flat DLC
packages. The saved header cache was readable and yielded zero hits. The
pre-Start scan reread all 1,939 headers in 89.076 s. The menu-music cache
reused zero entries. This is a DLC-cache-cold sample with unknown Windows
filesystem cache state. The existing guest `songcache` was read once and
never written. The edition, profile, library size, and launch conditions
differ from the isolated Retail baselines.

| Phase | Time | Result |
| --- | ---: | --- |
| Discovery attempt to native enumeration | 0.631 s | Published all 1,939 paths while the catalog was pending. |
| Native enumeration | 36.250 s | Two batches of 1,939 successful entries and zero failures. |
| Native mounting | 808.250 s | 3,874 increments against a total of 3,878, plus 3,836 successful guest metadata reads. |
| Native mount completion to usable menu | 7.055 s | Graphics progress appeared, then the menu receipt closed the attempt at 100%. |
| Discovery attempt to usable menu | 852.224 s | Mounting accounted for about 95% of the interval. |

Evidence is in `out/_swap/dlc-startup-2026-12-26/windows-d3d12-2026-12-28-cold-summary.log`.

#### Windows D3D12 first ownership catalog with warm headers, 2026-12-28

The later Ultimate run used the 1,939-package desktop library and the local
Windows release executable. It reused all 1,939 header records in 0.327 s and
1,917 of 1,939 menu-music metadata records. The new ownership catalog had
zero hits. The guest read its existing song cache and reported zero guest
metadata reads.

| Event or phase | Time | Result |
| --- | ---: | --- |
| Discovery attempt to native enumeration | 0.296 s | The ownership catalog was still pending. |
| Native enumeration | About 43.637 s | Two batches, 3,878 successes, zero failures. |
| Native mounting | About 0.460 s | 44 increments. The fill reached 90%. |
| Catalog wait after native content was ready | 275.657 s | The fill held at 90%. The worker accepted 1,917 packages and indexed 2,040 songs. |
| Catalog ready to usable menu | About 10.686 s | Graphics preparation advanced the fill before the usable menu receipt reached 100%. |
| Discovery attempt to usable menu | 330.743 s | The catalog wait accounted for 83% of the interval. |

This run and the earlier 852.224 s run have different header, native mount,
and menu-music workloads. Use a fully quit relaunch on the same executable,
profile and library to measure the effect of the saved ownership catalog. The
worker should reuse 1,917 records and retry the 22 inputs it could not index.
Evidence is in
`out/_swap/dlc-startup-2026-12-26/windows-d3d12-2026-12-28-first-song-catalog.log`.

#### Windows qualification controls, 2026-12-28

The Windows release binary dated 11:46 booted isolated Retail profiles on an
inactive desktop at below-normal priority with game audio muted. The launcher
confirmed the input desktop stayed `Default`, the diagnostic pad presses were
delivered, guest PNG capture worked, and all five completed control sessions
exited with code 0. The mixed fixture used the same local corpus and short drive
alias as the baseline. Times measure discovery attempt start to usable menu.

| Fixture | Renderer | Cold | Warm | Receipt |
| --- | --- | ---: | ---: | --- |
| Empty | D3D12 | 10.187 s | — | Initial isolation and capture check. |
| Empty | Vulkan | 14.123 s | 1.071 s | The first run spent 13.632 s after enumeration. |
| Mixed | D3D12 | 44.355 s | 3.115 s | 12 prepared packages and 13 indexed packages on both launches. |

The mixed warm run is inside the earlier D3D12 warm control range. The Vulkan
warm run is inside its earlier warm range. Both empty cold observations were
slower than the initial controls. The sampled time after enumeration includes
first-time graphics work. Use matched cold repetitions before assigning that
difference to a subsystem. Filtered logs and desktop receipts are under
`out/_swap/dlc-startup-2026-12-26/qualification/`.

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

#### Windows cold and Xbox warm progress logs, 2026-12-28

The Windows D3D12 run delivered enumeration samples through 45%, mounting
samples from 45% to 89%, and graphics samples through 98%. The biggest gap
between mounting samples was 115.559 s from 46% to 47%. At this total the
display advances by about 86 native increments per point. The usable-menu
receipt reported 100%. The log passed `--require-mount`.

Device Portal verified importer 1.0.23.0 on Xbox Series X. The warm startup
on December 27 reached the usable menu in 49.412 s. Enumeration finished at
48.687 s after 3,852 successes. The 48 mounting increments took 0.673 s and
reported zero guest metadata reads. The log passed `--require-mount` with
enumeration through 45%, mounting through 90%, and the usable menu at 100%.
Evidence is in `out/_swap/dlc-startup-2026-12-26/xbox-1.0.23-warm-summary.log`.

These receipts cover starting discovery and mounting on Windows D3D12 and
Xbox Dev Mode. The later Windows qualification controls also cover an empty
Vulkan startup. Failed attempts, Back and retry, and the post-install pass
still need live qualification. Linux, macOS, Android and iOS still need startup
evidence for the current progress hooks.

#### Inactive-desktop Windows presentation, 2026-12-28

The Retail D3D12 cold stress run showed a single native bar with
“Discovering songs…” and then “Mounting songs…”. Guest captures
`large-d3d12-discovery.png` and `large-d3d12-mounting.png` show the same bar
and layout at enumeration 0% and mounting 45%. The progress log advanced
to 55% before the test session was stopped. The launcher confirmed the
desktop stayed inactive. Back input reached the game during mounting in this
skip-offline startup, with no abandonment receipt before the session stopped.
Refresh, Back and retry remain separate live cases.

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
the catalog was pending. The December 28 Windows D3D12 log passed the check.
Menu music finished 597.191 s into mounting. The store index finished at
601.913 s with 2,040 songs across 1,917 packages and 22 that could not be
indexed. Mounting continued for another 206.337 s after both workers had
finished. The trace contains no wait for the catalog after native content
became ready. It measures the overlap and leaves the effect of concurrent
I/O on mount time open. The Xbox warm run opened the gate with the catalog
ready, so first-view visibility, grouped selection, receipt presentation and
Xbox cold overlap still need live checks.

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

The 1.0.23.0 warm run reused all 1,926 header records in a 0.316 s scan.
The store and menu-music catalogs each reused 1,902 package records and
retried 24 inputs. The store catalog was ready 5.466 s before the discovery
attempt. Menu music finished 7.766 s after the attempt began. The paired
Xbox cache-reuse gate still needs cold and warm runs with the same known-good
fixture to measure successful reuse.

#### Persistent ownership and song identity on regular files, 2026-12-28

The store and song-management worker uses the existing versioned catalog on
Windows, Linux, macOS, Android, and iOS when it can verify a regular STFS
file. Package path, size and modification time guard reuse. The live source
list supplies aliases and prepared content still goes through the existing
reader. A deep refresh invalidates earlier cached records before rereading the
library. The writer checks the worker's source revision and the persistent
catalog revision before replacing the file, so a concurrent older scan cannot
restore a superseded catalog.

[DLC-CACHE-01](../todo/2026-12-13-end-to-end-testing-plan.md#startup-and-setup-choice-coverage)
covers paired cold and warm logs, same-stamp edits followed by Refresh Songs,
and recovery from a damaged catalog. The receipt checker accepts both host
and Xbox catalog lines. Synthetic log pairs passed on both providers, and
the checker rejected partial reuse and mixed providers. The later Windows run
read all 1,939 packages and saved the new catalog. Its cold leg passes
`check_xbox_warm_dlc.py COLD_LOG --expected-retries 22`. Supplying the warm log
requires hits for all 1,917 accepted packages and reads for exactly 22 retries.
The default known-good fixture still requires zero warm reads. The on-disk
catalog contains 1,917 records. Twelve checker cases passed using the Windows
cold receipt and synthetic logs, including partial-reuse and provider mismatch
rejections. The local release test binaries passed package-stamp and revision
checks. The matching warm launch, same-stamp edit and damaged-catalog routes
remain open.

#### Refresh requests during an install scan, 2026-12-28

The native discovery hook uses the captured store intent to keep the post-install
scan incremental. A Refresh Songs request arriving during an incremental scan
keeps its deep-read requirement. It consumes the pending shallow result before
publication where possible, or waits for one deep successor after a publisher
that is already active. The next native enumerator waits for the requested
scan. A store commit arriving after a scan has finished queues another scan
so its package can reach the published source list.

The `refresh_discovery` and `refresh_state` tests cover the request ordering,
including a store visit with no pending receipt, a deep request joining shallow
work, and a deep request joining a deep scan. Both passed on the rebuilt
Windows release configuration. The change still needs an Xbox build and live
overlap qualification.

#### Same-stamp replacement leaves a stale guest entry, 2026-12-28

The rebuilt Windows Retail D3D12 test replaced a scratch STFS package while
its session was closed, preserving the exact path, length and modification
time. The first launch reused the old host record. Refresh Songs read one
package, replaced that record, and reached the menu in 1.616 s. The guest
reported zero metadata reads and Your Songs still listed the old title. The
guest filename currently incorporates path, size and modification time, which
keeps the same guest cache key for this replacement. The refreshed host catalog
contains the replacement title. The screenshot and the size and time receipt
are under `out/_swap/dlc-startup-2026-12-26/qualification/`.

Refresh Songs now compares the current STFS header fingerprint with the saved
header and publishes a new guest filename only when that package needs a fresh
native lookup. A versioned identity snapshot keeps the filename across boots
and subsequent scans. Older snapshots keep their warm filenames and are
validated on the first explicit refresh using the previous package identity
and available filesystem change times. Custom edits that preserve the whole
STFS header remain outside the new header check.

The rebuilt Windows Retail D3D12 release opened a copy of the already-stale
profile. Warm startup performed zero guest metadata reads. Refresh Songs
finished in 2.021 s, performed two guest metadata reads, and displayed the
replacement in Your Songs. A relaunch displayed the same replacement with zero
header and guest metadata rereads. Five focused CTest entries passed. The first
live attempt encountered a separate startup crash when DLC menu music tried
the old cached stream. The successful checks used the Default soundtrack.
The before, after, and relaunch captures and log excerpts are available under
`out/_swap/dlc-startup-2026-12-26/qualification/same-stamp-fix-*`.

The focused follow-up covers this regression in DLC-CACHE-01. The large-library
benchmarks, remaining live routes, and other targets are deferred.

#### Shared cold package inspection, 2026-12-28

During ordinary boot the menu-music catalog can consume stream and artwork
paths and parsed metadata from a completed store inspection. A successful
mount can supply music facts even when the chart identity fails. Stream-only
packages keep the existing menu fallback. Offers require a regular STFS file
with stable attributes. The background catalog checks the file stamp again
and the handoff generation before publishing. Refresh, deletion and teardown
retire the handoff. When facts are unavailable,
the catalog uses its existing isolated reader. The demand queue still opens
and validates the package for playback.

Within one STFS mount, the selected metadata read also reuses the bytes from
mount validation when the exact resolved path and size match. Ambiguous or
unverified entries use the provider read. The original validation still
visits every metadata node. Extracted and prepared folders retain their
existing package route.

[DLC-SHARED-01](../todo/2026-12-13-end-to-end-testing-plan.md#startup-and-setup-choice-coverage)
checks `dlc_timing` for shared hits and standalone music reads. The handoff
can avoid duplicate package opens when the store gets there first. Work
already underway in the menu catalog follows its normal route. Synthetic
receipts passed with shared hits and rejected zero hits, overlapping counts,
and incomplete passes. Ten existing Windows tests passed before the new C++
assertions were built.
The later Windows run exercised the updated music worker with 1,917 cache hits
and logged zero shared inspections. Its music catalog was already warm for all
1,917 accepted packages. Use a run with both host catalogs cold and
`RBBLITZ_DLC_TIMING=1` to measure sharing. The rebuilt content-safety and
focused music runtime cases passed on Windows.

The isolated 1,939-package Retail D3D12 stress run started with zero host
header and music cache hits. Native enumeration started with the ownership
catalog pending. The last music timing line visited 963 packages and reused
64 store inspections, with 897 separate reads and two packages already
handled before the background cursor reached them. The bounded run stopped
11m 18s after discovery began at
55% of the native bar, before the music worker or discovery attempt finished.
The child logged title shutdown. The launcher had to stop the remaining
process tree at its close deadline. The partial receipt and inventory are under
`out/_swap/dlc-startup-2026-12-26/qualification/`.

The 240-package STFS control completed both cold host catalogs. Ownership
accepted and saved 240 records after 240 reads. The music worker completed
its pass with 234 standalone reads, two shared inspections and four entries
already supplied through demand playback. Native enumeration began with the
ownership catalog pending. The guest mount was at 68% when the 290 s discovery
limit ended, so the trace has no cold time-to-menu receipt. The warm leg was
skipped for this fixture.

On the rebuilt Windows release, a paired 24-package Retail D3D12 fixture
started with empty application caches and a sequentially warmed filesystem
cache. The cold launch saved both host catalogs and reached the menu in
32.102 s. The unchanged warm launch reached it in 15.589 s, reused all 24
ownership records with zero package reads, and reused all 24 menu-music
records with zero metadata retries. Both logs passed progress verification,
including the native mounting phase. The cold log also passed the catalog
overlap check. These timings include first-run graphics and native cache work.
They are measurements of the full attempt, with no isolated estimate of the
catalog's contribution to the time difference.

The same Windows release rebuilt a corrupt one-package ownership catalog with
one package read and reached the menu in 3.276 s. A separate run replaced the
package while the game was closed and preserved its size and modification time.
Both discovery attempts passed the progress checker. The explicit refresh
reopened the package and saved the corrected ownership record. The guest list
remained stale as recorded above.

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

The December 27 Xbox warm run with 1.0.23.0 again spent almost all of its
discovery attempt in enumeration. The first December 28 Windows run spent
about 95% in native mounting. In the later Windows run the header scan took
0.327 s before Start and the post-mount catalog wait took 275.657 s. Keep the
current scanner. Source walking took 7.253 ms in the later 1,939-package
Retail trace and 0.849 ms in the 240-package control. The 240-package header
pass took 4.397 s. The same trace spent 196.132 s in store package mounting
and validation, with another 57.700 s reading charts. Neither Windows sample
supports replacing walking and classification as a startup optimization.
Matched Xbox cold and incremental runs still need measurement.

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

#### Existing-log acceptance, 2026-12-28

`acceptance_dlc.ps1 -ProgressLog GAME_LOG` runs the progress checker on a
Windows or device log without launching the game. Add `-RequireMount` for a
trace with measurable mounting, `-RequireCatalogOverlap` for a cold overlap
case, and `-ExpectedProgressOutcomes menu,abandoned,menu` for a logged Back
and retry sequence. `-RequireEarlyDlcMusic` checks for a DLC opener during
startup. The Windows cold receipt passed both required progress checks.
The Xbox warm receipt passed the mounting check. UI and format parity still
require the live routes above.

`acceptance_dlc.ps1 -ColdCatalogLog COLD_LOG -WarmCatalogLog WARM_LOG` checks
the catalog pair without launching a game. `-ExpectedCatalogRetries` is the
ownership catalog's expected reread count. `-RequireMenuMusicReuse` checks the
startup music catalog with its own `-ExpectedMusicRetries` count.
`-RequireSharedMusic` requires a positive shared inspection count from the
timed cold pass.

The 15 pre-build Windows test binaries passed the native format adapters,
progress, refresh, catalog, content safety, store payload and transfer, and
song-management cases. The nine Python acceptance log tests also passed,
including independent ownership and music retry counts on the PowerShell
route.

The Windows release preset built `rb_blitz.exe` and the focused test targets.
All 12 post-build CTest cases passed. The revised menu-music runtime suite
passed 791 assertions, including the Default soundtrack and live navigation
settings. The refresh state suite passed 49 assertions. The executable and its
runtime libraries are in `out/build/win-amd64-release/`.

The rebuilt Windows release reached the native loadout and song-loading phase
for a prepared loose-chart fixture. The run ended before active gameplay and
Results. A separate run opened song management for a regular STFS package.
The captured frame lagged behind the guest's management-panel receipt, so the
test did not proceed with hiding or deleting the package. Those live checks,
first-view grouped visibility, and the post-install progress route remain
open. Host transfer and receipt-ordering tests passed.

Xbox Device Portal reports importer 1.0.24.0 x64 installed. The accessible
diagnostics contain the already recorded 1.0.23.0 startup, so the installed
version has no startup receipt for this plan. There is no current Linux
binary or configured macOS/iOS runner. The December 22 Android package
predates the host catalog changes, and no Android device or emulator was
connected for qualification.

#### Earlier validation before rebuilding Windows

Eight existing Windows test binaries passed for DLC layout, library discovery,
progress, refresh, menu-music catalog, content safety, store ownership, and
song management. The documentation checker reported the baseline 66 errors
outside the changed documents.

The later Windows log passed both progress checks and independently showed a
DLC menu opener playing before catalog and mounting completion. On the local
release binaries, 23 of 24 focused CTest cases passed, including catalog
stamps and revisions, content safety, refresh, store payload, early music and
cold hidden-song coverage, plus the five native format tests. The separate
base-game music runtime case passed 113 checks. `menu_music_runtime` failed
its navigation gate test and terminated with `std::out_of_range` (`0xc0000409`),
the same failure class as the baseline. The failing case writes the guest's
navigation flag directly while the file query reads the queued settings.
The subsequent case expects navigation on the Default soundtrack, which does
not enable those controls. The documentation checker reports 71 existing
errors at that point and none introduced by those updates. The later rebuilt
release supersedes this test result.
