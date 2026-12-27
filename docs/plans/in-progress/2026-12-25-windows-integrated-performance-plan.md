# Windows integrated graphics performance

Status as of 2026-12-25. The three implementation steps are in place. The
Windows Release link and final focused suite remain in progress. Live game
qualification remains open.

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
master switch and draw, alias and hazard checks. The default is off. Look for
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
- **WIN-UMA-03. Isolate gameplay file I/O and memory pressure.** The second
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
  large-library discovery in the separate [DLC startup plan](2026-12-26-dlc-startup-and-progress-plan.md).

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
