# iOS and iPadOS performance and thermal optimization

> **Cancelled 2027-01-02.** [DEVICE-03](../todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md) replaces the remaining work. Separate cold launch heating from sustained energy and resize work. Earlier status and tasks below are historical.

Status as of 2026-12-26. Initial log review and cache validation are complete.
Implementation and matched device measurements are pending.

Reduce CPU and GPU work at the player's selected FPS limit and graphics
settings so Rock Band Blitz can sustain its cadence with less heat. Scope is
the ARM64 iPhone and iPad importer on Vulkan through MoltenVK. The
[Apple performance plan](../finished/2026-11-26-apple-performance-plan.md)
and [mobile workload plan](../finished/2026-12-15-mobile-workload-plan.md)
hold the earlier implementation and measurements.

## December 26 device evidence

The iPhone 16 Pro sessions began at 09:24 and 09:27 device time. Both used
`rexglue-v0.11.0-ios-arm64-Release@20261226_0845` and a 60 FPS limit.
The source logs were `Documents/Diagnostics/previous.log` and `game.log`
in the app container when retrieved on December 26. The
[cache checker](../../../scripts/acceptance/check_ios_graphics_cache.py)
passed on the two copies in `out/_scratch/ios-finale/` during the review.
Those scratch copies have since been cleared.

| Observation | What to investigate |
| --- | --- |
| The graphics preparation interval fell from 109.3 s cold to 2.6 s warm, with both native cache entries reused. The cold session went from Fair to Serious before gameplay. The warm session was Serious at its first thermal sample. | Preserve cache reuse. Measure the cold launch separately with a matched starting thermal state to quantify its CPU work and heat. |
| The warm session stayed at Serious. Most of the portrait song ran at roughly 58–60 guest FPS while using about 2.2–2.6 CPU cores' worth of process time across threads. | Attribute CPU time to guest work, polling, recording, audio and other workers. Measure distinct displayed frames and GPU execution separately. |
| The song applied 30 target changes, repeatedly alternating between 372×810 and 414×900, with a brief 720×1566 tier. Eleven measured post-resize windows contained a guest interval over 50 ms. Sampled Vulkan render-target backing reached 1,181 MiB. | Attribute each resize's work and count repeated allocation, initialization, transfer and retirement. Check compact attachment eligibility. |
| The longest gameplay interval was 208.23 ms, outside the measured post-resize windows. The same sampled interval saw the cumulative audio underrun count rise from 39 to 82. | Align individual frame gaps with producer scheduling, stream I/O, decoding and compilation. The aggregate logs leave their causal order unresolved. |

The native portrait drawable was 1206×2622. Lower internal tiers still used
that presentation surface. The captures contain guest refreshes and successful
UI presents. Physical display cadence, GPU execution time and energy are open.

## Implementation order

### IOS-PERF-01 · Establish a matched device baseline

- Use the [matched mobile capture workflow](../../engine/diagnostics.md#matched-mobile-gameplay-captures).
  Start on the iPhone 16 Pro. Add a supported iPhone with less memory and a
  physical iPad when available. Record the device, OS, build, graphics mode,
  actual FPS limit, AA, filtering, drawable and internal extents, orientation,
  song order and content revision. Match brightness, charging and Low Power
  Mode. Keep mirroring off and record initial thermal state.
- Repeat a cold/warm launch pair and a warm menu → song → Pause/Resume →
  Results → song select route. Include a dense Ultimate song and a Retail
  control. Repeat matched runs with the phone cooled and after the same warmup.
  Use a 20-minute set for sustained qualification. Repeat candidate/control
  arms with their order rotated across comparable starting conditions.
- Use ordinary logs for soak runs. In separate short passes, align guest
  swaps, native presentation timing where exposed, process and thread CPU,
  ready/blocked time, Metal GPU scopes, underrun deltas, memory and energy.
  Reserve the first 30 seconds of gameplay and a steady mid-song passage for
  comparisons. Join receipts on `host_us` and record instrumentation overhead.
  Report guest and display p95/p99, intervals over 50 ms, thermal transitions
  and minutes per state. Mark unavailable counters explicitly.

### IOS-PERF-02 · Replace verified GPU ring spins with event waits

- Use Time Profiler and scheduling traces during menu idle, Pause and active
  play to identify time spent in the guest ring watchdog. If it is material,
  trial the [existing ring-wait hook](../../../src/hooks/gpu_ring_wait.cpp)
  on iOS. The Quest post-Pause sample went from 99.89% to 1.66% of one CPU
  core. iOS and active-song savings require their own A/B.
  [Quest evidence](../../performance/platform-optimizations.md#android-and-meta-quest)
- Admit the event path for the verified cursor address and preserve the
  watchdog and original poll on unsupported paths. Check progress racing
  with wait admission, missed signals, timeout, suspension and shutdown.
  Compare thread CPU, wake latency, guest and display tails, audio and
  touch/controller response before enabling it by default.

### IOS-PERF-03 · Reduce adaptive resize and attachment work

- Count attachment allocations and reuse by dimensions, format and samples.
  Record compact color/depth coverage, ownership transfers, initialization,
  and bytes held by old, replacement and retiring resources. Test bounded,
  fence-safe backing reuse for revisited tiers and keep current memory
  admission and recovery active. Check byte usage and fence progress as well
  as frame intervals. [Resize admission record](../finished/2026-12-04-ios-adaptive-resize-admission-plan.md)
- Match color, depth, stencil and aliased resolves. Exercise repeated native
  and subnative portrait/landscape rotation, Pause/Resume, Results and the
  transition from Performance+ back to an adaptive mode. Cover allocation
  deferral and background/foreground with the last complete frame retained.
- Measure tier dwell and promotions under Serious thermal state. If repeated
  promotions remain costly after making resizing cheaper, quantify the
  savings and the extra time a longer promotion cooldown would spend at a
  lower tier. Obtain approval before implementing a cooldown or another
  change that constrains adaptive resolution.

### IOS-PERF-04 · Reduce copies, uploads and render-pass interruptions

- A/B a headroom-admitted exact upload snapshot cache on iOS while holding
  MoltenVK's existing upload batching constant. Start with the Windows and
  Android 32 MiB trial size and measure actual hits, bytes copied, CPU equality
  work, pass exits and memory pressure. Compare independently with the
  default-off control. Windows' measured gains combined snapshots and
  stencil skipping. The Apple captures used shader stencil export.
  [Windows evidence](../finished/2026-12-02-windows-performance-plan.md)
- If traces show material resolve or tile traffic, isolate eligible direct
  RGBA8 loads/write-through, deferred resolves or omission of provably
  unwritten attachment stores. Preserve alias invalidation, ownership,
  barriers and generic fallbacks. Check pixel/depth/stencil equivalence, CPU
  and GPU time, and headroom through rotation and song transitions.
  [Android experiments](2026-12-21-android-quest-performance-plan.md)

### IOS-PERF-05 · Protect audio from startup and song-entry contention

- Correlate refill, decoder and mixer timing with I/O completion, scheduler
  delays and required, live-demand or speculative pipeline work. Keep cold
  boot and warm song restart as separate comparisons. If optional preparation
  overlaps low audio queue depth, qualify the Android policy of deferring
  new speculative requests while letting required and live work run.
  [Android audio-pressure implementation](2026-12-21-android-quest-performance-plan.md#2026-12-22--unsigned-vertex-texture-variant-and-audio-pressure-warmup)
- Compare underrun deltas, producer ready time and cold/warm preparation
  times. Preserve audio buffer sizes, song clock, calibration, seek and
  Pause/Resume behavior. Re-run `IOS-CACHE-01` for startup changes. Reserve
  native iOS PGO for follow-up if guest execution remains material and a
  full-song training route can produce matching profiles.

### IOS-PERF-06 · Reduce the hottest Metal pass at equal output

- Attribute ownership transfers, game draws, guest output resolve and final
  upscale/composite separately. If the eligible 15-tap fragment is hot,
  compare the existing MoltenVK unsigned variant with the generic route at
  the same dimensions and bindings. The isolated M1 batch measured about
  8.31 to 2.85 ms. Measure actual iPhone/iPad draw coverage and GPU savings,
  validate image equivalence, and include first-use compilation cost.
  [Apple shader evidence](../finished/2026-12-15-mobile-workload-plan.md#2026-12-15--same-output-workload-follow-up)
- If presentation dominates, look for redundant setup, copies and
  submissions at the native drawable size. Keep guest refresh, host presents
  and distinct displayed frames separate. Moving to a smaller drawable or
  reducing visual effects requires a measured tradeoff and approval.

## Qualification and delivery

- Compare one candidate at a time at matched output and then run the accepted
  changes together with adaptive resolution active. Promote an optimization
  when the intended metric improves beyond control-run variation without
  degrading cadence tails, audio, input, visuals, load times or memory
  headroom. Use repeated matched energy and thermal observations for a heat
  claim. Keep dynamic resolution, the selected FPS limit and user-selected
  fixed modes available. Automatic recovery preserves adaptive mode.
- Reuse existing SDK patches and tests where they own the path. Define the
  target scope before editing, update patch lineage and verify full-stack
  replay. Validate shared changes on available macOS MoltenVK and Android,
  Linux and Windows Vulkan configurations, plus D3D12 when shared code
  changes. Record builds and hardware coverage separately.
- Extend the [E2E inventory](../todo/2026-12-13-end-to-end-testing-plan.md) for any
  uncovered behavior. Reuse `IOS-CACHE-01`, `IOS-ADAPTIVE-01` and
  `IOS-DISPLAY-01` through `IOS-DISPLAY-04` where applicable. Add an opt-in
  sustained case for the full-song route and a clear accounting of device
  coverage. Include touch and controller input, rotation, Pause/Resume,
  Results and interruption recovery. Build before handing off a device test.
  Obtain authorization before driving the live UI and include screenshots
  from authorized runs.
- Reuse the standard iOS build paths and deliver the importer IPA without game
  assets at its established path in `out/ios/packages/`. Retain compact
  comparison receipts and remove disposable captures after extracting the
  evidence. Record which device cases ran and which remain unverified.
