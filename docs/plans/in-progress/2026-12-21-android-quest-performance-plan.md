# Android and Quest performance

**Status (2026-12-22)** — Implementation in progress. The 60 FPS goal remains open. Current native GPU bottleneck is the fourth ordinary gameplay draw pass.

## Current handoff

Start with the most recent dated entries at the end of this plan. Version 16's
combined unsigned-pixel and direct shared-memory load trial is the latest
measured comparison: 35.62 FPS over 49.430 s at 1102×720, compared with the
generic v15 baseline of 34.32 FPS (52.381 s, 1092×720). Both ran at 690 MHz.
The v16 log proves both shader paths active, mean GPU submission time 26.519 ms,
fourth ordinary draw pass median 17.867 ms, and 15,159 actual unsigned variant
draws. Evidence is `out/performance/quest-2026-12-21/multimesh-v16-gameplay.json`;
retain the v15 comparison in `out/performance/quest-2026-12-21/unsigned-direct-generic-v15-gameplay.json`.
The v16 index-prefix receipts confirm repeated values, observed constants and
substantial whole-mesh software instancing. Patch 0159 implements the guarded
native indexed-instancing candidate. Full SDK replay, host proof, module validation,
Windows and Android release builds, 17 focused CTest suites and APK audit passed.

The currently verified installed package is **version code 17**,
`org.rbblitz.android.dev`, ARM64 developer importer, at
`out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`.
Installed in place over Wi-Fi at 21:51:22 on 2026-12-22. Local and installed
APK SHA-256 match
`7a2954bdd58d09c9852b4b0a51ab540a8f99475a5e95f2607399824a7f4b98a9`.
Physical gameplay remains pending.
The same physical Quest 3 can appear in ADB as USB serial `2G0YC1ZF8F05F5` or
Wi-Fi `192.168.15.151:5555`; verify with `adb devices -l` and
`adb -s <serial> shell getprop ro.serialno` before selecting a transport.
Wi-Fi can drop while the device sleeps. Reconnect only the known endpoint and
retry a read, or use the USB serial when available. ADB path is
`%LOCALAPPDATA%/Android/Sdk/platform-tools/adb.exe`. The headset user performs
gameplay; do not drive the UI without authorization.

The verified version 17 configuration enables `android_native_multimesh` in
`files/user/rb_blitz.toml` within `[gpu.vulkan]`, retaining
`android_unsigned_pixel_textures`, `android_direct_shared_memory_loads`,
`gpu_timing_sample_scopes`, draw pass 4 and `gpu_timing_sample_multimesh` true.
`android_static_pixel_registers`, `bounded_draw_render_area` and
`gpu_timing_sample_draw_groups` remain false. Compact RGBA8, previous
attachment/transfer options and every other parsed config value are preserved. Verify the new process logs
`Vulkan Android native multimesh variants` with working creation workers, the
previous two optimization startup receipts, and nonzero `native_used_draws` in
`gpu_timing_multimesh_summary`. Compare against v16 at a matched extent, clock,
settings and song, including guest CPU, full sampled native GPU submission and
fourth pass times, audio, visual integrity and actual native workload coverage.

Read private application logs with the matched performance tool's
`android-collect` and `android-analyze` commands. Capture the active-song phase,
verify APK identity, retain compact evidence alongside prior captures and remove
disposable raw captures. Stale frame CSVs are rejected by the analyzer, so use
the current session's cumulative guest-frame receipt in that case. The detailed
native instancing pre-implementation design remains in
`out/performance/quest-2026-12-21/multimesh-native-instancing-design.txt`.

## Requirements

Make the Android ARM64 release viable for sustained rhythm gameplay on Quest 3, then qualify the improvements on ordinary Android phones. The primary goal is stable 60 FPS at the supported automatic render settings (16.67 ms per frame). Use stable 30 FPS (33.33 ms) as an intermediate engineering milestone. Keep the frame-rate choices, dynamic resolution, rendering features, input responsiveness, song timing, audio and save behavior. A reduction in an existing capability requires a separate approved tradeoff. General Vulkan and recompiler improvements should benefit the other targets where their capabilities permit.

This investigation follows the [Android runtime optimization](../finished/2026-12-12-android-runtime-optimization-plan.md), [cross-platform performance](../finished/2026-11-29-cross-platform-performance-plan.md) and [Apple performance](../finished/2026-11-26-apple-performance-plan.md) work. The physical Quest exposes a different presentation problem, along with another opportunity to improve shader preparation.

## 1. Physical baseline

ADB retrieved the application's rotated `game.1.log`, `game.log`, `previous.log`, corresponding session receipts, Android logcat and `cmd gpu vkjson` on 2026-12-21. A compact evidence excerpt is retained locally at `out/performance/quest-2026-12-21/evidence.txt`. The source on the headset is `files/user/Diagnostics/` in the private app directory of `org.rbblitz.android.dev`. System logcat and Vulkan capabilities are separate from the game's CPU-span trace.

| Configuration | Observed value |
| --- | --- |
| Device | Quest 3, SXR2230P, Android 14/API 34, 6 logical processors reported to the app, 7,756 MiB physical RAM |
| GPU | Adreno 740, Vulkan 1.3.295, driver `0x80345009` |
| Installed package | ARM64 importer debug APK, version 0.1.0/code 8, installed 2026-12-13. Native SDK build `rexglue-v0.11.0-android-arm64-Release@20261212_2001`, SDK `a3e1d82`, Clang 21.0.0 |
| Game settings | Ultimate enabled, Quality automatic, guest 1152×720 at 1× during landscape gameplay, 720p interface and gameplay ceiling, native filtering, native 2× MSAA off, readback-resolve off |
| Presentation | 1216×760 landscape swapchain, `VK_PRESENT_MODE_MAILBOX_KHR` (mode 1), vsync false in trace configuration |
| Latest route | Boot 20:13:09, post-A loading 20:13:33.367, menu 20:14:20.928, song loading 20:15:00.453, active song 20:15:06.596–20:16:38.021, Pause, return to menu, shutdown 20:16:46 |
| Previous route | Same native build, 2026-12-13, active song 02:46:06.863–02:46:46.828 (approximately 40 s), smaller changing panel extents before gameplay |

The tested package predates the checkout on 2026-12-21. Establish a current-release baseline before attributing any subsequent improvement. The song identity is absent from the available trace, so the two historical sessions are corroborating observations with unmatched workloads. The latest capture ends during Pause and the earlier one during gameplay. A completed song and Results remain unverified.

### 1.1 Sustained cadence and presentation

Latest final trace summary (snapshot 30, `reason=title_stopping`) and logged individual spans give the following measurements.

| Phase / measurement | Count | Mean | Longest / tail |
| --- | ---: | ---: | --- |
| Menu guest frame interval | 1,984 | 21.18 ms (~47.2 FPS equivalent) | 179.25 ms max |
| Active guest frame interval | 1,414 | **64.60 ms (15.48 FPS)** | 1,406 ≥50 ms, 146.75 ms max |
| Active GPU command-processor frame interval | 1,413 | 64.59 ms | 1,409 ≥50 ms, 89.55 ms max |
| Active logged guest main-loop draw | 1,406 | 62.23 ms | logged p95 68.98 ms |
| Active logged `vulkan.queue_present` | 1,024 | **59.11 ms** | logged p50 59.25 ms, p95 64.27 ms, max 66.01 ms |
| Active logged `presenter.paint_and_present` | 1,024 | 59.52 ms | logged p95 64.64 ms |
| Pause guest frame interval | 72 | 75.09 ms (~13.3 FPS) | 72 ≥50 ms, 83.01 ms max |
| Previous session active guest frame interval | 806 | 49.44 ms (~20.2 FPS) | 332 ≥50 ms, 202.38 ms max |

Independent wall-clock check: 1,414 guest frames over 91.425 s yields 15.47 FPS. More than 99% of active guest frames exceed 50 ms. Later individual presentation spans are suppressed after the trace site limit, so the individual statistics describe recorded spans. The final `present` summary includes 2,814 long events from nested scopes (766 suppressed). These scopes overlap. Guest draw and command-processor intervals measure elapsed host time, including waits, and do not measure executed CPU instructions or native GPU execution time. The present call takes about 99% of the recorded encompassing paint span, and its mean is about 92% of the guest frame interval. These ratios identify a major critical-path candidate, not an additive time budget or an automatic speedup prediction.

### 1.2 Shared queue contention

After returning from Pause, two guest submission events isolate the queue-acquisition time from driver submission.

| Time | `vulkan.guest_queue_wait` | `vulkan.guest_submit` | Difference |
| --- | ---: | ---: | ---: |
| 20:16:43.721 | 61.978 ms | 62.158 ms | 0.180 ms |
| 20:16:43.799 | 66.391 ms | 68.291 ms | 1.900 ms |

This proves substantial host-side lock blocking on the menu return path. In-song lock attribution still needs the matched capture in D1. Its matching cadence with the long present calls and the current queue implementation make it the strongest candidate for a large recoverable loss.

The 2026-12-21 checkout's [Vulkan device](../../../rexglue-sdk/src/gpu/xenos/host/vulkan/vulkan_device.cpp) requests one queue per selected family. `VulkanDevice::Queue::Acquisition` in [vulkan_device.h](../../../rexglue-sdk/src/gpu/xenos/host/vulkan/vulkan_device.h) holds a recursive mutex and a lifecycle permit. The [guest command processor](../../../rexglue-sdk/src/gpu/xenos/vulkan/command_processor.cpp) submits to graphics/compute queue 0. [VulkanPresenter](../../../rexglue-sdk/src/gpu/xenos/host/vulkan/vulkan_presenter.cpp) prefers this family for presentation, submits paint work to graphics/compute queue 0, and takes the selected family's queue 0 lock around `vkQueuePresentKHR`. While that call blocks, further submissions to the same queue must wait. Vulkan permits a blocking present call and requires externally synchronized queue access. [Vulkan present specification](https://docs.vulkan.org/refpages/latest/refpages/source/vkQueuePresentKHR.html)

The Quest driver capability dump reports family 0 with **four queues** (`queueFlags=415`, including graphics and compute, 48 valid timestamp bits) and family 1 with one sparse-binding queue. Family 0's present support must still be queried on the real surface. This makes a separate present-only queue a concrete experiment. The existing paint submission already signals a semaphore consumed by presentation. Queue-family sharing, semaphore lifetime and teardown remain important. GPU scheduling or compositor backpressure may persist even if the queue lock contention disappears.

### 1.3 Shader preparation and startup

| Measurement | 2026-12-21 | 2026-12-13 |
| --- | ---: | ---: |
| Post-A loading wall time | 47.56 s | 53.54 s |
| Post-A guest graphics pipeline creation count | 423 | 423 |
| Pipeline creation CPU span sum across workers | 184.29 s | 207.62 s |
| Pipeline creations ≥250 ms | 286 | 286 |
| Longest individual pipeline creation | 1.275 s | 1.763 s |
| Native pipeline cache in preparation report | 0 reused, 2 absent | 2 reused, 0 absent |
| Active-song guest pipeline creation | 1 at 0.788 ms | 1 at 0.901 ms |

Latest post-A translation was only 0.402 s summed over 203 events. Preparation succeeded for 444/444 required recipes (27 already present), and native cache write succeeded (~7.6 MB). Cache reports count blob operations, not individual pipeline cache hits. The earlier run still created 423 pipelines despite reusing two cache blobs, so persistence alone does not establish cheap driver compilation. The latest absence after an earlier successful write needs a cache-key and lifecycle audit. Android's current cache root is `cache/runtime`, and the OS can reclaim cache files. Preserve the prepared recipe/pipeline identity semantics while investigating.

The prior Android boot optimizations appear effective in this capture. `post_xex` completes in 4.082 s, including 3.814 s of menu services/payload and 122 ms of controller schemes. These are small relative to shader preparation. In-song lag is sustained after preparation and almost no active song compilation occurs.

### 1.4 Potential GPU bandwidth and CPU work

Shutdown counters report direct RGBA8 texture loads of 10,682 dispatches / 8,856,034,560 pixels, direct resolves of 27,153 dispatches / 6,494,683,392 pixels, and write-through resolves of 7,574 dispatches / 6,279,145,920 pixels. These represent the full 217 s session and can overlap. They highlight substantial texture/resolve traffic even with existing fast paths. They cannot be added as unique pixels or used to infer native GPU time without per-frame counters and timestamps.

The log contains no native GPU timestamp capture, historical frequency, CPU runnable-time, or bandwidth measurements. Current thermal service status is 0 after the test, which says nothing conclusive about temperatures or throttling during the song. The device/vendor stack could have additional compositor, scheduling or bandwidth limits. Audio totals are 39,227 submitted and 24 starved frames, with a 182.9 ms maximum callback gap. The displayed latest starvation is near shutdown (128 ms). Previous session starvation was 93 frames. Gameplay audio and sync need qualified observation before changing the audio path.

## 2. Implementation priorities

| ID | Work | Potential contribution and scope | Evidence required |
| --- | --- | --- | --- |
| D1 | Matched Android measurements and inexpensive queue/present attribution | Mandatory for distinguishing CPU blocking, GPU time and compositor cadence. Android first, reusable on all Vulkan targets. | Current APK baseline, matched warm and first-run captures, device capability receipts, at least three runs for each change. |
| D2 | Isolate Vulkan presentation from the guest submission queue | **Highest FPS opportunity**. The Quest exposes four queues and the measured shared-lock waits are 62–66 ms. A dedicated present queue may recover much of the 64.6 ms frame interval if the shared lock is dominant. | Same settings and route, single vs dual queue A/B, blocked time, actual visible cadence, GPU timings, no sync or lifecycle regressions. |
| D3 | Fix Android surface/compositor pacing and unnecessary presentation work | **High**, conditional on D1/D2. A 59 ms present call can still limit visible FPS with a separate queue. Android/Quest specific policy; shared instrumentation. | Surface capabilities and modes, BufferQueue/latch timings, guest swaps vs unique presented frames, latency and sync. |
| D4 | Make shader preparation substantially faster | **High for startup**, approximately 48 s post-A delay. Android driver cache work, reusable native pipeline infrastructure. | Warm/cold preparation at the same pipeline recipe count, per-driver cache receipts and worker timings. |
| D5 | Reduce measured render passes, transfers and bandwidth on mobile GPUs | **Potentially high** after presentation isolation. General Vulkan optimizations may also benefit Apple and desktop. | GPU timestamps, attachment/resource counters, render parity and guest readback tests. |
| D6 | Optimize guest and GPU command-processing CPU, scheduling and audio | Conditional on runnable CPU hotspots or scheduling stalls. Android ARM64 first, reusable codegen/CPU changes on other targets. | Per-thread CPU/runnable/blocked metrics, profile-guided held-out song comparisons, stable power and audio. |
| D7 | Qualify sustainable performance and player journeys | Android release requirement. | Full songs, Results, input, settings, thermal soak and platform regression matrix. |

### D1. Measure the current build

- Use the established Android ARM64 build/package directory, identify the deployed APK and native build, then capture the same panel extent, song by stable ID, song segment, variant, power-ups, settings and input. Use the existing Android importer package. Record OS/driver identity and effective render scale, requested FPS/vsync, supported present modes, surface size, queue families/counts and enabled extensions. Include a warm and cold shader-preparation run and a repeat song in the same process.
- Reuse `gpu.xenos.gpu_timing=true`, [matched performance tools](../../../scripts/diagnostics/matched_performance.py), [frame diagnostics](../../../patches/rexglue-sdk-v0.11/0116-xenos-frame-diagnostics.patch) and [stutter attribution](../../../patches/rexglue-sdk-v0.11/0062-stutter-attribution.patch). Add Android-specific bounded, opt-in receipts for queue mutex wait (including the refresh fence), present call, acquire, fence wait, recording, driver submit, submission completion, swap generation and actual displayed frame. Collect histograms or aggregate counters without the thousands of per-frame warning lines, then compare diagnostics off/on. Keep metric scope and clock alignment explicit.
- Extend the existing Apple presentation-timing implementation from [0126](../../../patches/rexglue-sdk-v0.11/0126-apple-drawable-display-timing.patch) where its use of `VK_GOOGLE_display_timing` is portable. The Quest advertises that extension, `VK_EXT_swapchain_maintenance1` and 48-bit graphics/compute timestamps. Check feature enablement and query availability before use. Capture Android Perfetto scheduling, CPU frequencies, thermal, SurfaceFlinger FrameTimeline/BufferQueue and GPU render-stage/counter data where supported by the headset. If a source is unavailable, keep the missing observation explicit and use bounded CPU/GPU spans.
- Keep capture overhead bounded, separate the headset's current idle measurements from data collected during gameplay, and compare headset panel performance with normal foreground Android on a phone with an Adreno GPU and another vendor GPU where available.

### D2. Separate presentation queue

1. On capable Android devices, request two queues from the graphics/compute family, use queue 0 for guest rendering, mailbox refresh, and paint submission with their existing ordering, and use queue 1 exclusively for presentation. Prefer the existing selection of a distinct present-supported family when appropriate. Keep single-queue support for devices that expose only one queue, and retain the ability to compare both configurations in a diagnostic run.
2. Preserve all acquire/present dependencies, per-swapchain-image semaphore reuse, queue external synchronization, queue-lifecycle permits, error handling and fence-based retirement. Do not move the paint submission to another queue until the guest-output producer/consumer dependencies have explicit cross-queue synchronization. Audit queue-idle/device-idle, surface replacement, suspend/resume, cache reset, swapchain recreation and device-loss paths for all enabled queues. The same-family queue experiment avoids new image ownership transfers. Vulkan's presentation semaphore lifetime needs particular care. [Vulkan semaphore reuse guidance](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)
3. Measure queue lock wait separately from time inside the driver and visible output. Reaching 30 FPS (1.94× the baseline cadence) requires recovering approximately 31.3 ms per frame. Reaching 60 FPS (3.88×) requires approximately 47.9 ms. These are targets, conditional on the other CPU, GPU and compositor work fitting within the remaining budget. An improved guest frame rate without improved display cadence is an incomplete D2/D3 outcome.
4. Keep the Android experiment capability-gated. Consider enabling the common path on Windows/Linux Vulkan and Apple MoltenVK only with evidence on their applicable queue family and synchronization models. D3D12 and Xbox's D3D12 path have independent presentation synchronization. Reuse and extend the owning SDK patch where practical, record patch lineage, replay the full active v0.11 stack and compile all available affected configurations.

### D3. Investigate Android window-system presentation

- Compare supported FIFO and MAILBOX modes on the same Quest panel, recording actual cadence, queue latency and CPU/GPU cost. The tested session had MAILBOX and vsync false. Test a game-generated frame stream and a minimal equivalent Vulkan surface/present probe with the same extent and presentation mode, so driver/Quest panel costs can be isolated from game scene work. Do not change shipped VSync or frame-rate semantics without evidence and approval where feature behavior would be limited.
- If the long calls are inside Android's presentation path, compare existing present scheduling against Android Choreographer/Surface frame-rate hints and an opt-in AGDK Frame Pacing (Swappy) Vulkan integration or equivalent native timing policy. Preserve the user's target FPS and avoid competing SDK timers. Swappy provides frame pacing and latency statistics, and may insert queue work itself, so compare rather than assuming it fixes this bottleneck. Test surface changes and paused/input overlays. [Android Frame Pacing](https://developer.android.com/games/sdk/frame-pacing/)
- Coalesce redundant overlay-only paints when the output and UI have not changed, keep the latest guest output available independently, and avoid extra submissions/fence signals where dependencies allow. Preserve immediate UI feedback and screenshot content. Confirm the existing mailbox and overlay pacer behavior in [presenter.cpp](../../../rexglue-sdk/src/gpu/xenos/host/presenter.cpp) before altering it. Count actual swapchain images and compositor-queued frames. Any buffer-count adjustment must preserve correctness and bounded input latency.
- If the lightweight surface probe remains slow on Quest but performs well on standard Android, isolate the Quest 2D panel compositor limitation. A native Quest presentation route would then be a separate prototype, with panel/headset input, lifecycle and presentation guarantees. Establish that need before investing in an OpenXR route.

### D4. Reduce repeat compilation and first-run preparation

- Audit `cache/runtime`, native cache identity (driver/device UUID, shader/storage schema, render configuration, recipe hash) and cache persistence across process restarts, OS cache eviction, upgrades and settings changes. Preserve valid entries and measure driver pipeline creation with and without cache blobs. Investigate why the earlier cache-reused run still spent ~54 s in post-A loading. Separate translation, pipeline creation, worker contention, loading screen and cache serialization time.
- Tune `vulkan_pipeline_creation_threads` through matched A/B measurements (current auto setting `-1`). Shared driver synchronization on a mobile CPU may make excessive parallelism counterproductive; choose a measured setting per device class while retaining asynchronous preparation and render/audio responsiveness. Avoid duplicated pipeline creation across boot and post-A recipes, reuse immutable pipeline state where valid, and persist successful compatible native cache data. Measure first and warm startup independently. Device advertises `VK_KHR_pipeline_binary`; investigate only if its features are enabled and the existing cache path fails to realize worthwhile repeat gains. Do not ship device-specific binaries across incompatible drivers.
- Keep all required 444 recipes and preparation correctness. An optimized loading route must avoid introducing expensive first-use compilation into songs. This work has limited expected steady-state FPS impact because current active gameplay creates only one sub-millisecond guest pipeline.

### D5. Optimize measured GPU work on tile-based mobile GPUs

- Use native timestamps from D1 to rank guest draw passes, EDRAM tile ownership transfers, resolves, texture loads, shared-memory uploads, barriers and final presentation. Compare effective render extents and GPU busy time. Reuse the existing direct RGBA8 load/resolve/write-through paths, range-backed resolves, transfer rectangle reuse, bounded transfer render areas and frame diagnostics from the active SDK lineage. Both tested sessions already exercise the RGBA8 fast paths extensively.
- If transfer/resolve dominates, inspect repeated guest-memory writes and sampleable output aliases. Extend compatible resolve write-through and unchanged-region reuse, fuse redundant conversion/copy passes, and use measured dirty ranges instead of reloading unchanged contents. Maintain Xbox 360 tiling, endian, format, precision, MSAA, CPU readback and coherency semantics, with exact fallback for unsupported resources. Measure bytes and pixels per frame, including overlapping counters, and compare intermediate resources plus gameplay frames.
- If render-pass transitions dominate, measure draw-pass exit reasons, tile-store/load traffic, and attachment bounds. Keep compatible rendering within a pass, avoid unnecessary barriers and use exact dirty/load/store regions where ownership proves the result. Avoid discarding retained EDRAM tiles or suppressing guest-visible draws. If shader execution dominates, profile the most costly actual shaders before specializing safe precision/storage operations or optimizing generated SPIR-V. Validate on Adreno and a non-Adreno Android GPU, then desktop Vulkan and MoltenVK.
- Distinguish the title's existing resolution/adaptive policy from the new GPU work. The historical session was already admitted at 720p, so it offers no evidence that lowering the ceiling is a viable primary fix. Compare the new adaptive tiers on the current build for diagnosis. Any proposal to reduce existing render or quality options requires prior approval.

### D6. Improve CPU throughput and sustainability

- Profile actual running CPU time on guest main/render, GPU command processor, presentation, compiler and audio threads after removing proven blocking wait. Use the existing `CLOCK_THREAD_CPUTIME_ID` duration sampling in [Android lifecycle](../../../src/platform/android_lifecycle.cpp), Perfetto, and ARM64 sampling where available. Examine hot guest functions and PM4 replay/descriptor/state validation and memory handling. Evaluate existing tracing overhead with bounded instrumentation. Avoid optimizing guest instructions based only on the current 62 ms wall spans.
- Audit the Android performance hint integration. It currently opens a session for the guest draw thread with CPU duration and the selected frame deadline, during foreground songs. Log admission/rejection, retry after transient errors, and test adding demonstrated critical GPU command-processing thread IDs with appropriate work deadlines. Qualify scheduler placement, CPU frequency, power and thermal behavior; avoid forcing a permanent frequency or affinity policy. [Android Dynamic Performance Framework](https://developer.android.com/games/optimize/adpf)
- If actual guest CPU or instruction-cache misses remain substantial, reuse the existing `RBBLITZ_GUEST_PROFILE_GENERATE` / `RBBLITZ_GUEST_PROFILE_USE` pipeline and [mobile profile checkpoint](../../../src/diag/mobile_guest_profile.cpp). Train ARM64 PGO on title, menu, dense gameplay and power-ups, compare on held-out tracks after warming, and measure text size, startup, per-frame running time and thermal behavior. Test shared recompiler hot-path improvements across ARM64/x86-64 only when indicated by a profile.
- Investigate audio specifically if starvation occurs during stable gameplay. Preserve latency, timing, mixing and synchronization. Use silent PCM/telemetry validation and the existing SDL Game audio role, and qualify background/resume behavior. Current capture establishes substantial frame pacing loss with a shutdown-adjacent audio starvation event, so audio buffer tuning is lower priority.

### D7. Release and E2E acceptance

Use the [E2E plan](../todo/2026-12-13-end-to-end-testing-plan.md), [adaptive video coverage](../../../scripts/acceptance/adaptive_video_coverage.json) and [Android performance coverage](../../../scripts/acceptance/android_performance_coverage.json). The Android cases are recorded below and in the inventory. Live device navigation requires the normal authorization and screenshot evidence.

| Case | Acceptance | Targets |
| --- | --- | --- |
| AND-PERF-01 | Cold install/import and repeat launches to title/menu, including restored cache, accepted recipes, and restart/version upgrade. Compare post-A wall time and absence of compilation spikes in gameplay. | Quest 3, phone Adreno; Android non-Adreno where available |
| AND-PERF-02 | Matched full song using ordinary controls, 30 FPS milestone and stable 60 FPS target, continuous audio timing, cadence, note/power-up response, named Results, score/save and return to menu. Compare queue, write-watch and exact event-wait policies independently, and measure actual presented unique frames as well as guest swaps. | Quest 3, Android ARM64 phones; Retail and Ultimate fixtures |
| AND-PERF-03 | Repeated portrait/landscape and panel resizing, pause/resume, app interruption/re-entry, swapchain rebuild and quit while warmed. Inspect captures for image corruption and correct touch/controller inputs. | Quest panel, Android phone; shared Vulkan changes across Linux, Windows and Apple |
| AND-PERF-04 | Repeated songs for at least 20 minutes, recording sustained percentile frame times, thermal status, power, audio gaps, and memory growth. Same quality and FPS target throughout except normal dynamic scaling. | Quest 3 and physical Android phones |
| AND-PERF-05 | Capability fallbacks and visual equivalence for queue selection, resolve/load and synchronization changes. Exercise 1× and admitted scaled targets, MSAA settings, explicit fixed modes and adaptive settings, render recovery and screenshot path. | Android plus affected Windows/Linux Vulkan, macOS/iOS MoltenVK; D3D12 regression cases for shared code |

For each A/B run, report mean and p95/p99 guest frame intervals, p95 actual display intervals, share of frames over the target budget, worst gaps, queue-lock time, GPU timestamps and audio underruns. Target p95 within 16.67 ms plus measured display-timing tolerance at 60 FPS, with no recurring 50 ms gaps. Record the same statistics at the intermediate 30 FPS gate. Require repeat results and no regressions to image, inputs, rhythm timing or existing settings. Test at the same effective internal resolution when attributing performance to an individual change. Use Android ARM64 release native and packaging checks, Windows release build, focused unit tests through the Windows launcher, full SDK patch replay for SDK changes, and available platform build checks. Physical device coverage is independent of the emulator and desktop.

## 3. Reproduce the investigation

With the physical device connected, inspect the private logs from a debuggable package using the installed SDK tool. These commands read existing device state without launching or interacting with gameplay.

```powershell
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
& $adb devices -l
& $adb shell run-as org.rbblitz.android.dev ls -lh files/user/Diagnostics
& $adb exec-out run-as org.rbblitz.android.dev cat files/user/Diagnostics/game.1.log
& $adb exec-out run-as org.rbblitz.android.dev cat files/user/Diagnostics/game.log
& $adb exec-out run-as org.rbblitz.android.dev cat files/user/Diagnostics/previous.log
& $adb shell cmd gpu vkjson
```

Use the final `reason=title_stopping` summary for whole-session totals, or a completed phase-change snapshot for a bounded phase in a running session. Divide `total_us` by `count * 1000` for mean milliseconds, and use active phase start/end and the guest frame count for FPS. For detail, group individual event records by phase, event and exact `site`, and report nearest-lower empirical percentiles of available `duration_us` records. Do not sum nested `present` scopes. Read `vulkan.guest_queue_wait` and `vulkan.guest_submit` as independently nested spans of the same submission. Retain compact evidence after cleaning the disposable captures.

The highest-priority open question is whether the long `vkQueuePresentKHR` call comes from GPU completion or the Android/Quest presentation path. D1–D3 resolve this before major rendering or recompiler changes. Performance gains, current-build Quest behavior, the other Android devices and all cross-platform device/renderer acceptance remain unverified.

## 4. Implementation record

### 2026-12-21 — First Android queue-isolation candidate

- D1. Added read-only `android-collect` and `android-analyze` commands to the matched performance tool, including rotated logs, package digest, device capabilities, cumulative power/presentation receipts, GPU query spans when enabled, and phase/site statistics. Added Android guest-thread running-time and cumulative presentation counts to existing opt-in performance sampling. The collector reproduced 1,414 guest frames at 64.600 ms and 1,024 logged present samples at 59.115 ms from the historical Quest session. All 41 Python tool tests passed. See [diagnostic capture instructions](../../engine/diagnostics.md). Native display-latch timestamps and Perfetto scheduler/GPU capture on the new build remain pending.
- D2. [SDK patch 0145](../../../patches/rexglue-sdk-v0.11/0145-android-vulkan-presentation-queue.patch) admits a second graphics queue only on Android when requested and advertised. The default is enabled. Guest work, paint and refresh use queue 0, presentation uses queue 1 only in the selected graphics family, and failed two-queue device creation retries with one queue. Queue capability and chosen topology are logged. Dedicated presentation uses per-swapchain-image wait semaphores and presentation fences on devices admitting `VK_EXT_swapchain_maintenance1`; the fallback drains the presentation queue during retirement. The latter is the conventional core WSI retirement path, with the stronger fence guarantee on maintenance1. Queue lock and refresh driver submission now have separate timing sites. Single-queue devices and existing non-Android queue topology retain their paths.
- D3. Source review confirms normal live gameplay already paints on a distinct presentation thread because `XenosPresentation` registers an overlay layer throughout its lifetime. Synchronous paint from guest output is therefore not the demonstrated historical path. Preserve the existing pacing policy for the first A/B. Measure actual guest and display cadence, compare the advertised present modes and use a minimal surface probe if presentation remains slow.
- D4. The Quest retained a 7,647,210-byte native cache file and 444/444 preparation ledger with 46,843 ms of preparation. An identity change following SDK recompilation invalidates prior blobs. The native-cache reuse counter counts load/merge operations and cannot indicate per-pipeline driver hits. Four worker-equivalent creation spans already account for most of the latest loading delay. [SDK patch 0146](../../../patches/rexglue-sdk-v0.11/0146-vulkan-pipeline-preparation-feedback.patch) adds cache-open status/identity and aggregate Android Vulkan 1.3 preparation driver feedback and worker receipts. It leaves worker count and storage policy unchanged until matched warm runs establish the cause.
- D5 and D6. Android native GPU queries and active-thread CPU attribution should identify the next GPU or CPU workload. No render-quality, dynamic-resolution, frame-rate, shader precision or scheduling constraint is introduced. Prioritize optimizations using current-build results.
- Validation. Full active SDK replay passed with 118 patches and the FFmpeg patch, zero files requiring updates. The configured NDK ARM64 API 31 syntax checks passed for Vulkan device, instance, presenter and pipeline-cache translation units. The SDK queue policy fixture was expanded for capability admission, the opt-out and differing families. Windows and Android packaging validation are recorded separately below. Physical rendering, actual displayed frame cadence, audio, latency and thermal acceptance remain unverified.
- D7. Added AND-PERF-01 through AND-PERF-05 to the [coverage inventory](../../../scripts/acceptance/android_performance_coverage.json). The device navigation adapter and live execution remain pending; the existing read-only capture and analysis path can evaluate manually driven sessions.

The immediate gate is a matched current-release Quest A/B with the same song and effective internal resolution. Warm each setting separately. The first queue split is an optimization candidate; the 30 and 60 FPS milestones require device observation.

### 2026-12-21 — First build and deployment

- Nine queue policy assertions passed with the production header in a headless C++ compile. The first Windows build reached a stale generated glslang PCH failure following CMake reconfiguration; the generated precompiled-header files were cleared in the two active preset trees and the release build retried.
- The Android ARM64 host tools and native release game, setup, and Vulkan backend built with NDK r29. Gradle 8.13 assembled the importer debug APK, package `org.rbblitz.android.dev`, version code 9. The packaged Vulkan library contains the queue selection and preparation feedback receipts.
- ADB in-place installation succeeded on the connected Quest 3 at 21:08:20. The installed package reports ARM64 ABI, version 0.1.0/code 9 and SHA-256 `62e7c37cd5b4b7eb90a593d158faeca091d5647d4a7cf78eae9397f898aff3dd`, matching the standard local `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`. No game navigation was performed.
- Repository-wide documentation checker reports the existing 36 errors and 201 warnings. The new plan and coverage references resolve.
- APK audit passed signature, alignment, manifest, asset, ABI and ELF checks. Audit receipt is `out/performance/quest-2026-12-21/queue-candidate-apk-audit.json`. Windows release build completed successfully after regenerating stale PCHs. The 14 focused CTest suites passed, including SDK patch stack, matched performance tools, presented guest frames, present resize, mobile render scale, iOS lifecycle, all three compile trace configurations, shader catalogue, Vulkan resolve scale, descriptor cache, native conversion, and audio stability. Windows checks were headless.
- Version 9 is ready for physical acceptance. The game was not navigated by the capture or deployment steps. The next implementation decisions (D3–D6) depend on current-build Quest measurements with comparable settings and the user's selected live-test workflow. Actual fps gains, visual parity and non-Android live Vulkan regressions remain open.

### 2026-12-21 — Queue candidate physical gameplay and next Android changes

The owner exercised version code 9 on the physical Quest. A compact receipt is retained at `out/performance/quest-2026-12-21/queue-candidate-gameplay.txt`. The active song ran from 21:23:53.824 to 21:25:14.185 and ended in Pause. The device reported graphics queue family 0 (four advertised, two enabled), presentation queue index 1, four swapchain images and `present_fences=true` throughout the observed panel recreations.

| Measurement | Historical v8 | Queue candidate v9 |
| --- | ---: | ---: |
| Active guest frames | 1,414 | 2,260 |
| Mean guest frame interval | 64.60 ms | 35.54 ms |
| Guest cadence | 15.48 FPS | 28.14 FPS |
| Guest frames ≥50 ms | 1,406 | 1 |
| GPU command processor frame interval | 64.59 ms | 35.53 ms |
| Menu cadence | 47.2 FPS | 59.2 FPS |
| Post-A loading | 47.56 s | 35.37 s |
| Internal gameplay extent | 1152×720 (Quality) | 993×720 (Performance) |

The observed cadence improves by approximately 82%, with the queue 1 and present-fence receipts confirming the new path is active. The panel extent and automatic mode also changed, so the comparison is directional. GPU/guest CPU spans and successful presents still do not establish distinct displayed frames or native GPU execution time. No active-song present site exceeded the 50 ms trace threshold; the remaining ~35.5 ms is outside the range resolved by that threshold. A same-build repeat with GPU queries and frame sampling is needed. The 60 FPS target requires recovering another ~18.9 ms.

Native cache feedback identifies 418 valid prepared pipelines, 116 application-cache hits and 136.565 s summed creation time. The previous cache envelope was rejected after the SDK build identity changed. Warm same-build data remains necessary for D4; there is no evidence for changing the worker policy yet.

D5: enable the existing exact shared-memory upload snapshot cache at 32 MiB as an Android title default when the admitted app headroom has room for its pages and metadata. The existing Windows Vulkan matched test reduced 1080p GPU median from 22.72 ms to 12.37 ms with this policy; that result establishes motivation and does not predict the Quest gain. Existing guest writes, GPU invalidation, byte comparisons, explicit rollback and fallback paths remain. Quest reports ample headroom for the cache. Mobile admission and safe graphics defaults remain independent.

D3: extend the optional surface timing CSV from the existing Apple capture to Android via advertised `VK_GOOGLE_display_timing`. Mark unavailable timestamps explicitly and report host acquire/paint/submit/present spans through the same capture, retaining the existing Apple format and controls. Keep the present-fence extension chain intact. The current diagnostics collector identifies the current session and reads the Android timing receipt when a successful write exists. Android surface timing does not represent full headset display cadence.

Font acceptance: the Quest trace establishes missing system caption and keyboard fonts. Android packages open compatible font faces for the existing host caption/keyboard roles with original licenses. PC paths retain their system fonts. Quest shadows were confirmed correct, and no shadow change is needed. Host font visual parity is still pending.

### 2026-12-21 — Timestamped Quest capture and upload batching

The temporary diagnostic configuration produced native GPU timestamps and the guest-frame CSV on version 9. The end of the run was interrupted by Quest Link activation on cable reconnection. Analysis uses the earlier uninterrupted 10.03 s active-song sample (`254986334579`–`254996364383` steady microseconds, 248 complete GPU frames, internal 979×720), before the interruption. This is an instrumented diagnostic run, so the guest cadence differs from the prior 28.14 FPS uninstrumented run. Compact evidence is `out/performance/quest-2026-12-21/queue-candidate-gpu-window.json`.

| Metric in clean window | Value |
| --- | ---: |
| Native GPU frame median | 35.44 ms |
| Native GPU frame p95 | 52.84 ms |
| Draw pass starts, median | 377 per frame |
| Shared-memory upload pass exits, median | 351 per frame |
| Attachment exits, median | 23 per frame |
| GPU attachment scope sum, median | 3.04 ms |
| GPU resolve scope sum, median | 1.74 ms |
| GPU present scope sum, median | 0.27 ms |
| Guest refresh cadence | 24.73 FPS |
| Guest thread CPU time | 91.15% of one core |
| Thermal status | 0 |

The GPU frame time and pass counts identify excessive render pass exits as the next measured bottleneck. Enable both the budget-admitted exact snapshot cache and existing dependency-checked shared-memory upload batching on Android, keeping them independently configurable for A/B. SDK patch 0070 owns the transfer-ordering and read/write hazard checks; its Android eligibility is extended and the dependent contexts in 0098, 0101 and 0107 are updated. Vulkan code still rejects aliased uploads, read/write or untracked passes and retains transfer visibility barriers. The title enables batching during regular Android graphics startup; the SDK default stays off for Android recovery, preserving explicit overrides. Windows/Linux queue behavior and Apple's established batching policy stay unchanged. No shadow, render-resolution, or FPS-limit changes are made.

The warm diagnostic launch also confirmed acceptance of the 7,641,271-byte native cache payload and all 418/418 prepared pipeline application-cache hits. Post-A loading completed in 2.037 s. Cache preparation is now qualified for this same-build repeat, while driver-specific first-run compilation and other targets remain open. D6 still needs attribution of actual CPU running time to hot functions versus guest GPU-ring waits after reducing upload exits.

The diagnostic configuration was removed after collecting the run. Further physical gameplay is deferred. The next build contains the measured upload interventions, optional surface timing capture, and host font improvements.

Validation after enabling Android batching and the host fonts:

- Full SDK stack replay passed with 119 patches and FFmpeg, zero files needing update. SDK patch 0070 and dependent contexts replayed correctly. Android ARM64 Vulkan instance/device and presenter compilation was verified, including the new capture. Apple native hardware and Android x86-64 remain unverified.
- Windows release build completed. Parallel runtime DLL staging initially produced a transient permission error; source/destination digests matched, and the retry at reduced parallelism succeeded. All nine focused CTest suites passed: Android font atlas (including merged Cyrillic and all caption sizes), shared-memory snapshot, upload hazards, settings registry, mobile render scale, present resize, presented guest frames, texture descriptor cache and resolve scale. Python diagnostic checks passed 42/42 on retry after a scheduling-dependent sampler fixture missed a sample during the concurrent build. The Android APK audit unit suite passed nine checks.
- Font acceptance AND-FONT-01 is in the [coverage inventory](../../../scripts/acceptance/android_performance_coverage.json). [Packaged font origins and measured metrics](../../../assets/fonts/android/README.md) record the 1.37 MB asset addition and redistribution licenses. Host atlas layout is tested; device screenshots and visual parity with Windows await a later test.
- Diagnostics and performance changes preserve active settings and the user's selected FPS limit. The existing 60 FPS target remains the immediate milestone.

### 2026-12-21 — Upload candidate build and handoff

- Windows release completed and the Android ARM64 release native game, setup and Vulkan backend completed. The existing importer packager and Gradle 8.13 assembled version code 10 at `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`, SHA-256 `1f01e81c742f36e7235eb7864741661142f77ff197ba2d8d8352ff0028de1e0b`. The packaged native libraries contain the Android display timing, upload batching and font markers. The audit verified all four font faces, license notices, signature, alignment, manifest, assets and ELF checks; receipt `out/performance/quest-2026-12-21/upload-candidate-apk-audit.json`.
- ADB in-place installation was attempted, but the Quest disappeared from the device list during streaming installation. No deployment version is verified for this candidate. It remains available at the standard APK path. The earlier version 9 was confirmed on the device before capture.
- The repository-wide documentation check retains 36 existing errors and 201 warnings. All focused Windows and Python checks cited above passed on the final build/appropriate retry. The newly enabled Android paths have no physical-gameplay FPS or visual acceptance receipt yet. The owner has deferred further gameplay tests; no additional UI navigation or playback was performed.

### 2026-12-21 — Upload candidate gameplay and next workload attribution

Version code 10 was subsequently installed and exercised on Quest 3. The stable active-song phase ran from 22:52:37.442 to 22:53:41.807. The phase-change snapshot was collected while the process remained alive in Pause. Compact receipt: `out/performance/quest-2026-12-21/upload-candidate-gameplay.txt`.

| Measurement | v9 queue candidate | v10 upload candidate |
| --- | ---: | ---: |
| Mean guest frame interval | 35.54 ms | 27.89 ms |
| Guest cadence | 28.14 FPS | 35.85 FPS |
| Active guest frames | 2,260 | 2,306 |
| Guest frames ≥50 ms | 1 | 11 |
| GPU command processor mean frame interval | 35.53 ms | 27.88 ms |
| Logged internal guest target | 993×720 | 1101×720 |

The upload candidate improves average cadence by 27% despite a larger logged guest target. These runs differ in effective geometry, so the gain is directional. The next 60 FPS milestone requires recovering about 11.2 ms per frame. Native GPU query timing was disabled in this ordinary session. The same-build warm-cache gate remains separate from the cold preparation after the APK update (418 valid pipelines, 116 application-cache hits, 275.04 s aggregate driver time).

The admitted 32 MiB exact upload snapshot and transfer batching are active. During gameplay, ten-second windows reused 0.67–0.99 million unchanged pages while uploading approximately 8–20 thousand pages. The non-exact CPU physical write-watch callback currently expands the invalidated range to as many as 64 host pages. On 4 KiB hosts this can invalidate 256 KiB per fault and cause repeated exact comparisons and dependent resource invalidation. The next candidate narrows the Android Vulkan watch groups with unchanged byte-level upload correctness and measures both invalidated pages and faults.

An independent read-only Simpleperf sample of the original process after Pause measured 99.89% of one CPU core on guest Main XThread 10890. Among 415 user-mode samples (zero lost), 69.16% were in `__imp__sub_82511D80` (ring watchdog), 7.95% in its hook, 9.88% in `__imp__sub_8251E390` (ring-space loop) and 11.08% in watchdog callee `__imp__sub_821934A0`. This confirms excessive polling in the observed state; active-song CPU percentages require their own measurements. Review exact GPU cursor notification and missed-wakeup behavior before admitting the event wait by default on Android.

Ordinary Android gameplay now records the existing ten-second power/CPU/cadence receipt without requiring a separate frame-capture run. [SDK patch 0148](../../../patches/rexglue-sdk-v0.11/0148-android-vulkan-gpu-timing-sampler.patch) samples every 60th guest frame using submission-only timestamps on supported Android Vulkan queues. Full draw/attachment/resolve attribution remains available through the opt-in query trace. The analysis tool reports complete sampled submission sums by phase, rejecting missing, dropped and duplicate submissions.

[SDK patch 0149](../../../patches/rexglue-sdk-v0.11/0149-android-fine-shared-memory-write-watches.patch) admits 8-page non-exact CPU write-watch groups on regular Android Vulkan startup. The previous 64-page mode remains independently selectable and is used during graphics recovery. The shared boundary algorithm preserves the previous GPU-written and scaled-resolve bounds and exact notifications. The existing snapshot fixture now tests both group sizes and all page ranges across two bitmap blocks against a pagewise reference. Ten-second watch counters provide callback counts and requested/invalidated spans for the next comparison. Finer groups may increase OS fault frequency, so qualify the net change using those counters and cadence.

Android normal startup admits the verified-address event ring wait using 0111's existing atomic cursor recheck and bounded watchdog wait. Unsupported aliases fall back to the guest poll, and explicit settings and graphics recovery admit the original path. Other targets keep their existing defaults. This candidate addresses the observed post-pause busy polling; its effect during live gameplay remains unmeasured. The historical guest gameplay PGO profile is readable with the Android NDK toolchain, but profile applicability and held-out ARM64 gameplay qualification remain open. Do not assume that the Windows profile is suitable for a mobile release.

The affected physical acceptance cases are AND-PERF-02 (cadence, response, Results, audio and policy comparisons), AND-PERF-03 (pause/resume and lifecycle), AND-PERF-04 (sustained CPU/GPU and thermal behavior), and AND-PERF-05 (recovery and visual/capability equivalence). The existing coverage entry now includes the independent policy comparisons. Native device navigation and physical acceptance remain pending.

Validation: the full SDK replay passed with 121 SDK patches and one FFmpeg patch, zero files requiring updates. Windows AMD64 release and Android ARM64 release native game, setup and renderer builds completed. All ten focused CTest suites passed (snapshot/page-boundary reference, upload hazards, preparation settings registry, mobile render scale, present resize, presented guest frames, Vulkan texture descriptor cache, resolve scale, Android font and matched performance tools). The diagnostic suite passed 43 tests. The documentation checker retains 45 repository-wide errors and 202 warnings following unrelated plan moves and older stale links. References in the touched performance documents resolve. The native SDK event-wait fixture exists but was not executed separately in this production build. Other physical Android devices, Android x86-64, macOS/iOS, Linux and device visual equivalence remain unverified.

Version code 11 assembled successfully at the established importer APK path `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`. APK audit passed with receipt `out/performance/quest-2026-12-21/fine-watch-candidate-apk-audit.json`. The packaged native libraries contain the fine watch, event wait and sampled timing markers. ADB in-place installation on Quest 3 succeeded at 23:38:26, with ARM64 ABI, version 0.1.0/code 11 and matching local/installed SHA-256 `1590b2a944ec36144835b25782315e39d629ff8f16e769ad65f804b44d8b3ead`. No UI navigation was performed.

The next physical measurement is ordinary version 11 gameplay. Examine complete sampled GPU durations, CPU running time, write-watch faults and invalidation spans at comparable geometry, along with actual output cadence and audio. If GPU work remains above the 16.67 ms budget, qualify the existing raster-bounded compact RGBA8 target path on Adreno for further draw/attachment traffic reduction. If GPU time fits but the guest remains CPU-bound, attribute the remaining hot functions and qualify the ARM64 guest PGO workflow. The 60 FPS target and sustained-device acceptance remain open.

### 2026-12-21 — Fine-watch candidate physical gameplay

Version 11 completed a 63.93 s active-song phase at a logged 1050×720 internal extent. The phase-change capture and sampled GPU query receipts are retained in `out/performance/quest-2026-12-21/fine-watch-candidate-gameplay.json`.

| Measurement | v10 upload candidate | v11 fine-watch/event candidate |
| --- | ---: | ---: |
| Guest frames | 2,306 | 2,137 |
| Mean guest frame interval | 27.89 ms | 29.90 ms |
| Guest cadence | 35.85 FPS | 33.44 FPS |
| Guest frames ≥50 ms | 11 | 2 |
| GPU command processor frames ≥50 ms | 6 | 0 |
| GPU submission sample median | Unmeasured | 29.64 ms |
| GPU submission sample p95 | Unmeasured | 33.39 ms |
| Guest main thread active-song CPU | Unmeasured | 29.45% of one core (five complete 10 s windows) |

All 36 sampled GPU frames exceeded the 16.67 ms budget, and none were incomplete. Native submission sums averaged 29.08 ms, close to the 29.90 ms mean elapsed frame interval. The sampled GPU work identifies the main remaining bottleneck. The directional average FPS comparison is affected by differing internal geometry and song conditions. The reduced long-frame count supports the observed improved stability. Audio underrun totals remained unchanged during the sampled active-song windows and the thermal status was 0.

The shader event wake occurred during gameplay. A repeat two-second read-only Simpleperf measurement on the v11 main guest thread (19505) after Pause reported 33.22 ms task-clock over 2.001584 s, or 1.66% of one core, compared with the earlier v10 post-play measurement of 99.89%. This confirms that the busy polling reduction is effective in the observed post-play state. CPU profiling and PGO are lower priority for the 60 FPS target while native GPU durations exceed budget.

The 8-page watch policy is active. Over a 60.045 s wholly active window there were 5,146,417 reused snapshot pages, 107,606 uploaded pages, 16,046 non-exact write-watch callbacks and 128,368 expanded watch pages. The per-frame `gpu.xenos.clear_memory_page_state` coherency refresh accounts for the remaining broad revalidation. [Prior validation](../../engine/vulkan-performance.md) found that writable physical spans can bypass notification, so disabling this refresh risks stale GPU data. Comprehensive write tracking or a proven selective retention policy is required before modifying it. This CPU-side work is lower priority while GPU execution dominates cadence.

### 2026-12-21 — Same-build Adreno render-target comparison

All 36 complete active-song samples contain three GPU submissions. Median times by position are 25.596, 1.638 and 1.225 ms. The first submission accounts for approximately 88% of aggregate sampled GPU execution. Resolve and presentation changes alone have a limited potential contribution to the remaining frame budget.

The existing [SDK patch 0115](../../../patches/rexglue-sdk-v0.11/0115-compact-rgba8-render-targets.patch) supports raster-bounded single-sample RGBA8 native images through Vulkan capability admission, conservative access bounds and prefix-preserving promotion when a later access requires more rows. The Quest uses 1× draw scale and advertises native stencil export and dynamic rendering, while fragment shader interlock is unavailable. The compact RGBA8 implementation applies to the existing Android Vulkan backend. Depth/stencil and unsupported color/sample configurations retain their full-size paths.

Prepared an independent same-build experiment using the current verified version 11 APK. The device did not have `files/user/rb_blitz.toml`; created and read back the single setting `gpu.xenos.compact_rgba8_render_targets = true` in that file. It takes effect at the next title restart. The setting can be reverted by changing its value to `false`. Native capability admission, compact allocation, visual parity and throughput are unverified until the next physical session. No game launch or navigation was performed. This avoids another rebuild and preserves the cache identity and all other profile settings for comparison.

If the compact allocation does not recover meaningful time, qualify a separate ordinary draw-pass render-area candidate. The current Vulkan draw pass begins with the full physical framebuffer extent even when the union of draw scissors is substantially smaller. A deferred-stream implementation could accumulate conservative clipped draw rectangles and amend the render-area arguments before execution, preserving draw order, existing attachment LOAD/STORE operations and full-area fallback for unknown cases. The earlier macOS draw-scissor-union prototype did not improve throughput and increased backpressure, as recorded in [Vulkan performance](../../engine/vulkan-performance.md). Any renewed implementation should therefore start as a device-qualified Android opt-in, with separate legacy/dynamic rendering coverage, correct interaction with shared-memory upload hoisting, MSAA/attachment ownership and exact pixel-equivalence fixtures. The existing bounded transfer render-area setting is an independent lower-priority A/B for narrowly attributed attachment transfer and resolve work.

Current ordinary timing measures submission duration without pass-exit attribution. If upload-related exits remain frequent following snapshot and batching changes, investigate exact subpage dirty uploads. A valid snapshot can bound changed byte ranges inside a page and avoid treating disjoint allocations as overlapping transfer hazards. Preserve immutable upload staging, GPU-write invalidation, earlier hoisted reads and writes, retry behavior, and full-page fallback whenever a reliable snapshot is unavailable. Establish current pass counts before implementing this path.

### 2026-12-22 — Compact target trial and next GPU work

The owner exercised the same version 11 APK with compact RGBA8 enabled, from 23:57:58.096 to 23:59:01.199 on 2026-12-21. The completed active-song phase lasted 63.10 s. Compact evidence is retained in `out/performance/quest-2026-12-21/compact-candidate-gameplay.json`.

| Measurement | v11 regular | v11 compact enabled |
| --- | ---: | ---: |
| Internal extent | 1050×720 | 1097×720 |
| Guest cadence | 33.44 FPS | 35.60 FPS |
| Mean guest frame interval | 29.90 ms | 28.09 ms |
| Guest frames ≥50 ms | 2 | 1 |
| Native GPU submission sum, mean | 29.08 ms | 27.31 ms |
| Native GPU submission sum, median | 29.64 ms | 27.50 ms |
| Native GPU submission sum, p95 | 33.39 ms | 29.93 ms |
| First submission median | 25.60 ms | 23.77 ms |
| Guest main thread CPU (complete active windows) | 29.45% | 29.30% |

The compact trial confirms native RGBA8 image-copy admission. The log records compact allocations at EDRAM bases 788 and 0, including promotion of the initial 768-row base 788 image to its 2352-row full height. The logged compact allocations saved approximately 14.8 MB of raw image bytes before promotion. The average native GPU submission duration improves by 6.1%, and the upper tail by 10.4%, despite the larger internal extent. Differing geometry and gameplay conditions prevent a controlled attribution of the full difference. All 37 sampled frames still exceed 16.67 ms and the first submission remains dominant. The existing audio, pacing and thermal sampling recorded no active-window starvation or thermal throttling. The warm native pipeline cache was accepted, with all 418 prepared pipelines reporting application-cache hits and post-A loading completing in 1.64 s.

D5 next: investigate attachment load/store bandwidth of ordinary draw passes with a separate restart-admitted bounded render-area path. The Vulkan render-area rules restrict attachment load and store effects to the specified region and require all rendering to be contained within that region. Use conservative alignment and the union of actual draw scissors, with full-area fallback for unproven conditions. [Vulkan render-pass specification](https://docs.vulkan.org/spec/latest/chapters/renderpass.html) Physical-device qualification and visual equivalence remain necessary. The ordinary sampled GPU trace should also expose pass starts and exit causes to determine whether finer-grained uploads can reduce repeated render-pass breaks. Preserve the completed compact trial and the existing device config for the next candidate comparison.

The latest wholly active 50.044 s upload window contained 70,747 uploaded pages and 4,396,393 reused snapshot pages, equivalent to approximately 40 actual uploaded 4 KiB pages or 160 KiB per frame. This reduces the potential benefit of finer upload ranges unless sampled pass-exit counters demonstrate frequent false aliases. Current hazards also round descriptor reads to 4 KiB, while shader-computed vertex offsets lack a native descriptor-size clamp. Subpage transfers alone cannot prove a safe finer read dependency and remain deferred pending attribution and an in-bounds access proof.

Another attachment-bandwidth candidate is to omit dynamic-rendering stores for attachments proven unwritten across the complete pass using Vulkan's `VK_ATTACHMENT_STORE_OP_NONE`. The existing host-target path uses STORE for all attached color and depth/stencil images, including accumulated attachments. First measure how often a pass retains only read-only attachments. Any implementation must derive conservative color, depth and stencil write masks from all emitted draws and use STORE for uncertain state, queries, resolve, clear, or unclassified operations. This is independent of render-area bounds, preserves incoming contents and existing dependencies, and requires device feature admission and explicit image-equivalence qualification. Legacy render passes need separate compatible variants.

[SDK patch 0150](../../../patches/rexglue-sdk-v0.11/0150-android-vulkan-bounded-draw-render-area.patch) implements the next Android candidate. Its independent restart control defaults off for general device admission. The regular host-target path uses one layer, LOAD/STORE and no attachment resolves. The deferred buffer accumulates every admitted guest scissor, aligns the clipped union and amends the render-area arguments at the existing stable command-stream offset before execution. Uncertain draws, side effects, transfer-pass reuse, queries, clears and unknown commands retain the original full area. Existing barriers and upload-hoist ordering are preserved. Other renderer and platform policies retain their previous areas. The earlier 0113 transfer-bound setting remains independent.

Ordinary sampled GPU receipts now contain draw-pass starts, exit reasons and full/effective area pixels without issuing per-draw GPU timestamps. The Android analysis tool summarizes submission positions, pass counters and render-area fractions for complete samples. Readable KGSL GPU current and maximum frequency values are included in the ten-second Android power receipt when available; absent or inaccessible readings report `-1`. These are instantaneous values useful for checking clock variation during a future comparison. The existing Android device acceptance case AND-PERF-05 now includes bounded draw areas and both dynamic/legacy render passes. The compact setting will remain enabled for the next Quest trial, which admits 0150 explicitly via its separate setting.

Validation: full SDK replay passed with 122 SDK patches and the FFmpeg patch, zero updates. The direct headless production-header tracker and deferred-stream test passed 17 checks for aligned union, edge clipping, unsupported draws, empty/negative/outside rectangles, reset and stable argument offsets after stream reallocation (`out/performance/quest-2026-12-21/bounded-draw-headless.txt`). Windows AMD64 release and Android ARM64 release native game, setup and renderer builds passed. Eleven of twelve focused CTest suites passed initially; the existing Windows attach sampler fixture collected two samples during the concurrent build and failed its greater-than-two assertion. Its isolated retry passed, and all 43 Python diagnostics tests passed in separate runs. The twelve-suite selection included shared-memory snapshot/upload hazards, Vulkan descriptor and resolve, presentation, GPU memory retention, native cache, preparation settings, mobile render scale, Android font and diagnostics. Documentation validation retains 45 repository-wide errors and 202 warnings with no errors in the updated performance/diagnostic/patch documents. Physical rendering equivalence, measured GPU gains, dynamic versus legacy comparison and other native devices remain pending. No game-driving E2E route was executed.

Version code 12 assembled successfully at `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`. APK audit passed (`out/performance/quest-2026-12-21/bounded-draw-candidate-apk-audit.json`) and the packaged libraries contain the new bounded-area configuration, area counters and KGSL frequency markers. ADB in-place installation succeeded on Quest 3 at 00:25:15 on 2026-12-22. Installed package 0.1.0/code 12, ARM64 ABI, SHA-256 `c49f336df97d2d0b4fd4d2a256755755bded20ccd514254e9bb86ad88793f26b` matches the local APK. Preserved the existing `gpu.xenos.compact_rgba8_render_targets = true` device setting and added `gpu.vulkan.bounded_draw_render_area = true`, with both parsed and verified by readback. The new path activates on startup; change its value to `false` for a same-version compact-only comparison. No title launch or gameplay was performed. The next capture will measure actual draw-pass exit attribution, area reduction and GPU execution against the 60 FPS target.

### 2026-12-22 — Bounded draw trial: no measured throughput benefit

Version 12 completed a 44.30 s active-song phase at 00:39:03–00:39:48. The compact evidence is in `out/performance/quest-2026-12-21/bounded-draw-candidate-gameplay.json`.

| Measurement | v11 compact only | v12 compact + bounded draws |
| --- | ---: | ---: |
| Internal extent | 1097×720 | 1119×720 |
| Guest cadence | 35.60 FPS | 32.14 FPS |
| Mean guest interval | 28.09 ms | 31.11 ms |
| Guest frames ≥50 ms | 1 | 1 |
| GPU submission sum mean | 27.31 ms | 30.24 ms |
| GPU submission sum p95 | 29.93 ms | 33.75 ms |
| First submission median | 23.77 ms | 27.33 ms |
| Guest main thread CPU, whole active samples | 29.30% | 28.82% |

All 23 complete sampled frames exceeded the budget. Their median draw-pass count was 26, with 23 attachment exits, two texture exits, one submission exit and zero shared-memory upload exits. This supersedes the historical 351-upload-exit observation from the pre-batching v9 diagnostic. The bounded area fraction was 0.49997 (12,318,656 versus 24,638,720 pixels across ordinary draw passes). The geometry reduction did not improve the observed GPU time. Device geometry was larger and the cold native pipeline cache changed, which makes the throughput comparison directional. Active windows reported 640 MHz current/maximum GPU frequency and thermal status 0. Audio underrun totals were unchanged through the active sample windows.

A read-only post-pause capability check reports the KGSL `msm-adreno-tz` governor, GPU frequency steps from 285 to 690 MHz, and a 690 MHz maximum after Pause. The active 640 MHz maximum is therefore a workload-dependent device limit. Earlier v11 logs lack frequency receipts, so clock variation is another comparison confounder. The device advertises Perfetto GPU memory, power and ftrace sources; no native `gpu.counters` or `gpu.renderstages` source is listed. Retain ordinary native timestamp attribution and avoid device clock constraints.

Reverted the device-only `gpu.vulkan.bounded_draw_render_area` override to `false` while preserving compact RGBA8, verified by readback. The code and isolated restart control remain available for further comparison; the option is not a proven Android throughput improvement. No UI navigation was performed.

The next D5 candidates must address attachment store/ownership and actual shader execution instead of further area or upload-pass tuning. Qualify STORE_OP_NONE only for proven unwritten attachments on supported dynamic rendering, retain full fallback, and sample native draw/attachment/resolve durations to attribute the dominant submission. Evaluate the existing exact integer reciprocal transfer-pitch technique independently on Adreno. Preserve the selected AA configuration, resolution and existing features.

The native 2× MSAA capability was reviewed separately. The device advertises native 2× support, but the current emulated guest 2× path selects two positions within a physical four-sample image. Vulkan's native two-sample standard positions differ from those selected four-sample positions, so image-equivalent substitution is unproven and can change coverage at edges. That title AA choice remains as selected. [Vulkan sample locations](https://docs.vulkan.org/spec/latest/chapters/primsrast.html)

The Vulkan store-none contract only preserves previously stored data when the pass makes no writes to the attachment. Any possible write must admit the existing store operation. [Vulkan attachment store operation](https://docs.vulkan.org/refpages/latest/refpages/source/VkAttachmentStoreOp.html) For the next build, detailed scope sampling should use the existing query lifetime machinery on the sampled frames alone, keep submission sums independent and reject incomplete/dropped scope totals. Inclusive attachment, resolve, present and draw durations can overlap and must not be added as disjoint costs.

### 2026-12-22 — Attachment-store and transfer-arithmetic candidates

[SDK patch 0151](../../../patches/rexglue-sdk-v0.11/0151-android-vulkan-read-only-attachment-stores.patch) adds `gpu.vulkan.omit_read_only_attachment_stores`, an Android dynamic-rendering host-target restart opt-in. The deferred tracker starts with LOAD/STORE eligibility, intersects the set of potentially unwritten attachments across all emitted draws using the normalized pipeline write masks, couples depth/stencil, and rejects underlying image duplicates and uncertain commands. The deferred begin store operation is modified only for proven unwritten attachments. It preserves barriers, load operations and transfer-pass behavior. The sampled counters report total, eligible and actually omitted stores for color and combined depth/stencil. Fourteen direct headless checks passed, including multi-draw accumulation, disabled-option eligibility, alias/clear/resolve/unknown fallbacks and combined depth/stencil handling (`out/performance/quest-2026-12-21/read-only-attachment-stores-headless.txt`).

[SDK patch 0152](../../../patches/rexglue-sdk-v0.11/0152-android-vulkan-sampled-gpu-scopes.patch) adds `gpu.vulkan.gpu_timing_sample_scopes`, a separate Android restart opt-in. On the sampled frame it records existing attachment, resolve and present scopes and ordinary draw-pass duration. Unsampled frames use cached inactive timing pointers and do not record these timestamps. Detailed query allocation falls back to submission-only sampling if unavailable. Non-submission scopes cut off at submission boundaries are marked incomplete. Updated the diagnostics analyzer and fixture with independent scope and store-counter attribution and duplicate/dropped scope handling. The pre-existing Windows process sampler fixture now waits for actual sample receipts before the child exits, removing the short fixed-lifetime startup race seen in the earlier concurrent builds. All 44 diagnostics tests passed.

[SDK patch 0153](../../../patches/rexglue-sdk-v0.11/0153-android-vulkan-reciprocal-transfer-pitch.patch) adds `gpu.vulkan.android_reciprocal_transfer_pitch`, with separate restart admission. It reuses 0127's existing integer multiply/shift/subtract shader path and push-constant layouts for Android host-target ownership source addresses. The exhaustive headless quotient/remainder and product-bound proof passed 2,095,104 valid tile/pitch combinations (`out/performance/quest-2026-12-21/reciprocal-transfer-headless.txt`). All three candidate controls default off for general device admission. The next Quest build will admit them explicitly, retaining compact targets and disabling experimental bounded draw areas. This combined trial reduces repeated package work and the independent settings permit same-build isolation later. AND-PERF-05 now includes the alias, store/ownership, transfer address and image-preservation paths. Physical equivalence and performance changes remain unverified.

Validation: the initial full replay exposed a whitespace context mismatch in 0151 against 0150. Corrected the patch context without changing the live compiled source. Full replay then passed with 125 SDK patches and one FFmpeg patch, zero live updates. Both Windows AMD64 release and Android ARM64 release native builds passed. The twelve focused CTest suites (snapshot/upload hazards, Vulkan descriptor/resolve, presentation, GPU memory retention, native pipeline cache, preparation settings, mobile render scale, Android font and diagnostics) passed together without a retry; all 44 Python diagnostics tests passed. Documentation validation retains 45 repository-wide errors and 202 warnings with no reference errors in the updated plan, diagnostic, toggle or patch documents. Physical Quest rendering, native scope instrumentation overhead, other Android devices, Android x86-64 and live cross-platform renderer checks remain unverified. The affected player acceptance routes remain AND-PERF-02 through AND-PERF-05; no game-driving E2E route was executed.

Version code 13 assembled and passed APK audit at the standard importer path `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`, receipt `out/performance/quest-2026-12-21/attachment-scope-candidate-apk-audit.json`. The packaged Vulkan library contains the store omission, sparse scope sampling and reciprocal-address settings/receipts. ADB installation on Quest 3 succeeded at 01:03:41, with code 13, ARM64 ABI and installed SHA-256 `6d3893505ebc5301b384842efdac9f950bc2f81113b3f90b8ec068853656a0f7` matching the local APK. Device developer config readback confirms compact RGBA8 `true`, bounded draws `false`, read-only attachment stores `true`, Android reciprocal transfer pitch `true`, sampled GPU scopes `true` and `log.max_file_size_bytes = 8388608` for this diagnostic session. No other profile settings were changed. No launch or live UI navigation was performed. The next receipt should compare eligible/omitted stores and sampled inclusive GPU scope costs, with clock and geometry context, before selecting further shader or attachment changes. The 60 FPS target remains open.

### 2026-12-22 — Scoped GPU capture isolates one dominant draw pass

Version 13 completed a 63.07 s active-song phase from 01:10:18 to 01:11:21, with 36 complete GPU timing samples. Compact evidence is retained in `out/performance/quest-2026-12-21/attachment-scope-candidate-gameplay.json`.

| Measurement | v12 bounded trial | v13 attachment/reciprocal trial |
| --- | ---: | ---: |
| Internal extent | 1119×720 | 1119×720 |
| Guest cadence | 32.14 FPS | 34.05 FPS |
| Mean guest interval | 31.11 ms | 29.37 ms |
| Guest frames ≥50 ms | 1 | 1 |
| GPU submission sum, mean | 30.24 ms | 28.50 ms |
| GPU submission sum, p95 | 33.75 ms | 32.09 ms |
| Current/maximum KGSL frequency in active samples | 640 MHz | 640 MHz |
| Guest main thread CPU (whole active windows) | 28.82% | 28.89% |

The new paths are active and the combined candidate at equal logged internal extent and clock improved mean cadence by 5.9%. The device settings differ in bounded-render-area admission, read-only stores and reciprocal transfer arithmetic and scoped timing, so individual gains are not isolated. All 36 sampled frames still exceed 16.67 ms. The store counts per frame are two omitted color stores out of 26 and two omitted combined depth/stencil stores out of 11. There were 26 ordinary draw passes, 23 attachment exits and zero upload exits, unchanged from v12.

| Native inclusive scope | Mean sum per sampled frame | Median sum |
| --- | ---: | ---: |
| Draw passes | 22.08 ms | 21.88 ms |
| Attachment | 3.30 ms | 2.74 ms |
| Resolve | 2.36 ms | 1.94 ms |
| Present | 0.42 ms | 0.30 ms |

All scope categories had zero dropped spans. The categories can overlap and should be interpreted independently. The fourth ordinary draw pass in the first submission is the primary measured hotspot: 17.44 ms lower empirical median (17.67 ms midpoint median), 17.63 ms mean across all 36 sampled frames, 21.58 ms maximum. Its mean is approximately 62% of the total sampled GPU submission time and 80% of the ordinary draw sum. The next largest draw-pass median is about 0.70 ms. This supersedes the broader transfer/attachment hypothesis as the primary D5 priority.

An example early ownership receipt preceding the fourth pass identifies a single-sample depth image at EDRAM base 1418, pitch 14; the preceding color ownership transfer is single-sample RGBA8 at base 788, pitch 14. The precise per-draw target and shader identities inside the pass are not yet known. Further optimization should identify the actual shader recipes, draw/vertex counts and contributions of contiguous pipeline groups within that pass on sampled frames. Avoid general quality changes or unproven shader substitutions. If changing guest multisample representations or render resolution would alter the selected visual policy, that requires separate approval. Preserve the observed upload-pass improvements and device-specific restart controls.

Prior MoltenVK shader timing identified fragments `2D791500C49C6218`, `754C2748C238DE97` and `6AECEF3352000A1D`. All three appear in the Quest v13 preparation receipts, which establish compilation only. The existing 0139 exact specialization of the 15-tap shader `6AECEF3352000A1D` removes unused signed sampling paths when the actual texture binding is unsigned and the Vulkan device supports native image-view swizzle. The earlier fixture proved output equivalence for the audited binding and a substantial isolated shader-time reduction, but full M1 gameplay showed no repeatable throughput benefit. Evaluate independent Android admission for this already-audited hash with a generic-pipeline fallback while the variant compiles. The fourth pass association remains to be measured. A broad all-unsigned shader variant requires live binding validity/sign proof for every relevant texture, preservation of descriptor ordering and complete auditing of fetch operations, and is deferred pending the actual hot-shader receipts.

Archived PC main-surface PM4 decoding found 529–661 draw packets and 54–68 distinct loaded pixel shader addresses across three captures. Address/size correlations to the static shader catalogue associate likely main-surface draws with `multimesh`, `standard` and `sync_track` shader assets, including the previously hot `2D791500C49C6218` fragment. The 144-dword `6AECEF3352000A1D` blur shader appears in later, small single-draw groups in the archived data, so Android admission of 0139 is deferred. These are archived PC associations and not current Quest shader timing measurements.

### 2026-12-22 — Targeted draw-pass attribution and static-register experiment

[SDK patch 0154](../../../patches/rexglue-sdk-v0.11/0154-android-vulkan-sampled-draw-pass-attribution.patch) extends 0152's sampled scope telemetry. A restart setting selects one 1-based ordinary draw-pass ordinal, with bounded per-pipeline recipe/VS/PS hash receipts, actual draw and indexed-draw counts, host elements, scissor-area upper bounds, conservative live texture-sign eligibility, and pixel static-register bound/dynamic-addressing metadata. Optional contiguous ready-pipeline group timestamps are nested inside the selected draw pass and limited to 32 groups per sample. A rotating group window advances based on the previous pass group count to improve coverage over one gameplay session. Explicit positive start offsets remain available. Unknown pipeline and overflow draws, transfer interruptions, missing timestamps and timed group coverage are recorded. The analyzer now reports draw ordinal distributions and targeted per-group and per-pipeline metrics. Timestamp insertion may perturb native scheduling, so use these group times for diagnostic attribution with the unmodified v13 baseline as context.

[SDK patch 0155](../../../patches/rexglue-sdk-v0.11/0155-android-vulkan-static-pixel-registers.patch) adds the independent restart-only `gpu.vulkan.android_static_pixel_registers` candidate. The translator already analyzes static GPR bounds and dynamic register addressing. The opt-in emits a separate function-storage vec4 for each GPR of an absolute-addressed pixel shader, preserving initialization, register values, read/write and control flow semantics. Dynamically addressed pixel shaders and vertex shaders retain the prior register-array representation; shader arithmetic, sample positions, texture descriptors and resolution are unchanged. This is a potential way to reduce private-register-array compiler overhead on Adreno. It defaults off and will remain disabled on the Quest until targeted pass evidence indicates that a substantial share of the costly workload uses eligible pixel shaders. This ships a same-version comparison control for the next stage without requiring an additional APK build. The existing per-recipe storage uses guest microcode and pipeline descriptions; the driver shader module is built from the chosen representation at startup.

The retained archive evidence (`out/performance/quest-2026-12-21/archived-main-pass-shader-evidence.json`) uses exact external shader pointer lengths and consistent aligned asset-offset clusters across three PC frames to infer main-surface shader identities. The production guest microcode analyzer found static GPR addressing in all eight examined frequent pixel shaders, including `2D791500C49C6218` with ten registers, two fetches and numerous log/exp/MAD operations. This supports evaluating the static-register representation but does not establish current Quest draw identity or shader time. A speculative arithmetic approximation or replacing the log/multiply/exp chains with fused power could change output rounding and is outside the exact optimization scope.

Host structural validation for 0155 emitted and validated 20 Vulkan 1.2 SPIR-V modules with scalar block layout: both option states for eight archived static PS inputs, an archived vertex shader and a synthetic dynamically addressed PS. The two fallback shaders were byte-identical between option states. The `2D791500C49C6218` static representation removed 224 GPR access-chain instructions and reduced module size from 52,556 to 48,440 bytes. The standalone object-linked harness initially heap-corrupted on teardown after producing its module; the validation runs emitted modules and exited before the standalone destructor to isolate the structural check. This establishes SPIR-V validity and representation, without rendered equivalence or native Adreno speedup (`out/performance/quest-2026-12-21/static-register-headless.txt`). The candidate remains disabled for the next targeted device capture, and its setting permits a separate comparison without rebuilding.

Validation: 0154's production-header headless tracker assertions passed for fixed and rotating group windows, contiguous draw groups, aggregate work and texture signs, unknown pipelines, overflow, transfer boundaries and reset (`out/performance/quest-2026-12-21/sampled-draw-pass-headless.txt`). Full SDK stack replay succeeded with 127 SDK patches and one FFmpeg patch, zero live updates. Windows AMD64 and Android ARM64 release native builds passed. Seventeen focused CTest suites passed, extending the prior twelve with shader pipeline catalogue, shader-run candidate and the three shader compile-trace configurations. Forty-five Python diagnostics tests passed, including targeted group joins and bounded aggregation/overflow coverage. Documentation retains 45 repository-wide errors and 202 warnings with no errors in the updated performance, patch and diagnostic references. Physical Android group profiling overhead, shader output, device performance and cross-platform live rendering remain unverified. AND-PERF-05 includes static PS output preservation and dynamic-address/vertex fallback. No game-driving E2E route was invoked.

Version code 14 assembled successfully at the standard importer APK path `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk`. APK audit passed (`out/performance/quest-2026-12-21/targeted-draw-candidate-apk-audit.json`); the packaged Vulkan library has the targeted pass, pipeline and group markers, rotation/PS register metadata and static pixel register control. ADB in-place installation on Quest 3 succeeded at 01:41:50, with matching local/installed SHA-256 `48950010e1015e1682dbb3d95cc1311ff85a940d492c29a1c1d107abcabffacc`, code 14 and ARM64 ABI. The existing v13 rendering settings are retained. Added and verified `gpu.vulkan.gpu_timing_sample_draw_pass = 4`, `gpu.vulkan.gpu_timing_sample_draw_groups = true`, `gpu.vulkan.gpu_timing_sample_draw_group_first = 0`, and `gpu.vulkan.android_static_pixel_registers = false`. The existing 8 MiB diagnostic log limit remains. This is a targeted diagnostic configuration; timing instrumentation may affect sampled frames and should be used for workload attribution. No game launch or navigation was performed. The next capture determines the dominant pipeline groups and whether the same-build static PS candidate is relevant.

### 2026-12-22 — Version 14 targeted capture and same-build static-register trial

The Quest completed a 59.018 s active-song phase at 17:45:56–17:46:55. Retained evidence: `out/performance/quest-2026-12-21/targeted-draw-candidate-gameplay.json`. Active cadence was 33.22 FPS (1,959 guest intervals, mean 30.103 ms, one interval ≥50 ms and ≥100 ms). All 32 complete GPU samples exceeded 16.667 ms; submission sum mean was 29.566 ms and p95 32.707 ms. The internal extent was 1066×720, current/maximum GPU clock 640 MHz and thermal status 0 across the five complete active power windows. Guest main-thread CPU ranged from 26.56% to 32.96%. These are directional comparisons with v13 (34.05 FPS at 1119×720) because gameplay, dynamic resolution and detailed instrumentation differed.

The fourth ordinary draw pass remained the dominant scope (empirical median 20.246 ms, p95 21.742 ms). The sampled pass had a median 592 draws, 205 indexed draws, 1,280,568 host elements and 269 contiguous ready-pipeline groups. Scissor area is an upper bound; host elements are submitted counts rather than unique vertices. All 32 workload receipts were complete, but the 64-pipeline aggregate limit excluded a median 98 draws per pass. Across the receipts, every one of the 15,401 tracked draws (out of 18,844 total) used a pixel shader with a positive static GPR bound and no dynamic addressing. This establishes at least 81.73% of draws and 82.81% of host elements as eligible for 0155. Actual live texture-sign receipts also establish at least 78.99% of all draws as all-unsigned (14,885 tracked draws). The most frequent tracked PS hashes were `1F28609B5A7DA353` (2,687 draws), `05132E270E85BC22` (2,167), `15D6039595391564` (1,861), `34B29856453FE506` (1,385) and `D092500C6FA00B83` (758); `2D791500C49C6218` accounted for 720 draws. Draw counts indicate workload frequency only.

The 936 matched group timestamp receipts covered a median 61 draws per sample (10.25% of the pass), but the median sum for this subset was just 0.017265 ms. These inside-pass timestamp intervals are far too small to attribute the observed full-pass execution time and may reflect deferred tile execution. They cannot establish a GPU-cost ranking among pixel shaders. Keep the enclosing pass and submission measurements for comparison. Future shader-specific cost attribution would require an independent method that accounts for tiled execution.

The tracked static-register coverage supports a direct 0155 trial. Updated the installed version 14 restart configuration to enable `gpu.vulkan.android_static_pixel_registers` and disable `gpu.vulkan.gpu_timing_sample_draw_groups`. Readback verified both settings and retained pass ordinal 4, sampled scope timing, compact RGBA8 and the earlier attachment/transfer candidates. Verified the installed APK remains version code 14 with the recorded SHA-256; no new build or installation was necessary. Resolution, AA and feature policies are preserved. No game launch or navigation was performed. A fresh process must log the static pixel GPR representation at startup. AND-PERF-05 remains pending on-device visual and throughput qualification; compare the next complete active-song capture with v13 and v14, accounting for the removed group timestamp instrumentation. The next broader unsigned-fetch specialization remains subject to exact per-binding validity, swizzle, generic fallback and shader-output proof.

### 2026-12-22 — Static pixel GPR trial: no throughput benefit

The same version 14 APK restarted at 17:51:42 and logged `Vulkan uses individual static pixel GPR variables` with group timing disabled. Active gameplay lasted 67.002 s at 17:52:57–17:54:04. Evidence: `out/performance/quest-2026-12-21/static-register-candidate-gameplay.json`.

| Measurement | Generic PS, group timing on | Static PS, group timing off |
| --- | ---: | ---: |
| Internal extent | 1066×720 | 1074×720 |
| Guest cadence | 33.22 FPS | 32.86 FPS |
| Guest intervals ≥50 ms | 1 | 1 |
| GPU submission sum mean | 29.566 ms | 29.922 ms |
| GPU submission sum p95 | 32.707 ms | 32.975 ms |
| Fourth pass median | 20.246 ms | 19.772 ms |
| Fourth pass median draws | 592 | 620 |
| Fourth pass median host elements | 1,280,568 | 1,246,035 |

All 37 GPU submission sums exceeded 16.667 ms. Active clocks remained 640 MHz (current and maximum), thermal status 0, and guest main CPU 26.61–32.47%. The slightly lower selected-pass median, different draw workload and removal of in-pass query instrumentation cannot isolate a shader representation improvement. The observed end-to-end throughput did not improve. Reverted the device's static-register override to false by verified readback; group timing remains off. The compiled opt-in remains available, but it is not a qualified default. No UI navigation was performed. Prioritize exact elimination of live texture-fetch emulation paths and geometry work where the actual binding or render-state permits it, with the current settings as baseline.

### 2026-12-22 — Texture-fetch and split-buffer shader candidates

The current target pass is still the dominant GPU scope and the latest 37 sampled frames identify substantial vertex processing. VS `C526432A87EAEEF6` accounted for 15,241,089 of 46,480,458 submitted host elements (32.79%, 7,063 nonindexed draws). Its archived multimesh-packed microcode loads an index from vertex-fetch constant 94, then uses it for a packed vertex fetch at constant 95. It performs six scalar shared-memory loads per invocation. The top five observed VS hashes cover approximately 67% of submitted elements. This supports targeting vertex fetch overhead independently of texture sampling; submitted elements are not actual invocation or unique vertex counts.

[SDK patch 0156](../../../patches/rexglue-sdk-v0.11/0156-android-vulkan-unsigned-pixel-textures.patch) generalizes the existing 0139 unsigned-sampling branch for ordinary 2D pixel fetches under an Android restart opt-in. It requires native image-view format swizzle, current valid ordinary 2D images and unsigned swizzled signs for every translated pixel texture slot. Cube, 3D, signed, mixed and unknown bindings retain generic translation. The variant preserves image/sampler declaration order, the coordinate, derivative, LOD and exponent-bias calculations, and removes the unused signed sample and sign-dependent component conversion. It uses an independently queued optional pipeline with a real generic fallback. The normal synchronous/async pipeline policy is preserved; optional work is bounded and does not require submission to await compilation. The transient modification bit is excluded from portable pipeline recipes; 0139's MoltenVK hash-specific admission remains separate. Pass, pipeline and group receipts count eligible and actually specialized draws, including pass totals across aggregate overflow. The v14 tracked all-unsigned draws are candidates, with actual admission subject to the narrower binding dimension and validity checks.

[SDK patch 0157](../../../patches/rexglue-sdk-v0.11/0157-android-vulkan-direct-shared-memory-loads.patch) addresses the heavily repeated vertex fetch helper. Quest reports a 128 MiB maximum storage-buffer range, requiring four descriptor elements for the 512 MiB guest shared-memory layout. Previously each scalar split shared-memory load emitted a four-case descriptor switch, each case with an access chain and load, and a merged result. The Android restart option queries Vulkan 1.2 descriptor-indexing properties and admits the feature only when native storage-buffer nonuniform indexing is supported and enabled for split buffers. It uses one dynamically indexed descriptor load, with a range guard preserving zero on invalid segment indices. Existing segment offset, descriptor layout, stores and unsupported-device fallback are preserved. Other platforms keep their existing behavior. This may reduce shader control flow across high-volume multimesh-packed and mesh-packed vertex shaders; rendered equivalence and Adreno gain remain to be measured.

The two candidates have independent settings, `gpu.vulkan.android_unsigned_pixel_textures` and `gpu.vulkan.android_direct_shared_memory_loads`, both defaulting off. Keeping the variants independently switchable supports separate same-build A/B tests. AND-PERF-05 now includes actual unsigned/signed/mixed/unknown texture bindings, pending optional creation and dynamically selected split-memory segment boundaries with generic fallback. Device visual and performance acceptance remain pending.

Headless production validation for 0156 emitted 22 Vulkan 1.2 modules (nine archived PS pairs, a VS pair, and a no-native-swizzle PS pair). All validated. Texture/sampler binding order and used masks were identical; gradient and exponent-bias instruction counts were unchanged. In the frequent `1F28609B5A7DA353` PS, static sample instructions fell from four to two, switches from seven to one, and module size from 22,148 to 16,836 bytes. `15D6039595391564` fell from four samples and eight switches to two samples and one switch. The no-native-swizzle PS and vertex variants were byte-identical. The mixed cube/2D translator fixture only specialized its ordinary 2D fetch, while runtime admission excludes mixed dimensions. The production fetch source compiled independently, and sampled tracker checks passed for eligible/selected/generic draw counts and reset. GPU-rendered equivalence remains pending (`out/performance/quest-2026-12-21/unsigned-pixel-headless.txt`). In the exceptional transition from ordinary asynchronous compilation to synchronous while both required and optional jobs are already queued, the existing required-queue drain can also drain those optional jobs; the steady Quest synchronous policy only queues optional background work. This transition still requires qualification.

Headless 0157 validation exercised 200,066 address cases and validated 16 production-translated Vulkan 1.2 modules. In the dominant `C526432A87EAEEF6` VS with the 128 MiB descriptor range, switches fell from 18 to 12 (one four-way switch removed per scalar load), module size from 63,944 to 62,832 bytes. The top five VS removed six, four, seven, six and seven descriptor switches respectively. Split two-buffer modules validated, and the unsplit 512 MiB and pre-SPIR-V-1.5 fallbacks were byte-identical (`out/performance/quest-2026-12-21/direct-shared-memory-loads-headless.txt`). Both experiments retain ordinary shader arithmetic and need device qualification.

The multimesh-packed vertex shader family requires a separate, potentially larger investigation if these simplifications are insufficient. Archived disassembly shows software instancing: the original vertex ID, c254.y, reciprocal c86.x, truncation and c254.z produce both a per-instance matrix-constant index and an intra-mesh slot-94 index lookup. A native indexed instanced draw could restore post-transform reuse only after proving the exact float quotient and remainder over the actual VGT range, whole-instance boundaries, primitive ordering, all consumed guest index values, index-stream CPU ownership/coherency, endian conversion, and matrix selection. The archived PM4 capture does not include physical index-stream contents, so repetition and attainable vertex-invocation reduction are unmeasured. A bounded sampled CPU-owned index-stream diagnostic, skipping GPU-authored and invalid spans, would establish whether this is worth pursuing without GPU readback. Retain the existing software-instanced route as fallback.

Version 15 validation: the full 129-SDK-patch and one-FFmpeg-patch replay passed with zero live updates. Windows AMD64 release completed on a serial retry after concurrent runtime-DLL post-link copies failed; both Android ARM64 native game/setup and renderer builds passed. All 17 focused CTest suites passed, and the 45 Python diagnostics tests passed, including optional eligibility/use counters, backward-compatible receipts and invalid counter rejection. Documentation checker retains 45 existing errors and 202 warnings, with no errors in the touched paths. The debug APK was reassembled with base application ID `org.rbblitz.android` to account for Gradle's `.dev` suffix, after the first audit identified a doubled suffix. The corrected importer debug APK passed audit (`out/performance/quest-2026-12-21/unsigned-direct-candidate-apk-audit.json`), version code 15, application ID `org.rbblitz.android.dev`, ARM64 ABI, SHA-256 `33c10d1348155168437da6db3d0a6f87ff1a3978b8e248b5431b2941182c3783`. The packaged renderer contains the native nonuniform load and unsigned variant activation receipts and eligibility/use counters. No wrong-ID package was installed. Live Android shader equivalence, non-Adreno and non-Android device performance, and AND-PERF-05 player-route checks remain unverified.

The version 15 installation attempt encountered an ADB disconnect during streamed installation. Windows still reports the composite ADB interface, but the restarted ADB server reported the Quest offline and reconnect left no usable transport. Version 15 is verified locally at the standard importer debug APK path; installation and device configuration remain pending a working ADB connection. After reconnection, install in place and verify the installed package hash and code 15. Enable both new restart options for the combined throughput trial, keeping group timestamps and static GPR trial disabled, with existing compact target and resolution/AA policies retained. Startup must confirm native nonuniform indexing and the expected optional-variant worker capability. Targeted pass eligibility/use counters establish the actual unsigned variant coverage. A positive combined result warrants independent same-build comparisons. No UI launch or navigation was performed.

### 2026-12-22 — Version 15 generic baseline and activation

Wireless ADB recovered at `192.168.15.151:5555` (Quest serial previously 2G0YC1ZF8F05F5). Verified installed code 15, ARM64, APK SHA-256 `33c10d1348155168437da6db3d0a6f87ff1a3978b8e248b5431b2941182c3783`, matching the audited package. The owner completed 52.381 s of active gameplay at 20:09:06–20:09:58, with both new shader options still absent from the device configuration. The log has neither activation receipt and all 30 sampled passes report zero eligible and used unsigned variants. Evidence: `out/performance/quest-2026-12-21/unsigned-direct-generic-v15-gameplay.json`.

| Measurement | Version 15 generic baseline |
| --- | ---: |
| Guest cadence | 34.32 FPS |
| Guest intervals / mean | 1,796 / 29.138 ms |
| Guest intervals ≥50 ms / maximum | 12 / 284.139 ms |
| GPU submission sum mean / p95 | 28.214 / 31.835 ms |
| Fourth pass median duration | 18.031 ms |
| Fourth pass median draws / host elements | 616 / 1,289,949 |
| Internal extent | 1092×720 |

All 30 GPU samples exceeded 16.667 ms. Five complete power windows report 690 MHz current and maximum GPU frequency, thermal status 0, and guest main-thread CPU 37.62-41.02%. The three most frequent tracked pipeline recipes all used VS `C526432A87EAEEF6` in each of the 30 samples (PS `05132E270E85BC22`, `15D6039595391564`, `1F28609B5A7DA353`, median 61, 50 and 49 draws respectively). This reaffirms the software-instancing investigation priority. Post-capture battery readback over Wi-Fi reports USB-powered with a weak charger; the exact active-phase charging state is unverified. Earlier v14 captures ran at 640 MHz, so throughput comparisons should account for this difference. This establishes a generic baseline for v15 rather than qualification of 0156 or 0157. Both restart settings are now explicitly true by verified config readback, retaining compact RGBA8, scope and pass sampling, and the previous rendering quality policy. Static GPR and group timing options remain disabled. No game navigation was performed. The next fresh process must confirm both startup receipts and nonzero actual unsigned variant use before comparing performance.

### 2026-12-22 — Software multimesh qualification and sampled prefix receipts

More detailed archive inspection identified the `C526432A87EAEEF6`, `749E64DDEF5AB99F` and `C91929BEDCBB1B50` VS software-instancing family. Across three archived PC PM4 frames, candidate-length color/depth draws numbered 400, 440 and 576 and submitted 1,368,954, 1,407,012 and 1,510,188 elements respectively. All had auto-index triangle lists, valid vertex-type slot 94/95 descriptors, positive integral c86.x divisible by three, whole-instance element counts and VGT index offset/min 0, max 0xFFFFFF. Multi-instance draws accounted for 1,160,460, 1,192,194 and 808,272 elements. Length-based identity on the two non-unique lengths is an inference; the archived XSH microcode hashes and exact prefix were audited separately. External slot-94 bytes and memory-backed c254.y/z were unavailable. See `out/performance/quest-2026-12-21/multimesh-native-instancing-design.txt` for detailed source locations, raw prefix words, proof gaps, and an integration/validation plan. This is directional evidence for potentially large native vertex reuse, with zero fully qualified live substitutions.

The promising exact variant would retain the original six-ALU quotient/instance-matrix computation using a representative original ID for each instance, then intercept only the audited unsigned uint32 slot-94 fetch and feed the decoded native vertex index through the original integer-to-float path. This keeps the GPU's original reciprocal, multiply, truncation and dynamic matrix selection. A production implementation still needs to prove quotient and address mapping across every original ordinal for live c86.x/c254.y/z, register and previous-vector liveness after the replaced fetch, full index data and ownership, exact primitive order, base/offset/reset semantics, and no side effects or unsupported topology. For native issuance, prepare the index buffer before entering the ordinary render pass, record appropriate index-input/vertex-read dependencies for upload hoisting, and use a hash-keyed optional VS/pipeline with unmodified generic drawing until admitted and ready. Do not admit merely because a prefix shows repeated indices.

[SDK patch 0158](../../../patches/rexglue-sdk-v0.11/0158-android-vulkan-sampled-multimesh-receipts.patch) implements `gpu.vulkan.gpu_timing_sample_multimesh`, an Android Vulkan restart opt-in layered on the selected sampled draw pass. It records three exact audited VS hashes, per-shader draw/element totals with no aggregate-pipeline overflow, and up to four detailed receipts per shader in each sampled pass (one initial draw plus a rotating three-draw window). Receipts include primitive and index mode, VGT register bits, c86.x/c254.y/z bits and VS constant state, slot 94/95 raw fetch descriptors, shader/draw readiness and side effects. Where a conservative ordinary nonindexed triangle-list guard admits observation, it copies at most 512 dwords from the slot-94 prefix, bounded further by a valid integer mesh-size hint and fetch size. The existing 0101 upload snapshot cache provides private retained CPU bytes, under the shared-memory write-watch lock, only when all touched pages have valid, non-GPU-owned, non-scaled-resolve state and resident snapshots. The lookup does not mutate cache residency. No new upload, live guest memory read or GPU readback is issued. Missing or uncertain pages yield explicit status and coverage. The decoded prefix's distinct count, min/max and modeled LRU16/LRU32 reuse are diagnostic proxies, not actual native vertex invocation counts.

The analyzer adds a `multimesh` report keyed by sampled draw-pass and frame markers, validates completeness and prefix bounds and retains raw bit patterns, per-shader workload totals, prefix status counts and individual receipts. Older receipts remain readable. The headless production-header fixture passed rotation/budget, endian, cache reuse, and snapshot eviction/invalidation/no-residency-change checks (`out/performance/quest-2026-12-21/multimesh-receipts-headless.txt`); 46 Python matched-performance tests passed, including complete and unavailable prefixes, malformed/incomplete counts, and legacy logs. The diagnostic does not change player-visible rendering; AND-PERF-05 retains its existing physical player-route coverage and adds the bounded diagnostic host check. Device validity and native indexed instancing remain pending.

Version 16 validation and deployment: full 130-patch SDK and one-FFmpeg replay passed with zero live updates. Configured Windows AMD64 release passed serially; Android ARM64 release game/setup and Vulkan renderer passed. All 17 focused CTest suites passed, as did 46 Python diagnostics tests. The documentation checker retained 45 existing errors and 202 warnings with none in the changed paths. The compiled/packaged Vulkan renderer contains both optimization startup receipts, all multimesh markers and the restart setting. APK audit passed (`out/performance/quest-2026-12-21/multimesh-candidate-apk-audit.json`). The initial streamed USB installation disconnected; the in-place Wi-Fi retry on the same Quest succeeded at 21:00:22, code 16, ARM64 ABI. Local and installed APK SHA-256 match `83ace60f576f5cf9f0b9931f3a34c7ebefa895aace54cb09f618ffcf78f52f3e`. Verified config readback enables both 0156 and 0157 restart options, 0158 multimesh receipts, pass 4 and scope timing, retaining static register and group timing off. All existing rendering and resolution settings are preserved. Post-install battery was USB-powered (weak charger), exact test power/frequency still to be captured. No game launch or navigation was performed. The next action is a fresh owner-driven gameplay test on code 16, followed by log collection and analysis of activation, variant coverage, main-pass timing and multimesh raw constants/prefix reuse. The 60 FPS requirement and live AND-PERF-05 device/visual checks remain open; there is no proven new throughput result yet.

### 2026-12-22 — Version 16 activation, live multimesh reuse and native indexed candidate

The Quest completed 49.430 s of active gameplay from 21:14:31.512 to 21:15:20.942, then paused and closed normally. The collected installed APK hash matches code 16. Both startup markers confirm native nonuniform descriptor indexing and unsigned 2D variants with four workers. The cumulative active-song guest frame counter supplies cadence; the separately collected guest-frame CSV belongs to an earlier session and was correctly rejected. Retained active-phase log analysis, activation markers, raw constants, prefix data and APK identity: `out/performance/quest-2026-12-21/multimesh-v16-gameplay.json`.

| Measurement | v15 generic baseline | v16 both shader options |
| --- | ---: | ---: |
| Guest cadence | 34.32 FPS | 35.62 FPS |
| Guest intervals / mean | 1,796 / 29.138 ms | 1,759 / 28.076 ms |
| Guest intervals ≥50 ms / maximum | 12 / 284.139 ms | 26 / 266.339 ms |
| GPU submission mean / p95 | 28.214 / 31.835 ms | 26.519 / 29.301 ms |
| Fourth pass median | 18.031 ms | 17.867 ms |
| Fourth pass median draws / elements | 616 / 1,289,949 | 616 / 1,244,364 |
| Internal extent | 1092×720 | 1102×720 |
| Active KGSL current/maximum | 690 MHz | 690 MHz |

The 29 complete active-song GPU samples all exceeded 16.667 ms. Across the selected pass, 15,394 of 18,221 draws were eligible for unsigned pixel specialization and 15,159 actually used it (98.47% of eligible). The combined shader candidate is active and cadence is 3.78% higher, with a 6.01% lower mean GPU submission time. The panel extent, actual element count and session time differ, so individual candidate improvement is unisolated. Four complete active power windows reported thermal status 0, 690 MHz and 30.78–38.41% guest main-thread CPU. Audio starvation rose to 96 frames (512 ms cumulative) early in the active interval and remained at that total in all four complete windows. Audio qualification remains open.

The three audited multimesh shaders account for 7,432 draws and 19,231,659 host elements, 53.42% of the selected pass's 36,003,216 elements:

| Vertex shader | Draws | Host elements | Detailed receipts |
| --- | ---: | ---: | ---: |
| `C526432A87EAEEF6` | 5,882 | 11,403,969 | 116 |
| `749E64DDEF5AB99F` | 1,244 | 6,488,832 | 97 |
| `C91929BEDCBB1B50` | 306 | 1,338,858 | 47 |

All 260 detailed receipts have valid CPU snapshot prefixes, auto-indexed triangle lists, whole mesh intervals, VGT offset/min 0 and max 0xFFFFFF, constant base 0x000FF000, c254.y=0.5 and c254.z=3.0. Observed mesh sizes range from 6 to 9,276 elements, with up to 43 instances and 31,734 total elements in one draw. The 104,534 observed prefix words have 33,577 distinct values summed per observation, 68,019 modeled LRU16 hits and 70,224 modeled LRU32 hits (67.18%). Only 88 prefixes cover a whole mesh, so the native path checks the entire live consumed stream and uses no prefix-only admission.

The exact pre-shader arithmetic guard uses the title's observed 0.5 bias and 3.0 matrix stride. With a whole auto-indexed interval of M=N×K≤65,535, v+0.5 is exact in binary32. The quotient `(v+0.5)/N` is at least 0.5/N from either integer boundary. Allowing the Vulkan division error of 2.5 ULP and float multiplication error, the conservative bound K×5×2^-23 is below 0.5/N, so truncation gives floor(v/N), N×q and q×3 remain exact, and the intra-mesh ordinal is v−N×q. Thus a representative original ordinal instance×N retains the matrix computation. Vulkan primitive order traverses instances and their index stream in increasing order, preserving the original sequence of whole triangle lists. [SPIR-V environment](https://docs.vulkan.org/spec/latest/appendices/spirvenv.html), [Vulkan drawing commands](https://docs.vulkan.org/spec/latest/chapters/drawing.html).

[SDK patch 0159](../../../patches/rexglue-sdk-v0.11/0159-android-vulkan-native-multimesh.patch) adds an Android-only restart candidate `gpu.vulkan.android_native_multimesh`, default off. It checks exact VS hashes, an ordinary whole auto-index triangle list, VGT bounds, constant state, no memexport or occlusion query, and valid slot-94/95 fetch descriptors. The ordinary geometry upload is requested before reading the complete CPU-owned retained slot-94 stream; any invalid, GPU-written, scaled-resolved, missing or evicted page retains the existing draw. All indices are endian-decoded, bounded to uint16 and proven to address the audited nine-dword slot-95 stride and offsets through six. The candidate uploads native indices into the existing frame-completion-tracked index pool without caching converted bytes beyond the draw. The normal fetch-range read tracking preserves upload-hoist hazards.

The three exact shader variants retain the guest quotient, truncation, reciprocal and matrix-selection instructions; only the initial original ordinal is represented by InstanceIndex×c86.x. The audited slot-94 integer fetch uses the native VertexIndex through its original unsigned-to-float conversion. The slot-95 full fetch replaces the saved address before mini fetches. Actual disassembly confirms that the remaining ordinal-dependent intermediate in `749E64DDEF5AB99F` is overwritten by a slot-95 mini-fetch before later ALU reads. The ordinary triangle pipeline preserves primitive order, descriptors and bindings. Optional native and unsigned pixel variants share the existing bounded worker queue, and portable storage excludes runtime variants. Pending or failed pipelines and index allocation keep the already-configured generic or unsigned-only pipeline; no frame is skipped by this candidate. Sampled multimesh summaries distinguish validated draws, native draws, equivalent original elements and mesh indices. AND-PERF-05 now includes this per-draw admission, index ownership and bounds, single/multiple instances, matrix/primitive equivalence and fallback path.

Validation before full builds: all 169,067 headless snapshot and native multimesh checks passed, including whole-interval and float error bounds across every legal positive multiple-of-three mesh size, boundary ordinals, all endian modes, repeated indices, invalid bounds and sampled workload counters. All 46 Python diagnostics tests passed with backward-compatible and malformed native-workload receipts. Eight production-translated SPIR-V modules validated with NDK r29 for Vulkan 1.2 scalar block layout, including both modes for the three audited shaders plus byte-identical generic fallback for an unrelated shader. Descriptor bindings, entry interfaces except InstanceIndex, and the existing c86 uniform accesses were preserved. One fewer shared-buffer load remains in each variant; observed sizes were 62,832→62,028, 54,124→53,320 and 60,532→59,728 bytes. Evidence: `out/performance/quest-2026-12-21/native-multimesh-shader-headless.txt`. Full SDK replay, native release builds, APK audit, physical equivalence and native throughput are handled in the subsequent validation entry.

Version 17 validation and deployment: the full 131-SDK-patch and one-FFmpeg replay passed with zero live updates. The initial Windows AMD64 release build encountered a permission-denied post-link runtime DLL copy in a parallel test target. The serial retry completed successfully, including the title, Vulkan and D3D12 renderers, and all 17 focused CTest suites passed together (`out/performance/quest-2026-12-21/native-multimesh-focused-ctest.txt`). Android ARM64 native release game, setup and Vulkan backend built successfully. APK audit passed signature, alignment, manifest, assets, ABI and ELF checks (`out/performance/quest-2026-12-21/native-multimesh-candidate-apk-audit.json`). The packaged renderer contains the native multimesh activation and workload markers and both earlier shader option activation receipts. The documentation checker retains 45 existing errors and 202 warnings, with none in the updated performance, diagnostics, toggle, coverage or patch references.

ADB installed the importer debug APK in place on the verified Quest 3 via Wi-Fi at 21:51:22 on 2026-12-22. Installed version 0.1.0/code 17, ARM64 ABI, SHA-256 `7a2954bdd58d09c9852b4b0a51ab540a8f99475a5e95f2607399824a7f4b98a9` matches the local standard APK. Verified configuration enables `android_native_multimesh = true` and retains every other parsed setting, including v16's shader options, diagnostics, dynamic resolution and selected AA policy. No game launch or navigation was performed. The next owner gameplay session must confirm the native variant worker and nonzero native-use counters, rendered scene/HUD integrity, input and audio behavior, and compare guest cadence, CPU time and sampled GPU timings against the v16 baseline. The complete AND-PERF-02 through AND-PERF-05 physical routes, 20-minute soak, actual display cadence, other Android devices, Android x86-64, Linux/macOS/iOS native renderer checks and GPU-rendered equivalence remain unverified. The 60 FPS target remains open.
