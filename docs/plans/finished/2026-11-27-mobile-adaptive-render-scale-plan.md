# Mobile adaptive render scale implementation plan

Date 2026-11-27. Implementation started 2026-11-28. Target iOS arm64 with Vulkan/MoltenVK.

## 1. Behavior

| Mode | Interface | Gameplay |
| --- | --- | --- |
| Quality | Highest sustainable interface tier | Highest sustainable gameplay tier with margin for a steady 60 FPS |
| Performance | Same automatic interface policy | More frame-time headroom for dense sections, power-ups and warm sessions |
| Manual | Current Interface wheel | Current Gameplay wheel |

Quality and Performance share the same measurements and interface policy.
Performance can exceed 720p when there is sufficient headroom. Both modes use the
existing source-height tiers and aspect rules, including compact portrait targets.
Gameplay tier changes take effect on the next song entry. Keep the selected tier
for that playthrough, including pause and resume. Interface changes take effect
on entry to a stable menu route and hold through navigation within it. Defer
changes during loading, transitions, dialogs and calibration.

Use Performance for new mobile settings after device acceptance. Migrate existing
wheel settings to Manual and keep both saved tier selections when switching modes.
If automatic scaling cannot be supported on a device, use its conservative
recommended profile and keep Manual available.

## 2. Measure the useful range on iPhone

- [ ] Compare the same full songs on an older target phone and a newer phone.
  Include 720 source-height at backend 1×, the same effective size at 2× and
  higher tiers at 2×. Record source and visible internal dimensions separately
  for landscape and compact portrait. Include representative menus and transitions.
- [ ] Measure distinct delivered game frames, frame intervals and p95/p99,
  missed 60 FPS deadlines, CPU and GPU timing, the worst transition frame,
  app footprint, memory headroom, thermal state and peak memory during
  replacement. Compare cold and warm sessions using the full-song and
  sustained-run protocol in the [Apple performance plan](../todo/2026-11-26-apple-performance-plan.md#1-requirements-and-acceptance).
- [ ] Use per-frame records that correlate guest frames, GPU work and presenter
  submissions. Validate delivered-frame counts against a device trace.
  Instrument the existing [guest FPS probe](../../../src/diag/framerate_probe.cpp)
  and backend submission points. Read timestamp queries asynchronously where
  supported and validate the measured cost on MoltenVK. Record loading,
  compilation, queue waits and CPU work so that slow frames can be attributed.
  Use fixed conservative recommendations where the measurements are insufficient
  to support automatic upgrades.
- [ ] Establish a conservative ceiling for each validated device class from
  the measured startup, menu-to-song and replacement peaks. Continue with
  adaptive scaling where a higher tier holds the cadence target or a lower tier
  measurably recovers missed frames. Keep the conservative fixed recommendation
  where the higher backend multiplier costs more than the usable tiers deliver.

## 3. Plan capacity and apply tiers

- [ ] Reuse [resolution profile planning](../../../src/settings/resolution_profiles.h)
  for tier offers, orientation and guest extents. Plan against a validated
  startup ceiling and pick the smallest multiplier that supports both contexts'
  ceilings. Keep the startup ceiling, saved mode, saved Manual values and
  current automatic tiers as distinct state. Start conservatively or seed
  from a compatible tier validated in a previous session.
- [ ] Use the existing [startup admission](../../../src/settings/boot.cpp) and
  [pre-frame target replacement](../../../src/hooks/render_settings.cpp) paths.
  The guest frame limit is 1920×720 per multiplier unit. At 16:9, 1080p
  therefore requires a 2× startup capacity even if the active frame starts at
  720p. Admit tiers by actual planned dimensions. Use the existing reopen
  flow when a user-selected mode requires a higher startup capacity. Background
  adaptation stays within the running process capacity.
- [ ] Publish an automatic tier as a runtime choice. Commit it only after the
  replacement is acknowledged. Keep the prior frame on a recoverable refusal,
  suppress further probes of the rejected tier, and preserve existing relaunch
  recovery for backend failures. Attribute automatic refusals to the attempted
  tier and capacity so they cannot blacklist an unrelated saved Manual value.
  Budget for old and new resources coexisting and for deferred GPU retirement.
  Under memory pressure, block upgrades and skip any replacement that cannot
  safely fit its transient peak.

[Interface memory delivery](../finished/2026-11-26-interface-render-memory.md) · [Compact portrait gameplay](../finished/2026-11-26-portrait-gameplay-rendering.md)

## 4. Implement the automatic policy

- [ ] Combine [active gameplay state](../../../src/input/native_menu.h) with
  [song-load lifecycle signals](../../../src/loading/load_trace.cpp) and
  verified results and selection transitions. Confirm native routes for
  completion, quit, restart and replay before committing to a boundary. Track
  observations against a playthrough and the actually applied tier. Pause
  suspends sampling and preserves the playthrough. Quit, failed load and
  incomplete attempts supply no upgrade evidence. Ignore late timing results
  from an older attempt or tier.
- [ ] Summarize representative active gameplay. Tune separate increase and
  decrease thresholds from device captures. Raise one tier after repeated
  eligible songs with sustained headroom. Lower the tier for the next song
  after sustained GPU pressure or a thermal ceiling change. Use a cooldown
  after a failed upgrade and cap how often trials occur. Treat an isolated
  CPU or compilation stall as insufficient evidence to lower resolution.
  Performance uses stricter upgrade criteria and a larger margin to the
  16.7 ms frame budget. Quality can spend more of that budget when sustained
  delivery remains stable.
- [ ] Use a common interface controller for both modes. Learn from stable
  native menu windows at each applied tier. Choose the highest tier that
  preserves responsive menus, has memory and thermal headroom, and leaves
  the measured gameplay capacity viable. Use the same safety rules in both
  modes. Block upgrades on memory pressure or elevated thermals and allow
  a lower tier at the next eligible boundary. Reset timing windows after
  foreground return, orientation or graphics changes.
- [ ] Persist confirmed interface and gameplay tiers only after sufficient
  observations. Scope the records to device, renderer and build compatibility,
  orientation and relevant graphics settings such as AA. Revalidate after
  incompatible changes and ignore stale or failed records. Keep settings and
  journal writes off the frame-sampling path. Log each proposed tier, the
  applied dimensions, the trigger and any rejection.

## 5. Integrate the native settings page

- [ ] Add a mode selector to the existing mobile Render Scale page. Show
  Interface and Gameplay wheels in Manual. In automatic modes, use native
  labels to show the effective tiers and an apply or reopen status where
  needed. Keep menu and pause routes consistent and preserve touch, controller,
  Confirm and Back behavior. Keep at most six entries, names at most 28
  characters including values, and captions within 96 ASCII characters.
  Check the caption strip with all three Settings Labels sizes and the actual font.
- [ ] Cover persisted-mode migration, switching each direction, hardware
  fallback, reopen-required status, recovery and restoration of saved wheel
  selections. Exercise both mixed portrait/landscape orientations through the
  native settings routes.

[Settings schema](../../../src/settings/schema.cpp) · [Settings caption layout](../../../src/ui/help_layout.h)

## 6. Validate and decide rollout

- [ ] Add focused policy coverage for stable headroom, GPU versus CPU pressure,
  sparse or stale samples, thermal and memory changes, cooldown, bounds, and
  safe recovery from guest or backend allocation refusal. Test song completion,
  pause/resume, quit, restart, replay and missing results. Verify automatic
  mode changes do not mutate saved Manual tiers.
- [ ] Build iOS arm64 bundled and importer Release packages through the
  established presets and packaging paths. Validate the affected settings,
  resize and portrait fixtures on the available host builds. Shared title
  code must preserve desktop behavior on Windows, Linux and macOS across the
  applicable D3D12, Vulkan and MoltenVK paths. If instrumentation needs an SDK
  patch, identify the owning patch and backend scope before editing, update
  the lineage and verify full-stack replay. Record outstanding configurations.
- [ ] On signed iPhones, compare Manual, Quality and Performance over matching
  full songs and warm sessions. Include light and dense charts, power-ups,
  native menu transitions, both orientations, replays and background/resume.
  Verify actual frame sizes, video cadence, resize peak and hitch cost, audio
  timing, judgement, calibration, touch alignment and the return to menus.
- [ ] Enable the default only after the supported devices show repeatable
  quality or frame-pacing gains and bounded memory across transitions.
  Keep mid-song resizing deferred until a separate device trial validates
  the worst resize frame, resource lifetime and input timing.

## 7. Implementation and device evidence

2026-11-28. The latest physical iPhone 16 Pro capture is
`out/ios/diagnostics/mobile-adaptive-iphone16pro.log`. Both saved orientations
were portrait. The saved Interface tier was 1988p (0.758), Gameplay 1565p
(0.597), with a 3× backend multiplier.

| Context | Requested source | Guest frame | Visible internal frame |
| --- | --- | --- | --- |
| Interface, compact | 4322×1988 | 305×663 | 915×1989 |
| Gameplay, compact | 3403×1565 | 240×522 | 720×1566 |
| Results transition, full-width | 4322×1988 | 1441×663 | 4323×1989 |

Before pause, probe snapshots 77–96 contain 4,349 guest swap intervals in
190.220 seconds (22.86 Hz) and 4,349 GPU-thread swap intervals in 190.129 seconds
(22.87 Hz). There are 34 guest intervals of at least 50 ms and none of at least
100 ms in that window. These are swap observations. GPU execution time and
display-delivered cadence are unverified. The pause contributed a 4.267-second
GPU-thread gap outside the comparison window. The results transition reported
a 1.458-second GPU-thread gap and two 173888 KiB resolve allocation refusals
with 463 MiB in flight against a 512 MiB budget. Recovery then selected 720p.

Use the observed pair as the upper Quality comparison. For this display in
portrait, the highest offered tier under a 2× source-height limit is 1354p
(0.516, 2944×1354 source). The compact guest frame is 311×677, or 622×1354
internal at 2×. Compare that tier and the intermediate 931p/1143p tiers to
720p at 1× and 720p at 2×, retaining the same chart, orientation, AA and warm
up conditions. The 3× run establishes neither a Quality default nor a safe
ceiling for the full-width return from gameplay.

### Capacity, settings and recovery

2026-11-28. Render Scale offers Manual and Performance in the native menu and
pause routes, with Quality when the device assessment yields a higher
Gameplay tier. The startup probe reads app headroom, thermal state,
physical memory, Metal's current allocation and working-set recommendation,
and the maximum Metal buffer length. Three timed GPU copy submissions after warmup
estimate transfer throughput. The completion wait is bounded at 250 ms.
Performance leaves more bandwidth headroom than Quality. Missing data or
serious thermal pressure selects the 720p fallback. The shared 720p Interface
floor limits the full-width Results return in both modes.

Manual changes query the proposed pair at selection time. The calculation
uses actual guest extents and capacity, AA, live app and GPU headroom,
the current frame, and overlap with deferred resources. Estimated scaled
resolve backing is compared to the iOS backend's heap-derived limit and
512 MiB cap. Transfer estimates and thermal state only inform preset
selection. An elevated allocation estimate opens the native confirmation
before staging. Cancel retains the wheel and Continue saves the choice.
The same check applies when restoring both Manual wheels.

The mode and both saved wheel values are independent. Existing saved wheels
migrate to explicit Manual, and Manual remains the first-run default. Mode
changes apply on reopen. Startup chooses capacity from the profiles that will
render. The startup and allocation journals use the selected automatic mode
and its attempted profiles as the recovery key.
Frame receipts include source and actual guest extents with the running
multiplier. The recovery key stays tied to the running mode through edits
that await reopen.

### Observation and remaining rollout work

2026-11-28. The policy fixture covers tier bounds, headroom, CPU versus GPU
pressure, stale measurements, thermal and memory gates, acknowledgement,
refusal, cooldown and song-attempt transitions. Its timing margins are
provisional. The opt-in `blitz.diagnostics.probe_frame_timing` diagnostic
records guest draws and swaps with timestamps, attempt IDs and native route
classification. On iOS, the guest publishes win/loss before submitting
results, which uses a shared native route for both outcomes. Loading setup
starts a fresh generation. Pause suspends attribution and backgrounding
invalidates the interrupted run. The 4 MiB rolling capture writes to
`Diagnostics/guest-frame-timing.csv` on background and title stop.

The startup benchmark measures actual GPU copy time. It approximates
transfer headroom for tier selection. Correlated game GPU execution,
delivered cadence and transient allocation peaks still need device
verification. In-session tier changes and compatible last-good persistence
remain open.
The next signed-device pass compares the tiers above on an older iPhone
and the iPhone 16 Pro, measures peak memory during full-width returns, and
validates GPU/presenter correlation before enabling runtime trials. The presets
apply fixed tiers at boot until those observations qualify live changes.

### Validation

2026-11-28. macOS ARM64 Release and both iOS ARM64 Release targets built.
Twenty-one affected macOS CTest suites passed, including 146 policy and
song-lifecycle checks. The Render Scale scene fixture passed 105 checks
against extracted records. The native gameplay/HUD fixture passed 173 checks.
Headless measurement with the production Apple font kept Normal, Big and
Biggest captions inside the reserved strip across five phone and landscape
viewports. All 19 iOS packaging fixtures passed with Xcode selected.

Both current unsigned IPAs were produced in `out/ios/packages/`. The Windows
Release preset had no local build directory, and Linux was unavailable.
No local iOS signing identity was present. Live checking of the warning,
mixed orientations, Results return, touch and controller navigation, apply
status and mode persistence remains a signed-device gate.

The earlier 1354p portrait and 1206p landscape trial used 2× capacity on
iPhone 16 Pro. The startup device assessment supersedes that fixed profile.

The device assessment passed 201 policy and lifecycle checks under Clang
UBSan. The macOS Release build, 21 focused CTest suites, both iOS Release
builds and 19 packaging tests passed. Both unsigned IPAs were rebuilt and
their archive contents verified. On-device profiling latency, chosen tiers,
and safe versus high-risk Manual confirmations remain unverified.
