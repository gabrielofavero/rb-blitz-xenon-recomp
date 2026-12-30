# Scripts

Run scripts from the repository root unless a script says otherwise. Start with
the [build and run guide](../docs/tech-guides/build-and-run.md) for platform setup, or
the [development command reference](dev/README.md) for `dev.sh`, `dev.ps1`, build,
launch, mobile preview, and packaging shortcuts. Paths in the documentation and
build configuration use these directories:

| Directory | Purpose |
| --- | --- |
| `acceptance/` | End-to-end game acceptance runs. These launch and drive the game. |
| `assets/` | Game archive, scene, texture, and icon tools. |
| `controllers/` | Controller scheme assets, templates, and pad art generators. |
| `diagnostics/` | UI observation, probes, captures, and process diagnostics. Some launch and drive the game. |
| `dev/` | Shared development commands and Windows, Linux, macOS, and iOS helpers; load the root `dev.sh`. |
| `ios/` | Build either a private bundled-assets IPA or a separate first-launch importer IPA. |
| `macos/` | Direct native build, validated asset staging, and local launch. |
| `setup/` | Checkout repair, SDK patch application, and distributable audit. |
| `shaders/` | Shader discovery, catalogue, cache, coverage, and the [Windows Shader Run workflow](../docs/engine/shader-cache.md#part-10--developer-shader-run). |
| `xex/` | XEX header inspection and image decryption tools. |

### Matched Windows gameplay benchmarks

Use a fresh run name for each measurement and keep the built game, profile,
internal resolution, song, quality, presentation settings and shader-cache
state matched across runs. The Shader Run driver navigates the game with the
diagnostic pad.

```powershell
python scripts/shaders/shader_run.py baseline-d3d12 --renderer d3d12/rtv --route venue --no-powerup --perf-window 15 30
```

The benchmark waits for the rendering child, samples process CPU and Windows
GPU engines, and aligns the samples with the observed guest song clock. It
uses guest-state checkpoints and verifies the selected song by name in the
Ultimate loadout or retail Results. Each run retains its raw capture, route
evidence and `performance.json` under `out/shader-run/runs/<run-name>/`.
Repeat for Vulkan with `--renderer vulkan/fbo` and a distinct run name.
For equal-work trials, `--guest-fps-limit 30` applies the title's update
cap. Check the recorded guest draw counts to confirm both builds sustain
the selected cadence. The song clock must advance through the chosen window.
Use `--direct-rgba8-texture-load` to trial the Vulkan storage-image path
and `--event-gpu-ring-wait` to trial event-driven guest ring pacing.
Use `--resolve-write-through` for Vulkan FBO or scaled D3D12 RTV and
`--bounded-transfer-render-area` for the Vulkan FBO transfer-area trial.
Use `--defer-scaled-resolves` for Vulkan FBO at 2× draw scale and
`--compact-rgba8-render-targets` for the physical attachment sizing trial.
On Windows x64, Shader Run inherits the title's 32 MiB upload cache and
known-zero stencil skip defaults. Use `--shared-memory-snapshot-mb 0` and
`--no-skip-known-zero-stencil-transfers` for the explicit rollback control.
Set `--shared-memory-snapshot-mb 32` or `--skip-known-zero-stencil-transfers`
to isolate the corresponding trial on D3D12 RTV or Vulkan FBO. Hold the
profile, cap and song window constant. The run receipt records explicit
requests. For a warm comparison, seed both arms from the same completed run.
The same seed can serve both settings of `--skip-known-zero-stencil-transfers`.
With `--gpu-timing`, the report includes snapshot page-counter deltas
between the first and last samples inside each window when both exist,
and the attachment owner report records logical bytes covered by the
stencil skip. An unavailable delta leaves upload traffic unmeasured
for that interval.

Add `--gpu-timing --thread-cpu` to a matched run to record native GPU query
times and Windows thread CPU samples. The GPU report includes complete guest
submission groups, inclusive resolve/attachment/present preparation spans,
query drops, PM4 work counts and the numbers of complete GPU frames within
the 30 Hz and 60 Hz GPU budgets. The attachment scopes cover explicit work.
The attachment-work report joins destination EDRAM owners to fenced batches
and totals logical transfer, resolve clear, depth snapshot and prefix-copy
bytes. Vulkan includes actual transfer render-pass starts and their render
area. Multi-owner timestamps are kept at batch level. Logical byte coverage
excludes compression, physical sample expansion and implicit load/store traffic.
The present scope ends at guest output preparation. PresentMon remains the
independent source for displayed observations. Use timing-off controls at the
same cap to check capture overhead before comparing render options.

Use `--pm4-capture 2 --pm4-phase active_song --pm4-skip-swaps 60` to write
`commands.pm4` and `pm4.json` alongside the measurements. The capture keeps
decoder input, including visited indirect packets, and the registers at the
preceding swap. It does not serialize GPU resources or external guest memory.
Inspect an existing capture with `python scripts/diagnostics/pm4_capture.py`.
The draw inventory lists the most frequent topology and index shapes, their
first packet locations, and how many packets pass the captured bin predicate.
Use `--through-results` to keep the trace running through pause, resume and
Results after the timed window.
For a quick comparison, use an early representative `--perf-window` on the
Ultimate venue route. A run with just the window exits once it has the required
samples. Use Results capture for finish-transition, score and full-song audio
checks.
Use `--full-song` with `--perf-window` to finish the song continuously.
`performance.json` keeps the fixed song-clock comparison and adds a
`full_song_route` report aligned to the active gameplay and verified Results
checkpoints. The route interval includes the finish transition. A rejected
raw song-clock interval is reported in `fixed_song_window` while the
checkpoint-aligned route remains available.

Vulkan `--gpu-timing` reports `draw_pass_exits` for builds that record the
exit reasons. Divide each counter by the report's `samples` to get exits
per frame. The counters classify ordinary draw passes by their begin site
and count the operation that closed them. `draw_passes` is also available
when analyzing older captures that record only starts and draw-entry breaks.

Use `--presentmon <path>` with the pinned 2.3.1 x64 executable in an
ETW-authorized shell for per-present GPU and display observations. The
no-ETW counter records elapsed engine work for the selected process. Engines
can overlap, and the aggregate does not supply individual GPU frame times.
On Windows Vulkan, add `--gpu-timing --presentmon-guest-frames` to attempt
guest swap attribution. The SDK carries the swap ID with the painted guest
output and records a QPC bracket for the Vulkan present. PresentMon writes
raw QPC present timestamps and display times. The report counts a guest
generation only when the native call and display observation join uniquely
and the observation has a display time. Host display cadence and native
guest submissions remain available independently of this association. It
reports unmatched and ambiguous coverage explicitly. [PresentMon 2.3.1 CSV definitions](https://github.com/GameTechDev/PresentMon/blob/v2.3.1/PresentMon/CsvOutput.cpp)

For a capture attached independently to a running game, use
`matched_performance.py capture --pid <rendering-child> --gpu-engines` and
`matched_performance.py song --window 15 30` with the capture and game log.

For an owner-driven integrated GPU comparison, generate a rotated schedule.

```powershell
python scripts/diagnostics/matched_performance.py windows-render-schedule --output out/_scratch/windows-render-arms.json
```

The schedule gives launch arguments for D3D12 Auto, D3D12 RTV and Vulkan FBO.
Keep a separate warmed cache for each arm. Use matching profiles, game version,
song, extent, AA, filtering, FPS Limit, V-Sync, power mode and display refresh.
Attach to the rendering process near the title screen for cold/warm attribution
or before the song for a lightly instrumented warm comparison. The title's
`blitz.diagnostics.probe_frame_timing` writes the guest draw CSV at exit.
Change output paths for each run. An example for the Auto arm follows.

```powershell
python scripts/diagnostics/matched_performance.py capture --pid <rendering-child> --gpu-engines --output <capture-directory>
python scripts/diagnostics/matched_performance.py song --capture <capture-directory> --log <session-log> --guest-frames <frame-timing.csv> --window 15 30 --windows-render-arm d3d12-auto --output <report.json>
```

The report checks the selected adapter, backend and effective render target
path. Auto can resolve to RTV or ROV. Use the reported path when comparing
instead of assuming the driver took the requested path. The capture and
analysis commands leave input with the player. The Windows guest frame CSV
also records requested frame sleep and elapsed wait, allowing the report to
compare paced CPU work with independent display timing and audio receipts.

For an authorized automated Retail run on an inactive Windows desktop:

```powershell
python scripts/acceptance/acceptance_windows_integrated_performance.py --name ally-d3d12-auto-cold --arm d3d12-auto --cache-root out/_scratch/windows-uma-caches/d3d12-auto
```

Run `--smoke-only` first to check isolated input and guest capture. The runner
uses a disposable profile, the selected Performance adaptive mode, 1080p
ceilings, FXAA, Native filtering, a 60 FPS limit and V-Sync. It verifies One
Week through guest captures and analyzes song seconds 15 to 30. Use the same
`--cache-root` for a warm repeat of that arm. `--height 720` selects a separate
720p control; `--full-song --pause-resume` extends the journey through Results.
Use `--height 1080 --fixed-resolution` for a locked 1080p test profile. The
runner disables adaptation and rejects a timed window with another render extent.
`--native-2x` requests native backing with the same FXAA post-effect. Keep the
renderer arm and fixed extent matched across fresh run names. On Windows AMD64,
`windows_renderer.guest_2x_backing` reports `native` or `emulated` only after
both color and depth/stencil allocations agree with the startup receipt. A
partially observed or older log leaves backing unverified. Compare allocation
bytes only when the logged attachment type, extent and format match.
`--isolated-presentation-queue` and `--no-isolated-presentation-queue` select
and verify the two D3D12 queue configurations for matched Windows AMD64 runs.
Keep `--gpu-timing` attribution separate from the first cadence comparison.
Use `--vulkan-draw-pass-timing` on a short Vulkan FBO gameplay run to enable
native timestamp queries and require complete first-submission draw receipts
in the timed window. The song report's `gpu_timing.backends.vulkan.draw_pass_attribution`
gives the submission time, summed ordinary draw-pass time, pass counts and
per-pass times by their 1-based position. The totals use frames with a complete
submission set and a timestamp pair for every reported draw-pass start. Pass
times include attachment load/store and synchronization, and can overlap
other GPU timing scopes. Keep draws from different pass sequences separate
when comparing ordinal timings.

On Windows AMD64, the normal Blitz startup enables upload batching and RGBA8
write-through resolves on eligible integrated Vulkan FBO devices. For a
default capture, omit both launch overrides. Check `Vulkan Windows upload batching`
and `Vulkan Windows write-through resolve` in the startup log, and check the
write-through dispatch count emitted at shutdown. Use
`--game-arg=--gpu.vulkan.shared_memory_upload_batching_windows_integrated=false`
or `--game-arg=--gpu.vulkan.resolve_direct_to_texture=false` for a control that
rolls back one optimization at a time.
Evidence is retained under `out/diagnostics/windows-integrated-performance/`.
The process runs below normal priority and its mix is muted while real audio
callbacks continue. Physical display timing and audible continuity remain
unverified by this runner.

Windows `song` and `guest-song` reports include `guest_frames.windows_stalls`
when the CSV has pacing receipts. Draw intervals of at least 50 ms record
draw wall time, the cap wait after that draw and any remaining time before the
next draw. The report clips matching timestamped queue, present, empty-ring
and audio callback spans to the same interval. Correlate these with ETW
thread-state and GPU queue evidence to establish which thread was delayed.

Windows capture also samples system available physical RAM, memory load,
process page faults and logical read/write counters. The `memory_io` report
keeps memory ranges and counter deltas scoped to the selected interval.
Page-fault counts include soft faults; logical I/O includes cache hits. These
receipts do not measure hard faults or physical storage traffic. Older captures
without these fields remain readable and report unavailable measurements.

For example, regenerate the Steam Deck pad diagrams with
`python scripts/controllers/generate_steam_deck_pads.py`.
Regenerate both Switch Pro generations with
`python scripts/controllers/generate_switch_pro_pads.py`.
Regenerate both Switch Joy-Con generations with
`python scripts/controllers/generate_switch_joycon_pads.py`.
