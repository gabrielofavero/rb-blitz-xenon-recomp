# iOS adaptive resize admission

Created and delivered 2026-12-04. Release builds, IPA audits and available automated validation pass. The [Apple performance plan](../in-progress/2026-11-26-apple-performance-plan.md) owns signed-device qualification.

## Scope

Keep iOS Quality and Performance adaptive on Vulkan/MoltenVK. Each change must preserve the installed frame when a replacement is deferred. The fixed Performance+ choice remains available. Android and desktop keep their existing policies.

## Deliverables

| Area | Implementation | Acceptance |
| --- | --- | --- |
| Allocation accounting | Publish live and retiring Vulkan attachment, scaled resolve, and mailbox allocations. Use the measured state with process headroom to admit a replacement. | Test exact backing accounting, bounded admission from measured allocations, and the estimate fallback when the optional interface is absent. |
| Promotion cadence | Gate iOS promotions on a bounded guest swap percentile, the longest gap, and successful presents in the same window. | Show that a single severe gap, a slow tail, or a stalled present rate cancels promotion despite a healthy average. Exercise clean cadence and route resets. |
| Thermal settling | Require a receipt for the resized GPU frame and retirement completion before evaluating another thermal step. | Exercise incomplete and unrelated receipts, route transitions, and a fresh cadence window before accepting the next step. |

## Baseline

The 2026-12-04 iPhone log in `out/ios/diagnostics/resize-crash-instrumented/game.log` records a 13.68 ms guest commit at 1530p and a 512.96 ms guest swap gap in the next five intervals. The later log in `out/ios/diagnostics/ios-resize-waited-crash/game.log` records process headroom falling from 1,131 MiB to 581 MiB while successive thermal downshifts left more EDRAM owners resident. The device had no matching termination report. These captures predate compact depth/stencil and the admission changes.

## Validation

- 2026-12-04, allocation accounting. SDK patch 0132 adds the optional iOS Vulkan snapshot. All 104 SDK patches and the nested FFmpeg patch replay with no divergent files. Seven affected Vulkan translation units pass syntax checks for iOS and macOS arm64. The tracker check passed for live, retire and free accounting, concurrent snapshots and submission IDs across a command processor reset. The title charges new allocations to available headroom and resident segmented resolves to the pool limit. Incomplete snapshots retain the dimensional estimate.
- 2026-12-04, promotion cadence. `mobile_render_scale_policy` exercises healthy 30/60 FPS windows, an isolated 512 ms gap, a slow p95, stalled UI presents, rate changes and ring resets. The policy requires three steady windows before promotion. The iOS logs include the cadence values at each trial.
- 2026-12-04, thermal settling. `ios_resize_settling` passes 21 checks for matching framebuffer dimensions and submission, retire completion, context changes, cadence resets and continued heat. A thermal downshift waits through a fresh cadence window after the GPU evidence. If the device remains hot, the controller samples for ten seconds from that evidence before considering the next step.

- 2026-12-04, release and tests. The macOS arm64 `rb_blitz` release and iOS arm64 bundled and importer releases built with Xcode 26.0.1. Five focused CTest suites passed, including 386 mobile policy checks and 21 thermal settling checks. All 19 iOS packaging tests passed. `win-amd64-release` could not run because this Mac has no Windows preset build directory. Windows, Linux and Android runtime checks remain outside the iOS gate.
- 2026-12-04, artifacts. The unsigned importer and bundled IPAs replaced their corresponding files in `out/ios/packages/`. Logs prefixed `ios-adaptive-resize-` in `out/ios/` record those builds and tests. Both archives matched their audit hashes and the executable code matched the final app and Vulkan release builds.

## Signed iPhone acceptance

Device acceptance remains open. Compare Quality and Performance on a stable menu, through song selection, gameplay and the return to Results, at the same FPS limit. After warming the phone, check that a thermal downshift lands, the matching submission completes, and the previous allocations retire before another trial. Compare peak process and Vulkan memory, p95 and longest guest swap intervals, paint cadence, and time between thermal steps in `Diagnostics/game.log`.
