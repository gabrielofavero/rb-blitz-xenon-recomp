# Windows integrated graphics performance

> **Cancelled 2027-01-02.** [DEVICE-01](../todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md) replaces the remaining work. Separate GPU saturation from scheduling stalls and repeat Intel with an idle host. Earlier status and tasks below are historical.

Status as of 2026-12-29. The three implementation steps are in place. The
Windows Release build and focused suite passed on the Ryzen Z2 A ROG Xbox
Ally. Blitz now supplies integrated Vulkan FBO defaults for upload batching
and RGBA8 write-through resolves on Windows AMD64. Owner testing of those
defaults and native 2x backing remains open. The current receipts and
remaining checks are recorded below.

The development laptop is a Dell Inspiron 15 3520 with an i5-1155G7, Iris Xe
driver 32.0.101.7088, one 8 GiB DDR4-3200 module, and a 1080p 60 Hz display.
The Vulkan driver reports pixel shader interlock and memory budget support.
The Windows GTX 970 evidence covers D3D12 RTV and Vulkan FBO. Qualify the Intel
and AMD integrated-device routes separately. Use the Ryzen Z2 A ROG Xbox Ally
as the first AMD reference so the December 24 observations can be repeated.
Keep any Z1 Extreme results under their own device profile. Record the model,
graphics driver, power mode and panel refresh rate for each capture.
[Windows performance record](../finished/2026-12-02-windows-performance-plan.md), [platform optimization inventory](../../performance/platform-optimizations.md).

| Step | Deliverable | Acceptance |
| --- | --- | --- |
| WIN-UMA-01 | Make D3D12 Auto, explicit RTV and Vulkan FBO comparable with manual gameplay and the existing Windows capture tooling. Record the effective path, settings and available display/guest timings. | Validate command construction and report parsing without launching the game. On each target, keep the song, preset, AA, filtering, FPS/V-Sync and effective extent matched. Compare frame tails, audio and memory on warm runs. |
| WIN-UMA-02 | Reduce equivalent-output attachment, backing or upload work, starting with the native two-sample path where the guest requests two samples. Preserve the selected AA, internal resolution, dynamic resolution and fallbacks. | Test supported and unsupported capability paths and verify that the existing supersample and image-resolve handling remains valid. Compare attachment and upload receipts, memory, screenshots and a complete song on available Windows GPUs. |
| WIN-UMA-03 | Reduce or isolate Windows CPU scheduling and blocking work around shader creation, ring waits and audio. Use the existing host instrumentation and audio continuity checks. | Verify timing, wake or queue behavior with focused host checks. Run cold and warm menu-to-song, Pause/Resume and Results on AC and a recorded handheld power profile. Observe audio continuity and guest/display frame tails independently. |

Record guest cadence, display intervals, GPU execution and CPU ready/wait as
separate measurements. Keep the first comparison lightly instrumented and
collect detailed traces in a separate attribution pass. Keep known Windows
upload and stencil defaults in the control. Recheck both a dense Ultimate song
and a Retail route before promoting a comparative result to a default. Keep
Windows ARM64, Xbox UWP and non-Windows defaults within their existing scope.

## Ally performance targets

Qualify sustained 720p60 first, then sustained 1080p60 as the next Ally
performance target. Treat 1920x1080 internal rendering as a separate metric
from the panel resolution and from an adaptive profile's selected ceiling.
For each target, complete pinned songs, report guest and display cadence,
p95/p99/max frame intervals and audio continuity, and verify the effective
render extent throughout the measured route. A short near-60 window does
not satisfy the full-song gate.

The opt-in runner now supports `--height 1080 --fixed-resolution` for a
locked 1080p test profile. `--height 1080` alone selects a ceiling while
retaining Performance adaptation. The fixed mode disables adaptation in the
isolated profile and rejects a measured window whose output or resolve extent
differs from the selected size. Keep fixed
1080p controls and adaptive runs with a 1080p ceiling as separate results,
with matching renderer, AA, filtering, cap, V-Sync, cache and power conditions.

2026-12-29 extent audit: the four initial 1080p-ceiling captures spent only
about 3.3 to 3.6 seconds at 1920x1080 after song entry. Their reported 15 to
30 second windows were already at 1280x720, or changed between 1280x720 and
1440x810 in the native-2x trial. Those frame-rate figures are not 1080p
results. Full-song fixed-1080p performance remains unmeasured; the later
fixed-extent preview below supersedes the initial lack of any 1080p sample. Evidence:
`out/diagnostics/windows-integrated-performance/20261229-ally/1080p-audit.json`.

2026-12-29 fixed-1080p quick check: `20261229-ally-1080-quick-fixed` uses
the existing Release binary, D3D12 RTV, FXAA, Native filtering, V-Sync and
the 60 FPS cap. Desktop Mode Off is staged only in the isolated profile.
Song seconds 15 to 30 averaged 54.08 guest FPS, with 18.01 ms median,
22.45 ms p95, 25.94 ms p99 and 35.81 ms maximum draw intervals. Renderer
receipts verify stable 1920x1080 output and resolve surfaces. The title uses
its standard 960x540 guest layout with 2x draw rasterization for this extent.
GPU-engine activity was 98.39 percent; this is a counter observation, not
per-frame timestamp-query timing. The observed rate is 5.92 FPS below 60,
equivalent to about 10.95 percent more throughput. This short no-note-input
One Week capture is a preview, not full-song or physical-display qualification.
The preceding `1080-quick-rtv` attempt was rejected by the fixed-extent gate:
the unsupported desktop mode token `manual` was reconciled to Performance.
The runner now uses the desktop token `off` and verifies the resulting extent.

## Prioritized next actions, 2026-12-29

The existing diagnostics and candidates are implemented; stable-60 acceptance
is still open. Separate the two immediate problems: intermittent long stalls
at 720p, and sustained GPU throughput at fixed 1080p. Gains below are observed
in the existing receipts or explicitly unproven. Preserve output, AA, dynamic
resolution choices and fallback behavior while evaluating these candidates.

1. **WIN-UMA-03: attribute and remove submission/presentation stalls.** This
   is the first priority for sustained 720p60. The native-2x attribution run
   has roughly 12 ms of summed GPU execution beside a roughly 98 ms fence
   wait, while other controls also show long gaps. Capture a bounded Windows
   trace with CPU running/ready/wait states, GPU queue gaps, submission and
   presentation dependencies; correlate it with fence targets, draw receipts
   and audio events. Keep the below-normal background control, and distinguish
   workload starvation from an application dependency. Change only the
   demonstrated blocking or synchronization path, then repeat a lightly
   instrumented full song. The potential benefit is fewer large frame gaps
   and audio disruptions; the recoverable time and cause remain unproven.
   Shortening the fence timeout alone is not supported by the receipts.
2. **WIN-UMA-01/02: reduce GPU work at fixed 1080p.** The verified RTV preview
   averages 54.08 FPS with 98.39 percent GPU-engine activity. First repeat
   short matched fixed-1080p RTV and Vulkan controls, including Vulkan upload
   batching off/on. Collect separate GPU-timestamp attribution for submission
   work and existing pass/upload counters, then compare resolve, attachment
   and upload costs before selecting further changes. Upload batching already
   removes 23.34 upload-triggered pass exits per frame and reduces median
   summed GPU execution by about 7 percent in the paired 720p Vulkan sample.
   Its 1080p benefit and any FPS gain remain unproven; it does not apply to
   D3D12. The 10.95 percent throughput gap in the RTV preview is a target for
   that sample, not a predicted optimization gain. Fix the dominant measured
   GPU cost and repeat the matched controls before considering defaults.
3. **WIN-UMA-02: retain native 2x backing as a conditional experiment.** It
   can reduce attachment allocation and potentially bandwidth while retaining
   the requested sample count, but current Ally trials do not show an FPS
   improvement and include long fence waits. Revisit after stall attribution,
   with fixed equal guest base, draw scale and output, plus full-frame
   color/depth/stencil and resize checks. Allocation savings alone do not
   justify promotion; sample-location differences still require visual
   qualification.
4. **WIN-UMA-03: qualify DLC streaming and memory pressure (deferred).** The
   [DLC performance plan](../finished/2026-12-26-dlc-startup-and-progress-plan.md)
   records DLC discovery and startup optimization. The remaining gameplay
   streaming checks are deferred while base-song stalls are investigated. Extend the
   isolated automation fixture with a pinned DLC song, then compare warm/cold
   file-cache conditions, a base-song control and a same-build read-ahead
   rollback. Trace physical I/O and hard faults if long reads recur. Bounded
   STFS read-ahead already exists; further caching is conditional on evidence,
   especially with the measured low available RAM. The older 785 ms read is
   a reproduction lead, not an explanation for the current fence stalls.
5. **WIN-UMA-01/02/03: qualify each change before promotion.** Re-run full
   720p songs through Pause/Resume and Results, then full fixed-1080p songs,
   checking effective extents, frame tails and audio. Extend to the dense
   Ultimate fixture when available, Intel, a recorded handheld power profile
   and physical display/controller/audio checks. Background captures cannot
   close those physical checks. Verify the newly enabled integrated Vulkan
   defaults on these routes and keep native 2x a controlled comparison.

The first bounded 720p trace in item 1 identified a D3D12 submission blocked
behind the shared presentation path. The isolated-queue change and its
qualification are recorded below. The latest matched full songs reproduced
long stalls on both queue paths, with smaller tails in the isolated arm.
An elevated scheduler trace is needed to distinguish the remaining timer,
ready-thread and queue delays. Item 2 now has matched fixed-1080p cadence and
GPU timing captures. Settings-preparation timing remains a launch-time follow-up.

## Implementation and validation

2026-12-25. Confirmed the Windows host and Vulkan capabilities above through
Windows CIM and `vulkaninfo`. These probes do not establish the active game
renderer or gameplay throughput. Windows x86-64 is available for host builds
and fixtures. The owner drives game acceptance. Matched live qualification on
the Ally remains pending.

### WIN-UMA-01 renderer comparison

2026-12-25. The [manual Windows benchmark](../../../scripts/README.md#matched-windows-gameplay-benchmarks)
generates rotated renderer arms and validates the selected Windows PCI adapter,
backend and effective attachment path in a recorded session. SDK 0116 adds
the startup receipt to Windows desktop D3D12/Vulkan without enabling execution
timing. The 50 Python tests pass, and the schedule CLI produced three rotated
blocks with nine rows. Actual per-arm gameplay captures remain pending.

### WIN-UMA-02 attachment backing and upload batching

2026-12-25. A headless D3D12 probe confirmed Iris Xe 8086:9a49 reports ROV,
UMA and cache-coherent UMA. All 15 SDK format/quality checks passed in the
focused D3D12 capability run. For hypothetical 1920×1080 render-target descriptors,
D3D12 reports 20 versus 36 MiB for RGBA8 and 24 versus 44 MiB for D24S8 at
2× versus 4×. The resulting 36 MiB difference is allocation sizing for those
two descriptors. The actual game effect depends on eligible attachment draws,
cache and residency. Host sample locations differ, so a frame comparison is
needed to qualify native 2× as an automatic choice. The production D3D12 RGBA8
resolve matched 16,384 output words using equivalent synthetic sample planes
at native 2× and emulated 4× across four endian modes and both channel orders.
A wrong-sample control differed in 8,192 words. The check isolates resolve
output. Full-frame raster coverage, depth and stencil still need game captures. The
compact headless receipt is in
`out/diagnostics/windows-integrated-performance/d3d12-msaa-qualification.txt`.
Keep native 2× a controlled test
using `--gpu.xenos.native_2x_msaa=true` with the same FXAA/post-effect selection.

Windows desktop Vulkan FBO has an explicit
`--gpu.vulkan.shared_memory_upload_batching_windows_integrated=true` candidate.
SDK 0070 admits it on the selected integrated adapter and keeps the existing
master switch and draw, alias and hazard checks. The SDK default is off. Look for
`Vulkan Windows upload batching` in the startup log. Compare the off/on arms
with the same snapshot budget and color/depth and resolve checks. Use a
separate GPU-timing run for upload pass exits. [Setting and scope](../../engine/toggles.md).

The configured SDK checkout contained older registered source before this
work. An independent replay matched the prior contents of all 51 differing
sources and materialized the current stack. The production checker replayed all
137 parent patches and the nested FFmpeg patch with zero updates pending.

### WIN-UMA-03 frame waits and idle workers

2026-12-25. The Windows desktop guest frame capture records its FPS limit,
pacing mode, requested sleep and elapsed wait beside each completed draw.
The matched analyzer reports wait statistics independently of guest draw
and display intervals. The fields use the existing bounded capture buffer.

An empty store download queue now wakes on work or a lifecycle event instead
of timing out every 250 ms on two workers. A queued transfer keeps the bounded
recheck that handles settings changes published independently of the queue.
The standalone Release store fixture passed 1,018 checks in 27 cases. It
includes a queued transfer resumed solely by the settings master being
re-enabled. The native power and frame timing comparison remains pending.

### ROG Xbox Ally follow-ups

2026-12-27. `Rog Ally.zip` contains two December 24 sessions from Windows
AMD64 Release `20261222_2358`. `previous.log` is the first session. Read
`game.1.log` and `game.log` in that order as one rotated second session.
Both select D3D12 on Radeon `1002:163f` and report a Ryzen Z2 A, which matches
the ROG Xbox Ally with integrated RDNA 2 graphics.
[ASUS handheld specifications](https://rog.asus.com/gaming-handhelds/rog-ally/rog-xbox-ally-2025/spec/), [AMD processor specifications](https://www.amd.com/en/products/processors/handhelds/ryzen-z-series/z2-series/z2-a.html).

The logs predate the renderer-path receipt. The second session changes FPS
limit, V-Sync and render extent. Treat it as a source of reproduction cases.
The capture lacks a matched Vulkan run, display timings, and the handheld's
power mode.

- **WIN-UMA-01. Verify the actual image extent.** Both launches warn that a
  `960x540` swap source is unscaled while draw scaling is active. On the
  current build, record the guest base, scaled resolve or swap source and
  physical client extent independently at song entry and during steady
  gameplay. If the warning recurs, check the affected scene before deciding
  whether its presentation path needs work. Match the confirmed effective
  extent across renderer arms.
- **WIN-UMA-02. Repeat native 2× and resize checks on AMD.** Both launches
  log 4× backing for guest 2×. The warning can also appear when native 2× is
  disabled. Probe the Ally's format support with native 2× explicitly
  enabled before scheduling the matched attachment comparison. Four of the
  six reported active-song guest intervals at or above 250 ms occurred
  during or within one second after a frontbuffer resize. Repeat the same
  song on the current build with a stable-extent control and a dynamic
  resize run. Correlate the guest and display tails with attachment
  retirement, allocation and fence waits using
  [`D3D12-ADAPTIVE-01`](../../../scripts/acceptance/adaptive_video_coverage.json).
- **WIN-UMA-03. Isolate gameplay file I/O and memory pressure (deferred).** The second
  session reused 416 native pipelines and reported 34 of 6,834 active-song
  guest intervals at or above 50 ms. The largest was 810 ms and contained a
  785 ms DLC `.mogg` read on the same guest thread at `17:42:52` in
  `game.log`. The read span includes file-lock and host scheduling time.
  Repeat the DLC song with the same effective graphics settings and a warm
  pipeline cache. Compare cold and warm file-cache runs, using a bundled song
  as a control. Correlate slow reads with storage I/O, thread waits, hard
  faults, GPU residency and audio queue events. The sessions started with
  about 1.9–2.2 GiB available system memory. Sample memory pressure during
  play to test its role. If blocking reads recur, compare bounded read-ahead
  with the existing path and check memory use, audio continuity and sync.
- **WIN-UMA-03. Profile settings preparation at launch.** The settings menu
  mount took 4.5 and 6.2 s for 109 generated records. Record generation took
  2.3 and 3.5 s, with another 1.9 and 2.4 s outside the reported build,
  assembly and write stages. Time that remaining work on a current Retail
  and Ultimate launch before choosing where to reduce repeated work. Track
  large-library discovery in the separate [DLC startup plan](../finished/2026-12-26-dlc-startup-and-progress-plan.md).

### Delivery checkpoint

2026-12-25. Headless D3D12 checks, the standalone store fixture, the upload
hazard and snapshot checks, and all 50 capture-tool tests passed. Exact SDK
stack replay passed. The documentation checker has the same 71 errors and
52 warnings as the prior baseline. The Windows AMD64 Release preset is still
building the title and focused test targets. The previous executable is stale
until that build links. The plan stays in progress for the final build,
focused suite and matched live qualification.

The tool policy blocked recursive cleanup of the three disposable SDK replay
and D3D12 probe directories under `out/_scratch/`. The compact headless
qualification receipt remains under `out/diagnostics/windows-integrated-performance/`.

### Ally qualification, 2026-12-29

The current device is a ROG Xbox Ally RC73YA with a Ryzen Z2 A, Radeon
`1002:163f`, driver `32.0.21045.29003`, and a 1920x1080 60 Hz display. Windows
reports AC power, a full battery and the Turbo power plan. The operating
system sees 9.70 GiB of physical RAM, with about 1.9 GiB available before
launch. Captures run with VS Code open in desktop mode. The Windows power
plan is recorded; actual sustained TDP is unmeasured. Hardware receipts are
in `out/diagnostics/windows-integrated-performance/20261229-ally/hardware.json`.

The Windows Release preset passed with the new diagnostic changes. All
eight focused native tests passed: resolve segments, Vulkan resolve scale,
shared-memory snapshots and hazards, pipeline compilation priority, audio
stability, D3D12 fence synchronization and store downloads. The capture-tool
suite passed 57 tests, including memory/IO window boundaries, missing fields,
counter resets and effective-extent changes.

The opt-in background runner now covers the Retail title, library, named
song, timed gameplay and optional Pause/Resume and Results. It uses an
inactive desktop, a below-normal process, isolated paths, diagnostic pad
input and guest frame captures. The short isolation check passed: the active
desktop stayed `Default`, input was acknowledged and the autosave and title
images were captured. The performance route keeps the real audio device and
mutes the title mix. Audible continuity and physical display intervals remain
unverified. The fixture currently provides Retail game data; Ultimate is
unavailable.

Windows process captures now record available system RAM, memory load,
process page faults and logical I/O alongside CPU and GPU-engine counters.
These distinguish RAM pressure and process activity; they do not establish
hard faults or physical storage latency. Windows desktop D3D12 and Vulkan
also report changed swap and resolve extents at Info level, allowing the
existing extent receipts to accompany the lightly instrumented comparison.
Xbox and non-Windows log levels retain their previous scope.
The current D3D12 source lacked the effective-path startup receipt required by
the renderer checker. That receipt is restored independently of GPU timing;
Vulkan already retained its matching receipt. Window client extents are also
captured on the inactive desktop at route checkpoints, with the Win32 DPI
coordinate limitation recorded separately from guest output dimensions.

The current SDK already includes bounded sequential STFS read-ahead. The
December 27 file-read follow-up therefore needs qualification of that path,
including a DLC-song fixture and a matched rollback control, before further
I/O changes. No renderer, resolution, AA or scheduling default is promoted
by this qualification work.

#### Matched captures and full-song routes

The evidence root is `out/diagnostics/windows-integrated-performance/`.
Each named run keeps its launch arguments, runtime DLL hashes, renderer and
extent receipts, guest CSV, process/GPU-engine samples and guest images.
One initial library-only attempt was rejected because the selector read
artist/album metadata instead of the highlighted song title. The corrected
runner reads only the yellow selected row and requires an exact title match.
Thirteen subsequent capture runs passed, including three complete One Week routes
through Pause, Resume and verified Results. Input uses the diagnostic pad;
gameplay notes are not injected. Physical controller play is unverified.

All runs use FXAA, Native filtering, a 60 FPS limit and V-Sync. Auto selects
RTV on this adapter. The persistent window belongs to the launcher process;
the renderer is its child. The measured physical client is 1920x1061 pixels.
GPU/CPU process samples target the renderer child. The report's historical
`non_game_cpu_percent` field therefore means CPU outside that renderer,
including the frontend and helpers.

The following are guest draw intervals for song seconds 15 to 30. They are
observations under the desktop workload, not a causal ranking of renderers.

| Run suffix | Selected profile | Actual output / guest base / draw scale | Guest FPS | p99 interval | Maximum |
| --- | --- | --- | --- | --- | --- |
| `auto-01` | Performance, 1080p ceiling | 720p / 360p / 2x | 52.0 | 46.5 ms | 148.7 ms |
| `rtv-01` | Performance, 1080p ceiling | 720p / 360p / 2x | 56.5 | 25.1 ms | 41.4 ms |
| `native2x-01` | Performance, 1080p ceiling | 720p to 810p / 360p to 405p / 2x | 52.7 | 66.1 ms | 180.8 ms |
| `vulkan-01` | Performance, 1080p ceiling | 720p / 360p / 2x | 53.9 | 60.6 ms | 169.8 ms |
| `rtv-720` | Separate 720p control | 720p / 720p / 1x | 59.5 | 17.8 ms | 19.2 ms |
| `native2x-720` | Separate 720p control | 720p / 720p / 1x | 53.7 | 100.2 ms | 129.8 ms |

The directory prefix for these runs is `20261229-ally-`. A matching output
size alone does not make the adaptive and fixed controls equivalent: their
guest bases and draw scales differ. The native 2x adaptive run also changed
extent inside the comparison window and is excluded from equal-work claims.
The native-backing trials retain FXAA; they change attachment backing only.
The AMD startup receipt confirms native 2x attachments are supported.

The quiet `rtv-720` window demonstrates near-60 guest cadence, but the full
song still contains occasional long gaps. Full-song runs include a pause
after the first timed window; later windows are selected after resume.

| Full-song directory suffix | Song window | Guest FPS | p99 interval | Maximum |
| --- | --- | --- | --- | --- |
| `rtv-720-full` | 15 to 30 s | 57.9 | 26.3 ms | 100.9 ms |
| `rtv-720-full` | 60 to 90 s | 58.1 | 18.9 ms | 117.4 ms |
| `rtv-720-full` | 120 to 150 s | 59.5 | 18.0 ms | 34.0 ms |
| `vulkan-720-full` | 15 to 30 s | 57.5 | 23.3 ms | 154.8 ms |
| `vulkan-720-full` | 60 to 90 s | 55.3 | 48.3 ms | 137.1 ms |
| `vulkan-720-full` | 120 to 150 s | 57.6 | 27.2 ms | 111.0 ms |
| `upload-full` | 15 to 30 s | 58.7 | 17.8 ms | 103.1 ms |
| `upload-full` | 60 to 90 s | 59.1 | 18.3 ms | 117.6 ms |
| `upload-full` | 120 to 150 s | 59.0 | 18.2 ms | 120.7 ms |

Stable 60 FPS is not qualified. The comparison also does not establish
physical display cadence, audible continuity or audio/video sync.

#### Scheduling and fence attribution

The largest Auto draw took 142.7 ms. In its containing process-sample bin,
CPU outside the renderer reached 89.1 percent while renderer GPU activity
fell to about 32 percent, with six all-process page faults and 36 logical
read bytes. This supports a scheduling attribution pass. No directly traced
slow file reads or active-song pipeline creation were found in the two
initial RTV logs; both reused all 412 native pipelines. At least 32 additional
missing audio periods were reported inside the Auto comparison window.
Available system RAM in that window stayed between 2.38 and 2.49 GiB.

The fixed native 2x run also contains roughly 100 ms submission-fence waits
without a corresponding I/O burst. Desktop D3D12 now logs waits of at least
16 ms with wait outcomes, existing completion observations and per-call wall
times. This preserves event registration, the 100 ms timeout and removal
handling. The `native2x-fences` repeat recorded successful wakes after 67 to
94 ms; completion and removal queries took at most tens of microseconds.
The separate `native2x-gpu` pass also recorded a timeout while the observed
fence was still below its target, followed by a successful wake. These
receipts do not establish a lost notification or justify shortening the wait.

In the native 2x GPU attribution window, all 858 GPU frame groups were
complete with no dropped spans. Submission-duration sums had an 11.68 ms
median, 12.60 ms p99 and 13.10 ms maximum; all fit the 16.67 ms GPU budget.
These sums exclude gaps between submissions and are independent of the long
host fence waits. For fence target 14327, frame group 3835 contained 11.68 ms
of summed GPU work while the host event wait lasted 98.1 ms. The next
attribution target is submission scheduling and
presentation dependencies, with CPU-ready and queue-gap evidence, rather
than a shader-cost or wait-timeout change.

The existing optional guest ring-space event wait remains a separate trial.
It addresses the producer waiting for space; the observed
`gpu.command_ring_empty` spans describe the consumer waiting for commands.
Neither active ring-pacing receipt appeared in the initial controls.

#### Bounded Ally scheduling trace, 2026-12-29

The same Windows AMD64 Release executable ran Retail One Week on the Ally
with its warm D3D12 RTV cache, native 2x backing, FXAA, Native filtering,
V-Sync and a 60 FPS cap. The isolated below-normal session confirmed a stable
1280x720 guest output and resolve extent at 1x draw scale. The input desktop
stayed `Default`. The run reached the 39-second checkpoint and shut down
normally. An elevated WPR helper collected approximately 55 seconds with
`CPU.light` and `GPU.light` from loadout through the checkpoint. The merged
trace header reports zero lost events.

Song seconds 15 to 30 averaged 52.43 guest FPS with a 40.55 ms p99 and
92.98 ms maximum draw interval. All 795 timed GPU groups were complete.
Their summed execution had an 11.72 ms median and 13.10 ms maximum. The
instrumented run measures scheduling and queue behavior. The lightly
instrumented full-song runs remain the cadence controls.

- During the 88.77 ms draw associated with the 92.98 ms interval, the guest
  draw thread ran for 21.25 ms and spent 67.52 ms ready, including one
  continuous 62.46 ms interval. The audio callback thread had a 36.12 ms
  ready interval. The command processor's queue-packet starts had a
  77.68 ms gap, and adjacent GPU submission timestamps showed a 69.99 ms
  gap. This draw shows CPU scheduling delay alongside a gap in title GPU work.
- Submission 10452 spent 54.66 ms in the host `ExecuteCommandLists` call.
  Its thread was waiting for 53.12 ms and ready for 1.23 ms. Its first
  DxgKrnl queue-packet start appeared 54.53 ms into the call. The preceding
  GPU timestamp gap was 68.62 ms and the submission itself used 9.14 ms of
  GPU execution. The captured events place this delay before the packet
  started. The lock owner and any presentation dependency remain unverified.
- The earlier fence target 14327 had a 205.41 ms gap between the GPU
  timestamps for submissions 14325 and 14326, with 11.68 ms summed GPU
  execution in its frame group and a nearby 97.36 ms guest draw interval.
  The new trace did not reproduce a long active-song fence wait. Audio
  starvation reports increased from 147 missing periods before song entry
  to 418 at the last recorded report. The cumulative reports and muted
  title mix leave per-stall audible continuity and sync unverified.

Evidence is under
`out/diagnostics/windows-integrated-performance/20261229-ally-720-scheduling/`
in `scheduling.etl`, `scheduling-attribution.json`, `performance.json` and
the guest frames. The existing `WIN-UMA-03` Retail route supplied this
capture. This pass reused the Release binary. All 57 capture-tool tests
passed, and the documentation checker held at 76 errors and 52 warnings.
Physical display timing and the full-song follow-up remain open.

#### Isolated D3D12 presentation queue, 2026-12-29

Replaying the same ETL aligns the submission 10452 wait with an 84.31 ms
`DXGI Present` on the presenter thread. The command processor blocked
0.086 ms into `ExecuteCommandLists`. At 53.207 ms, the kernel marked it
ready on the CPU running the presenter thread, 0.031 ms before that thread's
next DxgKrnl Present event. The command processor's first queue packet
followed at 54.527 ms. The ETL also records independent guest-thread ready
delays while the GPU command ring is empty. Presentation isolation targets
the shared queue dependency. The scheduler delays require a separate
foreground and background comparison.

Windows AMD64 D3D12 can now create a second direct queue for swap-chain
paint commands and Present. The guest queue publishes the refreshed output
through its existing fence. Paint queues its wait before sampling the image
and publishes a paint fence before allowing that mailbox slot to be recycled.
Guest capture uses the guest queue and serializes its temporary resource-state
transition with paint. Each fence has one signaling queue. The swap chain,
paint allocators and overlay work stay on the paint queue. Device and queue
failure checks avoid waiting on fence values that were never submitted.

Use `--gpu.d3d12.isolate_presentation_queue=true` to enable the new path.
The default uses the shared queue, and failure to initialize the isolated
queue falls back to that path. `WIN-UMA-03-PRESENT` checks the effective
topology and reuses the Windows AMD64 Retail song route for matched runs.
Keep queue isolation opt-in pending matched song, resize and physical
display qualification.

The Windows AMD64 Release compiler flags passed syntax checks for the
presenter, submission tracker and updated fence fixture. All 57 capture-tool
tests passed. The runner rejects the D3D12 queue selector on Vulkan before
launch. The Windows AMD64 Release build passed, including the updated
two-queue GPU readback fixture. Native fence sync, present resize and audio
stability tests passed.

Paired One Week captures used the same Release executable and D3D12 module,
warm cache, fixed 1280x720, 1x draw scale, native 2x backing, FXAA, Native
filtering, V-Sync and the 60 FPS cap. Both verified the requested queue
and reported a clean shutdown. The isolated route completed the song,
Pause, Resume and Results with valid guest images.

| Queue | Song seconds | Guest FPS | p99 draw interval | Maximum |
| --- | --- | --- | --- | --- |
| Shared | 15 to 30 | 59.34 | 17.90 ms | 63.00 ms |
| Isolated | 15 to 30 | 57.81 | 20.76 ms | 106.60 ms |
| Isolated | 60 to 90 | 59.19 | 19.82 ms | 113.72 ms |
| Isolated | 120 to 150 | 59.09 | 20.44 ms | 110.17 ms |

Two isolated guest submissions still spent 101.80 and 93.50 ms in
`ExecuteCommandLists`, overlapping long Present calls by 97.29 and 93.50 ms.
The shared-queue control logged no calls of 50 ms or more in these two APIs
during the comparison window. The pair shows no cadence
benefit from queue separation alone on the Ally. Evidence is in
`out/diagnostics/windows-integrated-performance/20261229-ally-720-isolated-queue/queue-comparison.json`.

The follow-up combines the isolated queue with `Present1` nonblocking
submission when V-Sync is enabled. A busy status retries the same back
buffer with a short sleep outside DXGI. The existing blocking call is
the fallback for an unsupported flag or a retry that exceeds 110 ms.
[DXGI present flags](https://learn.microsoft.com/en-us/windows/desktop/direct3ddxgi/dxgi-present).

The updated Release build and the same three native tests passed. Matched
31-second captures on this build verified both queue topologies and stable
1280x720 output. At song seconds 15 to 30, shared presentation averaged
58.85 guest FPS (21.00 ms p99, 25.37 ms maximum). The isolated retry path
averaged 58.22 guest FPS (24.22 ms p99, 91.60 ms maximum). Neither window
logged a Present or `ExecuteCommandLists` call of 50 ms or more. The retry
window logged three empty command-ring intervals of 51 to 60 ms.

The retry route reported 24 busy presents of at least 16 ms before song
entry, all of which completed without the blocking fallback. The timed
gameplay window had no such reports, so the comparison does not reproduce
the earlier active-song presentation dependency. Keep the retry path opt-in.
The same-build results are in
`out/diagnostics/windows-integrated-performance/20261229-ally-720-retry-present/retry-comparison.json`.

An additional run of the updated binary completed the 172-second song,
Pause, Resume and Results at fixed 720p. The 15 to 30, 60 to 90 and
120 to 150 second windows averaged 57.64, 59.13 and 59.11 guest FPS,
with maxima of 115.61, 117.75 and 124.98 ms. The session logged 138
busy presents of at least 16 ms, all resolved without the blocking
fallback. It still reported a 212.31 ms submission-fence wait after the
song clock stopped, during the transition to Results. Stable 60 FPS and
physical display or audible continuity are still unqualified. The full
route, frame receipts and guest screenshots are in
`out/diagnostics/windows-integrated-performance/20261229-ally-720-retry-present-full/`.

#### Fixed-720p frame-stall replay and matched full songs, 2026-12-29

`WIN-UMA-03` and `WIN-UMA-03-PRESENT` ran Retail One Week sequentially on the
Ally with the existing Windows AMD64 Release executable and D3D12 runtime.
Both arms used the same warm cache, fixed 1280x720 at 1x draw scale, native 2x
backing, FXAA, Native filtering, V-Sync and the 60 FPS cap. The Ally reported
AC/Turbo and a 60 Hz panel. A separate smoke run verified diagnostic input and
guest capture. Both below-normal sessions ran on inactive desktops and kept
`Default` as the active input desktop. Both completed Pause, Resume, named
Results and clean shutdown without note input. Song seconds 1 to 47 and 49
to 172 give 169 matched song-clock seconds outside both pauses.

| Queue | Guest FPS | p95 draw interval | p99 draw interval | Maximum | Intervals at least 50 ms |
| --- | --- | --- | --- | --- | --- |
| Shared | 56.46 | 19.60 ms | 34.04 ms | 205.48 ms | 57 |
| Isolated with present retry | 57.50 | 19.58 ms | 27.67 ms | 136.06 ms | 26 |

The song report now breaks each long start-to-start interval into draw wall
time, the frame-cap wait after that draw and the rest of the between-draw
gap. It aligns overlapping trace spans by their monotonic timestamps and
excludes intervals across missing or out-of-route draw receipts from that
breakdown. In this pair, draw wall time reached 50 ms in 46 shared and 18
isolated intervals. A cap wait exceeded its request by at least 50 ms in
three shared intervals and one isolated interval.

The largest gap on each arm overlapped a long empty-ring interval and an
audio callback. The shared arm's two empty-ring spans overlapped its 205.48 ms
gap by 54.11 and 91.33 ms. The isolated arm's empty-ring span overlapped its
136.06 ms gap by 105.22 ms. Separately, one isolated active-song Present
scope took 115.51 ms and used the blocking fallback after eight retries.
It overlapped a 100 ms `ExecuteCommandLists` call. These overlaps establish
timing. The earlier ETL demonstrated guest-thread ready delay in one
empty-ring case. A new ETL for the current pair is unavailable because WPR
denied the system performance profile (`0xc5585011`).

Keep queue isolation opt-in. The new pair favored isolation, while the
earlier short pairs favored shared presentation and both paths still missed
the 720p60 target. Repeat the scheduler trace across a cap-wait overrun and
an empty-ring stall with the recorded queue topology. A matched foreground
control is still open. Physical display cadence and audible continuity
remain unverified.

Evidence includes the logs, guest frames and screenshots under
`out/diagnostics/windows-integrated-performance/20261229-ally-720-stall-shared-full/`
and `20261229-ally-720-stall-isolated-full/`. The shared directory contains
`stall-comparison.json` with the matched windows and exact overlap clocks.
All 59 performance-tool tests passed. The game binary was reused. The
documentation checker held at 76 errors and 52 warnings, and both isolated
profiles were removed after the sessions exited.

#### Vulkan upload-batching trial

`20261229-ally-upload-off` and `20261229-ally-upload-on` use the same current
build, warm Vulkan cache, 720p guest base/output, 1x draw scale and selected
graphics settings. Both enable GPU timing for attribution. The enabled run
reports `integrated_gpu=true framebuffer_path=true enabled=true` at startup.

| Upload batching | Complete GPU frame groups | Shared-upload pass exits per frame | Median GPU submission sum | p99 GPU submission sum |
| --- | --- | --- | --- | --- |
| Off | 780 | 23.34 | 11.21 ms | 12.26 ms |
| On | 850 | 0 | 10.43 ms | 11.49 ms |

The observed median reduction is about 7 percent in this pair. The exit
counters establish that the candidate removed upload-triggered pass breaks
on this route. They do not establish a general frame-rate gain under a
variable desktop workload. The separate `upload-full` run disables GPU
timing and completes the song, Pause/Resume and Results with batching enabled.
Its guest captures show the venue, notes, pause menu and named Results.
Long frame gaps remain despite the reduced GPU work. Dense Ultimate, wider
visual and hazard checks, and Intel qualification remain open. Compact
measurements are indexed in
`out/diagnostics/windows-integrated-performance/20261229-ally/summary.json`.

#### Matched fixed-1080p Ally captures, 2026-12-29

All six captures used the same Windows AMD64 Release executable and runtime
modules, a warm cache for each renderer, and Retail One Week. Output and
resolve receipts held at 1920x1080 over a 960x540 guest layout with 2x draw
scale. The isolated profiles used FXAA, Native filtering, V-Sync and a
60 FPS cap. The Ally retained its AC/Turbo profile and 60 Hz panel.
The table reports song seconds 15 to 30 with GPU timestamps disabled.

| Renderer | Guest FPS | p95 draw interval | p99 draw interval | Maximum | Busiest GPU engine |
| --- | --- | --- | --- | --- | --- |
| D3D12 RTV, shared presentation queue | 49.73 | 23.28 ms | 25.22 ms | 33.58 ms | 96.33% |
| Vulkan FBO, Windows upload batching off | 51.05 | 23.55 ms | 31.01 ms | 53.59 ms | 96.63% |
| Vulkan FBO, Windows upload batching on | 51.67 | 22.89 ms | 24.97 ms | 67.56 ms | 96.15% |

Separate native query passes captured complete submission groups over the
same song window. Scope values are per-frame medians. The remaining column
subtracts the union of the recorded scope intervals from each frame's
submission time. It includes work without a named timestamp scope and
does not isolate shader execution.

| Renderer | Complete groups | GPU submission median | GPU submission p95 | GPU submission p99 | Attachment | Resolve | Guest output preparation | Remaining |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| D3D12 RTV | 717 | 18.41 ms | 22.09 ms | 36.28 ms | 4.16 ms | 2.81 ms | 1.51 ms | 10.28 ms |
| Vulkan FBO, batching off | 700 | 18.35 ms | 24.45 ms | 35.08 ms | 4.46 ms | 2.50 ms | 1.61 ms | 10.14 ms |
| Vulkan FBO, batching on | 714 | 18.04 ms | 23.11 ms | 36.63 ms | 4.34 ms | 2.47 ms | 1.50 ms | 10.08 ms |

Vulkan batching removed 29.53 upload-triggered pass exits per frame. Median
submission time fell by 0.31 ms in the pair. The enabled arm still had 22
attachment-driven pass exits per frame. Attachment transfers were the
largest named scope on both renderers. The GPU occupancy counters and
submission timing place the current 1080p throughput gap in GPU work.
Physical display cadence, audible continuity and sustained full-song
1080p60 remain unverified.

The run prefix is `out/diagnostics/windows-integrated-performance/20261229-ally-fixed1080-`.
The `rtv/fixed1080-comparison.json` receipt contains the renderer and extent
checks and the submission and scope statistics. The native timing logs are
archived as `game.log.gz` with original hashes in `rtv/gpu-log-archives.json`.

An additional Vulkan FBO timing run kept upload batching enabled and used
bounded transfer render areas. The per-frame sum of attachment pass areas
fell from 131.31 to 24.05 million pixels. The timed groups recorded the same
transfer and clear byte counts per frame. Median attachment time moved from 4.337 to
4.332 ms, and median submission time moved from 18.040 to 18.009 ms. This
run shows no material gain from bounding the pass areas on this route.

The scaled RGBA8 write-through resolve path used the same Vulkan FBO
configuration with upload batching enabled and bounded transfer areas off.
The renderer reported 5,338 write-through dispatches over the timed
session. Median native submission time fell from 18.040 to 17.005 ms
across 751 complete frame groups in song seconds 15 to 30. The resolve
scope grew from 2.466 to 2.915 ms while time outside the recorded scopes
fell from 10.078 to 8.603 ms. The first submission was the longest in
all 751 groups, with a median of 12.687 ms. Its ordinary draw passes
remain the main attribution target.

The write-through run with timestamp queries disabled averaged 57.54 guest
FPS, versus 51.99 in the fresh batching-only control on the same build.
P95 fell from 24.12 to 19.70 ms and p99 fell from 31.07 to 22.95 ms.
Maximum interval rose from 54.88 to 84.29 ms. CPU usage outside the renderer
was 11.99% and 19.48%, respectively, while the busiest GPU engine was
about 97.4% in both arms. The paired cadence observation and independent
GPU timestamps support a short-window gain. One pair leaves the size of a
repeatable gain and stable full-song cadence open.

Adding deferred canonical writes to the write-through settings averaged
56.21 guest FPS, with 22.51 ms p99 and a 66.69 ms maximum. The route recorded
5,759 deferred resolves and one materialization. The enabled path reduced
the measured maximum in this pair while averaging 1.33 FPS below
write-through alone. Retain write-through without deferral for the next
full-song comparison.

The best short capture used Vulkan FBO with
`gpu.vulkan.shared_memory_upload_batching_windows_integrated=true` and
`gpu.vulkan.resolve_direct_to_texture=true`. These settings preserved the
tested 1080p render extent and FXAA selection. The full-song comparison below
measures the same configuration over a longer route.
For further GPU work, attribute the remaining time in the first submission
on the Ally with ordinary draw-pass timestamps. Four native resolve and
upload tests and all 57 capture-tool tests passed against the existing
Release build.

#### Fixed-1080p full-song comparison, 2026-12-29

Two full Retail One Week routes completed on the Ally on AC/Turbo using the
same Windows AMD64 Release executable, runtime modules and warm Vulkan FBO
cache. Both used upload batching, FXAA, Native filtering, V-Sync and a 60 FPS
cap. The candidate enabled RGBA8 write-through resolves. Deferred canonical
writes and bounded transfer areas were off in both runs. GPU timestamp
queries were off. Both runs passed Pause, Resume, named Results, screenshot
readback and clean shutdown on the inactive desktop. The renderer receipts
held 1920x1080 guest output and resolve extent from gameplay through Results.

The cadence figures use 169 matched song-clock seconds across windows
1 to 35 and 37 to 172. Frame intervals exclude the intentional pause.

| Vulkan FBO route | Guest FPS | Median draw interval | p95 | p99 | Maximum | Intervals at least 50 ms |
| --- | --- | --- | --- | --- | --- | --- |
| Upload batching only | 50.54 | 19.12 ms | 24.19 ms | 30.95 ms | 118.79 ms | 14 |
| Upload batching with write-through resolves | 52.00 | 18.39 ms | 24.07 ms | 31.57 ms | 104.31 ms | 19 |

Write-through gained 1.45 guest FPS across the matched windows and recorded
22,108 write-through dispatches over the route. The early window gained
3.11 FPS (50.40 to 53.51). After Resume, the longer window gained 1.04 FPS
(50.58 to 51.62) and its p99 increased from 28.33 to 32.12 ms. CPU use
outside the renderer was 25.94% and 23.29% in the control windows, and
31.32% and 25.76% with write-through. The Vulkan process's busiest GPU
engine measured about 96% in both runs. The pair supports a smaller cadence
gain than the earlier short preview and leaves sustained 1080p60 open.

The cumulative audio starvation reports increased by 83 periods for the
control and 91 for write-through between the last pre-gameplay and last
pre-Results reports. Both tests muted the title mix. Audible continuity,
audio sync and physical display cadence remain unverified.

Evidence includes the matched interval and full-route extent receipts in
`out/diagnostics/windows-integrated-performance/20261229-ally-fixed1080-resolve-full/full-song-comparison.json`.
The calculation is recorded in `full-song-compare.py` in the same folder.
Both arms preserve the frame CSV, logs and gameplay, Pause, Resume and
Results images alongside their launch receipts.

#### Fixed-1080p Vulkan draw-pass attribution, 2026-12-29

The next attribution pass can use `gpu.vulkan.windows_time_draw_passes=true`
with native GPU timing. The Windows desktop Vulkan path uses the existing
timestamp pool and records each ordinary render pass within its guest
submission. `draw_pass_attribution` reports submission duration, pass totals
and individual pass positions. Aggregates require every submission and a
timestamp pair for every reported draw-pass start. Inclusive pass durations
can cover attachment load/store and synchronization.

`WIN-UMA-02-DRAW` scopes the live test to a short fixed-1080p Retail One Week
capture with upload batching and write-through resolves enabled, matching
the earlier timing arm. The inactive-desktop runner uses
`--vulkan-draw-pass-timing` to enable both timing settings and check for
complete first-submission draw receipts. The recorded guest cadence from
the earlier lightly instrumented runs remains the reference.

Windows AMD64 release-flag syntax checking and all 58 performance-tool tests
passed. The runner rejected the draw-timing selector on D3D12 and on a
smoke-only invocation before launch. Replaying the archived Ally Vulkan
write-through capture reproduced all 751 complete timing groups and their
existing duration and pass-counter summaries. Live timestamp coverage and
the first submission's draw-pass costs remain open on the Ally and Iris Xe.

#### Windows AMD64 integrated Vulkan defaults, 2026-12-29

Blitz enables upload batching and RGBA8 resolve write-through during normal
Windows AMD64 startup. The selected Vulkan device must report an integrated
GPU and use the effective framebuffer path. Each optimization retains its
existing resource, format and dependency checks. An explicit setting can
roll back either path. Native 2x backing remains a separate controlled trial.
The fixed-1080p owner test should select Vulkan and check both enablement
receipts in the startup log, the 1920x1080 guest output and resolve extent,
and the write-through dispatch count after a clean exit. Capture ordinary
cadence separately from the optional draw-pass timestamp run.

The Windows AMD64 Release preset built `rb_blitz.exe` (SHA-256 prefix
`c18a3abec387`) and `rexgpu-xenos-vulkan.dll` (`5d56a629d4f2`). The settings
registry test verified the late-registered defaults, explicit rollback and
ineligible-path fallback. All eight focused CTest cases passed, including
the 59-case capture-tool suite, resolve scale and segments, upload hazards
and snapshots, D3D12 fence synchronization and presenter resize. The
documentation checker held at 76 errors and 52 warnings. This is the
configured Release toolchain, with Clang and CMake differing from the frozen
record. No game UI or live capture ran against this build.

The full-song Ally evidence above measured 52.00 guest FPS with write-through
and 50.54 with batching alone. The bounded transfer-area trial showed no
material timing gain. The deferred canonical-write trial averaged 1.33 FPS
below write-through alone. Both remain optional. The 720p D3D12 queue trial
also remains optional while the source of the longer stalls is open.

#### Native 2× backing qualification, 2026-12-29

The Ally's Radeon `1002:163f` exposes 2× and 4× for all eight queried
Vulkan framebuffer and sampled-image sample masks, including integer views.
The physical-device limits are in
`out/diagnostics/windows-integrated-performance/20261229-ally-native2x-host/vulkan-capabilities.json`.
This is a host capability result. The standard native 2× sample positions
and the two selected 4× sample positions differ, leaving raster coverage
equivalence for the owner capture to establish.

On Windows AMD64, Vulkan FBO keeps its framebuffer route when native guest
2× attachments lack 2× integer sampled views and the matching 4× attachment
and integer views are available. It uses the existing emulated backing.
Missing baseline transfer support still uses the existing interlock fallback
or initialization error. Both Windows AMD64 attachment backends record the
first actual guest 2× color and depth/stencil allocations as `msaa_2x_backing`,
including host sample count, format, size and allocation bytes. The analyzer
requires both types to distinguish native 2× from 4× emulation and flags
disagreement with the startup receipt.

The Windows AMD64 Release rebuild passed. SHA-256 prefixes are
`00d418283511` for `rb_blitz.exe`, `33adf8946f4a` for the Vulkan module and
`3a65c9228599` for D3D12. All nine focused CTest cases passed, including the
new Vulkan fallback fixture and 60 performance-tool checks. Replaying three
older Ally logs retained their startup capability results without claiming
an allocation receipt. The documentation checker held at 76 errors and 52
warnings. Gameplay and image comparison remain open on the rebuilt binary.

Run the owner pair on Vulkan FBO at fixed 1920x1080 with the same song,
guest base, draw scale, FXAA, filtering, FPS cap, V-Sync and cache. Start the
control with `--gpu.xenos.native_2x_msaa=false` and the candidate with the
same setting at `true`. Compare color and depth/stencil allocations with
the same format and extent, then compare matching images through gameplay,
Pause/Resume, Results and a separate adaptive resize. The earlier Ally
D3D12 comparison showed no FPS gain and does not qualify a performance
default. The title's existing AA choices govern normal play.

#### Bounded Ally verification on the rebuilt Release, 2026-12-29

The latest Windows AMD64 Release (`rb_blitz.exe` SHA-256 prefix `00d418283511`)
ran sequential inactive-desktop Retail One Week captures on AC/Turbo. The
smoke run verified that `Default` stayed the input desktop and verified
diagnostic input and guest screenshot readback. The fixed comparison used
FXAA, Native filtering, V-Sync and a 60 FPS cap. Valid fixed windows held
1920x1080 output and resolve, a 960x540 guest base and 2x draw scale. The
reported interval is song seconds 15 to 30. GPU timestamp queries were off.

| Fixed 1080p arm | Guest FPS | p99 draw interval | Busiest GPU engine | CPU outside the measured game process |
| --- | --- | --- | --- | --- |
| Vulkan FBO, batching and write-through off, emulated 4× | 53.58 | 23.25 ms | 97.02% | 11.05% |
| Vulkan FBO, both defaults on, emulated 4× | 45.67 | 72.70 ms | 92.72% | 33.74% |
| Vulkan FBO, both defaults on, native 2× preview | 50.84 | 31.38 ms | 94.33% | 33.91% |
| D3D12 RTV, emulated 4× and native 2× | Timed window unavailable | | | |

Both Vulkan defaults were effective in gameplay. The emulated-4× defaults
run logged 5,773 write-through dispatches. The native-2× fixed run reached
gameplay, produced 1920x1080 guest images and flushed the frame CSV. Its
launcher exited with code 0, but the game log lacked the normal shutdown
receipt. Its timing is retained as a preview. CPU activity outside the game
process varied substantially between Vulkan runs, so the observed FPS changes
are insufficient to attribute a causal gain or regression. The earlier
matched full-song write-through comparison measured 50.54 to 52.00 guest FPS
with batching held on.

Both D3D12 runs hit their launcher deadlines before timed gameplay. The
emulated arm reached loadout and the native arm reached the server connection
screen. The batch stopped further D3D12 attempts at the same below-normal
priority. Both logged actual attachments. The matching first color and
depth/stencil allocation pair totals fell from 192.00 to 100.00 MiB on D3D12
and from 188.82 to 97.70 MiB on Vulkan. These are two matching attachments
per renderer. The earlier 720p RTV A/B measured 59.54 guest FPS for emulated
4× and 53.73 for native 2×, with intermittent long waits in the native run.
The current fixed-1080p D3D12 A/B remains unverified.

The short native-2× Vulkan adaptive route resized during the song through
1920x1080, 1760x990, 1600x900, 1440x810 and 1280x720, with matching resolve
extents and successful readback and shutdown. Its 720p seconds 15 to 30
averaged 54.69 guest FPS with a 48.55 ms p99. The Vulkan images showed the
expected venue, HUD and notes. They were taken at different song positions
and leave exact raster, depth and stencil equivalence unverified. This short
route omitted Pause/Resume and Results. Earlier full One Week controls in
this plan reached those checkpoints at fixed 720p and fixed 1080p.

The measured runs have yet to demonstrate sustained 720p60 or fixed 1080p60.
For fixed 1080p, the next performance investigation is ordinary draw-pass
cost in the first Vulkan submission. The earlier write-through timing run
put its median at 12.69 ms. The 52.00 FPS full-song result is approximately
2.56 ms per frame above the 60 FPS budget. At 720p, prioritize the intermittent
scheduling and submission stalls. The adaptive 720p window averaged 74.31%
on its busiest engine. WPR refused the CPU/GPU scheduler profiles again
(`0xc5585011`), leaving foreground scheduling attribution open. Intel,
Ultimate, physical display/input and audible continuity remain unverified.

The exact settings, extents, memory figures and route gate statuses are in
`out/diagnostics/windows-integrated-performance/20261229-ally-final-comparison.json`.
Each run directory with the `20261229-ally-final-` prefix contains its guest
images and capture receipts. The batch exited and removed its temporary
profiles. No gameplay executable was built or changed in this validation pass.

#### Remaining qualification

`WIN-UMA-01`, `WIN-UMA-02` and `WIN-UMA-03` now have opt-in Retail automation
and AMD evidence. Intel, Windows ARM64, Ultimate, physical input/display,
audible audio, battery and sustained TDP qualification remain unverified.
The DLC cold/warm file-cache case is deferred. The active-download comparison
remains open. OS and driver file caches were not flushed. Physical display
qualification also requires a separate foreground route.
Vulkan upload batching has paired AMD attribution and full-song coverage.
Live qualification of the Windows AMD64 defaults, including draw-pass cost,
remains open. Keep the plan in progress through the owner test.

The local build cache needed LLVM's resource compiler with the installed
Clang/CMake combination. Restoring `CMAKE_RC_COMPILER` to `llvm-rc.exe` and
reusing `out/deps/rex-vulkan` resolved the resource-build failure. The final
configuration retains Release, `-O3 -DNDEBUG`, `-march=x86-64-v2`, both
renderers and host tests. Clang 23.1.1 and CMake 4.4.3 differ from the frozen
toolchain record; the builds were not strict-toolchain qualification.

Final validation on 2026-12-29: the current Release build, all 57 capture-tool
tests and all eight focused native tests passed. Thirteen capture runs and
three full-song Pause/Resume/Results routes passed their capture/route gates;
these gates do not assert stable-60 performance. The documentation checker
reported 76 errors and 52 warnings, compared with the initial 77 errors and
52 warnings. The corrected DLC-plan link removed one existing error; no new
documentation findings were introduced. Completed benchmark profiles were
removed automatically, and no game test process remains. Automatic approval
review rejected recursive cleanup of the verified ignored directories
`out/_scratch/windows-uma-20261229/` and
`out/diagnostics/windows-integrated-performance/20261229-ally-auto-cold/`
with `blocked by policy`. The initial smoke profile, probes and rejected raw
capture therefore remain alongside retained warm renderer caches and the
compact investigation evidence. Free space after testing was about 54.5 GiB
on the Windows drive and 101.1 GiB on the project drive; no matching Android
or live-display staging was found in Windows temporary storage.
