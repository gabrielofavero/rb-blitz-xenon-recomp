# Device efficiency and recovery

**2027-01-02 · Planning.** Qualify each hardware and renderer combination
independently after [READY-01](2027-01-02-1-public-test-readiness.md). Use
[PLAY-01 through PLAY-04](2027-01-02-3-rhythm-and-frame-delivery.md) for timing,
audio, input and stalls. Use the [renderer trial](2027-01-02-4-renderer-replacement-trial.md)
for sustained GPU overload. No capability reductions, lower defaults or fixed
fallbacks to claim a pass. The targets here are unverified goals.

## Devices and test locations

| Where | Required equipment |
| --- | --- |
| DEVICE-01 handheld and Intel | ROG Xbox Ally Z2 A for AMD. Dell Inspiron 15 3520 with i5-1155G7 for Iris Xe if still available. Each runs its own comparisons. |
| DEVICE-02 console | Series X in Dev Mode, current TV or monitor, controller and local Device Portal from the PC. Series S checks run separately when available. |
| DEVICE-03 mobile | iPhone 16 Pro with its existing importer workflow and on-device diagnostics. Use the existing Mac for Instruments when available. |
| DEVICE-04 Android | Quest 3 with ADB from the PC. A separate Android phone is optional. |

These are per-device requirements. Reconfirm access before scheduling each
row. Finish local work on accessible devices and explicitly defer unavailable
rows without granting a pass. No iPad, additional phone, HDMI recorder, UHD
display, separate Linux host or new PC is required. A failure on available
hardware stays open for that device. Windows readiness is evaluated separately.

For each row freeze the named device, OS, driver, power state, title, input,
cache, profile and effective quality. Run three matched pairs per intervention
and at least 30 minutes continuously on the final candidate. Use full songs
with actual input. Report active play and transitions separately. Apply
READY-02 cadence, audio, input and continuity criteria at the tested resolution
using the device's supported inputs and default gameplay orientation.
For non-60 Hz panels target 60 distinct frames/s against the actual refresh
pattern. Report repeats and require p99 lateness ≤3 ms relative to the expected
display slots in place of the 20 ms interval test.
Document test instrumentation and timing uncertainty. Missing visibility,
power or hardware evidence stays unverified for the corresponding claim.

## DEVICE-01 · Windows integrated graphics

[December 29 Z2 A Ally](../../cancelled/2026-12-25-windows-integrated-performance-plan.md)
showed 18.04 ms median GPU submissions in one fixed-1080p Vulkan trial.
At fixed 720p the shared queue recorded 57 gaps ≥50 ms in 169 seconds.
The host ran below normal priority. Establish foreground behavior separately.

- Repeat WIN-UMA-01, WIN-UMA-02-DRAW and WIN-UMA-03 on AC/Turbo, 60 Hz.
  Measure fixed 720p at 1×, fixed 1080p and default adaptive separately.
  Compare D3D12 RTV and Vulkan FBO with verified sample backing. Attribute
  long gaps before changing queues. Qualify the default path first.
- The 2027-01-01 Iris Xe captures in
  `out/diagnostics/windows-integrated-performance/20270101-irisxe-release-*/`
  had 41–60% outside CPU load across filtered reports. D3D12 had clock
  failures. Repeat on the idle i5-1155G7 when available, logging memory channel configuration.
  Compare D3D12 Auto/ROV, explicit RTV and Vulkan FBO. Run WIN-UMA-RTV-DEPTH-CLEAR
  first. Verify menu backgrounds, depth, notes and occlusion at both heights.
  An incorrect fast image is a failure. Do not generalize from one device ID.
- **Exit per adapter:** qualify 720p60 and default behavior first. Record
  fixed 1080p60 as a separate stretch target with GPU p95 ≤15 ms. For an
  alternate default require parity, repeatable full-song improvement on
  the installed driver, explicit override precedence and a tested rollback.
  Limit approval to the tested driver until independently repeated. Failure
  leaves that configuration experimental.

## DEVICE-02 · Xbox Dev Mode

The [Results investigation](../../cancelled/2026-12-27-xbox-results-and-4k-headroom.md)
records allocation failures and a later six-song Series X run. The
[January 2 Series S trials](../../../performance/xbox-video-presets.md) averaged
58.82 FPS at 1080p after Guide return. A 17 ms interval could reflect timer
overshoot. Test before changing pacing.

1. On Series X record the actual Dev Mode process limit, peak usage and
   minimum headroom through loading, play, resize and Results. Reproduce
   within that limit. Never extrapolate from total console RAM. Record
   package, internal size, buffer count, surface and HDMI mode. Trace
   requested sleep, wake, GPU completion, queue and presentation. Use
   device logs and owner observation for recovery. If display timestamps
   are unavailable, report presentation only and defer physical HDMI
   cadence verification. Compare cap and sync independently on one build.
   Preserve all options and record discovery separately.
2. Run Series X at 1440p where supported, otherwise at the highest available
   preset. On Series S repeat at 1080p and 1440p where supported. Use the
   connected display signal and log any clamping. Repeat Guide cycles in menu and gameplay,
   controller artwork changes, two consecutive Results, six songs, Retry
   and return to library. Use XBOX-RENDER-10 through 12 and XBOX-MODE-01 in
   the [E2E inventory](../2026-12-13-end-to-end-testing-plan.md).
3. Inject failed optional texture, resolve and depth allocations. Check that
   the old image survives, no partial data publishes, and memory stabilizes
   after fences. Measure preparation through first visible new frame.
   Separate Guide time from time to recover after focus. Require correct
   input, audio and complete image within 1 s of focus return, no device reset,
   no uncaught allocation failure, no active-play blackout and no Results
   crash. A recurrence blocks Xbox testing. 4K remains a separate claim.
4. Replay XBOX-DLC-03 using the [large-library evidence](../../../performance/xbox-dlc-2027-01-02.md).
   Count songs, both enumeration handles, failed mappings, menu readiness
   and first playback. A faster catalog with missing content fails.

## DEVICE-03 · iPhone and iPad

[December 26 iPhone 16 Pro](../../cancelled/2026-12-26-ios-performance-thermal-plan.md)
started the warm run at Serious. It cannot establish how much heat the song
alone produced. The 30 resize events and the 208 ms gap outside resize windows
require separate explanations.

- Start unplugged at Nominal with matched ambient temperature (±1 °C),
  brightness, battery band, orientation, case, refresh and network conditions.
  Cool back to baseline between runs. Measure cold preparation separately
  from warm launch and sustained play. Log time to each thermal state, CPU
  by thread, GPU execution, drawable, internal pixel-seconds, peak backing,
  allocation churn, underruns and correlated frame gaps in one-minute bins.
- Use local CPU and GPU receipts, adding Instruments traces when available. Verify
  display timing independently. Measure joules per distinct frame with a
  calibrated energy source when available. Report relative profiler scores
  separately. Battery percentage alone cannot establish an energy gain.
- If CPU polling dominates, compare event wakeups with the existing wait.
  If backing churn dominates, reuse compatible fenced generations and test
  hysteresis with replayed cadence. If attachment traffic dominates, trial
  one redundant store or transfer elimination with parity tests. If cold
  preparation dominates, separate required work from speculative warming.
  Preserve dynamic resolution, promotion and user-selected fixed settings.
- **Exit:** 30 warm minutes without Serious or Critical, no thermal warning
  before first play on cold launch, final ten minutes meeting the cadence
  contract, and no fall in time-weighted internal pixel count versus baseline.
  Without calibrated power data require either ≥25% higher median internal
  pixel count without worse thermal state or ≥15% lower CPU time per
  delivered frame at matched quality and cadence. Report the lowest pixel
  decile too. These results establish quality or CPU gains only. A separate
  energy claim requires ≥15% less measured energy per distinct frame at
  comparable quality. Repeat portrait, landscape, rotation, touch, controller,
  background/resume and memory warning. Reuse IOS-CACHE-01, IOS-ADAPTIVE-01 and
  IOS-DISPLAY-01 through 04. Add a sustained case before implementation closes.
  Repeat on a lower-memory phone and physical iPad before extending claims.

## DEVICE-04 · Android, Quest and shared Vulkan

The [Quest record](../../cancelled/2026-12-21-android-quest-performance-plan.md)
measured 49.26 guest FPS on a version 21 restart. Establish the actual
current build first. Use [AND-PERF-01 through 05](../../../../scripts/acceptance/android_performance_coverage.json)
on Quest 3. Repeat on a phone only when available. Match clock, extent,
thermal start and cache. Compare first play, same-process restart and fresh
warm process. Trace GPU submissions, queue overlap, audio producer readiness,
shader variants, frame delivery to the compositor and visible cadence.
Separate app frames from compositor repeats. Recheck signed and unsupported
vertex formats and fallback. Test interruption, controller and touch as applicable.

**Exit:** sustain the selected 60 FPS route without severe throttling or
underruns, GPU p95 ≤15 ms and final-ten-minute throughput within 5% of the
first ten at equal or higher internal pixel count. Record cold readiness
and thermal state. Verify shared Vulkan changes on Linux and macOS with
the same image, recovery and pacing cases before claiming coverage. Include
Windows ARM64 and other Xbox models as separate unverified rows until tested.

## Decision record

For each configuration report build, effective path, matched baseline, worst
run, intervention, regression checks, rollback, evidence location and status
as qualified, failed or unverified. Store compact receipts under the READY-04
layout. Where only guest or host presentation data exists, mark display
cadence unverified. Close the local review with a dated list of tested
routes, remaining failures and deferred equipment. A device failure keeps its row open. It blocks the Windows preview
only if it exposes a defect on a required route or a shared safety issue.
