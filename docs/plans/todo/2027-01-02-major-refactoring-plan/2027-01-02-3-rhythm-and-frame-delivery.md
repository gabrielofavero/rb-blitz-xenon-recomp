# Rhythm, audio and frame delivery

**2027-01-02 · Planning.** Required for [READY-02](2027-01-02-1-public-test-readiness.md).
Start with the validated READY-01 capture. The goal is dependable play from
library selection through saved Results. Use the same songs, timestamps,
input schedule, cache state and release thresholds throughout.

## Devices and test locations

| Where | Required equipment |
| --- | --- |
| PLAY-01 and PLAY-02 diagnosis | GTX 970 PC at 60 Hz. Use the background runner for screening and owner-run normal play for confirmation. |
| PLAY-03 timing | Same PC, keyboard, gamepad and normal audio device. Use Windows input, audio endpoint and display timestamps. |
| PLAY-04 selection and loading | Same PC and existing game drive. Reuse the local library with isolated cache and profile copies. |
| Optional reproduction | Z2 A Ally for handheld-only stalls. External video and audio timing are optional corroboration. |

## PLAY-01 · Locate lost time before changing code

The [December 29 Ally traces](../../cancelled/2026-12-25-windows-integrated-performance-plan.md)
found a 62.46 ms continuous ready delay and a separate 54.66 ms submission
call. The first observation involved below-normal background scheduling.
The [December 2 GTX 970 tests](../../finished/2026-12-02-windows-performance-plan.md)
also found stalls introduced by synchronous timing logs.

Extend WIN-UMA-03 and WIN-UMA-03-PRESENT. For each interval ≥34 ms retain
a bounded in-memory history of the preceding and following 250 ms. Flush
outside gameplay. Link draw, command arrival, submission, fence, present,
display, audio refill, I/O, shader compilation and resize to a common clock.
Reconstruct the critical path. Overlapping spans cannot simply be summed.
Report time running, ready, blocked and unobserved separately. Include normal
foreground owner captures before attributing delays to shipping behavior.

**Exit:** replay fixtures for scheduler delay, cap overshoot, empty GPU queue,
GPU saturation, slow read, synchronous compile and overlapping symptoms.
Account for at least 90% of excess time above one refresh across long frames
and investigate every ≥50 ms event. If no event reproduces across the complete
qualification set, retain the clean result and skip speculative fixes.

## PLAY-02 · Repair the dominant cause

Take the largest reproducible category first. Test one change per comparison.
Use three alternating baseline/candidate pairs, same host and full song.
Compare per-run counts and total excess time. Require improvement in all
three pairs and at least 30% lower median excess time or elimination of a
reproducible failure. Reject regressions in audio, input, image or stability.
Keep investigating until READY-02 passes even if one intervention succeeds.

| Evidence | First intervention to evaluate | Guardrail |
| --- | --- | --- |
| Wait overshoot accumulates on otherwise idle frames | Compare current [limiter](../../../../src/diag/framerate_probe.cpp) with absolute deadlines, small overshoot compensation and rebase after stalls | Replay 30/60/120/unlocked, V-Sync, refresh mismatch, discovery, pause and resume. No burst catch-up, busy spin or song-clock edits |
| Guest or audio producer ready but unscheduled | Identify competing workers in a scheduler trace. Move only proven speculative work off the critical interval | Preserve required compilation, worker progress, priority policy and audible buffer duration |
| Queue empty while a read or compile blocks the producer | Prepare confirmed next dependencies asynchronously and cancel obsolete work | Bounded memory, identical assets, no skipped draw, no indefinite starvation |
| Present or submission blocks a ready producer | Compare shared and isolated queue paths with wait chains and fence ownership | Require full-song and focus recovery evidence. Keep retry fallback finite |
| GPU busy past budget | Hand the measured pass and resource dependencies to the [renderer trial](2027-01-02-4-renderer-replacement-trial.md) | Do not mask a miss with lower resolution, reduced effects or a new cap |

## PLAY-03 · Verify the rhythm independently

Add an opt-in timed-input case to the [E2E suite](../2026-12-13-end-to-end-testing-plan.md).
Pin chart events and accepted early/on-time/late inputs against a verified
reference. Include simultaneous notes, lane changes, a power-up, intentional
misses, pause, restart and a reconnect. Compare event IDs, accepted actions,
combo and score checkpoints. Replaying the candidate against itself cannot
establish correct judgment boundaries.

For local acceptance, timestamp each OS input receipt, matching guest
action and first corresponding display event on one monotonic timeline.
Sample the audio endpoint clock against it and correlate known song cues
at the beginning, middle and end. Record measurement uncertainty, jitter
and drift. Reject missing links. Verify detection of an injected 20 ms drift
and one repeated frame. Confirm uninterrupted playback by listening during
normal play and require READY-02 limits. These checks exclude controller
hardware delay, panel scanout and acoustic latency. If available, synchronize
a physical input marker, high-speed video and audio to quantify those separately. Compare queue counters only within their named phases. Startup
starvation and audible gameplay failure require separate reports.

## PLAY-04 · Eliminate library and first-note stalls

On 2026-12-28 the [library study](../../finished/2026-12-28-windows-song-selection-performance-plan.md)
recorded a 700 ms frame containing 189 ms of artwork reads and 494 ms of
preview reads. First verify which read-ahead changes are in the candidate.
Replay the same 30 highlights cold and warm, including rapid reversals, a
preview seek, missing media, leaving mid-read and immediate song launch.
Measure input to highlight, correct artwork and first audible preview separately.
Use [the menu checker](../../../../scripts/acceptance/check_desktop_menu_performance.py)
and extend it to reject stale publication. Compare fixed-size and adaptive runs.
Record drive type. A second storage device is optional.

If reads serialize the UI, move bounded initial reads to an existing worker
with a selection generation, cancellation and foreground playback precedence.
Test slow and failed reads, switch songs during completion, and shut down with
pending work. Check that the correct preview and artwork win every time.
Verify no speculative read delays the first scheduled note.

**Exit:** p95 input-to-highlight ≤100 ms, no selection freeze ≥250 ms,
warm preview onset p95 ≤1 s after the configured preview delay, no old
selection published and no audio overlap. Report cold onset separately.
Measure launch to interactive menu and song selection to playable note.
No phase may regress by more than 10% against matched baseline. Require
progress or an actionable recoverable error on failed media. Pass READY-02
after the complete route with diagnostics minimized. Record unresolved
devices and exact failed phases in the readiness report.
