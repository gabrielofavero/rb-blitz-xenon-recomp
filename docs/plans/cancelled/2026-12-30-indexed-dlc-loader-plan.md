# Finish the opt-in DLC loader

> **Cancelled 2027-01-02.** The former scope below is historical. Use READY-03 and DEVICE-02 for release checks.

**Scope revised 2027-01-02.** The independent speed work in steps 1–3 is
cancelled. Keep the indexed loader opt-in. Retain step 4, package parity,
correct playback, diagnostics, source safety and rollback checks. Use
[READY-03](../todo/2027-01-02-major-refactoring-plan/2027-01-02-1-public-test-readiness.md) and
[DEVICE-02](../todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md) for release evidence. Existing
timing results and proposed experiments below are historical.

## Implementation history

Start with the [DLC guide](../../tech-guides/dlc.md) and compare the working
revision against these checkpoints.

| Revision | What is present |
| --- | --- |
| `11b96ffa` | Counted scan progress and imported menu music |
| `915f5a45` | Opt-in directory inventory, parallel preparation, preparation index and RB4 source-backed audio |
| `f8b99301` | Follow-up music handoff, reporting, importer changes, audit probes and partial SDK work. Treat these as unqualified. |

The Windows build linked the game before the remaining targets and the
396-source audit were stopped. There is no complete build or audit result for
the last checkpoint. Rebuild before treating its test binaries as current.
The figures below describe the earlier experiment.

Use `--dlc_yarg_scan=true --dlc_scan_threads=8` for the experiment. Compare with
`--dlc_yarg_scan=false --dlc_scan_threads=8` after restarting. Omission selects
the default. Keep both paths available and keep their caches separate.
The indexed path uses `ny/index.bin`, `dlc-yarg-identities.cache` and
`yarg-song-catalog.cache`. The default preparation cache lives under `ns/`.
Never delete a player's cache or profile to simulate a cold start.

## Evidence and open questions

The [Series S comparison](../../performance/xbox-dlc-2027-01-02.md) covers
a separate 2,045-package STFS fixture. The Xbox index and default scanner
both found 2,020 accepted packages. The results below cover extracted inputs.

Windows AMD64, D3D12. Times are seconds. Scan time is included in elapsed
launch time. The menu and music measurements have different endpoints.

| Fixture and run | Scan | Launch to menu | Prepared | Index hits | First music |
| --- | ---: | ---: | ---: | ---: | --- |
| 10 songs, default cold | 29.06 | 66.00 | 10 | n/a | Bundled |
| 10 songs, indexed cold | 1.80 | 31.48 | 10 | 0 | DLC |
| 10 songs, indexed warm | 0.12 | 26.19 | 10 | 10 | DLC |
| 2,168 sources, indexed cold | Incomplete | Incomplete | 1,521 at stop | Unknown | Bundled |
| Same sources, resumed with partial cache | 288.38 | 675.86 | 1,772 | 0 | Bundled |
| Same sources, warm cache and completed profile | 90.99 | 141.70 | 1,772 | 1,772 | Bundled |

The cold run stopped at 1,908 of 2,168 sources. The resumed run used a fresh
profile. Neither gives a complete cold timing. The full warm run walked 8,328
directories with zero Xbox candidates. Native preparation took **82.26 s**.
The store catalog later reported 1,772 hits and zero package reads. The index
can supply the completion record while the scanner still inspects individual
files and retries rejected inputs. Measure both costs before assigning blame.
The earlier default scan stopped accepting many RB4 songs at the 4 GiB copy
budget. Compare the bytes used as well as the accepted count.

The 396 prior rejections were extracted PS4 sources. The separate Xbox fixture
had 2,030 CON headers and one LIVE header. A successful header read establishes
neither a successful mount nor a playable song. No CON reader defect was
established. Preserve any local receipts in
`out/_scratch/yarg-915f5a45-evidence/` while useful. The table is sufficient
to resume without that ignored directory.

## Previous implementation order

### 1. Instrument the existing path

- [ ] In [dlc.cpp](../../../src/hooks/dlc.cpp), record elapsed time from launch
  to inventory complete, first prepared song, first song delivered to menu
  music, final publication, menu ready and first advancing DLC stream. Record
  fallback playback separately. Use a shared monotonic origin.
- [ ] In [native_song_folders.cpp](../../../src/fs/native_song_folders.cpp),
  split the native phase into discovery, fingerprinting, generation lookup,
  `PreparationIndex::Read`, `ReadPrepared` / `PreparedFiles`, fresh conversion,
  stream binding and ordered publication. Count file queries, bytes read and
  written, retries, cache misses by reason and elapsed wait for each batch.
  Report worker totals separately from wall time.
- [ ] Compare the same warm library with and without the known failed inputs.
  Use an isolated fixture or a read-only manifest. Separate unchanged failures,
  valid hits, changed dependencies and genuinely cold sources. Keep reporting
  enabled in both runs.

### 2. Make an unchanged launch cheap

- [ ] Reuse file size and modification time from the shared directory inventory
  where available. Measure the remaining per-file probes on Windows exFAT.
  A cache hit currently still checks the completion marker, enumerates the
  prepared files and validates the stream binding.
- [ ] Version the index to retain the validated source dependencies, generation,
  prepared asset sizes, song IDs, routing information and source audio offset.
  Reuse only matching records. Check the actual opened file and retain the
  existing path, link, bounds and metadata validation. Fall back to the existing
  per-song path for missing, stale or damaged entries.
- [ ] Cache deterministic conversion failures by dependency fingerprint and
  importer version. Re-emit their diagnostics on a warm hit. Retry after a
  source or converter change and on explicit refresh. Never persist a transient
  sharing error, cancellation, storage failure or unavailable root as a bad song.
- [ ] Publish an index atomically. Preserve the previous usable snapshot on
  cancellation. Evaluate periodic checkpoints of completed generations so an
  interrupted first scan can resume. Deep refresh must still find a same-size,
  same-timestamp edit and invalidate stale audio bindings.

### 3. Reduce time to the first playable song

- [ ] Trace `LibraryScanState::PublishReadyMusic` through
  [shell_music.cpp](../../../src/hooks/shell_music.cpp) and the boot catalog.
  Check whether the first ready candidate waits for a full inventory, a slow
  batch, the native discovery gate or another catalog pass. Independent jobs
  currently merge in source order in batches of up to twice the worker count.
- [ ] Deliver a validated, playable candidate as soon as practical. Preserve
  deterministic final ordering and duplicate handling. Skip unavailable and
  hidden tracks, advance to another candidate on failure and keep the existing
  music setting, bundled fallback, Next and gameplay handoff working. Avoid
  opening one source twice for competing catalog and playback jobs.
- [ ] Profile cold RB4 reads separately. The indexed path normally caches a
  rebuilt seek table and still validates the full source on first import.
  Check [stream bindings](../../../src/fs/dlc_song_metadata.cpp) in both menu
  and gameplay mounts. Measure cache pressure from full cached copies.
  Preserve the original audio and existing validation. Do not make damaged
  source recovery a prerequisite for loader completion.
- [ ] Keep the native progress bar responsive through discovery and preparation.
  Count sources against the same denominator, include failures exactly once,
  and distinguish checking files from preparing songs. Test zero sources,
  cancellation, restart and refresh without adding a host overlay.

### 4. Retained diagnostics and package verification

- [ ] Verify `NativeFolderConfig`, `WriteBadSongReport` and `BadSongReport`
  together. Each completed scan should replace one UTF-8 `badsongs.txt` in
  the active log directory, including an absolute `--log_file` override.
  Include the full source path and specific reason for each failure across all
  roots. Keep recovered entries distinguishable. A clean scan clears stale
  findings and cancellation preserves the last completed report.
- [ ] Cover identical filenames in two roots, non-ASCII paths, read-only inputs,
  an unwritable log folder and a log filename collision. Verify that failure to
  write the report leaves discovery usable. Check later mount and metadata
  failures separately because they occur after the scan report is written.
  Reconcile the older source-directory reporting advice in the DLC guide.
- [ ] Audit known-good CON and LIVE packages through the actual SDK mount and
  metadata reader. Xbox uses `Container::OpenUnmappedSTFS` on a failed mapping
  and defers large streams until first read during external song discovery.
  Compare both paths for identical directory trees, metadata and seek results
  for contiguous and fragmented packages, including multi-song packs.
  Follow [SDK maintenance](../../../rexglue-sdk/AGENTS.md) for SDK changes.
- [ ] Review the unqualified importer changes separately. In particular, a
  cached copy that omits a damaged final Ogg page can end early. Keep such
  recoveries visible in the report and outside the clean performance fixture.
  Never count a partial audit or a suppressed rejection as successful playback.

## Reproduction and acceptance

Use an authorized Windows build with `cmake --build --preset win-amd64-release`.
Run the focused host tests first. These commands use the configured output.

```powershell
$build = 'out/build/win-amd64-release'
ctest --test-dir $build -C Release --output-on-failure -R 'dlc_library|native_song_.*|song_content_safety|menu_music_.*|refresh_.*|song_management'
python tests/acceptance_rb4_addons_tests.py
& "$build/rb_blitz_windows_test_runner.exe" (Resolve-Path "$build/rb_blitz_song_content_safety_tests.exe").Path --audit 'D:\Games\Rock Band DLCs\CONs' 2031
```

The last command assumes the recorded fixture count. Confirm it before running.
For a clean RB4 subset, pass `LIST EMPTY_CACHE EXPECTED_COUNT --audit` to
`rb_blitz_native_song_rb4_tests.exe` via the same runner. The UTF-8 list has
one absolute song directory per line. The cache must be a new scratch path.
This probe checks cold and warm imports and report consistency. Its stream
callback only checks offsets. Use live tests to verify actual playback.

With live testing authorized, use the [RB4 runner](../../../scripts/acceptance/acceptance_rb4_addons.py)
with `--addons`, a fresh `--evidence` directory and one mode per run.
Use `--yarg-scan` for cold and warm playback, `--startup` for the progress
capture, `--play` for gameplay and `--refresh` for native refresh. Use the
isolated Windows desktop launcher and a bounded timeout for stress runs.
Keep the large source library read-only. Apply mutations to scratch copies.

| Gate | Evidence to retain |
| --- | --- |
| Correctness | Same known-good songs, stable IDs, scores and visibility across cold, warm, refresh and rollback. Exercise add, replace, remove, damaged index and interrupted scan. |
| Performance | At least three matched runs per configuration on the same storage, build, thread count, renderer and profile state. Report median and range for scan, menu and first DLC audio. Include a complete large cold run. Compare equal accepted sets. |
| Playback | Test Xbox containers and extracted Xbox songs, PS3 directories and PKGs, Clone Hero directories and archives, extracted RB4 and mixed roots. Record advancing menu audio, Next, gameplay and return to menu. Verify actual output separately from silent-sink timing. |
| Reporting | Save the scan summary, diagnostic file and guest captures. Confirm no source writes, no lost failures, and zero unexpected rejections in the known-good fixture. |
| Rollback | Restart with the flag disabled and the same player profile. Verify normal discovery, playback and saved progress without moving files or clearing caches. |

Update [coverage](../../../scripts/acceptance/rb4_addons_coverage.json) and the
[E2E plan](../todo/2026-12-13-end-to-end-testing-plan.md) for `DLC-YARG-01`,
`DLC-RB4-01/02/03`, `DLC-PROGRESS-01`, `DLC-MUSIC-01`, `DLC-DISCOVERY-01`,
`DLC-SHARED-01`, `DLC-REPLACE-01` and `DLC-ERROR-01`. Start with Windows
D3D12 and Vulkan in Retail and Ultimate. Record outstanding Linux, macOS,
Xbox, Android and iOS checks separately. Keep rollout opt-in until the
large-library measurements show a repeatable gain with the same playable
content and a verified rollback.
