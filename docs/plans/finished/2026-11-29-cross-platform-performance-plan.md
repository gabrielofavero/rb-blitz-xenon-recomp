# Core game performance implementation plan

The [Windows x64 delivery](2026-12-02-windows-performance-plan.md)
is complete. It enables the 32 MiB snapshot budget and eligible stencil
skipping automatically for desktop D3D12 and Vulkan. This plan retains the
shared implementation history and remaining platform work.

Status on 2026-12-02. M1 meets the local baseline gate. M2 has native
resolve and attachment prototypes and attributed Windows gameplay captures.
M3 has local CPU and submission candidates and matched Windows evidence.
M4 has full-song tooling and Xbox provider compile evidence.
R5 has repeated Windows Vulkan gains at 720p, a 60 Hz host-display comparison,
and a 1080p full-song pair with Point Doubler. The Windows 1080p60 budget
gate selected 32 MiB as the local opt-in reference with stencil skip.
Other device classes and exact displayed guest frame attribution remain open.
R5 also shares exact upload snapshots with D3D12. On the GTX 970, the
32 MiB D3D12 RTV trial cut GPU median time by 35.8–42.2% across two
matched 1080p30 windows and 44.5% in one 1080p60 full-song pair.
R4 captured and replayed production stencil transfers on Windows Vulkan
and D3D12. The replay exposed and corrected the Vulkan per-bit fallback.
One corrected 1080p60 full-song block used the Windows desktop AA defaults
and confirmed 32 MiB as the local reference. It attributed the drop from
505 to 54 ordinary passes per frame to fewer upload-driven exits. Follow-up
Windows pairs with native 2×, Point Doubler and FXAA qualified the 32 MiB
cache and stencil skip on the GTX 970. Other devices and native platforms
remain open.
R7 traced a reproduced D3D12 menu starvation episode to CPU contention from
D3D background workers and the largest gaps in a short gameplay trace to
synchronous diagnostic logging. The original mid-song and Vulkan multi-second
stalls still lack scheduler data.
The initial R4/R5 combined Vulkan 1080p gate predates the fallback correction.
The cache and stencil skip together cut full-song median GPU time
from 25.56 to 12.34 ms, with a 51.6–53.4% reduction across three matched
song-window blocks before the Windows default change.
Source baseline is title
revision `950444a5` and
[the ReXGlue v0.11.0 production stack](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk-v0.11/README.md).

## 1. Goal and priorities

Make Blitz render the same frames with substantially less CPU work, GPU work,
memory traffic and peak render memory. Apply shared improvements to retail
and Ultimate, bundled and imported content, and both Direct3D 12 and Vulkan.
Use the savings to improve frame pacing and make native resolutions and
higher refresh rates affordable on capable hardware.

- **GPU.** Remove the EDRAM dump/resolve/reload chain, shrink and reuse
  attachments, eliminate repeated loads/stores and full-screen copies, and
  keep static geometry and resolved images resident.
- **CPU.** Cut guest scene traversal and draw production, repeated packet
  decoding and draw setup, and CPU-side staging and conversions. Optimize
  executed PPC hot paths and audio or streaming work that competes for frame
  time.
- **Architecture.** Compare incremental SDK improvements against a
  title-native renderer for one expensive scene early. A successful native
  path can eliminate entire layers of translation for additional routes.

The plan starts from checked-in code and generates its own baselines and
replay fixtures. See §4 for the comparison protocol. The title's output,
quality, content and cadence form the control. Lower-cost quality modes are
an additional option after equivalent-output savings are measured.

Blitz guest PPC is compiled ahead of time and still drives the Xenos command
ring. The host command processor consumes PM4 packets and maps vertex fetch,
shader microcode, EDRAM ownership, resolves and guest memory onto a native
API. The presenter consumes the translated output separately. That pipeline
gives this game opportunities to eliminate intermediate work without changing
the scene or requiring faster hardware. [ReXGlue graphics architecture](https://docs.rexglue.com/devices/graphics/)

### Decisions

| ID | Decision |
| --- | --- |
| D1 | Track guest draw/update, command recording, GPU execution, distinct frames displayed, and audio independently. Report output, full internal, visible internal, guest dimensions, scale, and effective sample count. |
| D2 | Establish an equivalent-output control before measuring optional quality trade-offs. Report internal scene pixels and output pixels separately. |
| D3 | Keep audio as the song clock and preserve timing, input, scoring, visibility, and saves across all throughput work. A rate above 60 Hz is a separate delivery gate. |
| D4 | Use real device budgets and measured peaks. Admit a profile only when the old frame, new frame, tentative resources, and resources retained by the GPU fit together. Report process commit/residency, GPU allocation/residency, and reserved VA separately. |
| D5 | Start on D3D12 RTV and Vulkan FBO. Keep ROV/FSI as independently measured paths where supported. Share address, lifetime, and eligibility rules while giving each backend its own resource, barrier, and presentation implementation. |
| D6 | Keep the current path as a parity oracle and rollback for each large candidate. Default only work that passes repeated paired measurements and the corresponding native coverage. Fold changes into the active patch owner where practical. |
| D7 | Treat the initial 20% reductions as a checkpoint. Re-measure after each promoted change and pursue the next limiting stage on each hardware class. Keep a cumulative comparison against the frozen source baseline. |

## 2. Source findings and optimization hypotheses

| Checked-in path | Work visible in the implementation | Candidate |
| --- | --- | --- |
| `d3d12/render_target_cache.cpp:4784` and `vulkan/render_target_cache.cpp:5511` under `rexglue-sdk/src/gpu/xenos/` | Both direct-resolve helpers call `DumpRenderTargets` and the callers still dispatch the resolve copy. A resolved range can then be loaded as a host texture. | R3 fuses the dump and copy, then tests skipping guest-layout materialization for GPU-only consumers. |
| `pipeline/render_target/cache.cpp:649` and backend render-target caches | Physical attachments use a height derived from the guest EDRAM tile span. Vulkan render passes regularly load and store attachments. Width, scale and physical sample count multiply cost. | R4 tracks actual accessed tiles and lifetime, then sizes, reuses and merges passes accordingly. |
| `d3d12/texture_cache.cpp:1091`, `vulkan/texture_cache.cpp:2299` | D3D12 has reserved scaled buffers and physical tile heaps. Existing range-backed Vulkan storage can migrate overlapping ranges and retain old allocations until completion. | R2 measures touched versus committed or retained bytes, then limits backing and copies to the live working set. |
| `shared_memory.cpp:327` and both backend shared-memory upload paths | Guest buffers are requested by ranges. Cache misses can stage and copy data. Conservative invalidation protects guest memory semantics. | R5 measures duplicate requests and copies, keeps immutable geometry resident and improves dirty-range tracking. |
| `command_processor.cpp:326,783,1406` and both backend `IssueDraw` paths | Packet interpretation precedes draw-state derivation, primitive processing and backend recording. PPC manifest optimizations and shader preparation are already enabled. | R6 removes repeated draw setup. R8 profiles the remaining guest CPU cost. R11 bypasses the stack for classified title draws. |
| Backend `IssueSwap` and presenter `DriverPaintAndPresent` | The backends prepare guest output and then paint through the presenter, with separate buffering and synchronization. | R7 tests removing eligible intermediate outputs and unnecessary wakeups or paints. |

These code paths establish where work can occur. Their frequency, cost and
benefit from a refactor require new measurements. Use the [active patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk-v0.11/README.md)
to reuse existing texture conversion, descriptor caching, upload hoisting,
pipeline preparation, range-backed resolves and cache-lifetime work.

Resolution magnifies the opportunity. A 1080p RGBA8 intermediate that is
fully written and then read accounts for approximately 15.8 MiB of logical
traffic per frame before any compression or cache reuse. Doubling both
backend scale axes grows the logical resolve span by 4×. The physical
working set depends on which ranges are used and how the backend backs them.
Use measured bytes, lifetimes and GPU timing to rank an optimization.

### Priorities from the Windows gameplay captures

- **1080p GPU execution.** The GTX 970 controls took 26.59 ms per frame on
  Vulkan FBO and 21.39 ms on D3D12 RTV at the median. Both exceed a 16.67 ms
  frame budget. Attachment work outside resolves accounted for 4.30 and
  5.69 ms per frame respectively in the inclusive scopes. Use R4 to remove
  ownership work and pass breaks first. Rank additional R3 resolve variants
  by residual whole-frame cost.
- **720p Vulkan upload traffic.** The single 64 MiB snapshot comparison moved
  median GPU time from 16.47 to 8.10 ms and p95 from 18.03 to 8.80 ms. Process
  CPU rose from 7.79 to 9.05 ms per draw and peak working set rose 60.34 MiB.
  The issued draw mix differed and both runs were capped at 30 Hz. Make this
  the first R5 experiment to repeat at equal work, then measure delivered
  cadence at 60 Hz. Prior Apple captures also showed page reuse with variable
  system pressure. Qualify the budget by device class. [Vulkan performance study](../../engine/vulkan-performance.md#exact-upload-snapshots)
- **CPU and memory pressure.** At 720p the D3D12 control fit the GPU budget
  at p95. Once GPU time falls, measure guest production, command recording,
  queue starvation and presentation before choosing the next target. Track
  upload and attachment traffic separately from memory capacity. Current byte
  counts establish logical work, and physical bandwidth, residency and paging
  require their own measurements.

## 3. Implementation packages

| ID | Work | Priority and scope | Dependency |
| --- | --- | --- | --- |
| R1 | Matched capture, timelines, and differential replay | First, all hosts | — |
| R2 | Bound scaled resolve backing and resource retention | High if memory or copy pressure dominates, both backends | R1 resource lifetime measurements, coordinate with R3–R4 |
| R3 | Eliminate EDRAM dump/resolve/reload and unnecessary readback | Continue where residual resolve costs warrant it, both backends | R1 resolve trace and replay |
| R4 | Pass and attachment lifetimes, transient memory and pass merging | First 1080p GPU refactor, both backends | R1 lifetime trace, coordinate storage contract with R2–R3 |
| R5 | Persistent vertex/index data, immutable uploads and precise GPU hazards | First Vulkan qualification, then evaluate shared upload changes | R1 upload trace, proceed independently from R4 |
| R6 | Reduce command generation, shader work, and PSO disruption | High if CPU recording, draw overhead, or shader execution dominates | R1 shader and packet trace |
| R7 | Presentation and frame pacing | High if the producer is blocked or scanout duplicates frames | R1 correlated frame timeline |
| R8 | AOT PPC, guest hot loops, audio and loading | High on CPU-limited devices, shared with ARM64 specialization | R1 CPU and audio trace |
| R9 | Optional work-reducing quality tiers | Secondary to equivalent-output savings, both backends | R1 attribution and R2–R8 cost reductions |
| R10 | Separate simulation cost from render and display cadence | When repeated updates or timing dependencies limit scalability | R7 and measured headroom |
| R11 | Title-native shared renderer prototype | Highest potential work removal, experiment alongside R3–R6 | R1 replay and title draw boundary |

### R1. Instrument and reproduce the critical path

- Extend `blitz.diagnostics.probe_frame_timing` and [matched performance collection](../../../scripts/diagnostics/matched_performance.py) with a common frame receipt. Link guest attempt, swap/frontbuffer generation, render extent, command-recording batch, submit ID, GPU timestamp spans, present ID, and display observation where available. Record wall, running and blocked time on guest main/render, GPU CP, audio and I/O/compile workers. Separate CPU PM4 decode/validation, driver encoding, GPU queue start/end and compositor latency. Cross-calibrate clocks, and account for timestamp wrap, disjoint/unavailable samples, duplicate content and callback loss.
- Add bounded counters for packets, guest and executed draws, pipeline identity/misses, index conversion, texture loads/evictions/format expansion, uploads, exact cache hits, descriptors and barriers. Classify every pass break, ownership transfer, resolve and CPU readback dependency. Record attachment extent, format, sample count, touched rectangles, load/store intent, backing class, bytes requested/allocated/live/retiring, peak alignment overhead and fence age. Correlate shader keys with per-pass GPU cost. Aggregate in memory, preserve a bounded crash breadcrumb tail, flush off the frame path. Use asynchronous query readout after fences. Validate overhead with capture on/off and keep deep traces separate from timing runs.
- Start on an available host with both backends. Use ETW/PresentMon or PIX for D3D12 timing, Vulkan timestamp queries and RenderDoc for Vulkan, and system CPU sampling when attributable to the built modules. Add platform-native tools where available, such as Metal System Trace or Perfetto. Mark unavailable counters. [Apple bandwidth profiling](https://developer.apple.com/documentation/xcode/measuring-the-gpus-use-of-memory-bandwidth) · [PIX timing captures](https://devblogs.microsoft.com/pix/timing-captures-new/)
- Add a bounded PM4 recorder and replay at the SDK command-processor boundary. Preserve the required initial register and memory snapshots, packet order, synchronization and upload lifetimes. Feed both backends from the same fixture. Capture the title, song-select scroll, dense gameplay with power-ups and pause-to-Results around the measured costly ranges. Preserve representative retail and Ultimate frames, compare hashes at stable intermediate resources and use pixel diffs for approximate host format paths. A replay removes live sampling noise for GPU work. Use full gameplay runs for end-to-end results, including audio, timing and sustained load.
- Use a fixed low and high internal resolution that the available host can render, with the same aspect, content, AA, cache state, cap and output extent. Compare different guest geometries and multipliers that produce the same final extent where valid. Bin costs by pixels, draws, copied bytes and waits. A flat CPU slope, a pixel-sensitive GPU slope, and an idle GPU behind a fence identify different priorities.
- For late frames, follow the dependency from guest input and update through
  command submission, GPU completion and the first display of that generation.
  Attribute stalls to CPU submission, GPU work, memory paging or presentation
  using queue occupancy, wait reasons and correlated timestamps. Report CPU
  work across threads and elapsed time on the limiting thread separately.
  Report attribution gaps when a platform cannot observe a dependency.

**Exit gate.** Produce reproducible, time-aligned control captures for D3D12 RTV and Vulkan FBO, plus a deterministic replay or synthetic case for the first refactor. Use local development hardware and keep complete baseline telemetry. Additional hardware broadens qualification as it becomes available.

### R2. Bound scaled-resolve backing and resource retention

1. Record logical address span, touched ranges, physically allocated bytes,
   alignment overhead, pending retirements and copy bytes by resource owner.
   Exercise two resolutions, repeated menu/song/Results transitions, and
   changes with several frames in flight. Isolate changes in source
   dimensions from changes in backend capacity or presentation size.
2. Reuse the existing range allocator and admission model as a reference.
   Current Vulkan segmentation can allocate and copy an overlapping union,
   retain former blocks until retirement, and track accesses across the
   segment list (`vulkan/texture_cache.cpp:2299–2459`). Measure binding-scoped
   barriers, stable non-migrating pages, suballocated slabs or smaller range
   classes against union migration. Compare D3D12 reserved tile granularity,
   reclamation and fence-safe placed or committed backing where supported.
   Keep backend-specific resource implementations behind shared lifetime and
   eligibility rules. Include R3 host-image promotion in the comparison
   because it can eliminate the scaled backing entirely for eligible draws.
3. Admit new allocations using live, reusable, retiring and tentative bytes.
   Reclaim after fences and retain old mappings on failure. Apply budget
   pressure to resources by measured working-set value and reuse cache
   storage across compatible frames. Feed a failed admission to the
   existing profile recovery path. Verify that limiting capacity saves
   physical allocation or traffic at equal rendered dimensions.

**Validation.** Replay boundary and overlapping ranges, stale descriptors,
simultaneous readers, cross-page resolve writes and reads, budget refusal,
retries and retirement ordering. Compare peak physical bytes and migration
traffic at equivalent quality. Use process memory, GPU allocation and
reserved virtual address space as distinct metrics.

### R3. Eliminate EDRAM round trips and keep GPU data on the GPU

**Baseline and current path.** The original direct-resolve scaffold found eligible dispatches and still called `DumpRenderTargets`, followed by a copy from the EDRAM buffer. Patch 0106 fuses those two stages for eligible host RGBA8 attachments. The canonical guest-layout bytes can subsequently be loaded into a host texture, including for scanout. Patch 0110 removes the Vulkan reload scratch copy in eligible cases. Patch 0112 trials refreshing an exact cached image inside the resolve while preserving the guest write. CPU readback is an additional conditional path that can downscale, stage and wait for submission completion. Capture readback mode and actual CPU consumers before attributing waits.

1. Classify the current scaffold separately from a fused dispatch. Record bytes and ownership rectangles, source/destination formats, guest/host sample count, alignment, downscale, CPU use and destination reuse. A/B the scaffold overhead and inventory dominant pairs by bandwidth and time, including main color, post effects and the final frontbuffer. Define eligibility using the shared resolve request and EDRAM owner rectangles.
2. Build a fused source attachment → final guest-layout buffer compute shader for the highest-volume exact color case. Apply the existing sample selection, scale and outer-edge half-pixel policy in that dispatch. Emit both Vulkan and D3D12 helper shaders from a common specification and compare the destination bytes against the canonical two-stage path. Add support for more formats, split owners and MSAA only as measured coverage warrants it. Preserve depth/stencil reconstruction, aliasing, endian order, clipping, gamma, rounding, clears and weird pitch or format through the general route until qualified.
3. Build a second variant that keeps compatible resolves in host images and publishes a versioned guest-range alias. Start with one full-color, GPU-only resolve consumed by a later texture fetch or swap. Let consumers use a compatible view or native resolve/blit directly. Track guest interval, generation, source host subresource, format/scale and ownership fence. Materialize canonical tiled bytes before a conflicting write, partial alias, CPU read, memexport consumer or unsupported sample interpretation. Keep multiple readers valid and retire the image only after its last use. This can remove the EDRAM dump, intermediate backing and texture decode/reload from high-volume paths.
4. Replace blanket readback waits only where consumer tracking demonstrates an opportunity. Use asynchronous batches for eligible transfers, remember GPU authority by generation and block at real CPU dependencies. Capture any legacy/full/fast behavior differences, guest-visible results, screenshots and diagnostic capture. Preserve cross-queue ordering and CPU-visible memory semantics.

**Validation.** Differential tests cover endian permutations, MSAA samples, edges, scissored/partial resolves, read-after-write, write-after-read, out-of-order fence completion, overlap, allocation refusal and 0104's UI fill behavior. Compare intermediate bytes and visible alpha, text, stars and power-up effects. For each fast path report eligible byte coverage, GPU time, bandwidth, and residual materializations. Promote based on end-to-end gain.

### R4. Rebuild attachment lifetimes and merge render passes

**Current path.** `pipeline/render_target/cache.cpp:649–667` calculates height against the EDRAM tile address span. Both `d3d12/render_target_cache.cpp:1462` and `vulkan/render_target_cache.cpp:1766` allocate from these dimensions. For a 960-pixel pitch, 1× MSAA, and 2× draw scale, the uncapped calculation can produce a 1920×5472 RGBA8 attachment, about 40.1 MiB before padding versus 7.9 MiB for 1920×1080. This is a computed example. Capture actual allocations by format and owner. Vulkan FBO regularly uses attachment LOAD/STORE and may represent guest 2× MSAA with physical 4× on a device lacking usable 2× support. Both can magnify traffic as the scene grows.

1. Prototype an attachment lifetime tracker populated from ordered draws, owner transfers, resolves and clears. Keep logical tile extent separate from physical extent. Allocate tightly to verified tile rows or subresources and grow in bounded classes when later accesses exceed the current physical extent. Carry forward valid rows and alias generations through growth and retire the old generation after its last use. Use the full-height fallback for unknown reads, overscan, incompatible aliases or ambiguous ownership. Compare with a paged attachment design if growth copies dominate. Admit the peak before growing and distinguish retryable failure from permanent lack of format support.
2. Add a pass planner that computes full overwrites, discarded regions, live depth/stencil, persistent aliases and dependencies. Merge compatible draw batches, hoist safe uploads, turn proven overwrites into native attachment clears, and drop stores for dead aspects. On Vulkan/MoltenVK prototype transient or memoryless attachments and hardware resolve for eligible lifetimes. Validate actual Metal encoder/load/store counts and bandwidth. On D3D12 benchmark native render passes and placed-resource reuse with explicit alias transitions. Check graphics API and driver feature support before choosing an implementation. Retain compressed color/depth paths where useful. Test untouched pixels outside a partial clear and later alias reads. [Khronos tile rendering guidance](https://github.com/KhronosGroup/Vulkan-Guide/blob/main/chapters/tile_based_rendering_best_practices.adoc) · [Apple tile rendering guidance](https://developer.apple.com/documentation/Metal/tailor-your-apps-for-apple-gpus-and-tile-based-deferred-rendering) · [D3D12 render passes](https://learn.microsoft.com/en-us/windows/win32/direct3d12/direct3d-12-render-passes)
3. Replace coarse cache lifecycle rules with a budgeted working set where captures show churn. Track current resources, reusable completed resources, and resource generations still referenced by submissions. Warm mode changes using bounded arenas sized for actual use. Reclaim by fence and working-set cost. Use dedicated allocations for resources that require them. Delay aliasing and evacuation until hazards are proven. Record allocator padding, fragment size, eviction churn, work reissued after trim and worst transition peak. Start with exact render extents and reuse before introducing relocation.
4. Decouple source, scene, interface and output geometry under a preflighted frame receipt. Preserve the title's 540p/720p guest layout assumptions. Extend compact authored targets to additional camera/Results routes only after proving visible content and pointer mapping. Compare matched dimensions at 1× and 2× where supported and use the smallest capacity for admitted profiles. Continue to account for first-frame and full-width return buffers, including a pause or Results entered while a prior frame is on the GPU.
5. Start with the color and depth owners at EDRAM tiles 1232 and 1640 in
   the 1080p fixture. Together they cover 99.90% of logical transfer destination
   bytes in the measured window. Trace prior and next owner, physical and guest
   samples, affected tiles, last reader, first overwrite and every stencil
   redraw. Build a replay with the surrounding draws. Test native 2× backing
   in isolation where guest sample behavior can be preserved, then test skipping
   transfers for fully overwritten tiles or dead aspects and keeping compatible
   draws in one pass. Measure ordinary draw-pass restarts as well as transfer
   passes. The bounded Vulkan trial reduced pass area by 81.68% with flat
   attachment time. Use removed operations, native bandwidth where available,
   and whole-frame timings to choose the next change.

**Validation.** Replay adversarial ownership, partial clears, sample changes, simultaneous reads, failed growth and suspend/resize. Compare allocation and traffic reductions in ordinary gameplay and full-width transitions. Inspect the resulting Vulkan or D3D12 passes and Metal encoders to prove intended loads/stores were actually removed. Require bounded peaks under repeated changes and no increase in memory-induced stutter.

### R5. Keep geometry resident and remove redundant guest-memory uploads

- Profile `SharedMemory::RequestRanges` at `shared_memory.cpp:327`, Vulkan and D3D12 `UploadRanges`, primitive processing and vertex-fetch ranges. Record byte changes, repeated address requests, upload-pool stalls, explicit staging copies, GPU barriers, memexport fallback, vertex/endian conversion and immutable-buffer reuse. D3D12 currently stages to a pool, transitions the common buffer and emits `CopyBufferRegion`. Unresolved memexport can request the whole shared address range. Separate this from texture loads and index conversion. Re-evaluate the disabled-by-default Vulkan exact snapshot cache (0101) with a bounded budget and matched runs.
- Add persistent native buffers for proven immutable mesh/index data and cache its decoded stream by covered pages, generation, layout, primitive type and endian interpretation. For dynamic data use aligned per-frame upload arenas and cache immutable snapshots across draws until a write. Coalesce intervals, avoid redundant scrub/copy of identical proven data and collect explicit dirty spans from the title's dynamic vertex writers. Profile a restricted coherent host-visible arena on UMA plus Vulkan discrete staging and D3D12 staging/GPU upload capability. Compare buffer bandwidth and BAR or UMA behavior before choosing each device path.
- Audit page invalidation and writable spans including PPC stores, DMA, kernel bulk writes, files, aliases, CPU-visible resolve/memexport and writes made through raw host pointers. Only bypass frame-wide invalidation for ranges with proven producer coverage. Keep conservative invalidation for uncontrolled spans, and implement exact snapshot or generation checks on candidate bypasses. Protect immutable snapshots from subsequent guest writes and include the submit fence in each arena's reuse policy. A global relaxation of page validity is already known to be unsafe. Preserve SDK-wide behavior when a scope is Blitz-specific.
- Batch Vulkan uploads under the existing 0070 rules and extend to transfer/state-aware segments with minimal barriers. On D3D12 coalesce early or small submissions only when measured; `d3d12/command_processor.cpp:2250` has a primary-ring-end submission and `:3388–3476` uses submission boundaries for UAV and alias order. Preserve those dependencies explicitly if submissions merge. Start on one queue; compare a transfer queue only if captures show useful overlap after ownership and synchronization costs.
- Repeat the 0/64 MiB pair with the same Vulkan binary and replay or matched
  guest work. Confirm with full songs at a common cap and a separate 60 Hz
  run. Measure bytes compared and staged, cache hits and evictions, copy and
  barrier counts, pass restarts, GPU queue idle time, CPU comparison time and
  command-worker wall time. This distinguishes work saved on the GPU from GPU
  starvation and CPU or driver synchronization. If the improvement repeats,
  screen intermediate budgets up to the documented 128 MiB maximum and confirm
  the smallest budget that captures the gain for each tested device class.
- Group repeated pages by vertex, index and other consumer where attribution is
  possible. Measure reuse across menus, gameplay, transitions and multiple
  songs. Prioritize proven immutable producers for generation-based residency
  to remove both per-frame comparisons and uploads. Keep exact snapshots for
  ranges that still require comparison. Investigate equivalent D3D12 residency
  changes if its upload trace shows the same pressure. Under constrained memory,
  measure process and device peaks, eviction or paging stalls, and the cost of
  repopulation after trim and resume before selecting a default.

**Validation.** Replay self-modifying buffers, writes after draw submission, suspend/reload, GPU writeback and same-address reuse. Measure CPU memory traffic, GPU copies, render-pass interruptions, p99 frame time and power. Track every fast-path hit and its canonical fallback. A cache that eliminates bytes without improving a limiting resource remains diagnostic.

### R6. Reduce per-draw CPU work, shader execution and PSO disruption

1. Measure the shared PM4 worker in `xenos/command_processor.cpp:326,783,1406` and `IssueDraw` in each backend. Attribute normalized state calculation, register dirtiness, primitive conversion, shader/pipeline lookup, descriptors and deferred command replay. Use producer-known generations to cache stable packet/geometry recipes and normalized render state, with explicit invalidation for dynamic constants, targets and guest writes. Add instanced/multi-draw batches for compatible consecutive work, beginning with measured repeated notes, lanes, or menu glyphs. Confirm blending/depth order, per-draw constants, animation, stencil, predication and queries. GPU-independent preparation can run ahead on immutable snapshots. Keep guest packet side effects and resource hazards in original order.
2. Audit the most expensive translated shader IDs in DXBC/host DXIL where available, SPIR-V and generated MSL. Look for repeated endian/format conversion, manual vertex fetch, register spills, dynamic indexing, branching and overdraw. Prototype native vertex inputs for stable layout families, static state specialization, dead instruction removal, or native compressed inputs from R5. Keep portable shader/pipeline keys stable until semantics change, then version translator and cache together. Validate NaN, signed-zero, LOD/gradients, alpha and blend edges. Allow approximate precision or effects only in a named, visually reviewed quality tier.
3. Use existing `src/graphics/` preparation assets, shader-run watch IDs and `config/shader_vertex_layouts.json`. Warm only entry-critical recipes first, prefetch predicted song-specific and effect recipes during established load windows, and bound background work by CPU and resident memory. Keep portable recipes and driver caches separate. Preserve real pending-draw correctness and qualify console native cache interfaces independently after the prior blob failure. Measure compilation time, missing first effects, cache bytes and warmed gameplay independently.
4. Measure texture conversion and expansion on the available backend. Preserve supported compressed formats, reduce format conversion passes and cache immutable derived assets where repeated conversions dominate. Compare native compressed variants on backends that otherwise expand frequently used textures. Check all mips, alpha, color space and custom asset invalidation. Report image error separately for lossy recompression and keep user assets usable on existing fallback paths.
5. Once transfers and pass breaks are accounted for, rank the remaining draw
   groups by CPU producer time, GPU time and shaded fragments. Check whether
   static scene traversal, offscreen geometry, repeated material setup or
   overdraw remains expensive. Prototype reuse and culling before PM4 emission
   where camera, effect and query semantics prove the eliminated work invisible.
   Use the same groups to choose R11's first semantic scene and compare against
   the improved legacy path.

**Validation.** Keep first-use and representative full-song data, including Point Doubler, alpha-composited text and dense charts. Attribute reduction to encoding, GPU instructions or late pipeline work with A/B capture. Use offline differential replay for order, vertex data and shader parity. Qualify default RTV/FBO before extending optimizations to supported ROV/FSI.

### R7. Simplify presentation and reduce pacing overhead

Both `d3d12/command_processor.cpp:1877` and `vulkan/command_processor.cpp:2357` request a swap texture, apply guest color/gamma and optional processing, and publish a guest output for a separate presenter paint. The backend processors can keep three frames in flight. Vulkan drawable acquisition can block in `host/vulkan/vulkan_presenter.cpp:1209`. D3D12 CoreWindow has its own swapchain buffering. The first step is measuring producer stalls, queue delay, old-frame repeats and input-to-display latency independently.

- Fuse final gamma/swizzle/output scaling into presenter sampling for eligible host-image sources from R3. Start without FXAA and offer separate parity experiments for its luma input. Preserve the guest/presenter ownership handoff, frame receipt, HDR/SDR and sRGB treatment where supported, border/crop alignment, dithering, UI overdraw order, and capture semantics. Keep lifecycle recovery for resize, focus, backgrounding and lost surface. Compare removed copy passes and measured Metal bandwidth.
- Coalesce repeated paints without new guest output when there is no host UI invalidation or lifecycle work. Examine `rexglue-sdk/src/gpu/present_thread.cpp` alongside frontend wake/swap stats. Tune one/two/three outstanding work slots and swap buffering with frame latency, vblank margin and memory retention measured together. Apply latest-ready selection only to display of superseded completed frames. Keep guest execution, fences, audio, and interrupts in order. Benchmark MoltenVK command prefill and argument-buffer options using the pinned version, keeping existing asynchronous queue behavior and drawable lifetime fixes. [MoltenVK configuration](https://github.com/KhronosGroup/MoltenVK/blob/main/Docs/MoltenVK_Configuration_Parameters.md)
- Attribute wakeups in the ReXGlue VSync/interrupt worker, idle PM4 worker and title FPS cap. The SDK's virtual vblank loop can wake around 1 kHz with synchronization off (`xenos_graphics_driver_base.cpp:168–197`), and the command worker polls periodically to service preparation (`command_processor.cpp:326–353`). Replace measured needless polling with work, readiness and shutdown signals. Use measured absolute deadlines where host pacing is needed. Preserve guest interrupt delivery, input latency and thread wake semantics. Compare 30/60 Hz capped idle and active power and queue use before expanding to high refresh.

**Validation.** Correlate displayed frame IDs and GPU completion at fixed refresh and variable/120 Hz where available. Measure duplicated output, acquisition time, queue latency, process wakeups and temperature/power at a fixed quality. Validate screenshots, UI-only updates, display resize, rotation, suspend/resume, and scene-to-Results transitions with in-flight frames.

### R8. Optimize compiled game code, audio, and asset delivery

1. Profile optimized builds by guest PC or symbol with the available host sampler. Instrument the update, draw and sleep spans using the logical roles mapped by `src/diag/framerate_probe.cpp`. Inspect per-slice virtual calls for repeated scene traversal, static draw emission, layout, visibility checks and CPU vertex construction. Retain immutable scene and draw data across frames and refresh it when the corresponding game objects or materials change. Map these roles in retail and Ultimate by code and data signature. Share the title-side logic and validate its bindings in each variant.
2. Start AOT work from current `rb_blitz_manifest.toml:24–29`, which already enables stack-store forwarding and localized non-argument and nonvolatile registers. Compare shipping diagnostics disabled/enabled, ThinLTO, then profile-guided optimization from representative warm menu and in-song workloads. Start with guest translation units and test against held-out songs. Track executed helper cost, code size, instruction-cache misses, build/link memory and startup independently. Test portable code generation and capability-gated kernels on x64 and ARM64. Expand into hot-region liveness for CR/CTR/XER, register and guest-stack scalars, profile-guided guarded direct calls from stable virtual targets, and typed/SSA native compilation of the hottest guest call clusters. Keep the existing generic dispatch for hooks, mutable bindings, callbacks or failed guards. Preserve PPC context at the runtime ABI, SEH, long jumps, overlays and interrupt boundaries, and preserve memory semantics for MMIO and writable aliases.
3. Pilot ARM64 VMX fused add and negated subtract in `rexglue-sdk/include/rex/ppc/fpu.h:1241–1339` if profiling shows a material helper cost. The existing fused selection checks `__FMA__`, and the pinned SIMDe fmsub does not select the ARM fused instruction. Use explicit NEON fused operations with signed-zero, NaN, underflow, rounding and NJ=0 reference tests. Test optional x64 FMA behind hardware checks. Profile hot endian loads and memcpy-like loops separately and replace high-cost guest functions with equivalent host implementations only once their calling and memory contracts are known.
4. Treat audio CPU, wake latency and starvation as first-class frame results. `src/hooks/audio_stream.cpp:29–94` expands selected ARK reads and can run up to four owner-thread catch-up polls with PPC context copies. ReXGlue APU uses 256-sample/48 kHz quanta in `rexglue-sdk/src/apu/audio_system.cpp`. Capture compressed-read, decrypt, decode, mix, PCM cursors, callback time and underruns. Prototype an optimized native Vorbis boundary and a bounded generation-scoped decode queue if representative songs show material guest audio cost. Preserve encryption, channel layout, stem gains, sample positions, seek, loop, pause and calibration. Compare SDL and UWP XAudio2 independently. Profile XMA active-context scanning for auxiliary audio before optimizing it. Audit Darwin runtime QoS (`base/threading_posix.cpp:930,991`) and background compile/asset budgets using measured deadline misses and return codes.
5. Trace asset I/O for bundled ARK, DLC/STFS and imported native formats. Build a bounded prefetch graph for chart, textures, shaders and audio if read or decode bursts starve in-song work. Prepare content during known loading windows, cancel old attempt work promptly, and reuse existing demand-driven menu audio scheduling in `src/hooks/shell_music.cpp`. Scope the load cache to immutable identity and validate save/metadata changes and cancellation across profile or content switches.

**Validation.** Check numeric equivalence of helpers and guest-visible state at hook returns, ABI edge cases and replayed input. Require no extra underruns under ordinary warmed load and no regression in input or audio timing, actual score/note judgements, song length or pause/resume. Report gains in the limiting thread and end-to-end performance. Compare hot CPU work both at low resolution and at the target profile to identify overlap with GPU bottlenecks.

### R9. Reduce expensive visuals through optional quality tiers

- Use pass and shader attribution to choose changes that remove real GPU
  work. Compare 1× MSAA or FXAA, lower-resolution bloom and post-processing,
  simpler materials, less anisotropic sampling, visibility culling, and
  selective LOD. Preserve score-relevant notes, feedback, text and input.
  Report each tier's intended visual changes and actual GPU cost.
- Separate scene, interface and output resolutions. Keep text and score
  information sharp while comparing a smaller scene and a spatial upscaler.
  Test temporal reconstruction only if motion vectors, history validity and
  transparency masks are feasible. Check fast movement and note ghosting.
- Use fixed tiers to prove their cost and quality. If adaptive scaling is
  worthwhile, drive it from observed GPU time and memory admission with
  hysteresis, cooldown and bounded transition peaks. Report native and
  reconstructed resolution distinctly. Measure energy and sustained load
  where available.

**Validation.** Reproduce equivalent-output savings first and report quality
trade-offs independently. Compare each optional tier at equal output and
gameplay state. Check effects, text, capture, and mode transitions.

### R10. Decouple simulation, rendering and display cadence

Use the [framerate expansion study](2026-10-25-framerate-expansion-plan.md) and live `src/diag/framerate_probe.cpp:310–355` cap and clock hooks. Differentiate title cap, virtual vblank, guest updates, GPU submissions, repeated presents and display refresh. Determine which camera, animation, effects and gameplay subsystems consume frame counts or per-poll smoothing. The 32-sample song-clock filter at `sub_82470248` uses a verified direct call site. Preserve audio-based time and derive any adjustment from measured sample windows and reference input. Avoid a global timestep or clock rewrite without an identified dependency.

Compare high-rate native updates against a 60 Hz gameplay/update path with independently interpolated display state. For the latter, publish immutable previous/current state for transforms, camera and cosmetic motion. Keep note spawn, score writes, input events and song cursor authoritative at update time. Test latency and visual corrections at the display scheduler, including fast lane changes, pause, reverse transitions and seek. A 120 Hz interpolated tier reports both update and distinct rendered rates. After equivalent-output savings are established, qualify any higher-rate modes on capable hardware. Compare cost per displayed frame, total work per song and input-to-display latency. Count distinct frames in full-song gameplay.

### R11. Prototype bypassing the Xenos translation layer

Begin this prototype with the first comparable replay, alongside R3–R6. Measure the cost of producing, submitting and rendering the same scene through a shared semantic renderer, including the interop needed by the remaining legacy draws. Use that comparison to choose where to invest in a larger refactor.

1. At the guest draw entry and the proven per-slice draw/scene calls, identify a common semantic rendering boundary for one expensive route. Candidates are the gameplay highway and notes or the primary opaque scene with static meshes. Capture resource descriptors, native layout, effect state and render ordering from both retail and Ultimate. Use a small shared frame description for objects/passes with immutable assets, explicit resources and dependencies, and per-frame constants. Validate the semantic boundary on both variants before choosing how much title code to bypass.
2. First replay that scene offline on D3D12 and Vulkan with native vertex/index data, hardware depth/blend/resolve, no guest packet decoding for the captured group, fewer passes and explicit draw batches. Compare against the legacy path on the same hardware, frame extent, content and AA. Track CPU producer time as well as encoding, GPU time, bytes, retained memory and parity. A native scene path has to earn back the cost of any shared interop copy.
3. Then integrate a single guest route behind a reversible switch. When the scene runs natively, prove all externally visible side effects, including textures later read by legacy draws, screenshots and results, and maintain resource ownership across both paths. Keep the guest renderer available for unsupported assets or unclassified routes. Expand to effects and UI only when capture coverage and measured savings justify it. Design data and shaders around shared responsibilities, with native backend implementations and platform features behind the same tested contract.
4. Keep the frame description backend-independent. Where a translation layer shows significant overhead, compare its replay with a native API backend using the same data and pass lifetimes. Measure encoder count, CPU work, GPU work and bandwidth before expanding the implementation.

**Expansion gate.** On a representative scene, show a clear end-to-end prospective gain beyond a narrow microbenchmark, with graph costs, ownership and parity demonstrated. As an initial investment threshold, look for at least 25% less CPU or GPU critical-path time or at least 25% lower resident render working set at equal quality, recurring across measured target scenes. Express the interop and long-tail cost explicitly. A stronger prototype can move ahead of incremental work if it removes the measured limiting cost and the staged rollout is feasible.

## 4. Benchmark and acceptance

1. Use a shipping-equivalent build on an available reference host. Build the
   baseline and candidate with the same toolchain, content, patch stack and
   optimization settings. Record the actual API, GPU, driver, output and
   scene dimensions, AA, effects, refresh, cap and cache state. Fix the
   input sequence and test the title, song-selection scroll, a full song, a
   dense chart, a representative power-up, and pause/Results. Capture both
   content variants where code paths differ. Compare startup separately with
   cold and warm caches. For game/UI tests, build before offering the
   manual-testing choice in `AGENTS.md`.
2. Run at least three alternating baseline/candidate pairs. Use matched
   frame receipts, compare the same intervals, and publish variability.
   Profile both at a common fixed cadence to measure cost at equal work.
   Run a separate uncapped comparison to show achievable throughput.
   Synthetic fixtures prove mechanisms and correctness. Full-song runs
   establish the end-to-end result.
3. Measure CPU milliseconds per frame and CPU seconds per song, with guest
   update/draw, renderer recording, driver, audio and worker costs visible.
   Measure GPU execution milliseconds per rendered frame and per pass.
   Report median and p95/p99 frame times, distinct frames presented, physical
   allocation peaks, bytes copied, relevant memory-bandwidth counters,
   render-pass count, and queue latency. Keep CPU and GPU times separate
   because work overlaps. Report the bottleneck that changed and any cost
   moved between stages.
4. Target repeatable reductions of at least 20% in GPU execution time and
   CPU frame work on representative workloads as an initial program goal.
   Set final targets from the first baseline. Individual packages can pass
   with a large improvement on one axis and no meaningful regression on the
   other. At equal internal resolution and quality require unchanged song
   clock, scoring, input, audio continuity and visual correctness. Accept
   increased resolution or refresh as headroom demonstrated after the
   equivalent-output comparison. Include correctly attributed regression
   checks for cold start, profile transitions and sustained runs.
5. Start with D3D12 RTV and Vulkan FBO on the same hardware if possible.
   Qualify ROV/FSI separately where supported. Expand to the project's
   desktop, console and mobile builds, including MoltenVK and relevant x64
   and ARM64 configurations. Validate native feature fallbacks and device
   lifecycle as hardware becomes available. Record coverage explicitly,
   including paths built without a hardware run. A shared change can be
   developed and measured before every platform is available.
6. Keep each large candidate reversible and compare with the original path.
   Run resource and command-order differential tests against recorded
   buffers or frames as appropriate. For SDK changes document the owning
   patch and backend scope, update patch lineage and replay the full active
   stack from the pin.

### Compare individual changes and the combined build

- Use matching replay input or matching full-song frame receipts for isolated
  A/B comparisons. Hold song, input, internal and output extent, sample
  backing, effects, asset and shader cache state, and guest optimization
  settings constant unless one is the variable under test. Report changes in
  draws, passes and bytes, and account for differences in the guest workload
  before attributing gains. Separate warm gameplay from cold-start costs.
- Once upload and attachment candidates have isolated results, compare the
  control, each candidate alone and both together on Vulkan. A change that
  removes a copy or pass boundary may reduce the other change's opportunity.
  Repeat qualifying pairs for the combined build. Compare it with the frozen
  `950444a5` source baseline using equivalent instrumentation and compatible
  settings. Record the scope of any metric the baseline cannot provide.
- A candidate that trades CPU work or memory for faster GPU execution can
  qualify on a device if it improves the limiting stage, preserves audio and
  input deadlines, and fits memory budgets during steady gameplay and
  transitions. Use p95/p99 frame and display intervals, missed deadlines and
  time on the limiting CPU thread alongside total process CPU. At 60 Hz,
  verify the rate and pacing of distinct displayed frames over a full song
  and inspect the frames that exceed 16.67 ms. Use a sustained session to
  check whether the gain persists through repeated songs and thermal changes.
- Keep a cumulative result for each tested hardware class and backend. For
  each result report CPU work, GPU time, delivered cadence, memory peaks and
  copy volume at equivalent output. Report the first stage that misses its
  budget after each change. Repeat on a discrete desktop and a shared-memory
  or memory-constrained device where available before choosing broader defaults.

## 5. Delivery order

| Milestone | Deliverable and decision |
| --- | --- |
| M1. Measure the cost of a frame | R1 local baselines and repeatable fixtures. Rank capture costs by GPU time, CPU time, memory traffic and peak allocation. |
| M2. Remove shared GPU work | Prototype R3 fused resolves and R4 bounded attachments. Use R2 for verified backing and retention costs. Start the R11 native-scene replay against the same workload to measure the larger architectural option. |
| M3. Reduce CPU and submission work | R5 immutable geometry and upload improvements, R6 common draw preparation and batching, and R8 measured guest hotspots. R7 removes presentation work or stalls when quantified. Promote whichever prototypes remove the most end-to-end work with equivalent output. |
| M4. Demonstrate headroom | Repeat the matched full-song suite and add supported architectures and backends. Qualify more scene pixels, better cadence and optional quality tiers through R9–R10. |

### Remaining platform work in order of measured opportunity

1. **Qualify upload snapshots.** Use 32 MiB as a local reference and
   retain 64 MiB for Vulkan comparison. Repeat with default AA and
   representative content on shared-memory or constrained devices before
   choosing release defaults. Use Vulkan draw-pass exits and the page
   counters on both backends to measure remaining upload work. Use a
   per-page consumer inventory to identify the first producer that can
   stay resident under R5.
2. **Remove 1080p attachment work.** Build on the captured production
   stencil replay. Expand the corrected Vulkan fallback and stencil-skip
   comparison to additional AA backing, dense gameplay, power-up effects
   and native devices. Use the remaining owner transitions to identify
   transfers and pass breaks that can be removed. Include relevant R2 and
   R3 lifetime overlaps.
3. **Find what limits the improved build.** Correlate the long host display
   gaps seen in the 1080p60 runs with guest frame production, recording and
   scheduler waits. Use low- and target-resolution captures to distinguish
   CPU draw production, command recording, GPU execution and display waits.
   Drive R6, R7 and R8 from those traces.
   Reuse the highest-cost semantically identified draw group and its
   resources for R11 and measure its native scene including legacy interop.
4. **Repeat on the target device classes.** Re-rank bottlenecks on discrete
   GPUs, shared-memory GPUs and constrained devices. Qualify 60 Hz throughput
   and larger scenes with the accepted equivalent-output build before testing
   higher rates and optional quality tiers. Where deadline or budget headroom
   remains scarce, keep the next proven bottleneck in the optimization backlog.

### Closure criteria

Close the delivery milestones after the combined build passes the acceptance
suite and records cumulative gains and remaining limits by tested backend and
device class. Resolve each major candidate with a measured decision to enable it,
keep it opt-in, or defer it with a reason and a concrete next experiment. Record
the native-scene decision and outstanding platform coverage. After the 20%
checkpoint, continue with changes that produce repeatable gains at equivalent
output. Use a follow-up plan for work that needs unavailable hardware, a new
renderer route or a separate high-refresh delivery effort.


## 6. Implementation record

### 2026-11-30 · Local control and first candidates

- The Windows AMD64 release snapshot is under `out/performance/baseline-build/`.
  The first D3D12 RTV route on the local GTX 970 reached song loading before
  the 155-second diagnostic deadline. It shut down cleanly. The run in
  `out/shader-run/runs/core-perf-baseline-d3d12/` does not qualify as a
  steady-gameplay baseline. PresentMon reported an ETW permissions error.
  Per-process CPU and Windows GPU-engine sampling continue through the revised
  matched runner. GPU-engine active time measures work across the sampled
  interval and has a different scope from per-frame GPU timing.
- The Clang 20.1.8 IR PGO toolchain smoke at
  `out/performance/pgo-toolchain/` generated, merged and consumed a profile
  successfully. Guest-only instrumentation and profile use are controlled by
  `RBBLITZ_GUEST_PROFILE_GENERATE` and `RBBLITZ_GUEST_PROFILE_USE`. Programme
  comparisons require optimized, non-instrumented binaries.
- SDK candidate 0107 batches vertex-fetch residency requests and deduplicates
  shared-memory pages on both graphics backends. Candidate 0108 uses
  capability-gated native fused vector arithmetic and retains the exact
  guest fallback. The isolated Clang x64 helper comparison in
  `out/performance/cpu-fma/` measured 127–130 ms in the software path and
  45–47 ms in the native path. This compares helper throughput. The game
  effect and ARM64 hardware validation remain pending.

- R1 captured the `One Week` D3D12 RTV control at 1707×720 internal and
  1× scale. Song seconds 15–30 include 468 recorded guest draws in
  15.032 s, 10.512 process CPU seconds, 7.503 seconds on the process's 3D
  engine, and 18.91% non-game system CPU activity. Earlier raw clock
  rebase prevents comparing seconds 10–30. The bounded analyzer validates
  the brackets and every point in the selected interval. The capture
  and `performance-15-30.json` are in
  `out/shader-run/runs/core-perf-d3d12-baseline-p1/`. GPU engine time is an
  aggregate and guest draws do not establish distinct displayed frames.
- R3 patch 0106 replaces the direct resolve scaffold with a sampled
  single-owner RGBA8 dispatch that writes the tiled destination directly.
  D3D12 and Vulkan both matched full destination-buffer bytes in a native
  fixture covering 12 scale, endian, swizzle and edge cases. On the local
  GTX 970, nine alternating D3D12 GPU timestamp pairs for the isolated
  1280×720 resolve measured a median **51.67% reduction**, range
  47.62–54.16%. Each batch ran 64 resolves with matched output. Legacy
  GPU dump plus resolve took roughly 97–102 µs per resolve, fused took
  47–51 µs. The full timed buffer and padding matched. See
  `out/performance/0106-shaders/timed_d3d12.log` and the parity logs there.
  Full-game coverage and GPU effect require the matched candidate runs.
- R5 patch 0107 moved four warmed validity-lock acquisitions to one in
  the isolated shared-memory fixture. A separate unsorted aliased input
  reduced four upload entries to two unique pages. R6 patch 0109 retains
  bindings after bit-identical bulk shader-constant writes. Its
  comparator passed 127,575 x64 pattern checks and an ARM64 compile check.
  The SDK command processor smoke and full-game CPU comparisons remain
  independent gates.

- Vulkan reproduced the timestamp comparison with the same fixture and
  nine alternating pairs. The isolated 720p median reduction was **49.49%**,
  range 47.80–53.31%, with all 3,768,320 output bytes equal. Both APIs also
  passed eight per-sample MSAA cases, covering native 2×, emulated 2× on
  physical 4×, and all four native 4× selections. See
  `out/performance/0106-shaders/timed_vulkan.log` and
  `parity_msaa_d3d12.log` / `parity_msaa_vulkan.log` in the same directory.
- All four SDK candidates compiled into the Windows AMD64 instrumented
  title. Its first launch exposed cached Xenos base objects from before
  0109's settings layout change. The old base read `provider_` at 0x1D60
  while the rebuilt D3D12 derived code assigned it at 0x1DE8. Rebuilding
  the entire `rexgpu-xenos-base` target and relinking all providers passed.
  The retained objects and rebuild log are under `out/performance/`.
- Strict full patch-context replay passed through 0106. The isolated
  81-patch replay covered all CPU-touched files. The official live audit
  stops on unrelated existing `src/gpu/xenos/CMakeLists.txt` drift after
  replay. The source checkout keeps that difference. The moved plan's
  links and whitespace checks pass, with 13 pre-existing errors in the
  repository documentation checker related to the separate Linux/macOS
  release plan.

- The rebuilt instrumented title completed 10 route checkpoints and shut
  down cleanly after sampling `These Days`. Clang recorded 38,204 guest
  functions and 223,282 counters. The merged profile is in
  `out/performance/guest-training-gameplay/`. The held-out comparison uses
  `One Week`. The active D3D12 route performed 23,803 fused resolves across
  boot, menus and song. Its 10,550,332,416 resolved pixels correspond to
  about 84.4 GB of avoided logical intermediate read/write traffic across
  that run, before cache and compression effects.
- R8 profile attribution exposed the guest ring-space loop at 0x8251E390.
  Its watchdog at 0x82511D80 accounted for 3.64 billion instrumented block
  counts across the training route, with original hardware backoff that
  disappears in the recompile. These counts include startup. The opt-in
  `blitz.performance.pace_gpu_ring_wait` hook preserves the original
  watchdog, identifies its ring caller, and blocks briefly only on
  repeated observations of the same cursor. Windows desktop uses a
  per-thread high-resolution timer and a bounded wait call. A standalone
  Windows backoff fixture passed progress, reset and saturation cases.
  An isolated timer test observed about 0.54 ms median scheduling delay
  for a requested 64 µs pause, so gameplay cadence is a release criterion.
- R4 found that the title's AA mapping can disable the SDK's permission
  to use native 2× attachments while the guest still requests its two
  samples. Both backends then use physical 4× attachments. The local
  probe verified all 15 D3D12 mode/format checks and the Vulkan attachment
  and sampling capability masks for native 2×. The matched runner has an
  explicit `--native-2x-msaa` trial flag. Backend fallbacks and the
  underlying guest sample count remain in effect.
- The first held-out D3D12 pair used the same `One Week` route, 1707×720
  internal resolution, 1× scale and song seconds 15–30. The candidate
  bundled SDK patches 0106–0109, guest PGO, ring wait pacing and permission
  to use native 2× attachments. Both runs completed and shut down cleanly.

  | Metric | Control | Candidate |
  | --- | ---: | ---: |
  | Game process CPU time | 10.512 s | 8.464 s |
  | Game process CPU time per guest draw | 22.46 ms | 13.56 ms |
  | Guest draws per second | 31.13 | 41.60 |
  | p95 guest draw interval | 55.48 ms | 32.39 ms |
  | p99 guest draw interval | 81.83 ms | 36.57 ms |
  | 3D GPU engine active time per guest draw | 16.03 ms | 16.48 ms |
  | Non-game system CPU activity | 18.91% | 3.92% |

  GPU active time per draw was effectively flat despite eliminating an
  intermediate pass in the resolve fixture. The CPU background load
  differed enough to require a repeat before using this pair as a CPU or
  cadence estimate. The candidate receipt is
  `out/shader-run/runs/core-perf-d3d12-optimized-p1/performance.json`.
- A second D3D12 control reported 18.40 CPU ms/draw and 34.10 draws/s
  over the same 15–30 s window. The second candidate completed the route
  but its raw song clock rewound multiple times inside the interval. The
  collector rejected the pair for timing qualification. Over the narrower
  25–30 s fallback, the second candidate drew more slowly than the second
  control (24.79 versus 34.88 draws/s) and non-game system CPU activity
  reached 30.11%. The first-pair cadence result is exploratory until it
  reproduces. A comparison with the same title update cap on each build
  is needed to qualify CPU and GPU work at a common draw rate.
- The first Vulkan control reached gameplay and shut down cleanly. Its
  raw-clock rebase at about 21 s prevented using the 15–30 s window.
  The bundled Vulkan candidate with both trial switches reached content
  discovery, then the route hit the 120 s main-menu checkpoint timeout
  during shader preparation. Of 444 required recipes, 330 were ready
  and 114 were cancelled at shutdown. The control prepared all 444.
  The candidate had greater system CPU activity and a physical-sample
  override that changes pipeline state. It yielded no gameplay metrics.
- A second D3D12 route used the same 30 Hz guest cap on both builds.
  The control had a raw-clock reversal near song second 28, so the
  receipts use the shared monotonic 29–45 s interval. Both runs finished
  cleanly. The candidate sustained 29.63 of the requested 30 draws/s.

  | Metric | Control | Candidate |
  | --- | ---: | ---: |
  | Game process CPU time | 9.80 s | 6.19 s |
  | Game process CPU time per guest draw | 23.45 ms | 13.07 ms |
  | Guest draws per second | 25.96 | 29.63 |
  | p95 guest draw interval | 61.04 ms | 34.81 ms |
  | p99 guest draw interval | 114.14 ms | 43.50 ms |
  | 3D GPU engine active time per guest draw | 17.09 ms | 17.09 ms |
  | Non-game system CPU activity | 14.43% | 4.29% |

  The CPU cost dropped 44.3% per guest draw and 36.8% over this song
  interval. System activity differed again, and the control did not
  sustain the 30 Hz cap. Treat these as field results, short of a
  quiet-host equal-work comparison. The capture directories are
  `core-perf-d3d12-baseline-fixed` and `core-perf-d3d12-optimized-fixed`.
- R3 trace attribution found 10,950 RGBA8 resolves into six recurring
  destinations. Four addresses account for 8,214 single-mip RGBA8 texture
  reloads across 2,738 frame groups, or three reloads per group. Both GPU
  backends currently detile these images into scratch buffers and then
  copy into native textures. Writing compatible RGBA8 destinations
  directly through a typed storage view would avoid the scratch write
  and read, about 15.8 MiB per group for three full 1280×540 surfaces
  before caches and compression. Patch 0110 adds an opt-in Vulkan route
  with the same guest-memory authority and texture invalidation.
- Both storage-image prototypes passed 16 full-image byte comparisons
  each. Cases included all four endians, odd widths, padded pitches,
  and 1×, 2× and 3×2 scaling. At 1280×540, Vulkan GPU timestamps moved
  from about 211 to 88 µs at 1× and 828 to 345 µs at 2×. The reductions
  were 58.08% and 57.77%. The D3D12 prototype increased GPU time by
  36.08% at 1× and 34.10% at 2×. That backend did not enter patch 0110.
  The fixture logs are `out/performance/direct-rgba8-load/parity_vulkan.log`
  and `parity_d3d12.log`. Gameplay qualification requires counting actual
  eligible reloads and observing the cost of sampling the writable images.
- The title's ring-space wait uses a shader-event cursor. The same
  allocation's primary command-processor read-pointer writeback lives at
  offset 60, while the guest waits on offset zero. R8 patch 0111 publishes
  the exact `EVENT_WRITE_SHD` release store. With both startup options
  enabled, the title can wake on that write instead of the timer. The
  watchdog still owns the retry decision, and CPU-only writes or unsupported
  aliases use bounded rechecks. The Windows platform-event fixture passed
  before-registration progress, byte order, exact-address wake, adjacent
  address rejection, timeout and cleanup. A measured gameplay wake and
  cadence comparison remain release gates.
- The exact 83-patch stack replayed from the SDK pin in a clean tree.
  The shared patches apply to both backends. The direct texture load
  patch only changes the Vulkan settings, command processor, texture
  cache and helper shaders. D3D12 and Vulkan timings above use the same
  local PC GPU. Additional native architectures and backends remain untested.
- The Windows AMD64 release build linked both current providers and
  passed 12 focused CTest registrations. The Vulkan 1080p experiment used
  that same executable and `One Week` route on each run. Both logged a
  960×540 guest base with 2× draw scale, completed all checkpoints and
  exported song seconds 25–45. Only the direct texture-load opt-in differed.

  | Metric | Scratch and copy | Direct texture load |
  | --- | ---: | ---: |
  | Game process CPU time | 15.44 s | 16.57 s |
  | Game process CPU time per guest draw | 20.61 ms | 21.35 ms |
  | Guest draws per second | 37.44 | 38.78 |
  | p95 guest draw interval | 31.03 ms | 31.05 ms |
  | Busiest GPU engine active time per guest draw | 26.18 ms | 25.50 ms |
  | Non-game system CPU activity | 8.65% | 11.34% |

  The direct route counted 30,237 eligible dispatches and 62.70 billion
  pixels across the full run, including menus. The timed gameplay interval
  showed 2.6% lower GPU engine time per draw and 3.6% higher cadence, with
  3.6% higher CPU time per draw. This single pair leaves the path opt-in.
  Receipts are in `core-perf-vulkan-copy-1080` and
  `core-perf-vulkan-direct-1080` under `out/shader-run/runs/`.
- The event-driven D3D12 route logged a real shader-event wake in active
  gameplay, completed all checkpoints and shut down cleanly. At the same
  30 Hz cap and 29–45 s interval as the timer trial it measured 22.53 CPU
  ms/draw, 26.55 draws/s, and a 47.81 ms p95 draw interval. The corresponding
  timer results were 13.07 ms, 29.63 draws/s and 34.81 ms under lower system
  activity. The event route proved the wake mechanism. This run does not
  justify a default change. See `core-perf-d3d12-event-fixed`.
- A third Vulkan 1080p run combined the direct path with permission to
  use native 2× attachments. It completed all checkpoints with 855
  recorded draws over song seconds 25–45. It reached 42.75 draws/s and
  23.14 GPU-engine ms/draw, versus 37.44 draws/s and 26.18 ms/draw on
  the copy-path control. Process CPU work was 13.25 ms/draw. Non-game
  system CPU activity was lower at 2.78%. This is a bundled result with
  a physical sample backing change. See `core-perf-vulkan-direct-native2-1080`.
- The isolated timer trial at an exact 1280×720 internal extent held the
  release image, settings, sample backing, song and 30 Hz cap constant.
  Song seconds 25–45 recorded 598 polling draws and 597 timer draws.
  The timer raised CPU time from 3.90 to 5.02 s, or 6.52 to 8.42 ms/draw.
  Non-game system CPU was 3.73% and 4.44%. This demonstrates a cost at
  steady capped cadence and leaves the timer startup option disabled by
  default. Receipts are `core-perf-d3d12-polling-720` and
  `core-perf-d3d12-timer-720`.
- The reversed warm-cache Vulkan pair preserved a smaller GPU gain for
  the combined direct-load and native 2× trial at 1920×1080. It moved
  from 26.04 to 24.76 GPU-engine ms/draw and from 37.99 to 39.68 draws/s.
  CPU time per draw rose from 16.08 to 17.67 ms. Non-game system CPU
  activity was 7.56% and 7.98%. Each run seeded its own completed shader
  and driver cache. The 4.9% per-draw GPU reduction and 4.4% throughput
  gain show that the work reduction survives an order change. Vulkan
  still needs a wider default qualification for quality, CPU and device
  coverage. See `core-perf-vulkan-copy-1080-repeat` and
  `core-perf-vulkan-native2-1080-repeat`.
- The original Windows release and the current release also ran at an
  exact 1280×720 internal extent with a 30 Hz cap and the same sample
  backing. The current release used the trained guest PGO profile and
  left the timer, event and native-2× trials off. Both sustained the cap
  through song seconds 25–45 with clean route and capture receipts.

  | Metric | Original release | Current release |
  | --- | ---: | ---: |
  | Recorded guest draws | 597 | 598 |
  | Game process CPU time | 5.80 s | 3.90 s |
  | Game process CPU time per guest draw | 9.71 ms | 6.52 ms |
  | Guest draws per second | 29.85 | 29.90 |
  | p95 guest draw interval | 35.01 ms | 34.29 ms |
  | 3D GPU engine active time per guest draw | 14.40 ms | 14.68 ms |
  | Non-game system CPU activity | 6.39% | 3.73% |

  CPU time fell 32.8% at comparable work. The difference in system load
  and the use of a tuned profile remain part of this result. The timer
  trial's cost does not explain the gain. The GPU engine aggregate was
  effectively flat at this cap. Receipts are `core-perf-d3d12-original-720`
  and `core-perf-d3d12-polling-720`. The staged build was restored to the
  current release after running the frozen control.

The matched runs establish shared pass-level GPU savings and a lower
CPU cost in this Windows release. The 20% whole-frame GPU goal remains
open. GPU timestamps for complete in-game frames and distinct displayed
frame receipts still need a supported capture session. The next shared GPU
work is the R3 native-image alias prototype and R4 attachment lifetime
planner. Use their measured residual copy, pass and memory costs to decide
whether to advance the R11 title-native scene replay. Broader scene and
architecture qualification are required before changing the trial defaults.

### 2026-11-30 · Resolve write-through and transfer render areas

- R3's first native-image reuse experiment refreshes a warmed, exact RGBA8
  texture in the dispatch that writes canonical tiled guest memory. It
  targets two full-width reloads per traced frame group. The candidate
  requires the complete logical image at the same guest address, pitch,
  endian and scale. Shader writes clip the rounded resolve rectangle to
  the logical texture. The normal cache retains the resource through its
  submission fence. Canonical guest bytes remain available for readback,
  incompatible views and fallback.
- The shared-memory write notification retains only the exact image's
  still-live watch under the same lock used by CPU invalidation.
  Other overlapping views invalidate normally. A missing or partially
  covered watch cannot make a stale image current. The Windows fixture
  compiled against the production shared-memory code passed live-watch
  retention, overlapping alias invalidation, partial-write rejection,
  CPU invalidation and adjacent-range checks. See
  `out/performance/resolve-write-through-shared/watch_probe.log`.
- The Vulkan device-local fixture passed 20 combined image and guest-buffer
  byte comparisons, including endian, swap, half-pixel fill, asymmetric
  scale, logical edge clipping and selected MSAA samples. Median GPU
  time fell **12.48% at 1×** and **15.43% at 2×** versus separate 0106 and
  0110 dispatches. All 18 paired timing samples favored write-through. See
  `out/performance/resolve-write-through-vulkan/parity_vulkan_device_local.log`.
- D3D12 passed 16 combined byte comparisons with the final UNORM shader,
  including all physical 2× and 4× sample slots. Against the fused resolve
  plus canonical detile and copy, 1× was 3.76% slower. At 2× the median was
  1.38% faster with mixed paired results from 5.62% slower to 5.70% faster.
  The D3D12 prototype is restricted to scaled rendering and remains opt-in.
  See `out/performance/resolve-write-through-d3d12/native_d3d12_single_hook.log`.
- The archived R4 traces include a 1× RGBA8 attachment with a 1280×2048
  logical allocation at a recurring 1280×544 resolve extent. At 2× draw
  scale those extents represent about 40 MiB of raw attachment storage
  and 10.6 MiB of resolved pixels. The resolve rectangle alone cannot
  establish the maximum rendered or transferred rows. The first R4
  prototype bounds Vulkan transfer and resolve-clear passes using the
  actual transfer rectangles. It preserves full attachment allocation
  and reports attachment pixels excluded from the pass render area.
  [Vulkan render-area rules](https://docs.vulkan.org/refpages/latest/refpages/source/VkRenderPassBeginInfo.html)
- The R4 native fixture matched all 10,485,760 output pixels in full and
  bounded passes on both Vulkan render APIs. It preserved 9,069,312 outside
  pixels and passed a later draw outside the bounded area. Over 36
  same-scissor timing pairs per API, the GTX 970 showed effectively flat
  GPU time. The Vulkan validation layer was unavailable. See
  `out/performance/r4-vulkan-transfer-render-area/native-parity.log`
  and `native-timing.log`. The prototype remains opt-in.
- The Windows AMD64 release rebuilt the Xenos base and both native
  providers. Twelve focused CTest registrations passed. The exact 85-patch
  SDK stack replayed from the pin, and all 26 touched files matched the
  live source. The live audit stopped on an unrelated local edit in
  `src/base/memory_posix.cpp`. The documentation checker still reports
  the 13 existing issues for the separate Linux/macOS release plan.
- The first write-through gameplay pairs used `One Week`, a 960×540 base
  at 2× scale, the 30 Hz title cap and song seconds 25–45. On Vulkan both
  runs enabled the existing direct RGBA8 load. Each backend used the same
  executable and sample backing in its control and candidate.

  | Backend | Guest draws/s | CPU ms/draw | Busiest GPU engine ms/draw | Non-game CPU |
  | --- | --- | --- | --- | --- |
  | Vulkan FBO, write-through off → on | 29.50 → 29.79 | 10.54 → 8.31 | 23.75 → 24.58 | 7.80% → 5.20% |
  | D3D12 RTV, write-through off → on | 29.83 → 29.90 | 7.36 → 7.60 | 21.64 → 21.49 | 7.42% → 4.45% |

  Vulkan recorded 7,496 write-through dispatches and D3D12 recorded 5,424
  across their full candidate runs. Each pair completed its route and shut
  down cleanly. The first Vulkan CPU reduction coincided with lower system
  activity. The aggregate D3D12 cost was effectively flat. Receipts use
  `core-perf-r3-vulkan-{control,write}-1080` and
  `core-perf-r3-d3d12-{control,write}-1080` under `out/shader-run/runs/`.
- The separate Vulkan transfer-area route completed and recorded 116,781
  bounded pass starts and 560.84 billion attachment pixels excluded from
  render areas across boot, menus and gameplay. This measures geometric
  coverage. Busiest-engine cost was 25.16 ms/draw versus 23.75 ms/draw on
  the unbounded control. Non-game CPU activity was 20.13% versus 7.80%.
  Together with the near-equal native timings, the gameplay result gives
  no basis for defaulting the prototype. The next R4 comparison needs
  total pass counts and actual attachment traffic, since a later full-area
  draw can cause an extra pass after a bounded transfer. See
  `out/shader-run/runs/core-perf-r4-vulkan-bounded-1080/`.
- The reversed warm-cache Vulkan repeat completed both routes. Guest draws
  were 29.74/s with write-through off and 29.80/s on. CPU time moved from
  7.98 to 8.44 ms/draw, and busiest-engine time from 25.61 to 25.52 ms/draw.
  Non-game CPU activity was 6.76% and 4.46% respectively. The warm repeat
  leaves the earlier CPU reduction unconfirmed and whole-frame GPU cost
  effectively flat. Receipts use
  `core-perf-r3-vulkan-{control,write}-1080-repeat`.

R3 now has a measured exact native-image refresh on both desktop APIs.
The whole-frame GPU goal and promotion gates are still open. The next R3
step is selective materialization for one proven GPU-only consumer, with
canonical bytes generated before incompatible reads or partial overwrites.
The next R4 step is physical attachment sizing with fence-safe growth.
Collect per-frame GPU timestamps and actual load/store traffic before
interpreting pass area or dispatch counts as whole-frame savings.

### 2026-11-30 · Selective materialization and compact attachments

- R3 patch 0114 adds a Vulkan FBO 2× trial for exact write-through images.
  The native image holds complete logical pixel groups. Padded groups still
  write immediately. Four pending records retain authority across submissions.
  Exact supersession replaces the prior generation. Overlapping texture
  reads, incompatible writes and cache clears materialize the missing bytes
  before use, and the cache pins backing images while those bytes are pending.
  Resolved output intended for CPU readback uses the canonical route.
- The Vulkan native fixture compared 16 complete tiled buffers and native
  images after successive deferred writes and materialization. All bytes
  matched, including tiled padding, endian, channel swap, half-pixel fill and
  selected physical MSAA samples. With supersession and no intervening guest
  access, the 1920×1080 image test reduced median GPU resolve time **19.77%**
  versus 0112 write-through across nine alternating pairs. See
  `out/performance/deferred-vulkan-resolve/parity.log`.
- R4 patch 0115 separates logical EDRAM ownership from physical attachment
  height in the host-target path. It allocates single-sample RGBA8 images
  in initial row classes based on draw scissors, owned tiles and resolve
  clears. Promotion copies the populated prefix before changing ownership
  and retires the previous backing after its last submission. The policy
  test covered offset and oversized scissors, partial and wrapped tile
  rows, and one-way promotion.
- The Vulkan native prefix-copy fixture preserved all 136,396,800 compared
  bytes across four cases. At 2× scale, the fixture's 1280-wide target
  allocated 12.5 MiB compact and 40 MiB full. The one-growth overlap was
  52.5 MiB. A 960-wide case allocated 9.375 MiB compact and 40.3125 MiB full.
  These are native fixture allocations, with actual gameplay coverage
  measured separately. See `out/performance/r4-vulkan-compact/`.
- D3D12 native prefix and suffix pixels matched at 1×, 2× and 3×, with no
  debug-layer errors in the fixture. One 2× case allocated 15 MiB compact
  and 40 MiB full. Compact mixed outputs require the device capability.
  It was unavailable on the test GPU and driver, so the D3D12 game trial
  uses full-height backing. See `out/performance/r4-d3d12/`.
  [D3D12 mixed render target requirements](https://microsoft.github.io/DirectX-Specs/d3d/VulkanOn12.html#mixed-render-target-resolutions)
- The Windows AMD64 release passed 12 focused CTest registrations. The 87
  patches replayed from the SDK pin, with all 34 files touched since 0112
  matching the working source. The live-tree patch check rejected a
  pre-existing local edit in `src/base/memory_posix.cpp`. The documentation
  checker reported 13 existing errors tied to the missing Linux/macOS
  release plan.
- At 1920×1080 and a 30 Hz cap, Vulkan write-through with deferral completed
  `One Week` and matched the control's guest cadence over seconds 25–45.
  Across the full route it deferred 7,747 resolves, materialized one and
  held two at shutdown. Supersession removed 64.23 GB of logical tiled
  writes. The paired gameplay figures were 29.80 → 29.85 guest draws/s,
  24.81 → 24.91 GPU-engine ms/draw and 7.96 → 8.18 CPU ms/draw.
  Non-game CPU activity was 7.74% and 4.32%. The fixed-cap pair shows
  flat performance at these settings. Receipts are
  `core-perf-r3-vulkan-materialize-control-1080` and
  `core-perf-r3-vulkan-defer-1080` under `out/shader-run/runs/`.
- The standalone 1080p Vulkan compaction run completed and logged two
  compact creations with 40,796,160 raw bytes saved in total. It logged
  no promotion, so the native fixtures supply the prefix-copy evidence.
  Guest cadence was 29.80 draws/s. GPU-engine time was 25.46 ms/draw
  versus 24.81 for the control, and CPU time was 9.00 versus 7.96 ms/draw.
  Non-game CPU activity was 4.33% versus 7.74%. The run establishes
  allocation coverage, with no demonstrated gameplay speedup. See
  `out/shader-run/runs/core-perf-r4-vulkan-compact-1080/`.
- The D3D12 1080p route logged the unavailable compact-target capability,
  completed gameplay and shut down cleanly with full-height backing. See
  `out/shader-run/runs/core-perf-r4-d3d12-compact-1080/`.
- The first combined Vulkan run at 1080p and 30 Hz recorded 9,163 deferred
  resolves, one materialization and 75.98 GB of superseded tiled writes.
  The same two compact creations saved 40,796,160 raw bytes. Against the
  write-through control, guest draws/s held at 29.80 → 29.85, GPU-engine
  time fell from 24.81 to 22.63 ms/draw and CPU time from 7.96 to 7.51
  ms/draw. Non-game CPU activity was 7.74% and 7.56%. The first pair's
  reductions were 8.8% GPU-engine time and 5.6% process CPU time per draw.
  See `out/shader-run/runs/core-perf-r3r4-vulkan-combined-1080/`.
- The reversed 30 Hz pair seeded each configuration from its own shader
  cache. The control and combined route reached 29.60 and 29.75 guest
  draws/s. GPU-engine time moved from 23.92 to 24.46 ms/draw, and process
  CPU time moved from 9.37 to 10.95 ms/draw. Non-game CPU activity was
  9.57% and 8.34%. The first pair's savings did not repeat. Receipts are
  `core-perf-r3-vulkan-materialize-control-1080-repeat` and
  `core-perf-r3r4-vulkan-combined-1080-repeat`.
- Raising the cap to 60 Hz tested deferral independently of compaction in
  reversed order. The control and deferred route reached 39.46 and 39.52
  guest draws/s. GPU-engine time was 24.96 and 25.02 ms/draw. Process CPU
  was 15.03 and 20.14 ms/draw, with non-game CPU activity of 6.14% and
  10.65%. The higher-cap pair showed no throughput gain for deferral alone.
  Receipts use `core-perf-r3-vulkan-{materialize-control,defer}-1080-60hz`.
- The combined 60 Hz pair completed the same 1080p route. The control and
  combined candidate reached 39.16 and 39.75 guest draws/s at 25.12 and
  24.90 GPU-engine ms/draw and 18.64 and 18.12 process CPU ms/draw.
  Non-game CPU activity was 13.07% and 15.79%. The combined route again
  saved 40,796,160 raw bytes across two compact creations and superseded
  76.99 GB of logical tiled writes. This pair measured 1.5% higher guest
  cadence and 0.9% lower GPU-engine time per draw. Receipts use
  `core-perf-r3r4-vulkan-{control,combined}-1080-60hz`.

Keep both trials opt-in. The resolve fixture establishes a pass-level
GPU gain and the compact path establishes an allocation saving. The
1080p gameplay comparisons leave the 20% whole-frame GPU target open.
Hardware coverage is Windows AMD64. Linux, macOS, iOS and Xbox remain
unverified. Add native GPU timestamps for complete guest frame submissions
on both backends, with separate scopes for resolves, attachment transfers
and presentation work. Use the measured costs to rank the next backend
refactor and to select the draw clusters for the R11 native scene replay.

### 2026-11-30 · R1 frame timing and PM4 capture

- SDK patch 0116 separates execution diagnostics from the existing compilation
  trace. Opt-in Vulkan and D3D12 timestamps cover guest submissions, resolves,
  explicit attachment operations and guest-output preparation. Query slots
  retire after existing fences. The frame receipt lists its submission range,
  host clock, output extent, draw scale and shared Xenos swap ID. Frame GPU
  time sums complete submissions. Nested scopes are inclusive. Displayed
  frames require a separate presentation observation.
  [Vulkan query semantics](https://docs.vulkan.org/spec/latest/chapters/queries.html)
  · [D3D12 timing](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing)
- Shared Xenos frame markers count decoded packets, issued draws and copies,
  indirect dispatches, waits and requested index bytes. The same swap ID
  links those counts to native frame receipts. The song report aligns its
  window to the guest attempt and records timestamp coverage, drops and per-pass
  distributions. Windows thread samples identify running CPU time by thread
  name and creation time, with unobserved roles and partial lifetimes reported.
- The optional PM4 recorder captures 1–8 swap intervals with an 8 MiB packet
  budget. It preserves initial registers, bin state, stream addresses, offsets
  and visited packet payloads. A deterministic recorder fixture validates byte
  order, wrap, frame cutoff and budget exhaustion. Arbitrary scene replay also
  requires external guest memory, active shader and EDRAM/host resource state.
  The current trace is decoder input for preparing such a replay.
- The rebuilt 0106 fixtures provide the deterministic first-refactor case.
  Both APIs pass 12 single-sample and eight MSAA cases. All 3,768,320 tiled
  bytes match in the timed 720p case. Median resolve time fell 51.60% on
  D3D12 and 49.69% on Vulkan over nine alternating pairs of 64 resolves.
  Commands and hashes are in `out/performance/r1-fixtures/README.md`.
- Windows AMD64 Release and 12 focused CTest registrations passed. A clean
  replay applied all 88 SDK patches and matched the 38 files touched since
  patch 0112. The native Vulkan query fixture verified nested timestamp
  scopes, capacity drops and fence-safe reuse on the local GPU.
  The live SDK check stopped on existing edits in `src/gpu/xenos/CMakeLists.txt`.
  The docs checker still reports 13 errors tied to the missing Linux/macOS
  release plan.
- The matched Windows controls sampled *One Week* from song seconds 25–45
  with the 30 Hz guest cap. The 1080p profile has a 960×540 guest frontbuffer
  and 2× draw scale. The 720p profile has a 1280×720 frontbuffer and 1× scale.
  The size comparison includes that guest geometry and scale change.

  | Control | Complete GPU frames | GPU ms/frame p50 / p95 | Attachment ms/frame p50 | Resolve ms/frame p50 |
  | --- | ---: | ---: | ---: | ---: |
  | Vulkan FBO 1080p | 596 | 26.59 / 28.07 | 4.37 | 1.09 |
  | D3D12 RTV 1080p | 588 | 21.39 / 22.79 | 5.76 | 1.08 |
  | D3D12 RTV 720p | 577 | 13.58 / 15.37 | 1.81 | 0.53 |
  | Vulkan FBO 720p | 589 | 18.14 / 19.80 | 1.10 | 0.53 |

  Attachment and resolve columns sum each scope's spans per frame before
  taking the median. These are inclusive scopes. Each listed window had zero
  missing submissions or query drops and every sampled frame linked to PM4
  work counts. The 1080p routes each captured two live PM4 frames and passed
  the capture inspector. The D3D12 720p route continued through pause, resume
  and the verified Results screen. Individual receipts are under
  `out/shader-run/runs/r1-{vulkan-fbo,d3d12-rtv}-{1080,720}-a/`.
- The normalized 1080p Vulkan thread report attributes 5.32 CPU seconds to
  guest workers, 3.74 to the command processor and 1.22 to the guest main
  thread over 20 song seconds. The raw Windows names and per-thread identity
  remain in `out/performance/r1-tools/vulkan-1080-role-report.json`.
- Continuous frame diagnostics grew the raw log to tens of megabytes. The
  route driver now reads appended bytes and retains bounded checkpoint and
  pad records. It preserved the latest route evidence from a 50.59 MB log
  and averaged 0.91 ms per unchanged poll in the fixture. The first three
  controls used the previous full-file reader. CPU and system-load figures
  across that observer change require separate interpretation. See
  `out/performance/r1-tools/route-log-test.log`.
- The warm 1080p Vulkan observer pair used identical binaries, profile,
  tool hashes and shader cache seed. Both kept the 30 Hz cap. Timing off
  and on measured 29.85 and 29.90 guest draws/s, 26.87 and 27.13 GPU-engine
  ms/draw, and 17.12 and 8.07 process CPU ms/draw. Non-game CPU activity
  was 21.32% and 3.30%, so this pair cannot isolate CPU observer cost.
  Timing on produced 598 complete frames and 26.82/28.45 ms native
  p50/p95, close to the original Vulkan 1080p capture. Receipts are
  `out/shader-run/runs/r1-vulkan-fbo-1080-observer-{off,on}/`.

R1 meets the local baseline gate. Both backends have time-aligned 720p
and 1080p controls, with a deterministic synthetic resolve case. At 1080p,
explicit attachment transfers and clears are the largest instrumented
scope. Break them down by owner, pass and bytes as the first R4 follow-up.
The larger performance plan stays in progress. Full-scene PM4 replay needs
external guest/GPU resource state. Distinct displayed frame IDs, scheduler
waits, implicit load/store traffic and additional OS/device qualification
remain open.

### 2026-11-30 · M2 attachment work and replay inventory

- Reanalysis of the archived matched *One Week* windows splits each
  attachment timestamp against resolve timestamps within its submission.
  The table gives the median per-frame sum of attachment time overlapping
  a resolve and time outside resolve scopes. Scopes are inclusive.
  Implicit attachment traffic requires separate measurement.

  | Control | Complete frames | Overlapping resolve (ms/frame) | Outside resolves (ms/frame) |
  | --- | ---: | ---: | ---: |
  | D3D12 RTV 720p | 577 | 0.032 | 1.775 |
  | D3D12 RTV 1080p | 588 | 0.066 | 5.689 |
  | Vulkan FBO 720p | 589 | 0.036 | 1.061 |
  | Vulkan FBO 1080p | 596 | 0.070 | 4.304 |

  For R4, prioritize draw-time ownership transfers and pass boundaries
  when examining the remaining 1080p attachment cost. Resolve-contained
  attachment work accounts for a small share of the measured scope on both
  APIs. The input geometry and scale differ between the two resolutions.
  The split is recorded in `out/performance/m2-attachment/archive-scope-overlap.json`.
- SDK patch 0116 now records logical bytes for ownership transfers,
  resolve clears, depth preservation and compact prefix copies, by
  destination EDRAM base, pitch, format and guest samples. Vulkan records
  actual transfer-pass starts and render area, including reuse. Counts
  ride on the existing fenced spans and add no GPU queries. The report
  treats a span with several owners as one time sample and flags missing
  or duplicate owner rows. Byte coverage uses guest sample count and
  format at draw scale. Physical MSAA expansion, compression, implicit
  LOAD/STORE traffic and device residency still require native measurement.
- The live Windows controls used *One Week* song seconds 25–45 at 30 Hz
  with a 960×540 guest frontbuffer and 2× draw scale. Both routes completed
  and shut down cleanly. All frames linked to their PM4 work receipts,
  with zero missing submissions, query drops, or rejected owner batches.

  | Control | Complete frames | GPU ms/frame p50 / p95 | Attributed attachment spans | Transfer pass starts/frame |
  | --- | ---: | ---: | ---: | ---: |
  | D3D12 RTV | 559 | 20.93 / 21.91 | 7,826 | — |
  | Vulkan FBO | 596 | 25.72 / 27.69 | 8,344 | 21 |

  Both controls recorded 119.65 MiB of logical transfer destination and
  31.88 MiB of clear destination per frame. The color owner at tile 1232
  and depth owner at tile 1640 accounted for 99.90% of the transfer
  coverage. Tile 1640 accounted for all 56 stencil redraws per frame.
  Vulkan opened 10 passes for tile 1232, nine for tile 1640 and two for
  tile 0 per frame. The D3D12 route recorded 53.58% non-game CPU activity,
  versus 5.23% for Vulkan. Relative backend CPU cost requires a repeat
  at comparable system load. The normalized receipt is
  `out/performance/m2-attachment/live-attachment-controls.json`.
- A third route isolated patch 0113's bounded Vulkan transfer areas on
  the same build, profile and song window. The candidate captured 598
  complete frames and 8,372 attributed spans with zero rejected batches.
  Transfer and clear work held at 21 pass starts per frame, while the
  total pass area fell from 131.31 to 24.05 million pixels per frame
  (81.68%). Attachment time held at 4.37 → 4.38 ms/frame p50, and whole-frame
  GPU time moved from 25.72 to 26.42 ms/frame p50. Ordinary draw-pass
  restarts and physical attachment traffic still need direct
  counters. See `out/performance/m2-attachment/vulkan-bounded-comparison.json`.
- For R2, the archived combined Vulkan route reduced peak process private
  bytes by 53.0, 34.0 and 53.0 MiB across two 30 Hz pairs and the 60 Hz pair.
  Peak working-set deltas on those pairs were −8.6, +1.0 and −19.2 MiB.
  These are process measurements in the matched song windows. The existing
  compact fixture separately measures a 40 MiB full image and a 52.5 MiB
  growth overlap at 2×. Use fence-retained allocation peaks to evaluate
  further R2 backing changes. Segment migration and local video-memory
  residency still need separate measurements.
- For R11, the first two-frame capture on each backend now has a draw
  inventory with topology, index source and ordered replay packet positions. D3D12
  has 1,500 bin-eligible packets out of 1,504 visited, and Vulkan has 1,734
  out of 1,738. Tracking the captured writes to `RB_MODECONTROL` finds
  34 of each backend's 46 three-vertex auto-index rectangles in copy
  mode and 12 in color/depth mode. The 34 copy-mode packets agree with
  the live counters for those same swaps. The 12 rasterization packets
  share one inline shader pair and the same four surface states on both
  backends. The packet positions, shader hashes and target registers
  give a starting set for locating a pass to replay. The
  guest-side boundary still needs to tie these packets to draw purpose
  and resources before taking renderer measurements. Inventories and the
  mode check are in `out/performance/m2-attachment/`.
- The Windows AMD64 Release build rebuilt both native backend DLLs and
  staged them with the game. Thirteen focused CTest registrations passed.
  The 88-patch SDK stack replayed from the pin and matched the eight
  updated source files. The live patch audit stopped at existing local
  edits in `src/base/memory_posix.cpp`. Native parity reruns passed for
  Vulkan transfer area, Vulkan and D3D12 prefix copies, and Vulkan
  deferred resolves. The D3D12 prefix fixture used WARP with its debug
  layer. Linux, macOS and iOS Vulkan, and Xbox D3D12 remain unverified.
  Logs are in `out/performance/m2-attachment/`.

M2 has local prototype and gameplay evidence. Keep the R3 and R4 candidates
opt-in. Follow the sample-count transitions at EDRAM tiles 1232 and 1640
to find ownership work that can be avoided. R11 needs resource snapshots
for the identified draws before native replay timing and parity. Repeated
end-to-end gains and broader platform coverage remain promotion gates.

### 2026-11-30 · M3 draw preparation and command worker

- R5 extends SDK patch 0107. A ready draw submits the exact validated
  DMA index span and dirty vertex-fetch ranges in one residency request.
  Vulkan records that same index span before deferred upload hoisting
  for native and shader-read DMA modes. Converted and auto index paths
  retain their existing buffers. The Windows fixture was built from the
  production primitive and shared-memory code. It passed 16- and 32-bit
  index ranges, built-in DMA expansion, end-of-buffer alignment, indexed
  and converted fallback cases, overlap and retry. In its overlapping
  draw, one batch replaced two cold upload calls with three pages staged
  either way. The warm draw took one validity lock in place of two.
- R6 adds SDK patch 0117. Both backends reuse the derived viewport while
  its full key matches, including depth format, half-pixel mode, host
  scale and limits. Both also skip the duplicate rasterization predicate
  on the branch that already passed that check. Archived predicate-passing
  color/depth draw packets repeated the selected viewport registers in
  about 90% of cases. Including shader and color/mode state yields about
  62%. Those packet counts estimate reuse opportunities. The rebuilt
  D3D12 DLL passed 62 cached-versus-canonical field and invalidation
  checks. Nine alternating pairs with two million evaluations each
  reduced median cycles per viewport by 25.38% at 90% synthetic reuse
  and 7.52% at 66⅔% reuse.
- R7 adds SDK patch 0118. An empty command ring parks on its existing
  event. Active preparation retains the 5 ms poll to service backend
  completions, and the incomplete-packet path retains its 1 ms retry.
  The validated worker callback publishes active preparation before
  calling the backend, serializing it with completion of the previous
  generation. The null driver fixture disabled vblank, observed the
  idle wait, executed actual MMIO ring publication and writeback, and
  shut down cleanly. The frame and preparation fixtures passed 24
  assertions. Presentation and vblank cadence remain separate
  from this worker. Distinct display frames and drawable acquisition
  still need direct measurements before a presentation trial.
- R8 retains the existing trained guest PGO profile in both builds.
  The quieter Vulkan M2 control attributed 2.31 CPU seconds to guest
  workers, 2.13 to the command processor, 0.97 to the guest main thread,
  and 0.06 to observed audio threads over song seconds 25–45. The ring
  watchdog dominates the archived training block counts across boot
  and gameplay. The prior matched timer route increased CPU work, so
  timer and shader-event guest ring pacing remain opt-in. Preserve
  the audio clock and decoder path while collecting finer guest PC
  attribution.

Evidence is under `out/performance/m3-cpu/`. The three SDK changes
are shared across D3D12 and Vulkan draw paths and the Xenos worker.
Windows AMD64 is the native validation platform. Linux, macOS and
iOS Vulkan, and Xbox D3D12 remain unverified.

- The Windows AMD64 Release build passed 16 focused CTest registrations.
  The 90-patch stack replayed from the SDK pin and matched all 17 source
  and test files affected by the three patches and their owning contexts.
  The archived VMX fused-arithmetic fixture also passed its special-value
  and result comparisons. See `sdk-replay-final.log`, `ctest.log` and
  `r8-fma-fixture.log` under the M3 evidence directory.
- The six matched *One Week* captures used Windows AMD64, the Ultimate
  venue route without a power-up, 1280×720 at 1×, and song seconds 25–45
  at the 30 Hz cap. Both builds used the same guest PGO profile and
  cold application shader caches. Driver cache state was uncontrolled.
  The control used the same development directory and was replaced with
  the candidate after each run. All six completed the route with clean
  shutdowns and complete native timing.

  | Pair | Complete GPU frames | Process CPU ms/draw | Command worker CPU seconds | GPU ms/frame p50 | Non-game system CPU |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | Vulkan FBO, control first | 596 → 596 | 9.67 → 9.88 | 1.63 → 1.96 | 17.80 → 17.29 | 5.67% → 6.84% |
  | D3D12 RTV, control first | 598 → 593 | 6.67 → 7.33 | 1.35 → 1.47 | 14.48 → 13.85 | 2.70% → 6.48% |
  | Vulkan FBO, candidate first | 589 → 593 | 13.66 → 7.79 | 2.34 → 1.47 | 17.64 → 16.47 | 17.97% → 8.25% |

  The table reads control to candidate for every pair. Recorded cadence
  ranged from 29.42 to 29.91 draws/s. The Vulkan CPU direction reversed
  with the run order and system load. Retain prototype status for the
  measured CPU bundle. Promotion requires quieter repeats and isolated
  attribution for each candidate. Receipts are under
  `out/shader-run/runs/m3-*`, with a summary in
  `out/performance/m3-cpu/matched-results.json`.
- Two setup attempts are outside the pairs. The first timed out at
  loadout when whole-frame OCR missed the song title in a wide capture.
  The route now retries the right-hand song card at higher scale.
  The relocated executable then completed the route but selected the
  distributed-build discovery journal. The matched run staged both
  builds in the configured development directory and used a log budget
  large enough to retain startup and song-window receipts.
- The separate 64 MiB Vulkan upload snapshot trial used the candidate
  build and changed only the snapshot budget. Between two status samples
  inside the song window, it reused 800,744 pages and staged 21,395.
  It linked all 595 GPU frames to their PM4 receipts with zero drops.
  Against the recent 0 MiB candidate run, median GPU time fell from
  16.47 to 8.10 ms/frame and p95 from 18.03 to 8.80 ms. Issued draws
  averaged 751 → 814 per frame and guest cadence was 29.64 → 29.75/s.
  Process CPU rose from 7.79 to 9.05 ms/draw, peak private bytes rose
  49.27 MiB, and peak working set rose 60.34 MiB. Non-game system CPU
  was 8.25% → 7.78%. This single sequential comparison keeps the cache
  opt-in and puts it first for repeated GPU qualification. The six paired
  draw-preparation runs used 0 MiB. All seven completed at the same
  internal geometry and restored the rebuilt staged runtime. Logs are
  in `out/shader-run/runs/m3-vulkan-720-snapshot64/`.

### 2026-11-30 · M4 full-song measurement and platform checks

- Shader Run's `--full-song` keeps the verified Results checkpoint and
  omits the pause/resume insertion used by `--through-results`. It
  reports both a fixed song-clock interval and the uninterrupted route
  from enabled song controller to Results. The latter includes the
  finish transition and verifies the same guest attempt as the fixed
  interval. The guest steady-clock anchor correlates these boundaries
  with the process and GPU receipts. The archived paused R1 route is
  rejected by the uninterrupted-route selector.
- The Windows AMD64 Release build and eight focused CTest registrations
  passed. The offline analyzer covers checkpoint order, pause rejection,
  Results verification and full-route CPU time.
  The Xbox WindowsStore AMD64 SDK compile linked the current D3D12 and
  null Xenos providers with Clang 20.1.8 and Windows SDK 10.0.26100.
  `llvm-readobj` identified both outputs as AMD64 COFF. Native console
  execution remains open. An isolated Windows ARM64 compile of the
  production VMX fused helpers emitted NEON fused instructions. Full
  linking requires the MSVC ARM64 libraries. The local Ubuntu WSL image
  lacks Clang, CMake and Ninja. Native Linux and Apple validation remains
  open.
- Desktop hardware probes on the GTX 970 with driver 566.14 found
  D3D12 rasterizer-ordered views and Vulkan sample/pixel fragment
  interlock support. Backend execution remains a separate check.
  The pinned PresentMon 2.3.1 recorder opened an ETW session from the
  unrestricted host shell. The sandboxed probe returned access denied.
  Gameplay cadence, distinct displayed frames and rates above the
  supported 60 Hz guest cap remain open.
- Against a 16.67 ms GPU budget, 591 of 595 native Vulkan frames in
  the archived 64 MiB run fit the budget. The two archived 0 MiB
  candidate controls fit on 244 of 596 and 343 of 593 frames. All
  three used the 30 Hz guest cap. The budget check motivates the
  60 Hz capture and is saved in `archived-60-budget.json`.

Evidence and the local run inventory are under
`out/performance/m4-headroom/`. The repeated 0/64 MiB full-song
comparisons, 60 Hz and larger-scene captures, and quality-tier validation
remain open.

### 2026-11-30 · R5 upload-cache qualification preparation

- The matched analyzer now reports the 30 Hz and 60 Hz budget counts for
  complete GPU submission groups. It also reports deltas between cumulative
  Vulkan snapshot counters inside each measured window, keeping that sampled
  interval explicit. Disabled snapshots yield no page-counter sample. Native
  GPU budget counts and host display timing remain separate measurements.
- Reanalysis of the existing `One Week` 720p captures reproduced the 60 Hz
  GPU budget counts of 244/596 and 343/593 for the 0 MiB runs and 591/595 for
  the 64 MiB run. The enabled run reused 800,744 pages and staged 21,395
  between two samples about 10 seconds apart inside the 20-second window.
  Process GPU-engine time fell from 16.87 to 8.88 ms per draw against the
  adjacent 0 MiB run, while command-worker CPU rose from 1.47 to 2.00 s.
  The measured resolve, attachment and present-preparation scope medians
  were slightly higher in the enabled run. This leaves most of the GPU
  difference outside those measured scopes. Actual copy and barrier costs
  and upload bytes on the disabled path remain unmeasured.
- The Windows AMD64 Release build and six focused CTest registrations passed,
  including the snapshot and upload-hazard oracles and the matched analyzer.
  The archived comparison uses an older executable and shader-cache seed.
  The prepared run sequence seeds each cap on the rebuilt binary, then runs
  three alternating 0/64 MiB full-song pairs at 30 Hz and a 0/64 MiB pair at
  60 Hz. The 60 Hz driver can collect PresentMon host display timings on an
  ETW-authorized shell. Distinct guest content displayed still needs a
  presenter-to-guest generation link.

The normalized archive reports, test log and launch sequence are under
`out/performance/r5-snapshot-qualification/`. Live gameplay repeats and
display validation are pending. Keep the cache opt-in while those gates
remain open.

### 2026-11-30 · R4 surface transitions in captured PM4

- The PM4 inspector tracks the declared color and depth bindings, guest pitch
  and sample count at changed, bin-eligible draw states. It marks whether each
  register came from the initial snapshot, a visited packet or a write whose
  value needs external state. Replay seeds include the same state.
- Both archived 1080p captures produced 24 state rows across two swaps with
  zero omissions. At color tile 1232 and depth tile 1640, the rectangle
  sequences included changes from 960-pixel pitch at 1× to 480 at 4× and
  back, and from 480 at 2× to 240 at 4× and back. Native 2× backing can
  affect the latter family. The 1× to 4× guest transitions remain candidates
  for skipping preservation when subsequent draws prove a full overwrite.
- The PM4 tests and both archived inspections passed. Receipts are
  `out/performance/r5-snapshot-qualification/r4-{d3d12,vulkan}-1080-surface.json`.
  Physical samples, actual attachment use and the geometry's coverage of
  touched EDRAM rows remain open. Use the inventory to target the next
  scoped runtime capture.

### 2026-11-30 · R5 repeated Vulkan upload-cache gameplay at 30 Hz

- The full-song shader-cache seed and all six measured runs completed
  `One Week` to verified Results and shut down cleanly. The measured runs
  used one Windows AMD64 release runtime, Vulkan FBO, a 1280×720 guest
  frontbuffer at 1× scale, and the same shader-cache seed. Application
  cache input was matched. Driver cache state was uncontrolled. The paired
  order was 0/64, 64/0, 0/64 MiB. All full-song GPU frames linked to PM4.

  | Pair | Full-route GPU p50 (ms) | GPU p95 (ms) | Process CPU ms/draw | Peak working set (MiB delta) | Issued draws/swap change |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | 1 | 18.00 → 8.26 | 21.05 → 9.71 | 8.59 → 8.21 | +43.68 | +0.6% |
  | 2 | 17.34 → 8.29 | 21.49 → 9.87 | 8.64 → 8.49 | +62.10 | +2.3% |
  | 3 | 17.11 → 8.24 | 20.66 → 9.82 | 9.39 → 7.25 | +61.99 | +0.4% |

  The table reads 0 to 64 MiB. Median GPU reductions were 51.8–54.1%.
  In the two valid song-clock 25–45 s comparisons, both arms held about
  29.90 guest draws/s. Process CPU rose 0.70 and 1.31 ms/draw, respectively.
  Full-route CPU moves in the other direction, alongside lower background
  CPU on every enabled run and incomplete role samples. Use the narrower
  results for CPU overhead and keep attribution open. The full-route
  interval includes the finish transition to verified Results.
- An initial 30–150 s control and the third 64 MiB run had raw song-clock
  reversals. The analyzer still rejects those fixed windows. It now
  reports a verified full-song route from independent guest-clock anchors,
  preserving usable full-route measurements when the fixed window fails.
  The measured set used a fresh 25–45 s comparison after the initial
  rejection. Full-route evidence is in `qualified-30.json` under
  `out/performance/r5-snapshot-qualification/`.
- A one-run screen at 16 and 32 MiB reused the same build and warm seed.
  The 16 MiB fixed interval rewound near second 28, so the reanalysis
  compared all four budgets over the common 29–45 s interval. The 16 MiB
  arm ran at 29.06 guest draws/s. The other three ran at 29.87 draws/s.

  | Budget (MiB) | GPU p50 (ms) | GPU p95 (ms) | Process CPU ms/draw | Peak working set (MiB) |
  | ---: | ---: | ---: | ---: | ---: |
  | 0 | 18.15 | 19.99 | 7.69 | 3,136.0 |
  | 16 | 9.14 | 11.41 | 6.89 | 3,160.8 |
  | 32 | 8.24 | 8.90 | 9.88 | 3,165.7 |
  | 64 | 8.20 | 8.60 | 8.79 | 3,196.7 |

  In this screen, 32 MiB recovered nearly all of the 64 MiB GPU reduction
  at about 31 MiB lower peak process working set. Its higher CPU figure
  and the limited sampling warrant repeated full-song and deadline
  checks before selecting a budget. See `budget-screen.json`.

### 2026-11-30 · R5 60 Hz Vulkan output and display cadence

- Patch 0116 carries the observed guest swap ID with the Vulkan presenter
  image. Windows desktop GPU diagnostics record a QPC bracket around the
  native present. The PresentMon 2.3.1 mode keeps raw QPC timestamps and
  display observations. The analyzer counts host display events and
  successfully submitted guest generations independently, then reports
  reciprocal in-call matches. [PresentMon CSV definitions](https://github.com/GameTechDev/PresentMon/blob/v2.3.1/PresentMon/CsvOutput.cpp)
- On the rebuilt Windows release, a same-cap warm seed and the 0/64 MiB
  pair completed `One Week` at 1280×720 and reached verified Results.
  Native GPU and PM4 evidence was complete in both arms. In the 25–45 s
  window, issued draws per swap differed by −4.4%, and guest draws/s rose
  from 54.00 to 59.65. Across the full route, issued draws per swap differed
  by −0.4%.

  | Window | GPU p50 (ms) | GPU p95 (ms) | Host displays/s | Host display interval p95 (ms) |
  | --- | ---: | ---: | ---: | ---: |
  | Song seconds 25–45 | 17.88 → 7.17 | 19.07 → 7.63 | 54.10 → 59.65 | 33.35 → 16.70 |
  | Full route to Results | 17.49 → 7.26 | 20.92 → 7.81 | 54.30 → 59.40 | 33.35 → 16.70 |

  The table reads 0 to 64 MiB. Fixed-window process CPU moved from 13.00 to
  4.16 ms/draw, including guest main-thread CPU from 7.20 to 0.84 seconds in
  that interval. Background CPU also moved from 7.37% to 2.98%. The pair
  measures throughput under different guest draw rates. The 30 Hz fixed
  comparisons remain the control for the cache's CPU cost at a common rate.
- The driver records most ETW present starts after the Vulkan call bracket.
  Only 17 of 10,268 control and 20 of 11,205 enabled full-route display
  events matched in-call. The strict guest counts are lower bounds. Host
  display cadence is measured independently. Keep distinct displayed guest
  cadence open until a native presentation identity can be observed.
  The GTX 970 advertises `VK_KHR_present_id` and `VK_KHR_present_wait`.
  A future probe can test presentation completion separately from display
  timing. [Vulkan present-wait semantics](https://docs.vulkan.org/refpages/latest/refpages/source/vkWaitForPresentKHR.html)
- The Windows AMD64 release rebuilt Vulkan, D3D12 and null providers.
  Eleven focused CTest registrations passed. All 90 pinned SDK patches
  replayed and the 18 files touched by 0116 matched. The live SDK audit
  reports the existing local edit to `src/base/memory_posix.cpp`. The
  display capture is Windows desktop Vulkan only. Native validation on
  Linux, macOS, iOS, Xbox and Windows ARM64 remains open. Evidence includes
  `qualified-60.json`, `presentmon-cadence-60.json`, `ctest-display.log`
  and `sdk-replay.log` under `out/performance/r5-snapshot-qualification/`.

### 2026-11-30 · R5 1080p dense gameplay and Point Doubler

- A 0/64 MiB pair used Windows Vulkan FBO at 1920×1080, with a 960×540
  guest frontbuffer and 2× draw scale at the 30 Hz cap. Both arms started
  with empty application shader stores. Driver caches were uncontrolled.
  Both runs activated Point Doubler, reached verified Results and shut
  down cleanly. The fixed song-clock window was seconds 98–118. The bundled
  chart's densest 20 seconds starts near 98.8 s and contains 621 expert
  instrument or pitched vocal note starts, including simultaneous notes.
  See `chart-workload.json` for the local chart comparison.

  | Window | GPU p50 (ms) | GPU p95 (ms) | Process CPU ms/draw | GPU frames within 16.67 ms |
  | --- | ---: | ---: | ---: | ---: |
  | Song seconds 98–118 | 27.28 → 14.94 | 30.82 → 15.51 | 8.28 → 8.54 | 0/598 → 597/598 |
  | Full route to Results | 25.90 → 15.04 | 28.98 → 15.60 | 8.65 → 10.37 | 11/5,548 → 5,538/5,547 |

  The table reads 0 to 64 MiB. Fixed-window guest cadence was 29.90 and
  29.89 draws/s. Issued draws per swap differed by −0.6% in that window and
  by +0.04% across the full route. Peak process working set rose about
  35 MiB. The measured explicit attachment scope held at about 4.38 ms per
  frame in the fixed window, which makes it a larger share of the remaining
  GPU work. Prioritize the owner transitions under R4. GPU budget coverage
  motivates a 1080p throughput test. This pair used the 30 Hz title cap.
- The Windows Vulkan evidence supports continuing with the 64 MiB opt-in
  reference. Repeat 32 MiB under full-song and 60 Hz conditions before
  selecting a smaller budget. Shared-memory and constrained devices still
  need their own memory and deadline qualification. Native upload copy,
  barrier and pass-restart costs remain unmeasured. See `qualified-1080.json`
  and `ctest-final.log` under `out/performance/r5-snapshot-qualification/`.

### 2026-11-30 · R4 known-zero stencil transfer candidate

- The archived depth owner at tile 1640 incurred seven transfers and 56
  stencil redraws per frame on each API. Its two clear spans and seven
  transfer spans cover the byte equivalent of two and seven 408-tile
  ranges at 2× draw scale. The sampled depth clears use zero stencil.
  The observed stencil-writing rectangles use zero replacement and otherwise
  preserve zero. Their vertices read 84 bytes of external guest memory per
  draw. The PM4 capture omits those bytes, so it cannot establish complete
  draw coverage, including padded rows. Skipping full depth or color transfers
  remains open.
- SDK patch 0119 tracks zero stencil for full logical EDRAM tiles after
  recording a clear. It invalidates proof when an owner changes, a nonzero
  clear touches the tile, a draw can write nonzero stencil, or the cache
  resets. For a proven-zero depth-to-depth transfer, the 8-bit fallback
  retains its destination clear and depth draw and omits the stencil-bit
  redraws. Partial, unknown, or color-source ranges use the general path.
  Native stencil export and interlock paths stay on their existing routes.
  The trial defaults off and uses the same policy for D3D12 RTV and Vulkan
  FBO on supported SDK platforms. The owner report counts logical destination
  bytes covered by the skip. Vulkan also reports ordinary draw-pass starts
  and barrier-driven breaks at draw entry.
- On the Windows GTX 970, the native 2× capability probe passed the D3D12
  format checks and the Vulkan attachment and integer sampling gates.
  The native resolve fixtures matched legacy bytes for every selected sample
  in guest 2× with physical 2× and 4× backing, and guest 4×. Each comparison
  held physical backing fixed. This validates the resolve fixtures and
  leaves whole-game parity between physical sample modes open.
- The Windows AMD64 release built both native providers and the 13 focused
  CTest registrations passed. All 91 pinned SDK patches replayed, and the
  eight 0119 source files matched. SDK, build and sample fixture receipts
  are under `out/performance/r4-stencil/`. Linux, macOS, iOS, Xbox and
  Windows ARM64 runtime validation remain open.
- A deterministic fixture linked each new provider and called the shared
  production cache policy. Both passed 48 checks covering full and partial
  clears, aliases, wraparound, ownership transfers, potentially nonzero
  stencil writes, cache resets and the disabled fallback. Staged and SDK
  provider hashes matched. The fixture uses the production host allocator
  shim. Its first standalone D3D12 link without that shim hit a heap error.
  See `out/performance/r5-snapshot-qualification/known-zero-stencil-policy/run.log`
  and `staged-runtime-hashes.log`. The live SDK audit still reports the
  existing local `src/base/memory_posix.cpp` edit.

### 2026-11-30 · R4 Windows 1080p attachment comparisons

- The isolated driver under `out/performance/r4-attachment-milestone/`
  used `One Week` with no power-up on the Windows AMD64 GTX 970 release.
  Both arms held the 30 Hz guest cap, 960×540 guest frontbuffer, 2× draw
  scale, 1920×1080 output and compositor AA off. The first pairs used
  empty application shader stores and song seconds 29–45. Driver cache
  state was uncontrolled. The Vulkan stencil pair held the upload cache
  at 64 MiB. The Vulkan native 2× pair held it at 0 MiB. The D3D12 marker
  records the scaled extent and the Vulkan marker records the guest
  extent. The linked PM4 swap confirmed the guest extent on both APIs.

  | Backend and trial | GPU p50 (ms) | GPU p95 (ms) | Attachment p50 (ms) | Stencil redraws/frame | Issued draws/swap change |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | Vulkan FBO, stencil skip | 18.27 → 13.93 | 18.97 → 14.52 | 4.91 → 2.25 | 56 → 0 | +0.7% |
  | D3D12 RTV, stencil skip | 21.87 → 18.46 | 22.75 → 19.38 | 5.75 → 2.10 | 56 → 0 | −3.2% |
  | Vulkan FBO, native 2× | 25.66 → 25.20 | 26.58 → 26.24 | 4.39 → 3.57 | 56 → 56 | +4.3% |
  | D3D12 RTV, native 2× | 20.67 → 20.72 | 23.49 → 21.83 | 5.75 → 5.48 | 56 → 56 | +5.1% |

  The table reads off to on, with 478–479 complete GPU frames per arm,
  all linked to PM4. Both APIs reported effective physical 2× backing
  in the native 2× trial. Its attachment-time gain translated to a small
  whole-frame Vulkan change and a flat D3D12 median. Keep it opt-in while
  the live draw mix varies and cross-backing output parity is open.
- The stencil skip retained 17 transfer draws and 125,460,480 logical
  transfer destination bytes per frame. The skipped stencil work covered
  58,490,880 logical destination bytes per frame. Vulkan retained 21
  attachment-pass starts per frame, with about 46 ordinary draw-pass
  starts per frame in both arms. These counters establish saved stencil
  redraws. Physical memory traffic remains unmeasured.
- The reverse-order stencil repeat ran the enabled arm first and used
  each arm's previous shader-store output as its warm input. The four
  application shader stores matched byte for byte across all repeat arms.
  All four runs completed `One Week` to verified Results with the same
  500-point score. Full-route coverage includes the finish transition.

  | Backend | GPU p50 (ms) | GPU p95 (ms) | Attachment p50 (ms) | GPU frames within 16.67 ms | Issued draws/swap change |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | Vulkan FBO | 16.75 → 14.08 | 18.02 → 16.99 | 4.70 → 2.25 | 2,469/5,534 → 5,176/5,550 | −1.2% |
  | D3D12 RTV | 21.23 → 18.11 | 24.58 → 20.43 | 5.75 → 1.99 | 21/5,529 → 964/5,543 | −0.2% |

  The repeat's 29–45 s GPU median fell from 16.38 to 13.91 ms on Vulkan
  and from 22.05 to 18.63 ms on D3D12. D3D12's repeat held background CPU
  at about 4.4% in both arms during that window. Its full-route process
  CPU was 8.34 → 8.25 ms per draw. Vulkan's CPU readings varied with
  background load, so the Vulkan CPU effect remains open. Complete GPU
  frames in both reports linked to PM4. Actual 60 Hz delivery remains
  open because these runs used the 30 Hz guest cap.
- An independent offscreen Vulkan fixture matched every destination depth
  and stencil sample between the masked redraw and zero-source skip.
  It covered physical 1→4, 4→1, 2→4, 4→2 and the 1→4 emulated-2×
  write mask. Untouched samples, a rectangular cutout and nonzero
  stencil controls passed. The fixture uses independent shaders on
  D32 float/S8. The full-game route validates progress through Results.
  Exact parity in a deterministic replay of the production transfer
  path and native validation on other platforms remain open. The
  stencil skip and native 2× backing remain opt-in.
- The 0 MiB control from the Vulkan native 2× screen opened about 502
  ordinary draw passes per frame. The 64 MiB control from the stencil
  screen opened about 46. Both reported zero barrier breaks at draw
  entry. The screens ran separately. Test the pass-start gap in a direct
  0/32/64 MiB sequence under R5. The all-hit snapshot path returns before
  `VulkanSharedMemory::UploadRanges` would force a pass exit for an
  unhoisted upload. The draw path currently admits read-only hoisting
  on MoltenVK. Count active draw-pass exits at that upload call and
  classify the other pass exits before trials that change hoist eligibility.
- Evidence is under `out/performance/r4-attachment-milestone/`. The
  `*-fixed.json` and `*-full.json` files contain matched arm receipts,
  and `stencil-native/native.log` records the depth/stencil differential.
  The Windows AMD64 release build and all 13 focused CTest registrations
  passed again after the live runs. See `build-final.log` and `ctest-final.log`.

### 2026-11-30 · R4/R5 combined Vulkan 1080p gate

- The Windows AMD64 GTX 970 comparison held the release runtime, Ultimate
  `One Week` venue route, 30 Hz cap, 960×540 guest frontbuffer at 2× draw
  scale, compositor AA off and no power-up constant. The four arms use
  0 or 64 MiB upload snapshots with stencil skip off or on. All six
  application shader inputs matched byte for byte. The source preparation
  journals matched their recipe and completion data. Driver cache state
  was uncontrolled.
- The first block ran uninterrupted to Results in all four arms with the
  same 500-point score. All 5,546–5,550 complete GPU frames per arm linked
  to PM4. Full-route metrics include the finish transition.

  | Configuration | GPU p50 (ms) | GPU p95 (ms) | Attachment p50 (ms) | Ordinary draw passes/frame | Peak process working set (MiB) |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | Control | 25.56 | 28.41 | 4.39 | 516.71 | 3,156.37 |
  | 64 MiB cache | 14.79 | 15.39 | 4.40 | 51.39 | 3,193.94 |
  | Stencil skip | 22.50 | 25.72 | 2.02 | 493.57 | 3,154.65 |
  | Both | 12.34 | 12.95 | 2.03 | 51.36 | 3,193.34 |

  The combined median fell 51.72%. The cache saved 10.77 ms with stencil
  skip off and 10.16 ms with it on. Stencil skip saved 3.06 ms at 0 MiB
  and 2.45 ms at 64 MiB. The gains largely persisted together. The 0.61 ms
  difference from the sum of the isolated median savings includes run
  variation. Issued draws per swap differed by −1.7% between the control
  and the combined run.
- With the cache, ordinary draw-pass starts fell by about 90%. Both
  64 MiB arms reported about 97% page reuse between their first and
  last full-route snapshot counter samples. Stencil skip removed all 56
  steady gameplay redraws per frame in both budget arms. The counters
  measure logical work and leave physical bandwidth and pass-exit
  attribution open.
- The combined run fit the 16.67 ms GPU budget in 5,547/5,549 frames,
  compared with 11/5,550 for the control. PresentMon GPUBusy p50 moved
  from 26.11 to 12.96 ms in the same full-route window. DisplayedTime p95
  was about 33.38 ms in both arms, consistent with the 30 Hz cap. Actual
  1080p delivery at 60 Hz and distinct displayed guest generations
  require their own capture.
- The subsequent two blocks changed arm order and stopped after completing
  the fixed song window. All 12 arms returned cleanly. Song seconds 29–45
  held 29.87–29.93 guest draws/s across the three blocks. All sampled GPU
  frames linked to PM4.

  | Block | Control GPU p50 (ms) | Cache GPU p50 (ms) | Stencil GPU p50 (ms) | Both GPU p50 (ms) | Combined reduction |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | 1 | 26.34 | 14.62 | 23.30 | 12.28 | 53.4% |
  | 2 | 25.48 | 14.86 | 22.90 | 12.32 | 51.6% |
  | 3 | 25.93 | 14.90 | 22.40 | 12.38 | 52.3% |

  Adding stencil skip to the cache saved 2.34–2.54 ms in the matched
  windows. The combined GPU p95 was 12.77–12.87 ms, down from
  26.56–27.45 ms. Combined process CPU changes versus control ranged
  from −0.39 to +0.43 ms/draw while background CPU varied. Peak private
  bytes rose 32–44 MiB in the matched windows and 38 MiB across the
  full route. The full-route peak process working set rose about 37 MiB.
  Physical GPU residency and audio or input deadline attribution remain
  open. See `matrix-30-fixed.json` and `matrix-30-full.json` under
  `out/performance/r4-r5-combined/`.
- A separate warmed full-song pair compared the archived `950444a5`
  release with the current release using both candidates. Recorder flags,
  execution directory, content, profile and guest cap matched. Each build
  used its own successful shader-store seed. The archive predates native
  GPU timestamps, so both runs used PresentMon 2.3.1 and process sampling
  with native GPU timing disabled. Both completed `One Week` to verified
  Results. The staged current runtime was backed up, restored and verified
  by file hash before running its comparison arm.

  | Full-route metric | Frozen release | Current with both |
  | --- | ---: | ---: |
  | PresentMon GPU busy p50 (ms) | 26.48 | 13.03 |
  | PresentMon GPU busy p95 (ms) | 29.75 | 13.65 |
  | Summed GPU-engine time (ms/guest draw) | 28.20 | 13.95 |
  | Process CPU (ms/guest draw) | 11.43 | 8.25 |
  | Non-game system CPU | 10.22% | 3.46% |
  | Peak process working set (MiB) | 3,151.51 | 3,191.51 |
  | PresentMon DisplayedTime p95 (ms) | 33.37 | 33.37 |

  The external pair measured a 50.8% reduction in median GPU busy time.
  The CPU difference includes the trained profile in the current build and
  different background load. Treat this as one cumulative runtime
  comparison. Native per-frame GPU and PM4 receipts against the frozen
  release need a diagnostics backport. See `frozen-950444a5-external.json`.
- The local combined performance gate passes. Both features remain opt-in
  for release while the 32/64 MiB budget, 1080p60 delivery, production
  stencil replay parity and wider device coverage are open.
  The Windows AMD64 release build and 13 focused CTest registrations
  passed after the frozen comparison. See `build-final.log` and
  `ctest-final.log` under the same evidence directory.

### 2026-11-30 · R5 Windows Vulkan 1080p60 cache budget gate

- The Windows AMD64 GTX 970 release ran the Ultimate `One Week` venue
  route through verified Results at the 60 Hz cap, with no power-up.
  All arms held Vulkan FBO, the 960×540 guest frontbuffer at 2× draw scale,
  compositor AA off and known-zero stencil skip on. The measured arms
  copied one successful 60 Hz shader seed. Binary, content, profile and
  application shader input hashes matched. Driver cache state was
  uncontrolled. Pair order was 32/64, 64/32, 32/64 MiB.

  | Pair | GPU p50 (ms) | GPU p95 (ms) | Host displays/s | Host display interval p99 (ms) | Peak working-set delta (MiB) |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | 1 | 12.41 → 12.35 | 12.99 → 12.96 | 55.30 → 59.45 | 50.00 → 16.76 | +33.26 |
  | 2 | 12.31 → 12.38 | 12.98 → 13.05 | 59.50 → 59.59 | 16.71 → 16.77 | +29.72 |
  | 3 | 12.32 → 12.31 | 13.03 → 12.94 | 59.58 → 59.59 | 16.72 → 16.76 | +37.08 |

  The table reads 32 to 64 MiB over each full route, including the finish
  transition. Every timed GPU frame linked to PM4. GPU budget coverage
  at 16.67 ms was 99.87–99.98% in the enabled runs. The 32 MiB arm saved
  30–37 MiB peak working set and 33–38 MiB peak private bytes across the
  pairs. Sampled page reuse was 96.44–96.57% at 32 MiB and 97.01–97.20% at
  64 MiB. CPU direction changed across pairs as background load varied.
- The first 32 MiB route had a 3.62-second gap between GPU frame markers
  and a 3.61-second guest draw interval. Its fixed 29–45 s report rejected
  a stalled song-clock probe interval. The full route remained valid.
  The other five enabled runs all delivered 59.50–59.69 host displays/s
  in their valid 29–45 s windows, with all measured GPU frames inside
  16.67 ms. The long gap did not repeat in the next two 32 MiB runs.
  The available samples leave the wait source open.
- The 0 MiB reference used the same stencil setting and warm input. The
  full route measured 22.22 ms GPU p50, 25.36 ms GPU p95, and 44.33 host
  displays/s. Only 0.32% of GPU frames fit 16.67 ms. The valid 29–45 s
  window measured 45.24 guest draws and host displays per second, with
  22.96 ms GPU p95. The cache-off arm delivered fewer guest updates.
  Its higher CPU per draw is a throughput observation.
- All seven arms reached the same verified 500-point Results and
  reported zero process-lifetime audio queue starvation. PresentMon
  counted host displays independently. The strict in-call join matched
  only 0.15–0.86% of present rows, so it gives lower bounds for distinct
  displayed guest generations. Input deadline attribution remains open.
- Reanalysis of the previously identified dense chart window at song
  seconds 98–118 succeeded for all seven arms. Every timed GPU frame in
  the enabled runs fit 16.67 ms, with GPU p95 of 12.43–13.04 ms. The 0 MiB
  reference had 25.48 ms GPU p95 and 44.60 host displays/s. The first
  32 MiB run had 58.04 displays/s there. The other five enabled arms
  reached 59.55–59.70 displays/s. The issued draw mix and system load
  varied across pairs.
- Use 32 MiB as the local opt-in budget for this renderer and workload.
  It recovered the measurable GPU gain with less process memory.
  Keep both features opt-in for release while default-AA, production
  stencil parity, varied content and other device classes are qualified.
  The current Windows AMD64 release build and all 13 focused CTest
  registrations passed. Evidence is in `out/performance/r45-vulkan-1080p60/`
  under `budget-1080p60-full.json`, `budget-1080p60-fixed.json`,
  `budget-1080p60-reanalysis.json`, `build-final.log` and `ctest-final.log`.

### 2026-11-30 · R4 production stencil transfer replay

- A temporary bounded diagnostic build captured two 1080p gameplay swaps
  on each Windows backend in the same `One Week` venue fixture. Every
  swap recorded the six stencil rectangle draws and seven proven-zero
  transfers at tile 1640. The 12 ordered CPU-authoritative 84-byte vertex
  payloads and normalized transfer sequences matched across APIs. The
  transfer range was tiles 1640–2047, with six distinct key and rectangle
  pairs. The viewport and vertex bounds left 4–8 bottom rows outside the
  draw geometry. The 1× and 2× rectangles also left most of the transferred
  height untouched. Those observations preserve the requirement to keep
  transferring depth.
- The Windows Vulkan replay reproduced an existing error in the pinned
  fallback. A depth-to-stencil-bit shader read the stencil aspect, but
  only selected a value for the discard test if a depth sample was present.
  This shader binds only stencil. Its eight draws wrote all stencil bits,
  producing `0xFF` from a zero source in the fixture. Patch 0119 now
  supplies the sampled stencil value to the bit test. The correction is
  specific to Vulkan depth-source stencil-bit transfer shaders. D3D12
  uses its separate implementation.
- The replay fixtures link the production ownership and transfer routines.
  They recreate the captured keys, scaled rectangles and physical
  backing, seed deterministic depth and stencil canaries, and read all
  destination samples after separate skip-off and skip-on submissions.
  This validates the captured transfer shapes and controlled fallback
  cases. Full guest frame replay requires the other scene resources.
- The D3D12 replay passed 17 cases. All six captured cases matched
  17,049,600 physical sample pairs, or 136,396,800 depth and stencil
  bytes, with nine transfer draws reduced to one per case. Eleven
  synthetic cases covered native and emulated sample backing, nonzero and
  partial clears, aliased ranges, cutouts and preserved host-depth inputs.
  The nonzero, partial and aliased cases kept the full fallback.
- Vulkan reproduced the original failure with the pinned shader generator.
  The corrected Release objects passed all six captured shapes, matching
  16,711,680 transferred and 337,920 outside depth and stencil sample
  pairs. Sixteen synthetic off/on comparisons also passed, covering
  native and emulated 2× backing, nonzero stencil, mixed partial clears,
  ownership aliases and resolve cutouts. Pinned SPIR-V validation passed
  all 55 generated modules, including 21 depth-to-stencil-bit variants
  checked for the bit test and conditional discard.
- The temporary capture code was removed. The final Windows AMD64
  release build and 16 focused CTest registrations passed. The first
  relink attempt hit a runtime DLL lock during a native fixture and the
  serialized retry passed. All 91 SDK patches replayed from the pin, and
  all eight source files owned by 0119 matched the working SDK. Native
  Linux, macOS, iOS, Xbox and Windows ARM64 runtime validation remain open.
- A reversed 1080p Vulkan gameplay pair used the corrected release,
  the 64 MiB upload cache and the 30 Hz cap. Both runs cleared the
  29–45 s window at 29.94 draws/s, with 479 complete GPU frames per run.
  With the skip enabled, median GPU time moved from 18.42 to 13.77 ms
  and p95 from 18.95 to 14.33 ms. Attachment time moved from 7.16 to
  2.25 ms and stencil redraws from 56 to zero per frame. The enabled run
  issued 5.27% more guest draws per swap. This is a single fixed-window
  check. Earlier Vulkan stencil and combined results used the original
  fallback. Refresh the full-song and 60 Hz results before promotion.
  The skip remains opt-in. See `r4-fallback-fixed-vulkan-fbo-stencil-fixed.json`
  under `out/performance/r4-attachment-milestone/`.
- Evidence is under `out/performance/r4-production-stencil/`. Inputs are
  `capture-d3d12.json` and `capture-vulkan.json`. Native receipts are
  `d3d12/captured-native.log`, `vulkan/native-legacy.log`,
  `vulkan/native-final.log` and `vulkan/spirv-final.log`. The native
  fixture directories contain the build scripts and replay recipes.

### 2026-11-30 · R5 Vulkan draw-pass exit attribution

- Patch 0120 adds a reason to the operation that ends an ordinary Vulkan
  draw pass. It uses the existing timing opt-in and classifies passes by
  their begin site. It reports shared-memory upload, draw-entry barrier,
  draw-target change, attachment work, texture work, submission end and
  other call sites separately. The upload reason counts the unhoisted
  copy path only when it closes an active ordinary draw pass. Existing
  pass reuse, barriers and uploads follow the same order.
- The matched analyzer reports the exit counts and their sample count
  independently of the existing pass-start totals. Its regression test
  covers available zero counts and mixed captures with older receipts.
  All 92 SDK patches replayed from the pin and the five Vulkan files
  touched by 0120 matched the working SDK.

### 2026-11-30 · R4/R5 corrected Windows Vulkan 1080p60 comparison

- Four full-song arms used the same Windows AMD64 GTX 970 release, Ultimate
  `One Week` venue fixture, 60 Hz guest cap and 960×540 frontbuffer at 2×
  draw scale. The isolated profile left AA at the desktop default. Native
  2× backing and the compositor AA pass were both off in all four receipts.
  The shader stores matched byte for byte and the preparation recipe and
  completion data matched across the two warm seeds. Driver cache state was
  uncontrolled. Each run reached verified 500-point Results and shut down
  cleanly. Audio telemetry showed zero process-lifetime starved frames.

  | Cache / stencil skip | GPU p50 (ms) | GPU p95 (ms) | GPU frames within 16.67 ms | Host displays/s | Draw passes/frame | Upload exits/frame | Peak working set (MiB) |
  | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
  | 32 MiB / off | 17.05 | 17.68 | 18.85% | 55.04 | 53.86 | 27.87 | 3,173.52 |
  | 32 MiB / on | 12.37 | 13.01 | 99.97% | 59.63 | 53.67 | 27.55 | 3,169.95 |
  | 0 MiB / on | 22.72 | 25.87 | 0.33% | 43.54 | 505.44 | 479.44 | 3,164.51 |
  | 64 MiB / on | 12.51 | 12.97 | 99.98% | 56.44 | 50.45 | 24.44 | 3,202.29 |

- All 40,566 timed GPU frames linked to PM4 and had exactly one exit per
  recorded ordinary pass start. At common stencil settings, the 32 MiB
  cache removed 94.3% of upload-triggered exits, accounting for the drop
  of about 452 pass starts per frame. Attachment exits held near 22 per
  frame and texture exits near three. The captures measure command and
  pass counts. Physical traffic and per-page producer attribution remain
  open. At 32 MiB the stencil skip cut median attachment time from 6.54
  to 2.02 ms and removed about 56 redraws per frame while ordinary pass
  counts stayed similar.
- In the 29–45 s window, GPU p95 was 17.45, 12.87, 23.42 and 12.74 ms
  in table order. Both cache-enabled stencil-skip arms met the GPU budget
  for every timed frame in this window. Song seconds 98–118 ran at
  59.70 host displays/s and 13.22 ms GPU p95 with 32 MiB and skip on,
  versus 41.59 displays/s and 26.20 ms p95 with cache off and skip on.
  The 32 MiB stencil-off and 64 MiB arms failed the dense window's
  song-clock continuity check. All four checkpoint-aligned routes passed.
- The 64 MiB arm used another 32.34 MiB of peak working set and saved
  3.11 upload exits/frame versus 32 MiB with skip on. GPU timing was close.
  The strict PresentMon QPC join linked 0.12–0.48% of full-route rows to a
  guest generation, so the observed display rates describe host displays.
  System CPU load and delivered guest draw cadence varied across arms.
  Keep 32 MiB as the local opt-in reference and retain both opt-in gates
  for release.
- The longest native frame gaps were 3.27 s at 32 MiB with skip off and
  2.55 s at 64 MiB with skip on. Each overlapped multi-second guest draw,
  GPU command and presenter spans. The host samples around the 32 MiB
  gap reported 100% busy, while the 64 MiB gap occurred at 8–19% busy.
  Reanalysis of the earlier 3.62 s gap found the same overlapping roles.
  Establish the first blocking call with scheduling and wait data under
  R7. Group upload pages by consumer under R5 before a residency trial.
  A broader upload-hoisting trial also needs proof that translated vertex
  fetches stay inside the ranges the current hazard tracking declares.
- Evidence is under `out/performance/r45-vulkan-pass-exits/` in
  `r45exits60-full.json`, `r45exits60-fixed.json`, the valid `*.dense.json`
  reports and `frame-gaps.json`. The Windows AMD64 release build and all
  16 focused CTest registrations passed. Records are in `build-final.log`,
  `ctest-final.log` and `sdk-replay.log`. The production fallback and
  instrumentation still need native coverage on the other Vulkan hosts
  and Windows ARM64. This block used one song and no power-up effect.

### 2026-11-30 · R5 D3D12 exact upload snapshots

- Patch 0121 shares patch 0101's exact-byte cache and staging policy with
  D3D12. A whole-page match avoids staging and copy recording. A miss
  stages the exact private bytes used for later comparisons. Write watches
  are armed before the comparison. GPU writes and cache invalidation
  discard stale snapshots. A failed upload rolls back page validity and
  retains the exact snapshots of any already recorded copies for retry.
  An exception during command recording also clears snapshots because
  some staged bytes may have no recorded copy.
  Each backend retains its native buffer state, barriers and submissions.
  The D3D12 budget accepts 0–128 MiB and defaults to 0.
- The native GTX 970 fixture linked the release D3D12 and shared objects.
  All four combinations of snapshot off/on and committed/tiled backing
  passed native mirror readback. The unchanged three-page refresh recorded
  12,288 → 0 copy bytes and a final-byte mutation 12,288 → 4,096 bytes.
  Real GPU overwrite, CPU invalidation, cache clear, full invalidation,
  staging immutability and retry after a partial upload passed.
  The hardened fixture injected an exception after the first 4,096-byte
  copy was recorded. The retry staged both pages and native readback
  matched on committed and tiled resources.
- Two alternating comparisons used the D3D12 RTV path on the GTX 970,
  `One Week` Ultimate venue with stencil skip on, a 960×540 frontbuffer
  at 2×, desktop AA disabled, and the same warm application shader seed.
  The GPU and process results use song seconds 25–50 at a 30 Hz cap.
  The upload deltas use the 10–20 s counter span inside each window.

  | Pair, 0 → 32 MiB | GPU p50 (ms) | GPU p95 (ms) | Pages staged/swap | Process CPU (ms/draw) | Peak working set (MiB) |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | Control first | 18.43 → 10.64 | 19.54 → 11.20 | 3,028 → 93 | 7.56 → 8.03 | 1,244.79 → 1,261.71 |
  | Candidate first | 17.43 → 11.19 | 18.39 → 12.20 | 2,747 → 98 | 10.98 → 10.74 | 1,243.30 → 1,267.86 |

  All 2,991 timed GPU frames linked to PM4. Guest cadence held at
  29.88–29.93 draws/s. The enabled runs issued 1.3–2.9% fewer draws per
  swap. Staged pages fell 96.4–96.9% and every enabled frame fit the
  16.67 ms GPU budget in these windows. The CPU change differed by pair
  and system activity varied. The table establishes the improvement in
  GPU time and logical staged payload for this workload.
- A separate 60 Hz pair used a fresh common shader seed and ran the
  same route through verified 500-point Results. Both arms had complete
  native GPU and PM4 receipts. The table covers the entire route,
  including the finish transition.

  | Metric | 0 MiB | 32 MiB |
  | --- | ---: | ---: |
  | GPU p50 / p95 (ms) | 17.06 / 19.83 | 9.47 / 9.98 |
  | GPU frames within 16.67 ms | 4,206 / 10,301 | 11,052 / 11,053 |
  | Staged pages per sampled swap | 2,791.73 | 100.72 |
  | PresentMon host displays/s | 55.63 | 59.26 |
  | Host display duration p99 (ms) | 33.37 | 16.73 |
  | Peak working set (MiB) | 1,310.20 | 1,314.79 |
  | Peak private bytes (MiB) | 2,228.75 | 2,247.39 |

  Song seconds 25–50 gave 56.87 → 59.40 host displays/s and
  18.05 → 9.93 ms GPU p95. The enabled full-song run issued 1.8% more
  draws per swap. Background CPU fell from 15.83% to 6.63%, and the
  measured CPU difference includes the workload and host load changes.
  PresentMon supplies host display observations. Exact guest-generation
  attribution remains open. Keep the D3D12 cache opt-in for broader
  content, sample backing, device and platform qualification. The matched
  gameplay receipts precede the exception-only rollback hardening.
- The Windows AMD64 Release build and 17 focused CTest registrations
  passed. On the final build, the Windows Vulkan FBO smoke route at
  32 MiB covered song seconds 25–50 with 748 timed frames linked to PM4.
  Its sampled counters recorded 1,743,685 page reuses and 59,431 staged
  pages. The Xbox UWP AMD64 D3D12 provider compiled in the Store shell.
  Xbox gameplay, Windows ARM64, and native Vulkan on Linux, macOS and
  iOS remain open. All 93 SDK patches replayed from the pin and the 11
  touched SDK paths matched the working tree. Evidence is in
  `out/performance/r5-d3d12-snapshots/`, including `r5d3d12-fixed.json`,
  `r5d3d1260-full.json`, `r5d3d1260-cadence.json`, `native-upload-final.log`,
  `build-final.log`, `xbox-provider-retry.log`, `vulkan-regression.log`,
  `ctest.log` and `sdk-replay.log`.

### 2026-12-02 · Windows R4/R5 upload and stencil qualification

- The Windows AMD64 release build and all 17 focused CTest registrations
  pass. The comparison uses a GTX 970 and a 960×540 guest frontbuffer at
  2× draw scale. Each pair compares 0 MiB and stencil skip off with 32 MiB
  and stencil skip on. Pair order alternates within each provider. The
  content, AA, guest cap and warm shader input are held fixed in each pair.
- The shader runner permits a common warm seed across stencil-skip flags.
  The flag affects internal transfer draws and leaves guest shader recipe
  compatibility intact. Independent D3D12 warm-up runs had identical
  portable shaders and normalized preparation receipts but differed in
  370 of 413 native PSO blob payloads. Both measured arms therefore copy
  the same native and portable shader inputs. Driver cache state is
  uncontrolled.
- In the default-AA pairs, the native 2× backing and compositor AA pass
  were both off. Both native 2× pairs confirmed physical backing and
  Point Doubler activation. The FXAA route confirmed the setting at boot,
  settings readback and creation of the gamma-luma and FXAA helper
  pipelines. Actual post-effect dispatch was unobserved. Arrows read
  from control to candidate.

  | Provider and fixture | GPU p50 (ms) | GPU p95 (ms) | Host displays/s | Audio-starved quanta |
  | --- | ---: | ---: | ---: | ---: |
  | D3D12 RTV, *One Week*, default AA, 60 Hz | 20.73 → 9.46 | 23.22 → 9.98 | 47.35 → 59.36 | 0 → 6 |
  | Vulkan FBO, *One Week*, default AA, 60 Hz | 26.81 → 12.38 | 30.08 → 13.07 | 36.76 → 59.59 | 0 → 0 |
  | D3D12 RTV, *One Week*, native 2× and Point Doubler, 30 Hz | 20.57 → 11.37 | 22.91 → 12.25 | 29.87 → 29.90 | 0 → 0 |
  | Vulkan FBO, *One Week*, native 2× and Point Doubler, 30 Hz | 26.24 → 11.91 | 29.21 → 12.69 | 29.90 → 29.89 | 0 → 0 |
  | D3D12 RTV, *Death on Two Legs*, FXAA, 30 Hz | 19.92 → 11.03 | 22.68 → 11.81 | 29.85 → 29.87 | 0 → 0 |

- All ten full-song arms reached verified 500-point Results and
  collected 74,330 complete GPU frames linked to PM4. Full-song GPU
  medians fell 44.6–54.6%. Both default-AA pairs delivered more host
  displays and guest draws per second. Within the dense 30 Hz windows,
  native 2× used song seconds 98–118 and D3D12 FXAA used seconds
  205–225. Guest draws stayed within 0.06/s across arms and GPU medians
  fell 47.6–54.8%. All candidate GPU frames in those dense windows fit
  the 16.67 ms budget.
- The shorter Vulkan FXAA comparison used *Death on Two Legs* seconds
  29–45 at 30 Hz. GPU p50/p95 fell from 25.73/26.90 to 12.20/13.08 ms.
  Host displays held at 29.87 → 29.88/s, issued draws per swap fell
  3.5%, and both runs logged zero audio-starved quanta before shutdown.
  All 478 timed candidate frames fit the 16.67 ms budget, compared
  with zero of 478 control frames. This window ended during gameplay.
- The first D3D12 default-AA candidate starvation warning
  coincided with a 92.75 ms guest draw gap, 125.20 ms GPU marker gap and
  83.33 ms display gap. The bracketing GPU frames took 9.72 and 9.91 ms.
  Non-game CPU reached 56.1% in the nearby host sample. The cause
  remains open. A targeted repeat captured song seconds 85–105 at the
  same 60 Hz setting. Its only starvation warning recorded five quanta
  (26.7 ms) in the menus, about 20 seconds before active gameplay.
  The original mid-song warning did not recur through second 105.
- The first Vulkan native 2× control exited before Results. The initial
  FXAA runs stopped during warm-up. Qualification resumed on 2026-12-02
  with a release rebuild from the same source revision and fresh warm
  seeds for each resumed pair. The Vulkan FXAA full-song attempt was
  stopped and replaced with a shorter matched window. Partial captures
  are retained outside the paired results.
- Keep the combination opt-in. The combined trials cover one GPU
  and driver, and the 30 Hz windows establish GPU headroom. Audio
  continuity, wider device and driver coverage, GPU residency and
  attribution of distinct displayed guest frames remain open.
- Harnesses and paired summaries are under
  `out/performance/windows-upload-stencil-qualification/`.

### 2026-12-02 · Windows 60 Hz frame gaps and audio starvation

- This check uses the available Windows x64 GTX 970 host. The archived
  D3D12 mid-song warning fell inside an 80.88 ms guest draw. Native GPU
  markers were 125.20 ms apart and the host display gap was 83.33 ms.
  The adjacent GPU frames took 9.72 and 9.91 ms.
- The D3D12 repeat's menu warning lined up with a 76.74 ms guest UI poll
  and a 70.58 ms command-ring-empty wait. The native GPU marker and
  display gaps were 77.56 and 50.00 ms. The adjacent GPU frames took
  6.67 and 6.37 ms. Nearby host samples were fully busy, with non-game
  CPU using 29.31% and 75.81% of sampled capacity. Those samples cannot
  resolve the Windows thread that ran or waited inside the gap.
- The audio counter counts empty pulls from primed streams. A later
  successful submission emits the rate-limited cumulative warning.
  Its timestamp follows the first empty pull and records submission recovery.
  An earlier D3D12 1080p60 full song with both options enabled logged
  zero starved quanta. The two warning episodes establish intermittent
  stream starvation. Whether the options change its incidence remains open.
- Two D3D12 RTV captures used the same Windows x64 Release runtime, warm
  shader seed, default AA, *One Week*, 1080p internal resolution and 60 Hz
  cap. Each ran through the menus and song second 45. In the matched
  29–45 s interval, GPU p50/p95 were 21.49/22.55 ms on the control and
  9.44/9.87 ms with 32 MiB and stencil skip. Host displays were
  45.12 → 59.19/s and display interval p99 was 33.37 → 16.71 ms.
  The control logged zero starved quanta. The candidate logged five
  (26.7 ms) at its only warning, during the post-title menu transition.
- The reproduced deficit coincided with an 86.21 ms GPU marker gap,
  85.59 ms guest UI poll and 66.66 ms host display interval. Windows
  recorded the audio worker waiting 64.62 ms in the ready queue after
  it woke. The guest main and GPU command threads had individual ready
  delays of 73.55 and 67.92 ms. The SDL audio thread continued waking
  approximately every 10 ms.
- Four D3D background threads in the game process accounted for
  287.14 core-ms, 83.3% of the four logical CPUs' time over the gap.
  Their stacks entered `D3D12Core.dll`. An in-gap stack also entered
  NVIDIA's `nvwgf2umx.dll`. DPC and ISR execution together accounted
  for 4.67 core-ms. This identifies CPU contention from D3D runtime and
  driver background work as the immediate cause of the reproduced
  menu starvation. The exact private call and its trigger remain open.
- The candidate's three largest gameplay GPU marker gaps in the short
  capture were 64.73–66.11 ms. Their adjacent GPU frames took
  9.15–9.42 ms. In each gap the GPU command thread blocked for
  54.82–56.48 ms in `WriteFile` through the synchronous log sink.
  Return addresses in the measured D3D12 binary identify the PM4,
  attachment and GPU timestamp log messages. These gaps include
  diagnostic overhead. The original mid-song warning and the historical
  Vulkan multi-second gaps lack scheduler traces. Distinct displayed
  guest-frame attribution remains open.
- The lower-overhead repeat kept the candidate, shader seed, 60 Hz cap,
  route and 29–45 s window. PresentMon stayed enabled while GPU timing
  logs and kernel stack tracing were off. The longest host display
  interval fell from 66.66 to 33.35 ms, and intervals above 40 ms fell
  from four to zero. Audio recorded zero starved quanta in the repeat.
  The stack evidence identifies the synchronous logging waits. The
  single repeat leaves the D3D worker trigger and starvation rate open.
  Use the lower-overhead route for display-tail and audio acceptance
  and short, detailed GPU captures for work attribution.
- The Release build passed and all three short captures had valid timing.
  Kernel ETW recorded 405 lost events across the session and zero lost
  buffers. The audio and
  SDL thread transitions reconcile within the reproduced gap, and xperf
  CPU accounting independently identifies the D3D workers. Evidence is
  under `out/performance/windows-scheduling/`, including
  `winsched-d3d-pair.json`, `winsched-d3d-b1-candidate-sched-with-stacks.json`,
  `reproduced-gap-switch.txt`, `reproduced-gap-dpc-isr.txt` and
  `reproduced-gap-workers.json`. Exact log call sites are in
  `gpu-wait-log-sites.json`. The repeat comparison is in
  `observer-check.json`.
