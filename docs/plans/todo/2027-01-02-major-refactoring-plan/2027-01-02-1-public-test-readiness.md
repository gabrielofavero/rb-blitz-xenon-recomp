# Public test readiness

**2027-01-02 · Planning. No candidate qualified.** This is the execution order
and release decision for the new program. The numbers below are proposed
acceptance criteria. Historical captures cannot pass them. Keep this plan open
until a named package passes. A completed investigation alone cannot close it.

## Devices and test locations

| Where | Required equipment |
| --- | --- |
| READY-01 baseline and READY-02 full songs | Windows PC with i5-4690K, GTX 970 and existing 60 Hz display. Use its keyboard, controller and normal audio output. |
| READY-03 install and recovery | Same PC, extracted package in a separate directory, clean local profile and copies of existing saves. |
| READY-04 decision | Review the receipts on the same PC. No additional hardware. |
| Optional after preview | Independent PC, 120 Hz display and external latency measurements extend coverage only. |

The GTX 970 PC alone can qualify the first Windows test. No newer GPU,
second PC, capture card or dedicated power meter is required. Record any
unavailable measurements as unverified and limit claims accordingly.

## Scope and sequence

Start with one asset-free Windows AMD64 importer, D3D12, 60 Hz, default settings.
Repeat on the GTX 970 after a reboot with a fresh profile to check
reproducibility. This establishes repeatability on one configuration.
Use the first public reports to investigate other PCs and drivers.
Series X has its own Dev Mode memory budget and cannot validate a Windows driver.
Do not remove or limit existing features to narrow the test matrix.

| Order | Deliverable | Decision |
| --- | --- | --- |
| 1. READY-01 | One trustworthy baseline and a checker that rejects bad input | No optimization work from invalid captures |
| 2. [Engine boundaries](2027-01-02-2-engine-boundaries.md) | One effective graphics policy, SDK change inventory and tested rollback | Land separately, with behavior unchanged |
| 3. [Rhythm and frame delivery](2027-01-02-3-rhythm-and-frame-delivery.md) | Reproduce and fix missed deadlines, audio glitches and selection stalls | The GTX 970 PC must pass READY-02 |
| 4. READY-03 and READY-04 | Qualify the exact distribution and publish a local go/no-go report | Required before inviting testers |
| Parallel after READY-01 | [Renderer trial](2027-01-02-4-renderer-replacement-trial.md) and [device qualification](2027-01-02-5-device-efficiency.md) | Required for claims on those routes. A prototype stays out of the candidate until qualified |

If Windows misses budget on GPU execution, bring the renderer trial forward.
If the GPU is idle during stalls, finish the scheduling and audio work first.
Do not merge experiments during qualification. Requalify a changed candidate.
The [E2E plan](../2026-12-13-end-to-end-testing-plan.md) owns reusable player
journeys. The [portable release plan](../2026-12-28-portable-builds-and-auto-update-plan.md)
owns distribution mechanics. Updater completion is independent of this preview.

## READY-01 · Establish a reproducible baseline

1. Freeze the revision, working-tree delta, executable and DLL hashes, driver,
   OS, power state, priority, storage, refresh, thermal start, library manifest,
   save, cache seed and controller. Record actual renderer, backing, guest base,
   draw scale, internal extent history, surface, AA, sync and cap. A 360p base
   at 2× and 720p at 1× are different workloads.
2. Start with Retail `One Week`, stock settings, timed lane actions and Results.
   Repeat with Ultimate. Pin a dense venue and a long song by content ID, input
   timeline and difficulty before comparison. Fix 1080p for attribution, then
   qualify untouched defaults on the existing 60 Hz display. Use 1920×1080
   if supported or a 1920×1080 client for the fixed-size comparison. Record
   the actual desktop and client extents, including ultrawide. Keep cold
   and warm runs separate.
3. Extend [matched performance](../../../../scripts/diagnostics/matched_performance.py)
   and [display correlation](../../../../scripts/diagnostics/presented_guest_frames.py).
   Carry a guest frame ID from draw through publication to display. Record audio
   producer, queue and output timestamps against the same clock. Separate CPU
   work, ready time, requested/actual cap wait, GPU execution and presentation.
   Use low-overhead acceptance runs and short detailed traces separately.
4. Implement a versioned machine-readable report and fixture tests for duplicate
   frames, a clock reversal, missing timestamps, wrong renderer, audio starvation,
   a 100 ms gap, truncated Results and a clean pass. Return distinct PASS, FAIL
   and INCONCLUSIVE results. A missing required signal cannot pass. Reject
   filtered song-clock repairs, unknown gaps, changed settings or sustained
   outside load above 10% of host CPU during a controlled comparison. Keep
   rejected runs visible. Replay the January 1 Iris Xe failures when available.
5. Require at least 99% display-event linkage with every long interval accounted
   for, or use an independently synchronized high-speed display recording.
   Count repeats as elapsed time until the next distinct frame. Never fill
   missing data by assuming one display per draw. Confirm instrumentation changes
   median and p99 by under 2% against a low-overhead control or use external timing.

Use isolated background runs for screening. A below-normal muted run cannot
establish normal foreground scheduling or audible quality. Use owner-run
interactive confirmation or obtain separate permission for foreground tests.
Follow repository build and UI authorization rules throughout. Keep game-driving
cases opt-in and add coverage entries when implementing each new case.

### First deliverable

Run the existing report pipeline on one archived failed capture and one
known-good synthetic fixture. Demonstrate that graphics throughput, song
progress and visible cadence can disagree. Then instrument the missing D3D12
frame identity path. The existing display join starts from Vulkan receipts.
The first live deliverable is a single full-song report on the GTX 970 with
the worst ten intervals explained, before changing any graphics policy.
Publish the three largest costs and the amount each could plausibly save.
If normal play already passes, spend the next cycle on replication and
recovery instead of introducing another optimization.

### Optional headroom measurement

On the current 60 Hz panel, measure unlocked guest and GPU headroom only.
Defer visible high-rate qualification until a suitable display is available.
On a verified 120 Hz or faster display compare fixed 1080p at 60, 120 and
unlocked with V-Sync off. Keep content, AA and backing identical. Record CPU
critical path, GPU p95, unique frames, input delay, tearing and score parity.
Report guest-only headroom separately on a 60 Hz panel. A high-rate claim
requires three complete songs at ≥99% of the claimed rate, p99 visible
interval within one refresh plus 2 ms on a matching display, no audio
underruns and unchanged judgment windows. At 120 Hz the work budget is
8.33 ms. A missed stretch target does not block the 60 Hz preview.

## READY-02 · Player experience contract

Run each pinned song three times warm per edition on the reference PC, plus one cold
launch through the first complete song per edition. Include a continuous
30-minute session with transitions, Pause/Resume, Retry and a controller reconnect.
Score every run separately. Measure active play from the first playable note
through the last. Exclude only explicit pause time. Keep entry, resume, exit,
focus loss and recovery in separate named windows. Include the first interval
after resume and any unrequested interruption. Report worst run alongside median.

| Required evidence | Pass on the GTX 970 PC |
| --- | --- |
| Visible cadence at 59.94/60 Hz | At least 59 distinct frames/s over each song, p99 interval ≤20 ms, at most one interval above 34 ms per five minutes rounded up, none ≥50 ms during play |
| Image quality | Correct venue, notes, HUD, effects and captions. At least 95% of active time at 1080p or higher on the default route with the current 1080-line display. Also pass fixed 1080p without altering AA |
| Sound and clock | Zero active-play output underruns, discontinuities or audible dropouts. Change in offset between audio endpoint and correlated display timestamps ≤10 ms from start to end |
| Input and scoring | At least 100 timed inputs across keyboard and pad over the qualification set. No lost or duplicated actions, exact expected lane and score outcomes for deterministic fixtures. Per-device p95 OS input to correlated display event within one refresh of the frozen baseline and ≤83 ms |
| Continuity | No crash, hang, reset, persistent black frame, lost save or failed Results. No missed opening note. Menu and transition budgets in the delivery plan apply |

Use PLAY-03 for the software timing boundary and listening check. Report
physical button-to-photon and speaker-to-screen timing separately only when
measured. The local checks cannot certify either physical quantity.

These are release targets, not universal perceptual thresholds. Log measurement
uncertainty. If uncertainty straddles a limit, improve the measurement. A new
threshold requires a dated rationale and fresh runs against both revisions.

## READY-03 · Ship the tested bits

- From a clean profile verify missing, invalid and valid imports, relocation,
  no network, cold shader preparation with visible progress, warm restart,
  safe graphics, display recovery, settings migration and clean uninstall.
  Check [distribution requirements](../../../tech-guides/distributable.md).
  Scan the actual archive for game content, personal data and development files.
- Exercise base-only, a known-good DLC fixture and a malformed package. Verify
  discovery, preview, play, Results, persisted scores and restart. Check the
  existing opt-in loader separately. Verify cancel/retry cannot damage the
  original profile. Test upgrade and rollback on copies with a known save hash.
- Smoke-test Vulkan and the alternate edition, plus shared-code regressions on
  reachable targets. Record unverified configurations. Verify safe fallback
  after an incompatible setting, a missing cache and a simulated failed write.
  Exercise an interrupted save. Require the previous or new complete save.
- Reproduce a seeded failure from a redacted tester report containing version,
  hardware, settings, route, timings and exception identity. No imported
  content, credentials, personal paths or profile data in the report.
  Provide a known-good rollback package and instructions verified on a copy.

## READY-04 · Decision record

Keep compact evidence under `out/diagnostics/public-test/<revision>/<device>/`.
Commit a dated summary with package hash, test IDs, hardware, edition, settings,
per-run figures, screenshots from authorized runs, failures, exclusions and
links to relevant issues. Delete disposable profiles and raw captures after
extracting evidence. Fill the table for the exact distributed archive.

| Check | Current status | Evidence required |
| --- | --- | --- |
| READY-01 | Pending | Positive and negative fixture reports and baseline |
| Engine boundaries | Pending | Parity matrix, rollback and dependency audit |
| READY-02 and delivery | Pending | Worst-song timing, A/V, input and recovery receipts |
| READY-03 | Pending | Clean-profile install, recovery, package and privacy audit |
| Public test | **Hold** | All required rows pass and no open blocker |

Block on reproducible data loss, crash, hang, broken import, incorrect timing
or scoring, missing content on supported routes, or a failed required metric.
Record other issues with reproduction, impact and workaround. Scope the first
invitation to the qualified configurations. Stop expansion on a blocker,
preserve the report, reproduce on the released hash and verify the fix on the
same route before resuming. A pass authorizes a recommendation to begin testing.
Distribution and sending invitations are separate actions.
