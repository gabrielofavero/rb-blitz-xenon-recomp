# Shader Run implementation plan

**2026-11-28 · Windows pilot delivered.** The native runner reproduces Point Doubler and validates
the route from portable discovery through startup preparation and ready Vulkan draw submission.
The pilot adds ten previously uncatalogued FBO recipes to the embedded catalogue.

## Outcome

A developer runs one command against a local game installation. The runner drives an explicit list
of screens and gameplay events, proves which scenarios rendered, and reports newly observed shader
identities and pipeline recipes. Where the guest exposes a usable entry point, the runner selects a
venue, chart segment, or effect directly through the game's own logic. Validated recipes become a
reviewable catalogue candidate. Once promoted and rebuilt, the existing post-A loading gate can
prepare them on the player's device from installed assets.

## Starting evidence

- At the start of the pilot, the catalogue held 210 source locators and 437 D3D12 RTV, 219 D3D12 ROV, 434 Vulkan FBO,
  and 228 Vulkan FSI guest pipeline recipes. A pipeline recipe includes the shader pairing and draw
  state, so a draw can discover a new pipeline using two shader stages already in the catalogue. The
  earlier Vulkan campaign found 12 new recipes from one song and two more `multimesh` pairings on
  its replay. [Current catalogue](../../../config/graphics_preparation.json) ·
  [Shader cache campaign](../../engine/shader-cache.md#still-unproven-after-the-campaign)
- Adding nine D3D12 recipes eliminated nine in-song guest pipeline creations on the six-loadout
  route. The 124–213 ms song-start gaps persisted. On the older Vulkan build, one of the two new
  pairings incurred a 230 ms compile wait. The current async path removes that explicit wait and
  can omit draws while their pipelines are pending. Measure first-use visual delays and
  shader-related hitches on the current build before estimating the player benefit. Steady-state
  frame rate is a regression check for the pilot.
  [D3D12 replay](../../engine/shader-cache.md#p8-d3d12-ultimate-rtv-cold-r2--2026-10-25--guest-work-zero-one-helper-first-use) ·
  [Vulkan replay and async changes](../../engine/shader-cache.md#p8-vulkan-ultimate-fbo-cold-r3--2026-10-25--fail-and-the-reason-corrects-the-plan)
- The existing coverage recorder scans the effective portable stores and journals unmapped recipes.
  Scan time describes when a recipe was read from disk, and a record can come from an earlier
  session or a write delayed by renderer work. The journal is suitable for collection, while
  scenario attribution needs evidence from the render path. The merge tool validates hashes and
  requires a local source locator for each referenced shader.
  [Coverage recorder](../../../src/graphics/shader_coverage.cpp) ·
  [Candidate tool](../../../scripts/shaders/shader_coverage.py)
- Windows already has controller-driven acceptance routes and can observe guest screen, panel,
  focus, and transition state. The gameplay controller probe can inject lane, track, and power-up
  input, and the shader trace observes when gameplay starts accepting input. A button press proves
  input delivery. An effect still needs its own activation and draw evidence.
  [Store acceptance harness](../../../scripts/acceptance/acceptance_store.ps1) ·
  [Shader trace](../../../src/diag/shader_trace.cpp) ·
  [Gameplay probe](../../../src/diag/gameplay_probe.cpp)
- The build embeds the catalogue, and the post-A gate resolves shaders from local content and waits
  for backend readiness. Native driver cache objects stay local. Backend presenter, transfer, and
  resolve helpers have their own creation paths and inventory.
  [Catalogue embedding](../../../CMakeLists.txt) ·
  [Startup and packaging](../../engine/shader-cache.md#part-9--packaging-and-release-close-out-p9) ·
  [Helper inventory](../../../config/pipeline_helper_inventory.json)

## Scope decisions

| Decision | Scope |
| --- | --- |
| D1 | Start with a Windows development build on D3D12 RTV, one known local Ultimate fixture for power-up selection, and an ordinary retail control. Use Vulkan FBO as the first additional path for measuring a dynamic scene. Let the pilot evidence determine whether to expand to D3D12 ROV, Vulkan FSI, Linux Vulkan, and macOS/iOS MoltenVK. Record each unsupported or untested row and the reason. |
| D2 | Keep the runner behind a development-only launch path with a disposable save, profile, settings, cache, and journal per run under `out/shader-run/`. Borrow the isolation setup from [`shader_cache_trace.py`](../../../scripts/shaders/shader_cache_trace.py). Read installed content in place, pin fixture IDs and fingerprints, and use an existing local fixture service for network-dependent UI such as the store. Normal play continues using the existing passive discovery path. |
| D3 | Use native menu navigation for ordinary routes. Force rare states through the smallest verified guest entry point on the thread that owns the state, after the relevant objects and assets are ready. Limit controls to a named set of actions with expected game states and per-song lifetimes. Use guest-drawn widgets and scenes. |
| D4 | Treat scene coverage, recipe discovery, and successful preload as separate checks. A screen checkpoint needs the expected guest state and rendered frames. A forced effect needs activation and evidence its native draw reached the renderer. A catalogue recipe needs compatible local source resolution and successful preloading on the target path. |
| D5 | Deliver the short runner and one deterministic gameplay case first. Expand where bounded runs repeatedly find misses that cause a visible delay or shader-related hitch and the fixes fit the target startup and memory budgets. Keep lower-impact discoveries as evidence for future promotion. Defer any grouped preload policy until measurements show a need for it. |

## Implementation sequence

### 1. Automate one short native route

Add a developer CLI around the existing isolated launch and collect workflow. Define a small
scenario format with prerequisites, native actions, expected guest state, a render checkpoint,
timeout, and recovery point. Start with the Windows acceptance input adapter and named screen
observations. Wait for conditions such as stable screen and post-transition frames, using timeouts
to bound a failed step. Use a structured run event stream for checkpoint evidence and the existing
guest-output capture for selected frames or failures. Record the actual active backend/path,
effective settings, title/content and build fingerprints, fixture identity, and scenario seed if
used.

The first route is title → post-A loading → main menu → Help & Options → song list → song loading →
active gameplay → pause → resume → results. If the fixture cannot produce a result reliably,
implement a short repeatable song fixture or a chart-driven input replay before expanding the route.
Retain the normal exit so the existing store flush can finish. On timeout, preserve the log and last
frame, reset to the last verified state or restart the scenario group, and mark incomplete coverage.
Resume runs from completed groups using pinned inputs and catalogue identity.

**Exit criterion.** The route reaches the same verified checkpoints on two clean runs, with an
absent or wrong checkpoint reported as a failure. The same command can be rerun without touching the
normal profile or cache.

### 2. Prove the capture-to-startup loop

Keep the existing portable recipe journal and report tool as the source of candidate records. Add
per-run journal routing and compare the final isolated store snapshot against the initial snapshot
and the embedded catalogue. Preserve flushed evidence on a normal exit and flag crash recovery,
missing flushes, and dropped telemetry as partial. Baseline known preloads retain their own phase.
Report by scenario group until finer attribution is supported.

Reuse existing compile diagnostics where they carry the needed identity. Where they cannot identify
a cache hit or attribute async work, add opt-in capture at the draw or pipeline request boundary.
Stamp an immutable scenario generation plus frame/submission and portable recipe identity before
async work is queued, then correlate request, eventual result, and render evidence. Cache hits and
preloaded draws count toward verified use. If a transient effect is omitted while its pipeline is
pending, replay the trigger and verify a draw after the pipeline becomes ready. Avoid waiting on
compilation in a render hot path. Use existing helper traces to report renderer helper gaps under
their own keys.

Build a deterministic candidate with the existing validators and local shader resolver. Deduplicate
by rendering path and recipe identity, preserve current coverage, and list unresolved sources and
incompatible records. Replay against a fresh application cache with the baseline and candidate as
two separate launches. Use a publishable discovery if the pilot finds one. A small deliberately
withheld control recipe can prove the loop even when the pilot route is fully covered. A candidate
only qualifies when its known-added recipes finish in post-A preparation and are then used
successfully by the same route. Track residual first-use guest work and helper creation separately.
Any SDK instrumentation should follow the owning trace/storage patch lineage for the active SDK and
be checked on the affected backends before promotion.

**Exit criterion.** A known missing recipe produces a reproducible candidate. On a clean candidate
launch that recipe is prepared before first use, renders correctly, and is absent from first-use
misses on the replayed route. Invalid, unresolved, failed, and unattributed records remain visible
in the report.

### 3. Force one native gameplay case

Use one power-up or venue variation for the pilot. Start with a power-up because the Ultimate
fixture already exposes native selection and readiness. Schedule a chart-driven replay against the
guest song clock, wait for native readiness, then issue a press and release. Clear held input on
pause, unload, or timeout. If natural setup dominates run time, trace a native guest action to set
up the charge or trigger the same effect while in active play, with a matching naturally earned
control. Use the current song attempt and a native effect or object marker alongside the draw
checkpoint. Reset between effects where overlapping state would obscure attribution. Record
availability by variant and keep retail offline restoration independent.
[Song acceptance route](../../../scripts/acceptance/acceptance_song.ps1) ·
[Power-up readiness signal](../../../src/hooks/hud_layout_runtime.cpp) ·
[Retail offline power-up work](../todo/2026-10-26-offline-powerups-restoration-plan.md)

If a venue looks more promising for the pilot or qualifies for the first expansion, trace where
the game chooses the venue and loads props, materials, and event sequences. Try selecting one
valid venue or pinning the narrow random choice that controls its variation before loading. For rare
props or transitions, try the real scene script event after the venue is ready. Compare the resulting
draws and recipes with a normal route where the same effect or prop appears. Require a fixture to
reproduce the actual material, vertex layout, and render state. If the native seam remains
unverified, use selected songs, chart segments, and observed replay seeds, and report the coverage
as sampled.

**Exit criterion.** A repeated short run reproduces one native power-up effect or venue variation
and shows its rendered recipe keys. Promotion requires evidence that the recipe can occur during
normal rendering.

### 4. Decide whether to expand

Run the short pilot against the current catalogue, then replay the same scenarios with the
candidate. Repeat each arm with matched renderer, fixtures, and settings. Use isolated cold
application caches, then check warm relaunches. Record driver cache conditions independently and
measure the difference between baseline and candidate for each of these outcomes.

| Measure | What it tells us |
| --- | --- |
| First-use guest pipeline misses removed, by checkpoint | How much gameplay compilation the candidate moves to startup |
| Frames from effect trigger to first successful draw, and frame gaps attributable to pipeline work | Whether the removal changes what the player sees or feels |
| Post-A preparation time, time to menu, and peak memory | What players pay for the additions when launching |
| Player-visible misses found per minute of discovery | Whether another group of scenarios or a new deterministic control is worth building |

Use an actual miss on the current build to demonstrate player benefit. A deliberately withheld
recipe can still verify capture and preload mechanics. Run one bounded follow-up on a previously
productive scenario such as a dynamic Vulkan venue to measure the next batch's yield. Set startup
and memory budgets from the measured baseline before deciding on the rollout. Expand the scenario
groups and developer controls when the short campaign continues to find reproducible misses whose
removal improves first-use rendering within those budgets. If it mostly finds rare variants with
little observable effect, retain the targeted runner for diagnostics and release checks. Record the
decision and measured trade-off in the pilot report.

| Scenario group | First expansion | Broader coverage |
| --- | --- | --- |
| UI and loading | Boot/title, offline prompts when enabled, Help & Options, song list and search, loading, pause, results and retry | Store browse/search/details with fixtures, messages, achievements, calibration, tutorials, dialogs, empty/error states and screen transitions |
| Gameplay | Fixed song IDs and difficulties, lane changes, streak/Blitz, one power-up, pause/resume and normal finish | Supported active and passive power-ups, combinations that change draw state, sustain and special notes, scoring tiers and HUD variants, verified venue/prop events, fail/quit/restart |
| Content | Small stock library and one representative local DLC fixture | Songs chosen for different observed venue/material use, representative supported custom DLC, and retail/Ultimate/trial routes where available |
| Renderer | Default D3D12 RTV, then Vulkan FBO, using matched fixtures and settings | Alternate renderer modes and representative AA, render scale, aspect or portrait, and presentation/resolve variants when they change captured keys or helper use. Validate supported device paths independently. |

Provide targeted, quick, and full scenario selections. Use a provisional 15-minute ceiling for a
quick run on one renderer path, then tune against measured fixture startup cost. Batch compatible
routes in one process, and use direct selections or short chart segments when they preserve native
draws. Start a fresh process only for relevant configuration, cache, or recovery boundaries. Run
required checkpoints before optional exploration. Rank optional scenarios by the observed yield of
player-visible misses, run a fixed seed list, and stop optional exploration at diminishing yield or
the time limit. A skipped scenario stays explicitly unverified. If the broader campaign earns its
place, keep it opt-in for graphics changes and release preparation. Reuse its fixtures in the
installed release matrix.
[Engine compatibility plan](../todo/2026-10-31-engine-compatibility-closeout-plan.md#prompt-e3a--installed-shader-preparation-matrix)

### 5. Promote validated recipes through the existing loading gate

Write a per-run evidence bundle under `out/shader-run/` with machine-readable and readable
summaries, scenario verdicts, first-seen and used keys, unresolved sources, helper gaps, and
timings. The campaign merges compatible records into a reviewable candidate. Review, then update
`config/graphics_preparation.json` and rebuild. Check embedded catalogue identity and packaging
through the existing audit. Ship only the metadata already accepted by the manifest. Installed game
assets supply the shader instructions, and players' machines produce and retain their own driver
caches.

Compare baseline and candidate on matched cold application caches and compatible warm relaunches,
recording driver cache conditions separately. Measure post-A preparation time, time to the menu,
peak memory, catalogue growth, guest pipeline misses by checkpoint, helper first-use events, and
visual continuity. Compare runs on the same path and settings. Agree the platform startup and memory
budgets from those baselines before broad promotion. Retain discoveries that exceed the budget as
evidence for a later candidate. Accept the shipped change when the pilot's promoted misses disappear
on verified routes and any remaining misses are listed with their covered or unverified scenarios.

## Open questions and release boundary

- Can venue selection, prop events, and enough power-up effects be controlled through stable native
  guest entry points across the supported title revisions? The forcing milestone establishes each
  control individually.
- Which optional settings actually change guest recipes or helper keys? Use small matched runs to
  select settings for the broader matrix.
- Which cheap renderer observation can establish effect-specific draws when a frame contains many
  unchanged draws? Pilot one effect with a normal control before generalizing the capture API.
- What is the approved startup and memory cost on low-end desktop and mobile hardware? Record it
  before growing the baseline substantially. Keep unknown hardware or title configurations explicit
  when reporting coverage.

The first release goal is a repeatable developer command and a measured reduction in first-use work
for named routes. Dynamic combinations from arbitrary DLC and untested states continue to be
discovered during ordinary play.

## Implementation record

### 2026-11-28 · Host validation and first boot

- The Windows launcher creates per-run copies of the save and profile, records the embedded
  catalogue and fixture fingerprints, and saves the guest trace, checkpoints, and portable stores
  under `out/shader-run/runs/`. The route checks current native UI state and captures rendered
  checkpoints. The retail smoke run reached and rendered the title. Its original foreground input
  adapter failed the Windows focus check and the process shut down cleanly. The route now uses the
  existing process-scoped diagnostic pad for native input.
- The offline candidate tool passed five focused checks. Against the installed game and Ultimate
  files it recovered withheld D3D12 RTV recipe `002c49b0cb934a97` and its linked vertex and pixel
  locators in `out/shader-run/tool-validation/`. This control establishes source resolution and
  candidate generation. Runtime preload and first-use behavior still need the matched replay.
- The fourteen focused shader, graphics preparation, pipeline preload, and gameplay remap CTest
  cases passed against the initial Windows build. The shader run power-up action passed Windows
  compile-command syntax checking. Its readiness, activation and frame capture need live testing.

### 2026-11-28 · Native route and dependency recovery

- The diagnostic pad completed all 12 checkpoints on Vulkan FBO, from title through the named
  One Week results, including Help & Options, loadout, pause and resume. The shutdown was clean
  and the four collected stores added zero recipes. The existing build lacked the dedicated
  Shader Run journal and stimulus, so the evidence under `out/shader-run/runs/vulkan-route-smoke/`
  qualifies as route validation with the older binary. The gate completed 434 pipelines in
  29,303 ms with a simultaneous code-generation workload.
- The first full Windows build exposed a stale local SDK, where the upload buffer pool lacked
  the two-argument constructor required by the existing memory-retention tests. Restored the
  registered patch stack through 0102 in the working dependency and preserved local SDK edits.
  The 36 affected files match the registered replay. Recovery evidence is under
  `out/shader-run/sdk-recovery/`. The current keyboard theme patch also advanced three files
  that matched the previous registered revision byte-for-byte.
- Two disposable attempts to seed Ultimate's `forceplot` setting, first with a minimal file and
  then with a copy of a complete saved provider file, hit the same startup access violation in the
  older build. Evidence is under `out/shader-run/runs/fbo-tokyo-smoke/` and
  `out/shader-run/runs/fbo-tokyo-profile/`. The runner uses named songs and bounded gameplay
  samples for venue coverage. Direct venue control through the native provider remains unproven.
- D3D12 ROV reached the post-A gate with the expected portable stores and an ROV native cache.
  It exceeded the 180-second main-menu checkpoint during a concurrent rebuild and exited
  cleanly. This attempt supplies no gameplay coverage or startup benchmark for ROV.
  Evidence is under `out/shader-run/runs/rov-route-smoke/`.
- The previous development discovery journal contains ten uncatalogued Vulkan FBO recipes with
  corresponding successful demand compiles in the 2026-11-18 and 2026-11-19 traces. The candidate
  preserves the 210 installed source locators. One other RTV discovery lacked a matching demand
  trace in the scanned logs. The candidate and origin report are
  `out/shader-run/passive-traced-candidate.json` and `out/shader-run/passive-origin.json`.
  The staged FBO changes require a clean startup replay before promotion is complete.

### 2026-11-28 · Portable startup proof and generated code recovery

- The 45-second Death on Two Legs FBO sample reached all 12 checkpoints and shut down cleanly on
  the older build. Its final stores added zero recipes against the original catalogue.
  Evidence is under `out/shader-run/runs/fbo-death-on-two-legs/`.
- The full Windows release build passed and the installer catalogue audit verified the embedded
  444-recipe FBO catalogue. Its initial runtime controls crashed before the title on both
  D3D12 RTV retail and Vulkan FBO Ultimate. The crash artifacts map the fault to guest cleanup
  function `0x821971E8`. The generated caller did not pass its live frame pointer in `r12`, so
  the generated callee read `0xFFFFFF20`. A normal incremental build had kept output from the
  generator predating registered patch 0100. Forced regeneration with the current SDK emitted
  `ctx.r12 = r12` in the caller and the corresponding context read in the callee. No new SDK
  patches or guest function annotations were required for this recovery.
- With only the ten candidate portable records seeded under a disposable cache, the older
  Vulkan build merged 444 recipes, prepared all 444 and logged a successful post-A creation for
  each of the ten keys. Evidence is under `out/shader-run/runs/legacy-portable-replay/`. This
  verifies the records on the Windows Vulkan renderer. The embedded-catalogue replay uses the
  regenerated build and an empty application cache.
- All 17 focused host tests passed for candidate validation, shader source resolution and
  coverage, trace parsing, pipeline preload, graphics preparation, Vulkan resolve policy, GPU
  memory retention and gameplay mapping.

### 2026-11-28 · Embedded catalogue replay and matched Vulkan sample

- The regenerated Windows release passed the clean FBO run and all 12 rendered or state
  checkpoints, then exited normally. The empty application cache prepared 444 of 444 recipes,
  including successful post-A events for all ten added keys. This promotes the 10 FBO records
  in `config/graphics_preparation.json`. The installed source locator count remains 210.
  Evidence is under `out/shader-run/runs/fbo-clean-replay/`.
- The original and expanded catalogues ran the same eight-second One Week sample with
  matching renderer, runtime modules, fixtures, settings, and empty application caches. The
  original prepared 434 in 28,574 ms and reached the menu in 29,440 ms. The expanded catalogue
  prepared 444 in 21,763 ms and reached the menu in 23,318 ms. Sampled peak process-tree working
  sets were 1,558,159,360 and 1,534,902,272 bytes. Both delivered the sample without a recorded
  gameplay compile wait. Driver cache conditions were uncontrolled and this was one observation
  per arm, so the timing difference supplies no estimate of a speedup from the catalogue.
  Neither route reproduced a player-visible miss attributable to these additions. Keep the
  runner targeted pending sustained discovery of high-impact misses. Comparison evidence is
  under `out/shader-run/fbo-matched-comparison.json`.
- The original D3D12 power-up sequence verified the Point Doubler loadout and active gameplay,
  but both trials left the native deployability signal false. The developer stimulus now calls
  the native Overdrive setter at the verified readiness caller. The regular native controller
  action deploys it after the game reports readiness.

### 2026-11-28 · Deterministic power-up

- Two isolated D3D12 runs of One Week recorded the native `overdrive` charge, readiness, dispatch,
  and activation in order. The `powerup_activated.png` capture shows the native 2× badge on the
  active lane and doubled multiplier targets. The first attempt verified the effect but stopped
  at a pause OCR mismatch. The pause checkpoint now uses the exact native panel and visible
  frame. The second run verified all 15 checkpoints, including the effect, pause, resume, and
  the named One Week results. It shut down cleanly and added no portable recipes. The trace
  recorded one active-song graphics helper creation of 6,936 µs and no guest pipeline creation.
  Evidence is under `out/shader-run/runs/rtv-native-powerup/` and
  `out/shader-run/runs/rtv-native-complete/`.
- An isolated D3D12 RTV warm relaunch copied the previous shader cache and reused the extraction
  and all four portable stores. It prepared 437 recipes in 5,030 ms, reached the menu 5,475 ms
  after A, reproduced Point Doubler, and completed the bounded gameplay sample after pause and
  resume. Evidence is under `out/shader-run/runs/rtv-native-warm/`.

### 2026-11-28 · Withheld control and ready draw trace

- A disposable catalogue withheld 15 known FBO recipes while retaining their local source
  locators. The same eight-second One Week window prepared 429 recipes and rediscovered three
  withheld keys in active gameplay: `039ee2c7ec4498dc`, `1f033712fc334e64`, and `fe499eab19b71140`.
  The asynchronous demand creation spans were 117,066 µs, 121,243 µs, and 131,769 µs. The journal
  and flushed portable store resolved all three through the candidate tool. On the prepared
  run these keys compiled at post-A with no further creation on the matched route. The control
  keys were already in the shipping catalogue. Evidence is in
  `out/shader-run/runs/fbo-withheld-control/`, `out/shader-run/withheld-live-report.json`, and
  `out/shader-run/fbo-withheld-comparison.json`.
- SDK patch 0103 supplies opt-in Vulkan ready-draw observations with the same portable hashes as
  the catalogue. The runner can watch up to 128 hashes. The observation records the first real
  draw per hash and trace phase only after its queue submission succeeds. It carries frame,
  submission, and draw-time identity. The trace excludes pending and retained fallback
  pipelines. Full-stack replay passed for all 75 active SDK patches and the nested MoltenVK
  patch. The SDK change is shared by Vulkan hosts. Live watch validation targets Windows AMD64
  FBO. D3D12 keeps the existing creation and helper trace.
- The in-place SDK verifier stopped at existing local changes to `src/gpu/xenos/CMakeLists.txt`.
  A separate replay from the pinned base verified the full stack, and each of the four 0103
  files matches that replay. The parallel build hit a runtime DLL copy race while linking
  independent targets. The retry passed with `CMAKE_BUILD_PARALLEL_LEVEL=1` for this build.
- The watched cold replay with the production catalogue recorded all three control recipe keys
  during active gameplay, in submissions 19811 and 19821. Each was ready for its submitted draw.
  A second cold run with the withheld catalogue recreated each key in active gameplay. The
  matched comparison verified that all three keys moved to post-A preparation and reached a
  submitted ready draw with no repeat demand compile. Both runs reached all 12 checkpoints and
  shut down cleanly. Evidence is in `out/shader-run/fbo-ready-comparison.json` and the
  `fbo-ready-replay` and `fbo-ready-withheld` run directories.
- The restored Windows release passed all 17 focused CTest cases. The installer audit matched
  the embedded catalogue to its sidecar and reported 210 source locators with 437 RTV, 219 ROV,
  444 FBO, and 228 FSI recipes.

### 2026-11-28 · Pilot closeout

- The default fresh-profile D3D12 RTV retail control reached all 11 checkpoints, including pause,
  resume, and the named One Week results, then flushed its stores and shut down cleanly.
  Evidence is under `out/shader-run/runs/rtv-retail-control/`.
- The ten new production recipes were collected from prior development captures and prepared on
  the current build. The bounded production replay found no additional recipes. The matched
  held-out control verifies the tooling independently of those ten recipes. The measured routes
  leave the size of any player-visible improvement unquantified.
- The delivered routes and targeted controls remain useful for checking graphics changes and
  investigating reported misses. Broader scenarios depend on evidence of repeatable visible
  misses. Direct venue selection, naturally earned Point Doubler as a matched control,
  effect-specific pipeline attribution on D3D12, and live runs on the remaining platforms and
  renderer paths remain unverified.
