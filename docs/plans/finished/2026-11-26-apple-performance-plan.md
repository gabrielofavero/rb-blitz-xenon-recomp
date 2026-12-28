# Apple performance implementation plan

Created 2026-11-26. In progress as of 2026-12-05. Current-build Apple gameplay
and release defaults are being qualified per device.

Reduce GPU work, CPU work and memory pressure at the same image quality on
macOS and iOS. Qualify sustained 60 FPS at real 1080p where the device can safely
admit it. The initial Windows Vulkan candidates had limited applicability on the
tested M1. Current Mac work follows the measured shader and attachment cost and
Retail audio deadlines. Use the same attribution on physical iPhones before
selecting their defaults. Shared implementation and replay history live in the
[core performance plan](2026-11-29-cross-platform-performance-plan.md).
The [Windows delivery](../finished/2026-12-02-windows-performance-plan.md)
records the comparison and desktop defaults.
The [iOS adaptive resize delivery](../finished/2026-12-04-ios-adaptive-resize-admission-plan.md)
records Vulkan memory admission, promotion cadence and GPU-confirmed thermal
settling. Signed-device verification remains part of this plan.

## 1. Requirements and acceptance

| ID | Requirement |
| --- | --- |
| R1 | Sustain 60 FPS over full songs, including dense charts and power-up effects. Report active-song tails and label entry and Results transitions separately. |
| R2 | For the 1080p claim, render a real 1920×1080 scene at 16:9. For other aspects, report visible scene dimensions, source pixel count, crop and output dimensions. Qualify each profile by its actual internal pixels. |
| R3 | Preserve song-clock progression, audio deadlines, calibration, judgement, scoring and pause/resume. Verify chart-time input in the final device pass. |
| R4 | Show repeatable reductions in actual work or footprint at fixed render dimensions, aspect, scene, textures, effects, filtering and effective AA. At a steady 60 FPS cap, lower GPU/CPU time, footprint or energy can still establish a gain. Account for cache CPU and memory costs and transient allocations. |
| R5 | Use the 8 GiB Apple Silicon M1 as the initial Mac reference, a physical iPhone in the intended lower support tier and a newer iPhone such as the previously captured iPhone 16 Pro. Establish the support floor from measurements. Qualify Intel macOS separately on native hardware and record outstanding coverage. |
| R6 | Cover Retail and Ultimate, bundled and imported content, saved-profile recovery and repeated menu/song/Results transitions. On iOS include both orientations, mixed Interface/Gameplay orientations and background/resume. On macOS include Retina window resizing, occlusion and return to the foreground. |

Use the following gates for comparative runs.

- At a verified 60 Hz delivery cadence, require at least 59.5 distinct
  displayed guest frames per second across each full active song, p99 intervals
  at most 17.5 ms, at most 0.1% of intervals above 33.4 ms and no
  application-caused interval above 50 ms in the warmed active segment.
  Identify the guest generation actually displayed, including on a 120 Hz
  panel running a 60 FPS target. Report host presentation separately when
  the generation link is unavailable and leave the distinct-frame gate open.
- Use 13.3 ms each as the CPU critical-path and GPU execution headroom targets
  against the 16.667 ms deadline. Report overlapping CPU and GPU intervals
  separately. Compare at least three alternating baseline/candidate pairs
  for promotion and report the variation and complete runs.
- Run at least 20 minutes continuously on the target phone, starting from
  comparable thermal states and power modes. Track early and late frame
  distributions, thermal state, energy or power where measurable, physical
  footprint, available process headroom and peak memory during transitions.
  Require bounded retention, no allocation failure on an admitted tier and
  no audio starvation attributable to the candidate. Validate refusal and
  lower-tier recovery separately.
- Check cold start and first-song preparation separately from warmed runs.
  Require complete scene output, including the draws and effects that depend
  on prepared pipelines.

## 2. Existing evidence and implementation

The baseline uses the [active ReXGlue v0.11 patch stack](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk-v0.11/README.md)
at upstream pin `a3e1d826`. Record the exact title, SDK, patch and MoltenVK
identities for new runs. Both Apple platforms use Vulkan through MoltenVK.
The [title defaults](../../../src/rb_blitz_app.h) select 32 MiB snapshots and
request stencil skip on the Windows x64 path. Apple keeps the SDK defaults
of 0 MiB and stencil skip off, with explicit startup overrides available.
Verify both the requested values and the effective runtime paths.

| Evidence | Apple relevance |
| --- | --- |
| 2026-11-15 M1 Metal trace, `out/macos/root-cause/song.trace` | About 1,080 encoders in one sampled gameplay command buffer, including roughly 500 render passes and 500 blits, with 9–20 MB of vertex/index uploads per frame. Upload hoisting in 0070 reduced the sampled pass count to 26. Compare today's residual exits against the already batched path. [Metal trace findings](../../engine/vulkan-performance.md#root-cause-follow-up-rendering-cost-and-audio-rewind-2026-11-15) |
| 2026-11-26 M1 study, `out/memory-optimization/` | The 720p routes peaked around 1.4–1.5 GiB physical footprint. Register localization yielded 46.2 versus 43.2 guest iterations/s in the common 5–45 s window. The 64 MiB snapshot trial reused about 2.09 million page uploads and averaged 37.9 versus 32.6 guest iterations/s in unequal probe windows. External CPU load, swap pressure and different song coverage limit these to evidence of work and reuse. [Memory study](../../engine/vulkan-performance.md#apple-gpu-memory-retention-2026-11-26) · [Register and snapshot study](../../engine/vulkan-performance.md#guest-register-allocation-and-frame-rate-2026-11-26) |
| 2026-11-28 iPhone 16 Pro, `out/ios/diagnostics/mobile-adaptive-iphone16pro.log` | The 3× portrait run averaged 22.86 guest swaps/s before pause. Returning to the full-width Results target hit two resolve allocation refusals and recovery chose 720p. This gives a transition and memory regression case. Displayed cadence and GPU timing were unmeasured. [Mobile device evidence](../finished/2026-11-27-mobile-adaptive-render-scale-plan.md#7-implementation-and-device-evidence) |
| 2026-11-30 corrected GTX 970 Vulkan FBO, `out/performance/r45-vulkan-pass-exits/` | At 1080p60 with stencil skip fixed on, 32 MiB snapshots cut upload-triggered pass exits from 479.44 to 27.55/frame and GPU median from 22.72 to 12.37 ms. At 32 MiB, stencil skip cut the median from 17.05 to 12.37 ms and removed about 56 fallback redraws/frame. The 64 MiB arm added 32.34 MiB peak working set versus 32 MiB at similar GPU timing. Use these results to rank trials. [Corrected Vulkan comparison](2026-11-29-cross-platform-performance-plan.md#2026-11-30--r4r5-corrected-windows-vulkan-1080p60-comparison) |
| 2026-12-02 Windows delivery, `out/performance/windows-delivery/` and `out/performance/windows-scheduling/` | The final combined Vulkan pair improved host display rate from 35.95 to 59.67/s and display p99 from 33.40 to 16.71 ms in the matched window. Windows traces also identified synchronous timing-log writes in gameplay gaps and D3D runtime/driver contention in a menu audio dropout. Apple needs its own drawable, scheduler and audio attribution. [Delivery](../finished/2026-12-02-windows-performance-plan.md#release-verification) · [Scheduling evidence](2026-11-29-cross-platform-performance-plan.md#2026-12-02--windows-60-hz-frame-gaps-and-audio-starvation) |

Use the already integrated work in the Apple control.

- MoltenVK upload hoisting (0070), batched vertex and DMA index residency and
  allocation-free single-range requests (0107), descriptor and binding reuse
  (0022–0024), fused eligible RGBA8 resolves (0106), unchanged shader constant
  writes (0109), viewport reuse (0117) and idle command-worker parking (0118)
  are already in the shared path. Qualify them through current builds and
  traces. Attribute remaining copies and waits after these changes.
- Register localization and its shared-register ABI correction (0100) and
  native ARM64 VMX fused add and negated subtract (0108) are already in the
  tree. Use the existing guest-only Clang PGO switches in
  [CMake](../../../CMakeLists.txt) if guest CPU time warrants a trial.
  The Windows PGO harness and training result supply a method for collecting
  Apple profiles with the Apple release toolchain and game workload.
- Compact range-backed MoltenVK scaled resolves (0102), Apple memory retention
  and host backing (0098), allocation admission (0097), resize cleanup (0095)
  and compact authored portrait targets are already implemented. The active
  [boot planner](../../../src/settings/boot.cpp) picks capacity from selected
  Interface and Gameplay profiles. The conservative iOS capability list and
  the active profile route are separate. The profile route already supports
  admitted capacities above 1×. Use the existing
  [interface memory](../finished/2026-11-26-interface-render-memory.md) and
  [portrait gameplay](../finished/2026-11-26-portrait-gameplay-rendering.md) paths.

## 3. Optimization decisions

| ID | Candidate | Decision for macOS and iOS |
| --- | --- | --- |
| O1 | Frame attribution | Reuse shared Vulkan GPU intervals, PM4 capture and pass-exit reasons (0116/0120). Add the minimum Apple timing and generation correlation needed for device evidence. |
| O2 / O3 | Profile capacity and resolve backing | Validate the existing fixed capacity, range allocation and recovery at the target dimensions. Optimize measured growth copies, fallback or retained bytes only if they limit the target. |
| O4 | Exact upload snapshots and residual residency | Keep the M1 default at 0 MiB. The 1080p screen had zero upload-triggered exits and the 720p screen showed little opportunity. On iOS, measure existing upload cost and actual exit counts before comparing budgets. Use the smallest budget that removes material Metal work within device headroom. |
| O5 | Proven-zero stencil transfers and attachment traffic | The M1 and the archived iPhone 16 Pro route use shader stencil export. Trial the skip only on physical devices that actually use the per-bit Vulkan FBO fallback. Follow measured remaining Apple attachment traffic independently. |
| O6 | Presentation and wakeups | Correlate guest production, submits, GPU completion and display. iOS MoltenVK shares the paint fence with overlays to remove an empty Metal submission. Keep asynchronous submits and drawable, resize and suspend handling. |
| O7 / O8 / O9 | Guest CPU, build policy and Darwin QoS | Validate the existing fused math on ARM64. Sample live guest and renderer CPU before testing locally trained PGO or changing code. Check effective runtime worker QoS only when scheduler delays or audio misses appear, distinguishing runtime requests from the existing creation-time QoS policy. |
| O10 / O11 | Shader, texture and pipeline work | Exact source-pitch specialization reduced attachment work in two M1 gameplay comparisons. iOS defaults to exact reciprocal multiplication, which shares the resize warmup pipelines. Qualify cold preparation and gameplay with fixed output. Use the Metal labels to identify exact guest shaders and measure remaining work. The M1 trace points to arithmetic and multi-tap filtering. The tested sample-mask and unsigned-filter variants gave no repeatable gameplay gain. |
| O12 | Quality and architecture | Track adaptive resolution with the [mobile render-scale delivery](../finished/2026-11-27-mobile-adaptive-render-scale-plan.md). Higher rates and a native renderer belong to separate work. This plan compares equivalent output on the existing Vulkan/MoltenVK route. |

Keep the Windows D3D12 and Xbox provider work outside Apple implementation.
The optional Vulkan direct RGBA8 texture load, resolve write-through, deferred
scaled resolves and bounded transfer areas (0110/0112–0114) stay at their
existing defaults. Windows found mixed or insufficient whole-frame benefits.
Reopen an individual experiment only when an Apple trace identifies the copy
or attachment traffic it would remove. The compact RGBA8 attachment prototype
(0115) saved allocation bytes in Windows fixtures and had mixed gameplay
timing. Consider it for measured memory pressure, including the temporary
growth copy and overlap cost. Native 2× MSAA and FXAA are quality comparison
arms. Hold AA fixed in the primary trials and record actual sample backing
separately from the backend draw multiplier. Keep the guest ring timer and
shader-event pacing experiments opt-in given the Windows CPU result.
[Shared experiment record](2026-11-29-cross-platform-performance-plan.md#6-implementation-record)

## 4. Establish the Apple baseline

1. Use the normal Release launch with explicit 60 FPS, fixed render profiles
   and private copies of the same warmed application shader seed. Match
   song/chart, venue, effects and song-clock window. Reuse the Windows
   `One Week` fixture for the first matched Apple pairs, then use complete
   songs and a dense imported chart with controlled power-up activation.
   Compare 720p with the highest safely admitted fixed tier. Include 900p
   as an intermediate diagnostic when needed. Capture cold runs separately.
2. Record GPU/device, OS, driver, physical display rate, refresh/cap settings,
   requested and effective profiles, guest/full/visible/output pixels, scale,
   actual sample backing, effective options, available memory and thermal
   state. Record competing CPU load and swap or memory pressure. Reject
   comparisons when load, caching or issued work diverges enough to
   explain the difference.
3. Reuse the [guest timing probe](../../../src/diag/framerate_probe.cpp) and
   common report and PM4 analysis where applicable. Pair guest generation
   IDs with the Metal drawable that consumed them and native display
   observations where available. The existing Windows presenter receipts
   use QPC and PresentMon. Capture Apple timing with Instruments and
   bounded signposts or receipts using a common monotonic clock. Separate
   guest production, host command recording and waits, GPU execution,
   and actual display. Record the correlation rate and clock uncertainty.
4. Use low-overhead captures for cadence, audio and sustained tests.
   Use short separate traces for Metal encoder/load/store counts, logical
   upload/pass counters, bandwidth if available, and scheduler attribution.
   Verify timestamp support on the active queue before using 0116. Reuse
   fence-completed reads, with Instruments GPU timing as the fallback. If
   timestamp support also blocks the SDK pass counters, use native traces
   or collect those counters separately in a diagnostic build.
   Compare capture on/off overhead and keep per-frame log I/O off the
   acceptance path, including the iOS session log. Record unavailable metrics.

**Gate.** Produce a repeatable baseline and rank the limiting stages on
each device. Mark 1080p unavailable on any device that cannot safely admit it.

## 5. Qualify the changes and target tiers

1. **Exact upload snapshots.** When the control has material upload cost or
   upload-triggered pass exits, compare
   `gpu.vulkan.shared_memory_snapshot_cache_mb` at 0, 16 and 32 MiB with
   stencil held fixed. Consider 64 MiB only while 32 MiB still leaves
   material upload exits and the device has memory headroom. Measure staged
   pages/bytes, comparison and staging CPU time, upload-triggered exits,
   actual Metal encoder/blit work and GPU p95/p99, then check cadence,
   physical footprint and sustained energy or thermal behavior. Reuse the
   queued-copy oracle and run native Vulkan mirror readback on MoltenVK for
   delayed copies, byte mutations, overlapping GPU writes, invalidation,
   eviction and partial-failure retry. Preserve immutable staged bytes,
   frame page refresh and write watches. For the remaining exits, distinguish
   vertex/index consumers from textures, resolve-related work and other
   producers before proposing finer residency.
2. **Proven-zero stencil transfers.** Reuse the corrected 0119 production
   replay on MoltenVK. Exercise zero and nonzero stencil, mixed/partial
   clears, aliasing, untouched samples and supported native/emulated AA
   backing. Require matching depth and stencil readback with
   `gpu.xenos.skip_known_zero_stencil_transfers` off and on. Preserve
   destination preclear and depth transfer. With the chosen cache budget
   held fixed, count eligible and skipped draws and measure attachment and
   GPU frame cost in the same dense and effects-heavy windows. If the
   device uses another stencil route or skips negligible work, leave the
   option off there.
3. **Combined and rollback checks.** Where both options can remove work,
   compare neither option, each option alone and the combination at the
   same quality. On other devices, compare the eligible option alone.
   Repeat promising arms through full songs on Mac and phone against the frozen
   control. Promote each proven option independently by hardware and
   renderer capability. Allow different cache budgets on Mac and iPhone.
   Verify that explicit settings take precedence and safe graphics bypasses
   any new automatic defaults. Retain restart rollback to 0 MiB and
   stencil skip off. Keep the current default on devices with
   inconclusive benefit or insufficient memory/thermal margin.
4. **Memory and real 1080p.** Use a 960×540 guest base at 2× for the
   1920×1080 reference. Keep capacity fixed through cache lifetime and use
   the existing rebuild/reopen and allocation journals for higher profiles.
   Verify active, retiring and tentative resolve/attachment allocations,
   imported host backing versus private fallback, process memory and
   retained drawable/upload memory. Include first-frame and full-width
   pause/Results returns. The compact resolve policy ceilings are 512 MiB
   on iOS and 1 GiB on macOS, further bounded by device heap limits.
   Compare them with actual process headroom. Where supported, compare the
   same 720p output at 1× and 2× to identify capacity overhead independently
   of pixels. Establish the safe lower tier through the normal recovery path.
5. **Follow the critical path after the two trials.** On MoltenVK, use
   named Metal shader samples to examine the arithmetic-heavy fragment,
   the multi-tap filters and the remaining unnamed helper. Verify runtime
   texture formats and signs before changing translation, then compare
   offline output and gameplay GPU time at fixed quality. Use EDRAM
   ownership, pass-exit reasons and encoder load/store bandwidth to
   identify removable attachment traffic. Preserve partial contents,
   aliases, depth/stencil, resolves and memory export in replay. For CPU and
   audio, profile the guest producer during underruns and correlate queue
   refill, execution and runnable delays with song-clock loss. Retain the
   Apple-trained guest PGO comparison and repeat on enough workloads to
   qualify it. Change QoS, preparation budgets or frames in flight only
   when the corresponding wait dominates. Measure energy, memory and input
   latency alongside throughput.
6. **Sustained acceptance.** Apply §1 on the reference Mac and both phone
   classes. Verify Retail/Ultimate, bundled/imported launches, calibration
   and real input, profile transitions and recovery, resize or rotation,
   background/resume and normal restart/shutdown. Report the highest
   measured 60 FPS tier, cumulative savings and the remaining limiting
   resource for each class. Keep the 1080p gate open wherever only a lower
   fixed tier qualifies.

## 6. Patch ownership and platform validation

| Responsibility | Existing owner |
| --- | --- |
| Vulkan snapshot requests and coherency | 0101/0121 snapshot selection and retry, 0070/0107 upload ordering and residency |
| Attachment transfers and pass counts | 0119 stencil fallback and ownership, 0115 compact RGBA8 targets, 0116/0120 timing and pass-exit attribution, 0127 MoltenVK transfer source pitch |
| Profile and memory lifetime | Title boot/profile planner, 0095/0097/0098/0102 cleanup, admission, memory retention and compact backing |
| CPU, audio and presentation | 0108 VMX math, 0031/0032 audio workers and diagnostic handoff, 0099 Darwin creation QoS and compiler priority, 0073/0076–0078/0080/0086 Apple submit, drawable and lifecycle paths |

Extend the owning patch when the responsibility matches. Scope changes to
the affected platform, architecture and backend, gate Apple GPU features by
capability, preserve explicit overrides and verify full-stack replay.
Shared Vulkan work retains Windows, Linux and Android behavior. Shared PPC
or Xenos changes cover other supported architectures and D3D12 paths as
applicable. Record each untested configuration.

Build the changed Release targets using the existing
[presets](../../../CMakePresets.json), including macOS arm64, macOS amd64 when
available and iOS arm64. Include the importer preset when it is affected and
reuse the established iOS build and package locations. Run the focused
native correctness fixtures and distinguish build checks from device proof.
Follow the repository's build and user authorization requirements before
driving the game UI, and capture changed views during authorized live tests.

## 7. Evidence and closeout

Store runs under
`out/apple-performance/<build>/<device>/<variant>/<resolution>/<run>/`
with the measured settings and source identities, song-clock bounds,
baseline/candidate order, raw frame/trace data, peak footprint and
thermal results, correctness artifacts and build/test receipts.
Record each trial's enabled, opt-in or deferred outcome with its evidence.
Close the plan when both Apple platforms show repeated equivalent-output
savings and the device tier report identifies which configurations pass
the full 60 FPS gate.

## 8. Implementation record

### 2026-12-05 · iOS periodic performance diagnostics

The existing ten-second power sample now reports user and kernel CPU time,
CPU milliseconds per guest image published to the mailbox, and the opening
and closing internal dimensions. The aligned rows share a monotonic
`host_us` timestamp and record guest swap p95, p99, maximum and hitch
counts, total Metal allocation and its recommended working set, and the
active and retired Vulkan backing with submission progress. Lost guest
history is marked discontinuous. The diagnostic window keeps 120 Hz
samples without changing the adaptive controller's percentile calculation.

Set `ios_moltenvk_perf_log = true` under `[gpu.vulkan]` in
`rb_blitz.toml` for native MoltenVK activity. Patch 0134 enables the
driver's counters at instance creation and logs interval counts and means
in the same game log. A long gap rebases the cumulative counters. The
default capture takes host snapshots without adding GPU timestamp queries
or waiting for GPU work. Detailed driver counters remain opt-in because
they add driver-side timing and synchronization.
[Diagnostics settings](../../engine/toggles.md)

| Observation in a matched window | Area to investigate |
| --- | --- |
| Guest swaps are steady and drawable acquisition increases | Presentation backpressure and drawable reuse. Check native display receipts against the same guest swap window. |
| Submit wait or encoding time increases | Renderer scheduling, command recording, and submission batching. Compare Metal command buffers per present. |
| MSL or pipeline compilation continues after a warmed launch | Shader-cache coverage and first-use compilation. Compare with the existing preparation receipt. |
| Footprint grows after internal dimensions stabilize | Retained attachments, resolve backing and mailbox lifetimes. Compare Metal totals with the live and retired Vulkan totals. |
| CPU time rises while queue activity stays similar | Guest or host CPU work. Use a short scheduler trace to attribute user and kernel time. |

The M1 native fixture enabled profiling through the instance setting and
verified interval deltas in synchronous and asynchronous MoltenVK modes.
It reported 24 Metal command buffers in the 12-render separate-fence
case and 12 in the shared-fence case, and reported pipeline compilation
only in the interval where it occurred. It also checked rebasing after
a simulated suspension. The fixture has no drawable. Source and receipts
are in `out/apple-performance/native-validation/ios-performance-logs/`.
Phone log capture, thermal results and collection overhead remain
unverified on a signed device.

macOS arm64 and both iPhoneOS arm64 Release builds passed. All 106 SDK
patches and the nested FFmpeg patch replayed exactly. The 18 focused Mac
CTest registrations and 19 iOS packaging tests passed. Both unsigned IPAs
passed CRC, SHA-256, iPhoneOS arm64 validation and diagnostic marker checks.
Receipts are under `out/apple-performance/` in the `*performance-logs*`
logs. This host has no configured Windows build directory or signing
identity. Windows, Linux, Android and native Intel Mac remain outside
this validation. The documentation checker reports its baseline 17
errors and 50 warnings.

### 2026-12-05 · iPhone heat reduction at the selected graphics settings

The iPhone 16 Pro log in `out/ios/diagnostics/quality-gameplay-followup/game.log`
recorded 120 guest frames/s in the menu and 67–76 frames/s for much of a 720p
song at Serious thermal state. These are useful routes for equivalent-output
comparison because they submit continuously at their selected cadence.

On iOS, the title now enables two MoltenVK paths outside safe graphics.
FPS Limit, refresh hints, internal and drawable dimensions, adaptive scaling,
filtering and AA keep their existing policies.

- Overlay setup and draw commands already share one Vulkan paint submission.
  Patch 0133 retires both resource sets on that submission's fence and removes
  the empty overlay fence submission. The M1 headless fixture compared four
  120-render arms in each MoltenVK queue mode. MoltenVK reported 240 Metal
  command buffers per separate-fence arm and 120 per shared-fence arm.
  It matched all 31,457,280 integer pixels per arm after waiting on the
  selected fence and verified each setup write from a separate command buffer
  in the paint. The fixture checks queue and memory behavior without a window
  or drawable. Receipts are under
  `out/apple-performance/native-validation/shared-paint-fence/`.
- Patch 0127 uses exact reciprocal multiplication for the primary transfer
  address and sends the pitch multiplier with the packed address in a
  single command. Transfer draw counts, sample mappings and pipeline keys
  stay fixed. The native fixture below establishes exact address parity
  and lower arithmetic time. iOS warming can still prepare the same
  pitch-independent pipelines.

To compare on a signed device, use the same fixed scene, orientation,
graphics settings, frame limit and initial thermal state. Compare
`gpu.vulkan.apple_share_paint_fence` and
`gpu.vulkan.apple_reciprocal_transfer_pitch` independently before timing
the combined configuration. Use the native display receipts for cadence and
Instruments for Metal work and energy. Exercise orientation changes, overlay
texture updates, background/resume and shutdown. Device thermal results,
whole-song cadence and signed playback remain open.

The macOS arm64 and both iPhoneOS arm64 Release builds passed. Exact replay
matched the 105 SDK patches and the nested FFmpeg patch. All 18 focused Mac
CTest registrations and all 19 iOS packaging tests passed. Both unsigned
IPAs passed archive integrity, SHA-256, iPhoneOS arm64, and renderer feature
checks. Receipts are in `out/apple-performance/` under `*equal-output*`.
The Windows build directory is unavailable on this host. Windows, Linux,
Android and native Intel Mac remain outside this validation. The documentation
checker reported its baseline 17 errors and 50 warnings.

### 2026-12-05 · Pitch-independent MoltenVK transfers and iOS presentation timing

The initial `gpu.vulkan.apple_reciprocal_transfer_pitch` trial uploads one
extra word with the primary source address. A multiply and shift give the
exact quotient for each wrapped EDRAM tile index. The shader recovers the
remainder with a multiply and subtract. All pitches use the same shader and
pipeline keys, so the iOS resize warmup can prepare the candidate. The static
specialization remains available for comparison and takes precedence if both
options are enabled. The initial build kept generic division as its default.
[Transfer address lowering](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/80e5febf2a6be2f2ec8816a535259db782576355)

Host checks compared 2,095,104 pitch/index pairs against integer division.
The M1 MoltenVK fixture read back 25,690,112 matching integer pixels in each
queue mode, across 98 cases with signed base offsets and pitches from 1 to
1023. Twelve alternating pairs per pitch ran 24 synthetic address draws
per sample.

| Source pitch | Generic median (ms) | Reciprocal median (ms) |
| --- | ---: | ---: |
| 6 | 0.0970 | 0.0387 |
| 12 | 0.0947 | 0.0475 |
| 16 | 0.1261 | 0.0907 |

The fixture measures address arithmetic and integer framebuffer output.
Real attachment sampling, depth/stencil output, whole-song cadence, and
energy still require matched captures. Fixture source, binaries and timings
are under `out/apple-performance/native-validation/transfer-reciprocal/`.

The native display capture now includes drawable and mailbox dimensions,
host fence waits, image acquisition, command recording, overlay recording,
submission and queue presentation. These durations are host wall time.
Overlay recording is part of the command recording interval. Use native GPU
timestamps or Instruments for GPU execution. A physical display time of zero
still means the display was unobserved. Devices without the native display
extension still collect host paint timing. The analyzer accepts both CSV
layouts and summarizes host timing when display times are missing. On iOS,
an opt-in capture checkpoints when the app backgrounds. Use
`apple_display_timing_capture = "Diagnostics/apple-display.csv"` in
`[gpu.vulkan]` to save it under Documents. Enable `probe_frame_timing`
under `[blitz.diagnostics]` for the companion guest frame CSV.
[Capture settings](../../engine/toggles.md)

Use the two capture files to compare the same fixed-size menu and full
song with reciprocal addressing off and on. Check cold pipeline
preparation and live resize separately. Repeat at constant FPS Limit, internal
pixels, drawable size and starting thermal state. Compare capture on and off
for its own CPU and footprint cost.

Mac arm64 and both iPhoneOS arm64 Release builds passed. All 104 SDK patches
and the nested FFmpeg patch replayed exactly. The 16 focused Mac CTest
registrations and all 19 iOS packaging tests passed. Both refreshed IPAs
passed CRC, SHA-256, iPhoneOS arm64 and feature checks. Receipts are in
`out/apple-performance/` under `*reciprocal-present*`. The Windows preset
has no configured build directory on this host. Windows, Linux, Android and
native Intel Mac coverage remain open. The documentation checker reported
the baseline 17 errors and 50 warnings.

The iPhone 16 Pro is reachable. The Mac has no valid signing identity, so
the packages are unsigned and the checkpoint, device performance and
sustained 60 FPS checks remain open.

### 2026-12-05 · iPhone adaptive gameplay cadence

The iPhone capture in `out/ios/diagnostics/quality-gameplay-followup/game.log`
identifies build `20261204_2351`. In the first stable window after the song's
initial 720p frame, Quality delivered 73.51 guest swaps and UI presents per
second, with a 15.12 ms p95 and about 1,471 MiB of process headroom. Serious
thermal state stopped all increases through Results. Earlier in the same run,
the interface admission estimate carried over 959 MiB of resident Vulkan
attachments when valuing a replacement.

Adaptive trials now continue at Serious when cadence and memory allow. The
admission estimate charges two replacement color and depth owner pairs at the
candidate pitch and keeps the scaled resolve cap and process reserve. Normal
cadence sampling resumes at the first completed and drained resize, while
Critical thermal downshifts still require a fresh observation period. Updated
policy tests cover the recorded 720p gameplay window and the earlier 582 MiB
pressure case. Signed-device verification of switch timing and stability remains
open.

The December 5 macOS-hosted tests pass 398 policy checks, 21 retirement and
thermal checks, and all 19 iOS packaging tests. Evidence logs use the
`quality-gameplay-` prefix under `out/ios/`. The rebuilt importer is
`20261205_0009` and the bundled release is `20261205_0010`.

### 2026-12-04 · Reference Mac and diagnostics

- The Mac is an Apple M1 MacBook Air with a seven-core GPU, 8 GiB RAM and
  macOS 27.2.1. A native Vulkan capability probe against the local MoltenVK
  build exposes shader stencil export, dynamic rendering and 64-bit timestamp
  counters. The normal route uses shader export and is ineligible for the
  proven-zero per-bit stencil skip trial.
- The matched performance analyzer accepts Apple guest, optional Vulkan and
  native display timing captures without a Windows host capture. Patch 0126
  links guest output to MoltenVK presentation IDs with bounded storage and
  a shutdown CSV. The nested drawable patch keeps an unobserved physical
  display timestamp at zero for tagged presentations. Record the loaded
  MoltenVK identity before using the report for display qualification.
  The diagnostic suite has 35 passing checks and one Windows-only skip.
- The isolated SDK replay applied and rechecked 97 production patches and
  the nested FFmpeg patch. The original SDK has local differences and was
  preserved. The patch stack and resolved dependency versions form the
  device build input. A second strict replay verifies all 98 patches with
  drawable timing and the updated nested MoltenVK patch. The changed SDK
  translation units pass macOS and iOS arm64 syntax checks.
- A native headless fixture passed 28 checks in each MoltenVK submission
  mode using 16 KiB host pages. It linked the production shared-memory
  snapshot selection and staging code to a test Vulkan mirror. Exact GPU
  readback covered unchanged refresh, mutation at a page boundary,
  delayed staging, overlapping GPU writes, watch invalidation, eviction,
  cache clear and retries after partial and exceptional recording failures.
  The command processor and title provider still need gameplay coverage.
  Sources and logs are under `out/apple-performance/native-validation/`.
- Both iOS Release presets configure with Xcode 26.0.1 and all 19
  packaging fixtures pass. Xcode detects a paired physical iPhone 16 Pro
  running iOS 27.2.1. The device tunnel is disconnected and this host
  reports zero valid signing identities. Device acceptance needs a signed
  installation and authorization to exercise the phone.

### 2026-12-04 · Native Release build and scaled-resolve lifetime

- The macOS arm64 Release build uses Xcode 26.0.1, CMake 3.31.6 and Ninja
  1.13.2. Existing native song import code needed two portability fixes.
  Decimal chart offsets use the classic locale on Apple deployment targets
  that lack floating-point `from_chars`. The metadata fingerprint preserves
  wide file-clock representations. The chart fixture passed all 14 checks
  and the chart translation unit passed iOS arm64 syntax validation at the
  iOS 17 deployment target.
- Two 1920×1080 boots reproduced a null read in MoltenVK's
  `MVKBuffer::applyBufferMemoryBarrier` during asynchronous queue encoding,
  once with display timing enabled and once with it disabled. The 720p
  control reached active gameplay. Patch 0102 now keeps later submissions
  from recording barriers on earlier retired segments. A retirement
  submission's fence still retains its buffers through migration.
- The lifetime correction is confined to compact non-sparse MoltenVK
  backing. The macOS Release rebuild passed and the full SDK stack replayed
  with zero files needing updates. Data is under
  `out/apple-performance/m1/` and `out/apple-performance/sdk-replay-lifetime.log`.
- All 11 focused macOS Release CTest registrations passed. Coverage includes
  upload hazards and snapshots, native scaled resolves in both submission
  modes, allocator and memory retention, Apple timing analysis, native chart
  offsets, mobile scale policy and iOS lifecycle. [Fixtures](../../../CMakeLists.txt)
  The receipt is `out/apple-performance/mac-focused-ctest.log`.
- This host has no native Intel Mac coverage. The Windows Release build
  command could not run because its configured build directory is absent.

### 2026-12-04 · M1 1080p upload-cache screen

The fixed build reached gameplay and exited cleanly in each run. The three
arms used Ultimate *One Week* with no power-ups, the same warm application
shader seed, the 60 FPS cap, no native 2× MSAA and no compositor AA pass.
Native GPU receipts verify a 960×540 guest frame at 2× on both axes. The
comparison covers song seconds 15–30 with detailed GPU timing enabled.
The loader identified the staged MoltenVK library and all three native
display reports linked their observed presentations without missing or
ambiguous timestamps.

| Snapshot budget | GPU p50 / p95 (ms) | Distinct guest displays/s | Distinct display p99 (ms) | Peak process footprint (MiB) |
| --- | ---: | ---: | ---: | ---: |
| 0 MiB | 54.71 / 56.25 | 18.00 | 66.66 | 1,946.0 |
| 16 MiB | 53.88 / 55.49 | 18.27 | 66.66 | 2,000.8 |
| 32 MiB | 56.06 / 57.77 | 17.60 | 66.66 | 1,983.4 |

The 16 MiB arm reused 125,165 pages and staged 29,367 between its two
in-window counters. The 32 MiB window had one sample, so a counter delta
could not be calculated. The upload-triggered draw-pass exit count was
zero in all 834 timed frames. Attachment-triggered exits were 22/frame
and texture-triggered exits were about three/frame. The Mac entered the
comparison with the upload pass breaks already avoided by its hoisting path.
System load varied across arms and each budget had one run. The result
keeps the existing Apple snapshot default and leaves 1080p60 open.
Use Apple-native encoder attribution to rank the remaining GPU work.

Artifacts are in `out/apple-performance/m1/1080p-gpu-{0,16,32}/`.
Each route has timing receipts, its settings and binary hashes, and
screenshots of song selection and gameplay.

### 2026-12-04 · M1 resolution comparison

The same Ultimate *One Week* window ran at native 1280×720 with a 1×
multiplier and the same AA, shader seed and cap. Both arms completed
the window and shut down cleanly.

| Snapshot budget | GPU p50 / p95 (ms) | Distinct guest displays/s | Distinct display p99 (ms) | Upload exits/frame |
| --- | ---: | ---: | ---: | ---: |
| 0 MiB | 28.42 / 30.30 | 32.63 | 66.66 | 0.36 |
| 16 MiB | 28.30 / 32.32 | 31.52 | 100.00 | 0.23 |

The GPU median nearly halves between the 1080p and 720p controls. At
720p, snapshots save a small number of upload exits and frame timing stays
in the same range. The Mac shows a strong resolution-sensitive GPU cost in
this scene. Use attachment and shader attribution to decide which work can
be removed. Sustained 60 FPS remains open at both resolutions.
Evidence is in `out/apple-performance/m1/720p-gpu-{0,16}/`.

The separate Retail smoke test reached gameplay at 720p with normal
startup and a fresh test profile. The preceding test used fast startup
and copied save data, reached the purchased short-boot recovery route and
faulted on guest address `0xC` in `sub_82474050`. Both cases are retained
under `out/apple-performance/m1/720p-retail-{full,normal}/`. Retail fast
startup remains a separate acceptance case.

### 2026-12-04 · Metal workload attribution

The Xcode 27.2 Metal System Trace export contains 17.78 seconds of
encoder activity from the separate 720p Retail run. Its 418 interior
Metal frame labels have medians of 41 render, 39 compute and 27 blit
encoders when counted by encoder type labels. The matched active GPU
intervals total 3.17 s in the vertex channel, 4.39 s in fragment and 2.18 s
in compute. Render encoder labels account for about 7.56 s of the summed
channel intervals. Channel intervals can overlap. These totals describe
attributed work by encoder type.

In the Ultimate control reports, logical attachment transfers increased
from 38.70 MiB/frame at 720p to 119.65 MiB/frame at 1080p. The same
comparison gives 14.06 to 31.88 MiB/frame of logical clear coverage.
Vulkan's median per-frame sum of attachment scope timings increased
from 4.51 to 15.43 ms, and the inclusive resolve sum from 3.46 to 7.00 ms.
The timing scopes can overlap. Logical bytes use guest formats and sample
coverage. Physical memory bandwidth and the fraction of the remaining
frame spent in ordinary guest draws remain unmeasured.

The first bounded transfer-area screen stopped at the locked Mac console
before the control entered gameplay. Its partial log is in
`out/apple-performance/m1/1080p-bounded-false/`. The subsequent paired
comparison is recorded below.

The raw trace is
`out/apple-performance/m1/720p-retail-metal-current-xcode.trace`.
The export index, encoder/GPU tables and reduction are under
`out/apple-performance/m1/720p-retail-normal/`. This profiling run
ended at 151.47 song seconds when the route deadline elapsed.
The exported shader inventory contains 2,353 entries. Its shader
sampling and GPU counter interval tables contain zero observations.
Use a capture with those measurements enabled to attribute the
ordinary draw time to individual shaders or resource access.

The subsequent normal-startup Retail run played *Death on Two Legs* to
the 500-point Results display and shut down cleanly. It used the 720p
profile, a fresh user directory and a warmed Retail shader seed.
Concurrent iOS compilation and the absence of chart-time inputs limit
this to functional route coverage. The Results screenshot and receipts
are in `out/apple-performance/m1/720p-retail-results/`.

A follow-up aligned the cumulative SDL starvation reports with the
sampled song clock in this Retail run. Across the report-aligned active
intervals, 482.97 host seconds advanced the song by 225.43 seconds.
The 48,289 missing 256-sample quanta at 48 kHz account for 257.54 seconds,
within 0.01 seconds of the observed clock deficit. The earlier Metal
route and four short Retail comparisons show the same relationship.
This leaves the audio deadline gate open even when a route reaches
Results. A stack sample from a separate Ultimate run places the APU
worker in a guest callback waiting for the guest audio producer.
Sample the producer during Retail starvation before changing worker
priority, buffering or the song-clock policy.

### 2026-12-04 · iOS Release validation

The bundled and importer iOS arm64 Release targets linked. Both unsigned
IPAs were refreshed at their established `out/ios/packages/` paths,
passed ZIP integrity checks and contain arm64 executables. Build and
packaging receipts are in `out/apple-performance/ios-arm64*-final-build.log`
and `out/apple-performance/ios-arm64*-package.log`. The paired phone
still needs a signed build and device acceptance.

Both Release packages were refreshed again after the draw timing extension.
The archive checks passed for both, and each arm64 Vulkan framework
contains the draw and native display timing options. Build and packaging
receipts are in `out/apple-performance/ios-arm64*-draw-diagnostics-*.log`.
The build host still reports zero valid signing identities.

### 2026-12-04 · M1 bounded transfer-area comparison

The completed retry used the same 1080p Ultimate *One Week* configuration,
seed and song seconds 15–30 with bounded transfer areas off and on.

| Transfer area | GPU p50 / p95 (ms) | Distinct guest displays/s | Attachment scope sum p50 (ms/frame) | Transfer-pass area (Mpixel/frame) |
| --- | ---: | ---: | ---: | ---: |
| Full | 24.66 / 26.70 | 39.54 | 6.13 | 131.31 |
| Bounded | 25.50 / 27.71 | 37.88 | 5.90 | 24.05 |

Both arms presented gameplay cleanly. The bounded arm reduced geometric
coverage by about 82%. The staged MoltenVK still uses Metal load and store
actions for partial render areas. Logical transfer bytes stayed at
119.65 MiB/frame and ordinary draw-pass starts stayed near 26/frame.
Keep the existing default. The receipts and gameplay screenshots are in
`out/apple-performance/m1/1080p-bounded-retry-{false,true}/`.

The retried control is materially faster than the earlier 1080p control on
the same binary, with the same draw counts and logical attachment payload.
Host conditions varied across those sessions. Compare adjacent arms and
use repeated controls before attributing a change to the renderer.
The archived iPhone 16 Pro launch on iOS also enabled shader stencil export,
so its observed renderer uses the same ineligible route for the per-bit
stencil fallback optimization. Current and lower-tier phone coverage is open.

### 2026-12-04 · M1 low-overhead attachment and sample-backing screen

The same 1080p window used native display receipts with detailed Vulkan
queries disabled. The native probe reports 1×, 2× and 4× support across
color, depth, stencil and all sampled-image masks required by the SDK.
The sample-backing arm requested the existing Native AA setting with the
compositor effect off. The compact arm confirmed RGBA8 image copy support.

| Arm | Distinct guest displays/s | Display p99 (ms) | Peak process footprint (MiB) |
| --- | ---: | ---: | ---: |
| Control | 40.55 | 33.33 | 1,947.3 |
| Native 2× requested | 40.11 | 33.33 | 1,912.9 |
| Compact RGBA8 | 36.46 | 33.33 | 1,922.8 |
| Control repeat | 31.57 | 33.33 | 1,965.9 |

All runs reached the matched window, linked every successful guest
presentation in it and shut down cleanly. The controls bracket both
candidate cadences. The short runs do not establish a cadence or
sustained footprint gain. Native 2× remains a separate sample-backing
comparison and retains its device and quality checks. Receipts are in
`out/apple-performance/m1/1080p-light-*/` and
`out/apple-performance/native-validation/vulkan-sample-capabilities.log`.

### 2026-12-04 · Ordinary draw-pass timing and color-transfer trials

Patch 0120 can add Apple Vulkan timestamps at ordinary draw-pass
boundaries. The analyzer includes them as an optional scope in the same
report. These are inclusive GPU intervals. MoltenVK can defer queries to
Metal encoder boundaries, and compatible draws appended to an existing
transfer pass can fall outside the ordinary draw scope. Separate
low-overhead display captures remain the cadence evidence.

The strict SDK replay applied all 98 patches and found zero files to
update. The macOS arm64 Release build and all 13 focused tests passed.
The fragment-gradient fixture used the staged Vulkan loader directory
for both synchronous and asynchronous MoltenVK runs. Receipts are in
`out/apple-performance/sdk-replay-draw-diagnostics.log` and
`out/apple-performance/mac-draw-diagnostics-final-tests.log`.

In the instrumented controls, GPU frame p50/p95 was 14.92/16.21 ms at
720p and 32.94/34.34 ms at 1080p. After splitting overlapping scopes,
the median draw-only interval was 7.85 ms at 720p and 15.23 ms at 1080p.
The attachment-only interval was 1.40 and 6.89 ms, respectively.
The corresponding display windows reached 49.40 and 29.70 distinct
guest frames/s. The 720p guest swap median was 20.43 ms even though 733
of 741 summed GPU frames fit 16.67 ms. The difference includes time
between GPU submissions and guest frame pacing.

The staged RGBA8 transfer prototype discarded the old destination load
only after a single transfer covered every live tile and no transfer in
the batch still read that destination. It counted 15,662 passes during
the route. The measured GPU median was 36.25 ms, with simultaneous
increases in draw and attachment intervals. The prototype was removed
from the staged source. The existing direct RGBA8 upload path logged
5,505 dispatches across its test route, and its matched GPU median was
38.04 ms. Sequential load variation limits comparisons across these
runs. The direct path stays opt-in.
Reports and screenshots are under
`out/apple-performance/m1/*-attachment-screen/`.

### 2026-12-04 · 720p draw area and guest pacing screen

The ordinary draw-area trial reduced Metal's target extent above the
effective scissor and kept the attachment load/store policy. It used
dynamic rendering and reused any current pass large enough for the
following draw. These captures used native presentation receipts with
detailed Vulkan queries disabled.

| Arm | Distinct guest displays/s | Display p99 (ms) |
| --- | ---: | ---: |
| 60 FPS control | 44.51 | 33.33 |
| Bounded ordinary draw area | 41.07 | 66.66 |
| Guest pacing disabled | 39.67 | 100.00 |
| 60 FPS control repeat | 40.19 | 33.33 |

The bounded arm counted 42,739 reduced passes during the route and
showed longer display intervals. The source trial was removed. Disabling
the guest pacer yielded no cadence gain and one missing display time.
A separate two-second stack sample in that route showed the guest main
thread in the draw hook in 44 of 55 snapshots, with the GPU command
worker also recording draws, staging geometry and updating bindings.
This supports a guest-only PGO trial. The sample does not establish time
spent on CPU, and neither result qualifies a tier. Captures are in
`out/apple-performance/m1/720p-*-draw-area/`.

### 2026-12-04 · Apple clang guest-only PGO

Xcode 26.0.1 built an IR-instrumented Mac executable by applying the
existing guest PGO flags to the Release guest objects. The Ultimate
and Retail training runs each captured the startup route and the first
65 song seconds. Both exited cleanly and produced raw profiles.
`llvm-profdata` merged the captures, then the same compiler rebuilt
the guest objects using the merged profile. The optimized executable
uses the same host objects and renderer libraries as the control.
The standard Release executable remains available beside it.

The Mac executable shrank from 48,426,216 to 44,385,536 bytes.
The Mach-O `__TEXT` segment shrank from 40,468,480 to 36,405,248 bytes.
The artifact size gives no measure of active-process memory or
sustained frame rate. Profiles and build logs are under
`out/apple-performance/guest-pgo/` and
`out/apple-performance/guest-pgo-*-build.log`.

The matched 720p Ultimate *One Week* windows used the same 60 FPS cap,
shader seed, AA and renderer. Detailed GPU queries were disabled.
Process user and system CPU time was converted using the native Mach
timebase, interpolated at the song-window boundaries and divided by
guest swaps. Native presentation receipts supplied the distinct display rate.

| Run order | Build | Process CPU (ms/guest swap) | Distinct guest displays/s | Display p99 (ms) |
| --- | --- | ---: | ---: | ---: |
| 1 | Release | 61.78 | 42.00 | 33.33 |
| 2 | Guest PGO | 54.96 | 41.31 | 33.33 |
| 3 | Guest PGO | 53.80 | 40.45 | 50.00 |
| 4 | Release | 60.07 | 40.12 | 50.00 |

PGO reduced process CPU time per guest swap by 11.0% and 10.4% in the
two paired comparisons. Display cadence remained in the same range.
This is evidence of lower CPU cost for this Mac workload.

The Retail comparisons used normal startup and fresh private profiles.

| Run order | Build | Wall time for the song window (s) | Process CPU (ms/guest swap) | Distinct guest displays/s | Display p99 (ms) |
| --- | --- | ---: | ---: | ---: | ---: |
| 1 | Release | 18.45 | 51.48 | 39.61 | 83.33 |
| 2 | Guest PGO | 15.29 | 58.64 | 39.64 | 33.33 |
| 3 | Guest PGO | 15.34 | 59.29 | 40.63 | 33.33 |
| 4 | Release | 15.05 | 59.05 | 41.47 | 33.33 |

The first Retail control had slower song-clock progression and more
variable display intervals. In the reversed pair, CPU cost and display
tails were similar. Audio starvation counters increased during the
Retail captures. The Retail results leave a title-wide PGO benefit
unqualified. The Mac PGO executable is available for comparison.
The standard builds remain the control for sustained cadence, audio,
scoring and signed-device qualification. Evidence and executable are
in `out/apple-performance/m1/720p-pgo-*/` and
`out/build/mac-arm64-release/rb_blitz-pgo-use`.

### 2026-12-04 · Metal shader sampling and sample-mask screen

Adding the Metal GPU Counters instrument to Metal System Trace enabled
shader sampling on the M1. The 1080p Ultimate capture contains 25,165
game shader timeline rows over 4.74 seconds. Summed sampled durations
were 2,166.26 ms for fragment, 683.57 ms for compute and 306.08 ms for
vertex. Sampling intervals can overlap. The fragment named
`main0 (217)` accounted for a median 95.1% of its sampled GPU kicks.
The default Metal symbols identify shaders within this capture.
Actual limiter percentages and a stable guest shader mapping are
separate measurements. See `out/apple-performance/m1/1080p-metal-counters/`.

The Vulkan translator supplied `SampleRateShading` for shaders with a
sample-mask output even when they had no sample-rate inputs. MoltenVK's
SPIRV-Cross lowering uses the declaration to select Metal sample-rate
evaluation. A staged SPIR-V 1.5 trial omitted the extra declaration
while keeping the mask result and explicit sample-rate routes. The
[Vulkan shader interface specification](https://docs.vulkan.org/spec/latest/chapters/interfaces.html#interfaces-builtin-variables-samplemask)
describes the output mask and the separate sample-rate inputs.

| Resolution | Control distinct displays/s | Pixel-rate trial distinct displays/s | Display p99 (ms) |
| --- | ---: | ---: | ---: |
| 1920×1080 | 40.59 | 40.57 | 33.33 |
| 1280×720 | 48.47 | 48.80 | 33.33 |

Each arm completed the matched *One Week* window with native display
associations. This screen yielded similar cadence at both sizes.
Receipts and screenshots are under
`out/apple-performance/m1/*-sample-mask/`.

A second staged variant omitted the mask output only when the guest draw
disabled alpha-to-coverage. The headless MoltenVK fixture read back
6,553,600 individual samples and 2,621,440 resolved pixels with exact RGBA8
agreement across both queue modes, physical 1×/2×/4× and emulated 2×. Its
single 64-draw 4× blend workload took 1.840 ms with the mask and 0.416 ms
without it. The fixture covered Bayer coverage, gradients and explicit
sample-ID reads. It did not exercise fragments killed by alpha discard.

| 1080p run order | Arm | Distinct guest displays/s | GPU median (ms) | Draw-only median (ms) |
| --- | --- | ---: | ---: | ---: |
| 1 | Generic | 38.24 | 25.62 | 10.89 |
| 2 | Inactive mask specialization | 36.35 | 27.01 | 11.63 |
| 3 | Inactive mask specialization, warm repeat | 26.24 | 37.43 | 17.97 |
| 4 | Generic, warm repeat | 24.02 | 40.79 | 19.50 |

The gameplay effect changed direction with run order, and performance
declined across both arms in the repeat. Keep the production mask path.
The fixture and captures are under
`out/apple-performance/native-validation/sample-mask/` and
`out/apple-performance/m1/1080p-*-inactive-mask/`.

### 2026-12-04 · Named Metal fragment capture

Patch 0120 exposes `gpu.vulkan.apple_name_fragment_shaders` for opt-in
Metal profiling on macOS and iOS. Ordinary translated guest fragments
carry their microcode hash and translation modification in the Vulkan
entry point and the Metal function label. The default keeps existing
entry points, including engine helpers and shader overrides.

The 1080p Ultimate *One Week* capture gathered 34,951 game shader timeline
samples over 6.86 seconds around song seconds 20–27. The summed sampled
durations were 3,605.91 ms fragment, 983.86 ms compute and 624.56 ms vertex.
Intervals can overlap. The named fragments tied 119 Metal shader records to
guest translation keys.

| Guest fragment hash | Translation key | Sampled duration (ms) | Observed work |
| --- | --- | ---: | --- |
| `2D791500C49C6218` | `000040000000000F` | 444.84 | Two guest fetches and an arithmetic-heavy translation |
| `754C2748C238DE97` | `0000400000000001` | 270.75 | Six 2D guest fetches |
| `6AECEF3352000A1D` | `0000400000000001` | 203.69 | Fifteen weighted taps on texture slot 0 |

All three enable early fragment tests and have no sample-mask writes or
kill instructions. Among fragments with exact shader identity, mask
writers accounted for 3.37 ms of 2,311.68 ms sampled duration (0.15%).
Another 1,294.23 ms of unnamed fragment sampling remains unclassified,
including 264.73 ms in the busiest unnamed helper. Static SPIR-V texture
instruction counts include separately guarded signed and unsigned paths.
Use the live binding modes and per-shader execution data when estimating
the savings from specialization. Hardware limiter percentages remain
unavailable for this trace.

The same unnamed fragment had the same sampled program-counter range in
both captures. Its activity repeats in pairs roughly once per frame,
consistent with a repeated attachment operation. The Metal symbol alone
cannot identify the exact transfer or conversion. Name the generated
transfer pipelines by their transfer keys and correlate them with the
existing attachment scopes before attributing this cost to a helper.

The trace, timeline export, summary and gameplay screenshot are under
`out/apple-performance/m1/1080p-metal-named-fragments-retry/`. The matching
microcode and SPIR-V dumps are under
`out/apple-performance/m1/1080p-metal-named-fragments/shader-dumps/`.

### 2026-12-04 · Unsigned texture filter screen

The staged MoltenVK trial selected a separate translation of the 15-tap
fragment after refreshing its active texture binding. The fast arm used
the unsigned 2D fetch and preserved descriptor assignments, coordinates,
gradient and LOD logic. Bindings with signed, biased or gamma components
used the generic shader. Both candidate runs observed sign byte `00` and
selected translation key `0002400000000001`.

| 1080p run order | Arm | Distinct guest displays/s | GPU median (ms) | Draw-only median (ms) |
| --- | --- | ---: | ---: | ---: |
| 1 | Generic | 38.53 | 25.28 | 10.73 |
| 2 | Unsigned specialization | 34.66 | 28.31 | 12.16 |
| 3 | Unsigned specialization, warm repeat | 28.97 | 33.96 | 15.57 |
| 4 | Generic, warm repeat | 26.65 | 36.89 | 17.85 |

The generic runs bracketed the candidates, and attachment time increased
throughout the sequence as well. The screen establishes no repeatable
gameplay gain. Keep the generic translation. Captures and GPU summaries
are under `out/apple-performance/m1/1080p-*-unsigned-filter-*/`.

### 2026-12-04 · Retail audio under host load

An isolated 720p Retail sample route displayed 50.15 distinct guest frames
per second over song seconds 15–30, with 33.33 ms display p99. Across the
warning-aligned interval, 20.03 wall seconds advanced the raw song clock
19.58 seconds. The 75 missing audio quanta account for 0.40 seconds of
that 0.45-second deficit. The external sampling tool returned no call
stacks in this run. See `out/apple-performance/m1/720p-retail-audio-samples/`.

The rebuilt Mac Release also ran the same short route during iOS
compilation and a native packaging fixture. This deliberate contention
run is for audio attribution. Keep it out of frame-rate tier qualification.
Across warning-aligned gameplay, 65.11 host seconds advanced the song by
45.45 seconds. The 3,692 missing quanta account for 19.69 seconds, within
0.03 seconds of the observed deficit.

The Time Profiler capture collected 21,065 samples over 9.26 seconds.
The two guest audio producer threads contained 1,553 ms of inclusive CPU
sample weight in `sub_82796A80`, the audio effects routine seen in the
earlier Ultimate sample. The entire host Audio Worker and SDL playback
threads had 90 ms and 60 ms of CPU sample weight respectively. The capture
samples CPU activity and does not measure runnable delay. Trace the
producer wakeups, DSP execution and output-queue refill against deadlines
before changing scheduling or queue depth. Evidence is under
`out/apple-performance/m1/720p-retail-audio-contention/`.

### 2026-12-04 · Release checkpoint

The final source restored the generic fragment path and retains the
opt-in Metal shader labels. Strict replay matched all 98 SDK patches and
the nested FFmpeg patch. The macOS arm64 Release build and 13 focused
tests passed. Retail reached active gameplay and shut down on the rebuilt
binary. The current host has no Windows Release build directory or native
Intel Mac test hardware.

Both iOS arm64 Release presets rebuilt and refreshed the bundled and
importer IPAs at their existing paths. The archive CRCs, audit digests,
main binary and Vulkan frameworks checked out. Both archives contain
the Metal diagnostic options. All 19 packaging tests passed with the
iPhoneOS SDK. The host still has zero valid signing identities, so these
packages are unsigned and physical-device validation remains open.
Receipts are under `out/apple-performance/` in the named-fragment build,
test, replay and package logs.

The M1 remains below the 60 FPS gate at real 1080p and 720p. Keep the
plan open for reducing measured shader and attachment work, resolving
Retail audio deadlines and running the signed iOS acceptance matrix.

### 2026-12-04 · Retail producer scheduling

A System Trace of the 720p Retail route joined the audio DSP stacks to
the two guest producer thread IDs. Over the common 8.89-second sample,
those threads spent 1.83 and 1.72 seconds runnable or preempted. They had
27 and 31 ready intervals longer than one 5.33 ms mixer quantum, with
maxima of 143.21 and 107.62 ms. The host Audio Worker and SDL playback
threads had no ready interval longer than one quantum. On-CPU samples
still show 1,204 ms inclusive in the guest effects routine across the
two producers. The ready intervals establish scheduling exposure; the
trace lacks a per-frame PCM-ready and queue-dequeue link.

The warning-aligned route advanced the song by 55.53 seconds in 60.25
wall seconds. Its 884 missed quanta account for 4.71 seconds of the
deficit. The two guest producer starts are `827ABB48` and `827ABBA8`.
Both request elevated guest priority before resuming. Changing the
global guest priority policy would also affect unrelated threads. Test
only the verified producer starts and hold the queue depth fixed if
comparing effective Darwin QoS. The capture and reduction are under
`out/apple-performance/m1/720p-retail-audio-scheduling/`.

### 2026-12-04 · Darwin pipeline preparation priority

Vulkan requests `ThreadPriority::kBelowNormal` for preparation workers.
The old Darwin mapping assigned that POSIX value (`8`) the
user-interactive QoS class. Patch 0099 now maps the POSIX priority
constants to their native classes, so preparation uses utility QoS on
macOS and iOS. A zero request continues to use the default thread
attributes. The symbolic native regression failed four checks on the
old library and passed all 15 on the corrected library. The standalone
Darwin probe also measured native priority 20 for the intended utility
class versus 31 for the old request, independently of the creating
thread's QoS. These checks establish the scheduling configuration.
Startup timing, sustained gameplay and on-device energy still need
matched captures. Evidence is under `out/apple-performance/` in the
`darwin-qos-probe` and `mac-qos-regression-*` logs.

### 2026-12-04 · MoltenVK ownership transfer source pitch

The transfer shader's primary source address divides the wrapped EDRAM
tile index by the source pitch to recover the tile coordinates. Patch
0127 keys the opt-in MoltenVK shader by the bound source pitch and emits
that exact divisor as a constant. The shader retains the coordinate,
sample, texture and depth/stencil operations. The host-depth source uses
its existing address path. The dedicated patch owns address lowering
independently of render-area bounds, stencil skipping and diagnostics.

The native MoltenVK fixture matched 25,690,112 integer pixels in each
queue mode, across 98 scenarios covering all 2,048 tile indices, seven
signed base offsets and fourteen pitches including 6, 12, 16 and 1023.
The 24-draw synthetic GPU timestamp pairs improved by 17–18% at pitches
6, 12 and 16. This measures address arithmetic and framebuffer writes.
The fixture does not sample real textures or exercise MSAA depth/stencil.
Source, parity runs and raw timestamps are under
`out/apple-performance/native-validation/transfer-pitch/`.

The instrumented 1080p Ultimate *One Week* gameplay screen linked
native display receipts over song seconds 15–30. The two candidate
runs compiled 14 pitch-keyed shaders using pitches 1, 3, 6 and 12.

| Run order | Arm | Distinct guest displays/s | GPU median (ms) | Attachment-only median (ms) | Draw-only median (ms) |
| --- | --- | ---: | ---: | ---: | ---: |
| 1 | Generic | 21.60 | 45.76 | 10.43 | 22.54 |
| 2 | Static source pitch | 24.40 | 40.42 | 6.04 | 21.43 |
| 3 | Static source pitch, warm repeat | 24.31 | 40.44 | 6.07 | 21.90 |
| 4 | Generic, warm repeat | 22.01 | 44.83 | 10.28 | 22.04 |

Attachment-only GPU time fell 41–42% and whole-frame GPU time 10–12%
in the two comparisons. The gain held when run order was reversed.
Candidate median physical footprint was 13.0 MiB higher in the first
matched window and 4.5 MiB lower in the reverse pair. The measured cadence
is specific to this instrumented screen. The
`gpu.vulkan.apple_static_transfer_pitch` switch remains opt-in while
full songs, real attachment readback, cold shader preparation and
signed iOS device results are pending. Captures and screenshots are
under `out/apple-performance/m1/1080p-*-static-transfer-pitch-*/`.

The final Mac Release also ran the same 15–30 second window with detailed
GPU queries disabled. The generic arm displayed 21.60 distinct frames/s
and the enabled arm, which ran first, displayed 23.20. Both had 66.66 ms
display p99 with no missing native timestamps. This confirms the option
runs through the production entry point. Neither run qualifies a 60 FPS
tier. Reports and screenshots are in
`out/apple-performance/m1/1080p-release-*-transfer-pitch/`.

A separate production run dumped 14 transfer shader variants. Each
variant's actual unsigned divide and remainder use the literal pitch
recorded in its pipeline key. Comparing each function's opcode sequence
with the matching generic dump found only the removed extraction of the
runtime divisor. The capture and comparison are in
`out/apple-performance/m1/1080p-release-transfer-pitch-shader-check/`.

The separate capture with named transfer fragments reached gameplay and
exited cleanly. Instruments saved an incomplete trace with missing run
data, so it could not identify the earlier unnamed fragment. That naming
trial remains outside the production patch stack. See
`out/apple-performance/m1/1080p-metal-named-transfers/`.

### 2026-12-04 · Retail audio producer QoS screen

The temporary Apple variant requested user-initiated QoS only in the
two confirmed Blitz audio producer threads. Both setters succeeded and
the assigned class was `0x19` in each candidate, versus the default
class `0x15` in both controls. All runs used the same 720p Retail route,
fresh user profile, shader seed and eight-frame audio queue.

| Run order | Arm | Wall time for 20 song seconds (s) | Distinct guest displays/s | Display p99 (ms) |
| --- | --- | ---: | ---: | ---: |
| 1 | Default producer QoS | 20.019 | 49.45 | 33.33 |
| 2 | User-initiated producer QoS | 19.979 | 44.15 | 33.33 |
| 3 | User-initiated producer QoS | 20.310 | 44.21 | 33.33 |
| 4 | Default producer QoS | 20.060 | 44.42 | 33.33 |

The higher QoS gave no repeatable improvement in clock progression or
display cadence. The warning-aligned intervals contained 15 and 21
missing audio quanta for the controls and 59 and 65 for the candidates.
Keep the default producer policy. A later audio change should join the
producer's PCM-ready event and DSP work to accepted submission and
mixer dequeue before attributing a missed deadline. Captures are in
`out/apple-performance/m1/720p-retail-*-audio-qos-*/`.

### 2026-12-04 · Transfer pitch and worker priority Release validation

Strict replay matched the 99 SDK patches and the nested FFmpeg patch.
The macOS arm64 and both iOS arm64 Release builds succeeded. All 15
focused Mac checks passed, including native worker QoS and pipeline
compilation priority. All 19 iOS packaging tests passed. Both refreshed
IPAs passed archive CRC, audit digest and iPhoneOS arm64 binary checks.
The Vulkan frameworks contain the opt-in pitch switch. Build, test and
audit receipts are in `out/apple-performance/` under `*worker-priority*`
and `ios-transfer-pitch-*`.

The host has zero valid signing identities. Both IPAs are unsigned, and
the iPhone acceptance matrix remains open. The Windows preset had no
configured build directory on this host, and native Intel Mac coverage
is pending. The documentation checker reported its existing 21 errors
and 50 warnings. The Apple plan and the new patch links passed its
reference checks. The plan remains in progress for the full 60 FPS gate,
the Retail producer deadline investigation and device qualification.

### 2026-12-04 · iPhone power and thermal investigation

The iPhone 16 Pro importer reported a cool boot at a 3× renderer capacity,
with planned interface and gameplay ceilings of 1710p and 1800p. It requested
120 Hz with FPS Limit set to Unlocked. The title then waited about 42 seconds
for input. The first logged serious thermal state arrived about 64 seconds
after boot, just after loading the main menu and preparing 427 pipelines.
The Display menu later showed 60 FPS at a 330×720 internal target. The
swapchain was 1206×2622. This session used iPhone Mirroring and emitted 955
shader trace lines in the first roughly 70 seconds with per-line flushing.
The log establishes when thermal policy prevented a resolution increase.
The relative contributions of the game, mirroring, and device conditions
remain unmeasured.

The same installed build returned from a roughly 14-minute suspension at
20:15. After the thermal limit cleared, Quality applied eleven successive
interface tiers in about 51 seconds, with 59.0–60.1 guest FPS recorded when it
proposed those increases. The 1710p tier rendered an internal portrait target
of 786×1710 at 3×. Serious thermal state returned about 20 seconds later.
The old policy kept that tier for another 9 minutes 30 seconds, then stepped
down at measured 29.0 and 29.3 FPS. The first twelve minutes of foreground use
therefore establish a reachable menu tier and show why a short FPS sample
alone cannot establish sustainability. The source excerpt is in
`out/ios/diagnostics/ios-thermal-baseline-summary.log`.

| Area | Decision |
| --- | --- |
| Frame pacing | Apply the selected FPS Limit throughout the game. For a matched 30 FPS power comparison, choose 30 FPS in Display. The iOS system can independently limit the display cadence. |
| Adaptive resolution during heat | If iOS reports serious or critical thermal state, trial a lower tier even when the current tier meets its frame target. Apply the normal resize safety checks and wait ten seconds between thermal trials. |
| Diagnostics | Keep shader tracing opt-in on iOS, with warnings flushed immediately and routine logs buffered. Sample process CPU, footprint, headroom, thermal state and the separate guest and UI presentation counters, including in Performance+. |
| Native presentation | Measure drawable acquisition, GPU blits, UI composition, and display generation on the 1206×2622 surface. Its 3.16 million output pixels per present remain even when the internal render target is smaller. Measure this separately before testing a smaller drawable. |
| Gameplay GPU and memory | Compare the same 720p source at 1×, 2×, and 3× before attributing the heat to adaptive resolution. Record real target sizes, Metal encoder time and allocation overlap. Compare fixed scenes at equal image quality before promoting the optional transfer-pitch specialization or changing boot capacity. |
| Startup preparation | Profile a cold cache and then a warmed launch at the same cadence. Record total preparation CPU time, critical-path time, and thermal state. Preserve known-correct prepared draws while investigating work already present in persistent shader caches. |

For device qualification, first compare ten minutes on the same menu with
Performance+ to fix the internal tier. Keep orientation, brightness, power
mode, charging, and mirroring consistent. Repeat with mirroring disconnected
to isolate its contribution. Then run matching warm gameplay and calibration
at the selected limit and exercise pause, Resume, loading, and foreground
return. Use the `ios_power` intervals for process CPU and thermal transitions.
Use Instruments Game Performance or Power Profiler for GPU time and energy.
Guest mailbox and UI-present counts remain separate from distinct displayed
frames. Promote timing or energy claims after repeating the comparable runs.
[Apple ProMotion guidance](https://developer.apple.com/documentation/quartzcore/optimizing-iphone-and-ipad-apps-to-support-promotion-displays) ·
[Apple Metal profiling guidance](https://developer.apple.com/documentation/xcode/analyzing-the-performance-of-your-metal-app)

An initial signed thermal trial used a temporary 30 FPS menu cap. It reached
786×1710 at about 30 guest frames/s while the phone reported fair thermal
state. Switching to Performance+ returned the interface to 330×720. The
delivered pacing policy uses FPS Limit uniformly across scenes. CoreDevice
could retrieve the game log and screenshot. Instruments timed out with the
same phone listed offline, leaving GPU time and energy unmeasured.

### 2026-12-04 · iPhone live resize cadence

The signed iPhone run raised Quality gameplay from 720p to 1170p at a
selected 60 FPS. Each replacement used the Vulkan full-cache cleanup path.
The startup setting bridge had skipped the resize retirement and transfer
warmup keys before the Vulkan owner registered. The title now queues the
canonical defaults at the title layer, and the game log records their active
values. The existing iOS MoltenVK preparation path compiles the transfer
pipelines during startup and the existing retirement path releases unused
attachments behind submission fences. Resize acknowledgements report the
guest-side installation time separately from CPU and presentation cadence.

During the warmed run, serious thermal state arrived at 1170p. The controller
proposed 1080p repeatedly and the active tier stayed at 1170p. With the observed
3× capacity, 1710p interface tier and 1467 MiB of available app memory, the
allocation model requires about 1107 MiB for the 1080p trial against a 1100 MiB
allowance. A 990p trial estimates about 1095 MiB. On iOS a deferred downshift
now continues to the nearest lower tier admitted by the same memory limits.
The device excerpt is in `out/ios/diagnostics/ios-resize-gameplay-baseline.log`.

Compare the largest frame intervals around the same resize in the signed
before and after builds. An active retirement receipt establishes that the
blocking cleanup path was avoided. Gameplay frame timing establishes whether
the remaining first-use work fits the selected FPS budget.

The same log also captures a live switch from Quality to Performance during
the song. Performance inherited the 1170p gameplay tier and used a 60 FPS
target. With serious thermal state and roughly 900 MiB of process headroom,
the full-profile memory check deferred lower gameplay tiers, including the
720p floor. Guest delivery was commonly 40–50 FPS after the switch. The
live iOS downshift now rechecks memory for the current and smaller active
targets when the whole profile pair exceeds app or GPU headroom. Startup,
upgrades, and the hard resolve limits retain their existing checks. Use
matched runs at the same thermal state to compare Performance and Quality.
The captured mode change and cadence samples are in
`out/ios/diagnostics/ios-performance-mode-switch.log`.

The startup trace showed a 522×240 first logo followed by 1566×720 through
the autosave warning. Quality and Performance now select a startup interface
tier before allocating the first frame. The selection uses the full-width
interface budget, the 720p gameplay target, and the existing backend capacity.
It can reach the 1440p source tier on a cool iPhone 16 Pro with sufficient
headroom. Performance+ and recovery start at 720p. The main menu resumes
normal adaptation, and cadence across scenes follows FPS Limit.

iOS prepares the guest replacement in eight steps while the current targets
remain bound. Each step starts after a different guest swap. The next frame
boundary commits the replacement and rebinds the native texture users.
Normal song playback continues to admit both higher and lower tiers. The
iOS Vulkan presenter can also retire replaced mailbox images behind their
last write fences, with bounded overlap and its existing allocation fallback.
The resize diagnostics report the longest guest preparation step, installation
time, and five guest swap intervals following the switch. A signed device run
must still compare those intervals and displayed cadence against the preceding
frames in the same song.

The importer and bundled iPhoneOS arm64 builds passed packaging and archive
verification with the staged target and Vulkan mailbox changes. The macOS
build, six focused CTest suites, 19 iOS packaging tests, and the 102-patch SDK
replay passed. Windows, Linux, Android, and live iPhone timing for this revision
remain unverified.

### 2026-12-05 · iPhone gameplay entry and resize handoff

The matching iPhone 16 Pro log in
`out/ios/diagnostics/latest-resize-recording/device/game.log` starts Quality
gameplay at 330×720 with an 1800p adaptive ceiling and a 3× draw scale. The
interface had reached 705×1530. The recording starts later, at 537×1170,
and covers the steps to 1530p. At the 1170p to 1260p step, the longest guest
swap interval was 155.67 ms. The Vulkan log shows a full queue wait and cache
clear followed by a second allocation of the same 48.5 MiB color attachment
and 61.0 MiB depth/stencil attachment. The other three switches in the
recording report 121.71–134.65 ms maximum guest swap intervals.

The first enlarged output at video offsets 6.385, 11.427, 16.503 and
26.122 seconds contains tiled pixels in strips above and to the right of the
scene. Adaptive target installation now runs at the guest's frame reset after
the previous backbuffer has been handed off, before setup for the next draw.
The resize log records the installation boundary.

The iOS gameplay controller now takes its starting tier from the admitted
interface density, the selected mode's cadence target, and the memory budget.
It rechecks available memory after the first song loads and continues normal
cadence sampling after entry. The captured startup budget selects 1170p in
Quality and 810p in Performance. The explicit Performance+ mode remains
fixed. This changes the initial adaptive sample without changing FPS Limit,
the draw scale or the adaptive ceilings.

Vulkan now keeps the live caches and fence-retires unowned attachments after
publishing the new iOS frame. A resize packet with a source smaller than its
active rectangle leaves the previous image available until a complete image
can be submitted. The normal per-image mailbox allocation policy stays in
place. Guest logs include the resize attempt on each cadence summary. GPU
logs identify the published source and output dimensions and the submission
and completion indices. The signed iPhone run remains necessary to measure
the new swap intervals and inspect the transition on the device.

The macOS arm64 release build, 19 focused CTest suites and 19 iOS packaging
tests passed. The 106 SDK patches and the nested FFmpeg patch replayed against
their pinned revisions. Both unsigned iPhoneOS arm64 IPAs passed CRC and
SHA-256 checks and contain the new frame reset hook and Vulkan resize path.
The Windows preset has no configured build tree on this host. Linux and D3D12
remain unverified for this revision.

### 2026-12-05 · iPhone memory peak after resize

The iPhone 16 Pro crash journal records a low memory warning on the first
frame at 1530p and a drop from 1,266 MiB of process headroom to 3 MiB before
recovery. At the next step to 1620p, the phone warned again and the game log
stopped after the second allocation of a 60.5 MiB color target and a 77 MiB
depth/stencil target. iOS did not publish a termination report for that run.

Patch 0128 now preserves attachments looked up during the published frame.
EDRAM ownership only records the most recent writer per tile, so it cannot
identify all attachments the next frame may reuse. Older unowned targets
still retire behind their submission fences. The resize log reports the
number of unowned attachments preserved for reuse. Confirm on the signed
device that the duplicate allocation is gone and process headroom recovers
across repeated promotions at the same resolution and FPS settings.

The signed iPhone run then reached 1710p in the interface without the
previous 1620p failure. After repeated changes in the pause menu, the live
attachment cache rose to 1,825 MiB with no retired bytes outstanding.
Resuming gameplay restored the saved 990p tier with 381 MiB of process
headroom. The first new frame published with a low of 2 MiB before the log
stopped. The usual adaptive trial used the live memory check, but restoring
the running gameplay profile skipped it after the first song entry.

The iOS attachment trim now follows up after three guest frames, retiring
unowned targets that were only used in the resize frame. The title rechecks
memory before restoring a larger adaptive gameplay profile. A refused
restore keeps the current render size and retries after 250 ms while the
same gameplay profile is active. Verify retained bytes, retry and recovery
during repeated mode changes and pause/resume on the signed device.

Both iPhoneOS arm64 packages and the macOS arm64 release build passed. The
106 SDK patches and nested FFmpeg patch replayed cleanly. Signed iPhone
playback, other architectures, Windows, Linux and Android remain unverified.

A signed iPhone 16 Pro replay on build `20261205_0223` held Quality at
537×1170 for four minutes of gameplay and returned to the interface. The
lowest recorded headroom at gameplay entry was 277 MiB, recovering to about
800 MiB. The controller deferred 1260p at 806 MiB of raw headroom against
an estimated 498 MiB resize and a 384 MiB reserve. This validates the steady
song route. Repeated mode changes and the gameplay restore retry remain open.
