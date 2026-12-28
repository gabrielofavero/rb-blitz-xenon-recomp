# Mobile workload optimizations

Status as of 2026-12-15. Implementation and platform qualification are in progress.

The iPhone 16 Pro Release capture under
`out/ios/diagnostics/sustained-mobile/` reached Serious thermal state before
gameplay. The last song switched internal targets 29 times. Fourteen switches
had a guest swap interval over 50 ms in the following five intervals. The
longest logged gap, 251.02 ms, fell between resizes at a steady 332×720
target while the audio starvation counter was rising. The existing log
establishes cadence and allocation timing. GPU execution and audio producer
scheduling require their own captures.

| Work | Acceptance |
| --- | --- |
| Vulkan render targets | Reduce attachment or transfer work while preserving ownership, pixels and barriers. Use focused backend checks and replay the complete SDK patch stack. |
| ARM64 guest PGO | Capture a mergeable profile across mobile lifecycle boundaries and build a guest-only optimized candidate. Confirm that the profile matches the compiler and generated code. Compare held-out Retail and Ultimate songs. |
| Translated fragment shaders | Screen changes against captured shader workloads at equal output. Verify guest arithmetic, filtering, and translation and cache compatibility before enabling a candidate. |
| Audio and song streaming | Reduce recurring work and correlate producer timing with queue starvation. Preserve compressed data, PCM output, seek, pause, calibration and song clock behavior. |

Use matched internal and drawable dimensions, AA, filtering, FPS limit, cache
warmth and song inputs across comparison builds. Record active-song guest and
native display p95/p99, long frame intervals, process CPU time, GPU work,
audio misses, peak footprint and thermal progression through the full set.
Use iOS Instruments and Android Perfetto to separate renderer work from
producer scheduling. The adaptive scaling policy keeps its current behavior.

Related evidence is in the [Apple performance plan](2026-11-26-apple-performance-plan.md)
and the [core game performance record](../finished/2026-11-29-cross-platform-performance-plan.md).

## 2026-12-15 · Guest profiling and audio

Mobile IR PGO training writes a cumulative checkpoint on backgrounding and
shutdown. An Apple clang runtime smoke test wrote two checkpoints and recovered
one mergeable raw file containing exactly two calls to the test function.
Four sampled iPhoneOS arm64 guest translation units accepted the archived
macOS Retail and Ultimate profile with mismatch and missing-profile warnings
treated as errors. Their object files totaled 1,419,232 bytes with PGO and
1,557,688 bytes with standard compilation. This measures object size. The
archived profile has no matched iPhone energy or gameplay proof.
The NDK r29 compiler reported three control-flow hash mismatches when
applying that archive to one Android arm64 translation unit. Android
training-mode source checks passed. Android needs an NDK-trained profile
before an optimized gameplay comparison.

The audio hook skips audio-specific settings and TLS work on unrelated
archive reads. Refill threshold arithmetic removes remainder operations while
preserving wraparound. Optimized iPhoneOS arm64 assembly lowered the two
refill predicates from four unsigned divide instructions to one. The audio
stability suite passed 7,518 checks,
including comparison with the previous formula. iOS and macOS arm64 Release
compiler checks passed for the affected sources. iOS periodic queue receipts
join frame and memory samples by `host_us`, and opt-in timing records the
stream poll and archive request. The request span measures enqueue rather than
I/O completion. Device attribution and playback remain open.
[Matched audio capture](../../engine/diagnostics.md)

## 2026-12-15 · Vulkan transfer geometry

SDK patch 0137 generates each EDRAM ownership transfer's rectangles once and
uses them for bounds, stencil clears and vertex emission. Four transfers
fit in local storage, with reusable overflow for larger batches. The common
stencil-export route with unbounded area makes one rectangle-generation call
per transfer, down from two. The fallback paths reuse the same ordered
rectangles for their additional draws. The normal 1-, 4- and 16-transfer
headless arms measured 58 to 46 ns, 282 to 222 ns, and 886 to 600 ns.
The four-transfer optional cutout arm measured 243 to 254 ns during
concurrent builds, with a lower-load run measuring 133 to 78 ns.
The sanitizer fixture matched 95,723 transfers and 269,565 rectangles,
including wrapped and empty ranges. Exact replay passed 109 SDK patches and
the nested FFmpeg patch. iOS, macOS and Android arm64 Release compiler checks
passed. Windows and Linux Vulkan, device frame timing, and the full-height
attachment allocations remain open. [SDK lineage](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)

## 2026-12-15 · Fragment candidate screening

Artifacts are in
`out/apple-performance/native-validation/fragment-zero-product/`.
Replacing a guest multiply's zero predicate with ordered comparisons
matched 336,200 covered pixels in each MoltenVK queue mode. GPU medians
were 4.403 and 4.438 ms in asynchronous mode, and 4.648 and 4.588 ms in
synchronous mode. Sharing repeated uniform arithmetic in the captured
15-tap Ultimate fragment matched 2,097,152 RGBA32F output pixels on M1.
Across three sign layouts, the paired workload medians were 8.324 to
8.339 ms, 8.164 to 8.237 ms, and 8.177 to 8.163 ms. The cold compile screen
for that one fragment improved from 261.236 to 246.320 ms on M1.
These two shader changes stayed experimental pending a repeatable draw-time
gain.

## 2026-12-15 · Validation and remaining qualification

The iPhoneOS arm64 Release importer linked with the archived macOS Retail
and Ultimate profile. Clang reported 108 function hash mismatches across
the full build, 18 with nonzero counts, and discarded those counters.
This is an experimental optimized build. A device-trained profile and
matched control remain necessary for performance claims. The unsigned
importer IPA is at the standard path
`out/ios/packages/RockBandBlitz-0.1.0-arm64-ios-importer.ipa`.
ZIP CRC, audit SHA-256, iPhoneOS arm64 identity and packaged code-section
parity with the build passed. The audit confirms that the archive contains
no private assets. That candidate selected the archived profile.
Clear both guest profile options to rebuild the control.

ReXGlue Vulkan and the title and setup libraries linked against NDK
29.0.14206865 as Android AArch64 shared objects. The Android SDK, JDK and
Gradle were unavailable for that build's APK packaging. Four rebuilt
macOS host executables passed 8,045 combined checks for audio stability,
iOS lifecycle, mobile scale policy and resize settling. The iOS packaging
and Android APK audit fixtures passed all 27 tests. The Windows Release build
preset has no configured build directory on this Mac. The documentation
checker reported 37 errors and 50 warnings, compared with 38 and 50 at
baseline. Patch replay used the configured SDK build tree.

Whole-set device measurements remain necessary. Use the same installed
content, orientation, selected graphics and FPS settings on the control and
candidate. Capture one set from nominal thermal state and repeat after warmup.
Compare the opening and final songs, including audio continuity, input and
scoring, pause/resume and Results. Source and host validation do not establish
an iOS thermal or frame-cadence improvement or Android device performance.

## 2026-12-15 · Same-output workload follow-up

The iPhone capture records 4,981 portrait camera messages. The usual log
level excludes the projection messages now, with Debug retaining them.
The hook also uses one lookup when recording each camera's active fit.
Projection, inverse, culling and finale behavior use the existing paths.

The default PCM guard checks finite samples without reducing their peak
when the peak limit is disabled. SDK 0140 preserves the finite fallback,
gain recovery and positive-limit path. An isolated arm64 comparison
against the prior routine matched all 5,000 frames bit for bit. Its median
was 5.27 µs before and 0.26 µs after per 1,536-sample call. The patched
audio integration test passed 10,603 checks. The phone also has opt-in
producer, DSP and PCM callback timing for locating the last-song stall.
Actual producer causality and whole-audio CPU savings are unverified.

The Android timing probe records ADPF thermal samples alongside existing
presentation and audio counters, CPU time and peak RSS. Both Android
ARM64 Release source checks passed. The probe is opt-in and does not feed
adaptive resolution. Android SDK 36, Build Tools 36.1.0, Gradle 8.13 and
JDK 21 were restored in the workspace. ADB listed no connected device.

The signed iPhone training importer launched and wrote three mergeable
checkpoints. The 08:46 session reported Serious thermal state and severe
menu audio starvation before gameplay. By 08:47:20, the mixer had recorded
1,358 underruns. Instrumentation and a hot phone coincided in this run,
so the log cannot isolate their individual effects. The captured profiles
cover startup and menu use. They were retained for diagnostics and excluded
from the regular Release build. Gameplay training needs a route that plays
correctly with instrumentation enabled.
Four sampled iPhoneOS guest translation units accepted the resulting
menu-only profile with profile mismatch warnings treated as errors.

The standard iPhoneOS Release importer replaced the training IPA at the
established path. Its package audit, ZIP CRC, arm64 executable, absence
of training counters, and optimized Vulkan framework marker passed.
Signed playback of the regular build is needed to distinguish a training
or thermal artifact from a general audio issue.

SDK 0138 bounds eligible compact Vulkan targets by the actual clipped,
filled viewport and preserves the rows required for EDRAM ownership.
In the reproduced 2× 480-pixel-wide fixture, backing decreased from
72.75 MiB to 3.42 MiB. Both queue modes matched color, depth and stencil
on all 368,640 shared pixels. This is headless MoltenVK backing and parity
evidence. The actual song's eligible draw coverage, bandwidth and frame
timing remain open. [SDK lineage](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)

SDK 0139 adds an opt-in unsigned variant of the captured 15-tap fragment on
MoltenVK. Ineligible draws and pending asynchronous pipeline creation use
the generic translation. Production SPIR-V went from 99,372 to 43,876
bytes and 30 to 15 emitted sample instructions. Actual shader-output
parity matched 20,971,520 RGBA32F pixels across sign, exponent and native
swizzle changes. M1 medians across four 12-render batch layouts went from
8.31–8.32 ms to 2.84–2.85 ms. This measures one eligible shader workload.
[Opt-in setting](../../engine/toggles.md)

The configured SDK tree matched all 112 patches and the nested FFmpeg
patch on exact replay after materialization.

Five rebuilt macOS host executables passed 12,246 assertions, including audio
stability, portrait camera, iOS lifecycle and both mobile resize suites.
All 27 packaging and APK audit fixtures passed. Windows Release had no
configured build directory on this Mac. The docs checker retains 37 errors
and 50 warnings outside this plan's new entries.

The standard Android ARM64 app and setup libraries linked, and the signed
debug importer passed APK CRC, manifest, 16 KiB alignment, dependency,
asset and digest checks. Its APK is
`out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-performance-debug.apk`.
It uses `org.rbblitz.android.performance.dev` so it can coexist with the older
debug app signed under a different certificate. The separate
`RockBandBlitz-0.1.0-arm64-android-importer-profile-training-debug.apk`
also passed the debug APK audit. Android hardware and whole-set tests remain
open. The current iPhone IPA is the standard Release importer.
