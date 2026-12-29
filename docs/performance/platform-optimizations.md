# Platform-specific optimizations

Source audit for 2026-12-25. Covers the title's platform policies, target build
choices, and the performance-related changes in the registered ReXGlue v0.11.0
stack. It includes startup, rendering, frame pacing, memory, guest code and
audio. The [production patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md#registered-production-v0110-stack-2026-11-18)
owns patch lineage. Patch IDs below refer to that stack. Historical test
results apply to their named builds and workloads. Source inspection establishes
which paths exist and when they run. Each device result below states what was
measured.

## Target map

| Target | Renderer route | Performance policy |
| --- | --- | --- |
| Windows x86-64 and ARM64 | D3D12 by default, Vulkan selectable when available | Desktop adaptive resolution. The x86-64 title enables upload snapshots and known-zero stencil skipping. |
| Linux x86-64 and ARM64 | Native Vulkan | Desktop adaptive resolution and shared Vulkan work. Steam Deck uses the Linux x86-64 route when built natively. |
| macOS Apple Silicon and Intel | Vulkan via the loader and MoltenVK ICD | Desktop adaptive resolution, native backing pixels and MoltenVK-specific work. |
| iPhone and iPad ARM64 | Vulkan via the directly loaded MoltenVK framework | Mobile Mode, live memory- and cadence-aware scaling, and iOS-specific resize, presentation and lifecycle handling. |
| Android ARM64 and x86-64 emulator | System Vulkan | Mobile Mode, bounded memory and upload work, conditional second presentation queue, and Android scheduling. Quest uses the Android ARM64 route. |
| Xbox Dev Mode x86-64 | D3D12 through UWP | Console model ceilings and Xbox-specific memory and audio paths, plus the x86-64 snapshot and stencil defaults. |

[Build and run guide](../tech-guides/build-and-run.md), [CMake presets](../../CMakePresets.json), [renderer and default settings](../../src/settings/schema.cpp).

The desktop release presets use `-march=x86-64-v2` for x86-64 and
`-march=armv8-a` for ARM64. These are compiler baselines. The Android and iOS
presets select native ABIs through their respective toolchains. SDK 0108
accelerates fused guest VMX arithmetic with an FMA-capable x86-64 Clang path
and ARM64 NEON. The x86 path checks CPU support at runtime. Guest-only Clang
PGO is opt-in with separate generation and profile-use controls. The shared
code generator keeps eligible guest registers in host locals and synchronizes
them at shared-register calls (0100). A generated table registers compiled
functions at startup (0075).
[Presets](../../CMakePresets.json), [PGO build controls](../../CMakeLists.txt), [guest vector FMA](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/50047b23a913033d0a98af2d567196c8d6bd69c1), [local register state](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/c3f91d8b0383ebdb8532ac663fd18439fafaa845), [function registration](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/5b58ed53be895aacf62994a462d514d629836152).

## Shared controls and renderer work

- On desktop, Interface and Gameplay have separate ceilings, both Auto by
  default. **Dynamic Res.** targets 60 FPS in Performance and 30 FPS in
  Quality, with the selected FPS Limit able to lower each target. Off holds
  each selected ceiling. An adaptive context scales down towards 720p when its
  ceiling is higher. Desktop samples guest output and successful paints, and
  clears its samples around loading, calibration and route changes.
  [Graphics settings](../settings/graphics.md), [adaptive controller](../../src/hooks/render_settings.cpp).
- iOS, Android and Xbox share the live **Mode** selector. Performance is the
  default, Quality and Performance adapt each active context independently,
  and the explicitly selected Performance+ holds the 720p source tier. The
  selected FPS Limit remains an independent cap. iOS and Android use guest FPS
  pacing with title-level V-Sync off. An upgrade migrates automatic
  Quality to Performance and preserves explicit selections. A device tier can
  use a native-aspect or portrait extent, so a source tier or internal render
  height and the physical display height describe different quantities.
  [Graphics settings](../settings/graphics.md), [coverage and migration](../../scripts/acceptance/adaptive_video_coverage.json).
- Both renderers use shared work such as batched vertex residency, unchanged
  shader-constant reuse, equivalent viewport reuse, register-write dispatch,
  event-driven command-worker idle waits, and eligible fused RGBA8 resolves.
  Shared audio work includes fixed PCM handoff, bounded guest refill and
  catch-up, and a cheaper finite-sample guard when peak limiting is disabled.
  Audio and XMA workers request higher priority, and lower-priority shader
  preparation uses bounded worker pools. [Audio scheduling patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/e68787474344a8a9383ac46247af8072c3685b5e).
  [Core performance record](../plans/finished/2026-11-29-cross-platform-performance-plan.md), [patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md).
- Vulkan's shared baseline includes GPU conversion of guest fixed-point
  textures, per-submission descriptor caching, compatible binding reuse and
  nonblocking fence queries (0002, 0023, 0024). Scaled resolve allocation
  admission checks backend limits (0097). Transfer rectangle reuse (0137)
  applies across Vulkan targets, including MoltenVK. Both backends use the
  title's outer-edge-only scaled resolve fill to preserve adjacent tile interiors
  (0104). Optional direct loads and
  resolve write-through, bounded transfer passes, deferred resolves, compact
  attachments and snapshot caching have separate eligibility and settings.
  Their presence in the stack alone establishes availability. The platform
  sections record where the title chooses to turn them on.
  [Vulkan performance study](../engine/vulkan-performance.md), [optimization switches](../engine/toggles.md), [patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md).
- Shared startup defers graphics preparation to the content-ready gate, reuses
  portable recipes and, on supported routes, device-specific native caches.
  The title draws its startup artwork with synchronous compilation before
  restoring configured async behavior at the usable menu. Prepared shaders
  reduce repeated compilation. Uploads, barriers and presentation remain part
  of every run. Package identity, menu music and generated payload caches avoid
  repeating verified startup work. Their effects depend on the storage and
  library observed. [Shader cache](../engine/shader-cache.md), [title setup](../../src/rb_blitz_app.h), [large-library boot record](boot-latency-2026-11-07.md).

## Windows desktop

| Path | Analysis |
| --- | --- |
| Exact upload snapshots (0101 Vulkan, 0121 D3D12) | The x86-64 title defaults the chosen backend's `shared_memory_snapshot_cache_mb` to 32 MiB. Exact comparison and write invalidation let repeated uploads reuse existing GPU data. Allocation failure uses the ordinary upload path. Safe graphics omits the title override, and explicit configuration can select 0. ARM64 has no automatic title opt-in. The same x86-64 title guard includes Xbox. [Title defaults](../../src/rb_blitz_app.h), [Windows performance record](../plans/finished/2026-12-02-windows-performance-plan.md). |
| Known-zero stencil transfers (0119) | The x86-64 title turns on `skip_known_zero_stencil_transfers` outside safe graphics. Proven-zero eligible tiles can omit bit-plane stencil draws. Unknown/nonzero tiles and other rendering paths keep the normal work. The payoff depends on the renderer's host attachment and stencil-export route. [Stencil patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/fb4eb11b743cb61f9e0817d95cbc13eabcbaf2d2). |
| Ring-wait pacing (0111 and title hook) | Opt-in on Windows. A repeated wait can sleep on the exact guest event write or use a per-thread high-resolution waitable timer with a yield fallback. This avoids the Windows backend's short busy-spin sleep. The requested 64 µs timer wait measured roughly 0.54 ms in the historical Windows test, making short delays and gameplay pacing separate concerns. [Ring-wait hook](../../src/hooks/gpu_ring_wait.cpp), [core performance record](../plans/finished/2026-11-29-cross-platform-performance-plan.md). |
| D3D12 fences, readback and modes (0025, 0016) | Orders signal, event arm and retirement checks, and fences CPU-visible resolves before consuming their bytes. Reports device loss while waiting. Excludes DXGI mode-transition statuses from successful presentation receipts. The historical headless byte check and recovered post-A menus validate specific paths. [D3D12 loading freeze study](../engine/d3d12-loading-freeze.md). |
| Background shader coverage | The Windows development collector lowers CPU, I/O and memory priority with `THREAD_MODE_BACKGROUND_BEGIN` and falls back to lowest thread priority. Its file handle permits atomic replacement by the preparation writer. Opt-in DRED, validation and timing diagnostics have their own overhead and belong in separate attribution runs. [Coverage collector](../../src/graphics/shader_coverage.cpp), [D3D12 startup diagnostics](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/738f2467455e8de8b9d866a9b859252b85eebd8f). |
| Attachment path selection | D3D12 normally uses host render targets (RTV), with a default preference for supported rasterizer-ordered views (ROV) on Intel. Vulkan defaults to host framebuffer attachments (FBO), and uses fragment shader interlock (FSI) when explicitly requested and supported. The path determines which conditional stencil and attachment optimizations can contribute. [Core performance record](../plans/finished/2026-11-29-cross-platform-performance-plan.md), [render backend policy](../settings/graphics.md). |
| Integrated GPU Vulkan upload batching and write-through resolves | Normal Windows AMD64 Blitz startup enables both policies on a selected integrated adapter using FBO. Upload batching preserves dependency checks. Eligible write-through resolves update the native RGBA8 image and canonical guest backing in one dispatch. Both permit independent rollback. The fixed-1080p Ally capture gained 1.45 guest FPS with write-through over batching alone; live qualification of the title defaults and the independent native 2x trial remain open. [Integrated graphics performance](../plans/in-progress/2026-12-25-windows-integrated-performance-plan.md). |

On 2026-12-02, matched warm 1080p60 GTX 970 runs of Ultimate *One Week*
(song seconds 15–30) measured 47.39 → 59.53 distinct displays/s on D3D12 RTV
and 35.95 → 59.67 on Vulkan FBO for the two defaults together. Display p99 went
from roughly 33.4 to 16.71 ms. Peak working set rose 11.74 and 17.96 MiB,
respectively. A separate full Retail D3D12 song measured 59.55 distinct
displays/s. The 64 MiB Vulkan comparison added 32.34 MiB of working set over
32 MiB with similar timing. The measured comparison supports the 32 MiB
choice on that machine. ARM64, other GPUs and ROV/fragment shader interlock
remain unqualified by that run. [Windows record and logs in `out/performance/windows-delivery/`](../plans/finished/2026-12-02-windows-performance-plan.md).

## Linux and Steam Deck

| Path | Analysis |
| --- | --- |
| System Vulkan and SDL | The native Linux build uses the shared Vulkan optimizations and the desktop render controller. The shipping settings expose only Vulkan and normalize an imported DirectX selection. SDL selects the available X11 or Wayland and ALSA, PulseAudio or PipeWire route. These interfaces establish platform support. Device-specific GPU and audio performance remain unmeasured. [Build and run guide](../tech-guides/build-and-run.md), [renderer choices](../../src/settings/schema.cpp). |
| Writable shader and content caches | The native launcher can boot an already imported title, and runtime caches use a writable XDG cache root. This lets installed read-only program trees reuse persistent graphics and library preparation. Development, portable and explicit path overrides can use other roots. [Path policy](../../src/settings/paths.cpp), [runtime setup](../../src/rb_blitz_app.h), [Linux release record](../plans/finished/2026-11-09-linux-release-plan.md). |
| Architecture and Deck | Linux x86-64 and ARM64 get their corresponding compiler baseline and guest arithmetic path. The repository includes Steam Deck controller assets. A native Deck build uses the same x86-64 Vulkan route. There is no observed Deck-specific rendering, TDP, affinity or frame-pacing policy in the title. The Windows settings simulations and earlier WSL probes leave native Linux package, GPU, audio and Deck performance qualification open. [Presets](../../CMakePresets.json), [Steam Deck scheme](../../assets/controller/steam-deck/scheme.toml), [Linux validation record](../plans/finished/2026-11-09-linux-release-plan.md). |

## macOS and iOS via MoltenVK

| Path | Analysis |
| --- | --- |
| Shader lowering and pipeline scheduling (0065, 0069, 0099) | Explicit FMA, signed-zero and contraction handling preserve guest shader arithmetic through Metal translation. Pending draws avoid synchronous placeholder pipeline creation and keep retry behavior. Foreground pipeline jobs can pass queued preparation at the MoltenVK compiler lock. Darwin maps worker priorities to native QoS, including Utility for preparation. A driver call already in progress still runs to completion. [Vulkan performance study](../engine/vulkan-performance.md), [Apple performance record](../plans/finished/2026-11-26-apple-performance-plan.md). |
| Uploads and queues (0070, 0073) | Hoists staging uploads before read-only passes when 4 KiB read/write dependency tracking proves it safe. Prior vertex/index reads, writes, aliases and memexport can block a hoist. The Apple loader setup also defaults `MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS` to `0` when absent. Submission order and explicit environment overrides are preserved. [Upload batching](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/5e46ff0b9b2bf761587f09756e0df4d72ed934a1), [ordered queue policy](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/371440e248f0da9d5330a1a6c99fc3246b88976d). |
| Memory retention and non-sparse resolves (0097, 0098, 0102) | Coherent host imports let eligible guest-mirror and resolve allocations use demand-paged backing, with private fallback. VMA preferred blocks are 16 MiB on iOS and 32 MiB on macOS. Bounded idle pools, upload-page retirement and shorter texture retention reduce idle memory, with possible reallocation and reupload. Texture soft/hard limits and age are 128/256 MiB and 3 s on iOS, and 192/384 MiB and 5 s on macOS. LZFSE retained MSL compression is an absent-only default. Non-sparse scaled resolves allocate accessed ranges, copy needed alias unions on GPU, and keep old backing until completion. macOS and iOS leave the title's upload snapshot and known-zero stencil opt-ins off. [Apple GPU memory study](../engine/vulkan-performance.md#apple-gpu-memory-retention-2026-11-26), [patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md). |
| Ownership transfers and shaders (0127, 0137, 0138, 0139) | Exact reciprocal arithmetic can remove runtime division without a separate pipeline for every source pitch. iOS enables it in regular graphics mode. Fixed-pitch specialization is a separate opt-in path. Shared Vulkan reuses transfer rectangles and lets eligible compact attachments use viewport bounds while preserving ownership rows. The optional MoltenVK 15-tap unsigned fragment uses a separate pipeline key, admits only native-swizzle unsigned inputs and falls back to the generic translation when ineligible or pending. [Apple performance record](../plans/finished/2026-11-26-apple-performance-plan.md), [mobile workload record](../plans/finished/2026-12-15-mobile-workload-plan.md). |
| Desktop backing and presentation recovery (0014, 0077, 0086) | macOS uses physical backing pixels for the Retina render basis and checks Metal buffer limits for explicit scale offers. MoltenVK checks the actual replacement drawable extent. macOS reconnects after a skipped occluded/exposed paint, and iOS receives late or pixel-only Metal-view resize events. These keep output and the active drawable aligned through window changes. [macOS display probe](../../src/settings/display_probe_mac.mm), [patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md). |
| ARM64 and controlled trials | Shared shader-constant reuse uses a native NEON equality reduction on Apple ARM64 (0109). On M1, a fixed-pitch trial during a short 1080p Ultimate window reduced attachment GPU time from about 10.3–10.4 to 6.0 ms while distinct display rate stayed around 24/s. Headless 0138 reduced one target pair from 72.75 to 3.42 MiB with 368,640 shared pixels matching. The 0139 headless workload measured about 8.31 → 2.85 ms in a batch on M1. These results concern the measured kernel and eligibility. PGO, fixed-pitch variants, other fragment and sample-mask experiments, and audio QoS trials remain outside ordinary defaults. [Apple performance record](../plans/finished/2026-11-26-apple-performance-plan.md), [2026-12-15 workload evidence](../plans/finished/2026-12-15-mobile-workload-plan.md). |

The 2026-11-26 M1 allocator fixture measured 288 MiB of VMA block backing with
the upstream policy, 40 MiB with the macOS policy and 24 MiB with the iOS
policy, holding live fixture allocations at 4 MiB in all three runs. This
establishes a reduction in allocator slack on the test workload. Whole-game
memory depends on actual texture, swapchain and guest backing use. The captured
M1 and iPhone 16 Pro paths used shader stencil export, so the Windows stencil
fallback result does not transfer to those captures. [M1 allocator and game captures in `out/memory-optimization/`](../engine/vulkan-performance.md#apple-gpu-memory-retention-2026-11-26), [Apple qualification](../plans/finished/2026-11-26-apple-performance-plan.md).

### iOS allocation, pacing and lifecycle

| Path | Analysis |
| --- | --- |
| Adaptive admission | Boot capacity uses physical memory, Metal resource limits and the drawable. Live promotion and orientation changes account for app headroom, Metal working set, and the simultaneous old, new and fence-retiring targets, mailbox images and resolve backing (0132). Promotion waits for stable cadence and matching GPU output. Post-resize settling waits for fence progress, and thermal observation can delay another step. Unsafe transitions retain the current frame and retry as capacity becomes available. Automatic recovery retains the selected adaptive mode when one is active. Performance+ is a player-selectable fixed mode. [iOS resize plan](../plans/finished/2026-12-04-ios-adaptive-resize-admission-plan.md), [render policy](../../src/hooks/render_settings.cpp), [boot recovery](../../src/settings/boot.cpp), [headroom policy](../../src/settings/mobile_render_budget.h). |
| Compact resources and retirement (0115, 0128–0131, 0138) | The scoped Vulkan boot enables compact RGBA8 targets and warms observed resize-transfer pipelines. Eligible single-sample depth/stencil allocations can use row classes and grow by copying both aspects before fenced retirement. Regular title policy keeps the old complete output until a new frame is published, trims unused attachments behind fences, and later trims targets touched only by the resize frame. Bounded mailbox retirement preserves GPU write and UI read lifetimes. [Startup policy](../../src/settings/boot.cpp), [patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md). |
| Paint and native rotation (0064 nested patch, 0077, 0086, 0133, 0135) | The MoltenVK drawable workaround keeps the intended layer extent and drops mismatched drawables safely during replacement. The title enables eligible MoltenVK overlay paints to share the paint fence, saving an empty submission in regular graphics mode. Geometry tags associate a new orientation with the matching published frame. Compact authored portrait targets and conservative visibility clipping reduce offscreen interface and gameplay work while preserving special render targets and HUD/touch mapping. [Patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md), [portrait gameplay study](../plans/finished/2026-11-26-portrait-gameplay-rendering.md), [interface memory study](../plans/finished/2026-11-26-interface-render-memory.md). |
| App activity and display cadence (0078, 0080) | Backgrounding coordinates guest clock, GPU and audio suspension, and shutdown wakes paused waiters. Resume retains the same-size swapchain and resumes at the unread mixed PCM sample when the output format matches. For selected rates above 60 FPS, iOS requests higher CADisplayLink cadence when the display supports it. Ordinary 30/60 pacing uses the system cadence and the guest's FPS Limit. [iOS runtime](../../src/platform/ios_runtime.mm), [lifecycle patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/a4ecf038b8f9346f0f0be656e087d027325756b7), [swapchain retention](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/8d19c277007d189a68e00f1d8f20d96cde461329). |
| Import and download responsiveness | The iOS importer uses user-initiated dispatch queues for file work. Store package downloads use a streamed native session, with bounded buffers for catalogue responses. This keeps file work off UIKit's main thread and bounds response memory. There is no matched timing result for these paths. [iOS importer](../../src/platform/ios_importer.mm), [Apple store transport](../../src/store/store_apple.mm). |
| Profiling overhead and evidence | Regular iOS logs are buffered and detailed shader tracing is off. Opt-in diagnostics correlate host paint, guest cadence, output IDs, actual display timestamps where exposed, MoltenVK activity, attachment coverage and audio starvation. A 2026-12-15 iPhone 16 Pro capture recorded 29 last-song target switches, with 14 near gaps over 50 ms. The longest gap, 251.02 ms, occurred at a steady 332×720 with rising audio starvation. Archived macOS PGO data reduced four sampled iOS object files in size, but a full iOS build had 108 hash mismatches and discarded those counters. Sustained iPhone/iPad cadence, thermal/energy improvement and Intel Mac behavior remain open. [Mobile workload record and evidence in `out/ios/diagnostics/sustained-mobile/`](../plans/finished/2026-12-15-mobile-workload-plan.md), [Apple record](../plans/finished/2026-11-26-apple-performance-plan.md). |

On 2026-12-05 a signed iPhone 16 Pro run held 537×1170 for four minutes of
gameplay and returned to the interface. The subsequent 1260p request was
deferred when measured headroom fell short. This validates an admission and
deferral sequence on that device. [Signed iPhone observation](../plans/finished/2026-11-26-apple-performance-plan.md#2026-12-05--iphone-memory-peak-after-resize).

## Android and Meta Quest

### Regular runtime defaults

| Path | Analysis |
| --- | --- |
| Presentation queue (0145) | Android requests a second queue in a graphics family that can present, when one is available. Guest and paint submission stay on queue 0, with native present using queue 1. Per-image semaphores preserve dependencies, and present fences or a retirement drain protect swapchain replacement. Single-queue devices and failed two-queue initialization use the original route. [Queue patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/d3b08312e419aceedff3d474c8e26bc3820e59d1). |
| Upload snapshots, batching and write watches (0101, 0070, 0149) | Regular Android admits 32 MiB of exact upload snapshots if half of uncommitted app headroom can cover 33 MiB including bookkeeping, otherwise 0. It enables hazard-checked upload hoisting and reduces coarse CPU write-watch groups from 64 to 8 pages. This can retain more valid cached data when a neighboring page is written. Exact GPU write tracking still covers the affected ranges. [Title defaults](../../src/rb_blitz_app.h), [snapshot budget](../../src/settings/mobile_render_budget.h), [watch patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/bf03dd14396f0afe7d75dc2e5401df64bfdad4a2). |
| Resolve backing and texture copies (0102, 0106, 0110, 0112, 0114) | On devices without suitable sparse residency, accessed ranges get backing on demand. This avoids reserving dense backing for every logical scaled range, including the old 2 GiB at 2×. Regular Android opts into direct RGBA8 texture loads, resolve write-through to a compatible cached texture, and deferring materialization of eligible scaled resolves. Format, ownership, residency and readback checks fall back to canonical paths. [Android runtime record](../plans/finished/2026-12-12-android-runtime-optimization-plan.md), [title defaults](../../src/rb_blitz_app.h), [patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md). |
| GPU ring waits (0111 and title hook) | The default paced wait can block on the exact shader event write after the guest watchdog confirms continued waiting. Unsupported cursor addresses keep the original poll. Safe graphics disables title ring pacing, omits the regular title graphics opt-ins and disables the routine GPU sampler. The separate present queue has its own SDK default. [Ring-wait hook](../../src/hooks/gpu_ring_wait.cpp), [title defaults](../../src/rb_blitz_app.h). |
| Adaptive resolution and scheduling (0122 and title) | The adaptive route starts from the 720p tier and admits higher render sizes based on drawable, graphics capacity and shared-RAM headroom. The Android runtime uses SDL's Game audio role and applies scheduling priorities through Android/Linux nice levels. Foreground songs on supported Android versions send ADPF CPU work durations and frame deadlines. Menu, background and uncapped runs skip those hints. Thermal sampling is diagnostic. [Android lifecycle](../../src/platform/android_lifecycle.cpp), [startup render policy](../../src/settings/boot.cpp), [Android SDK runtime](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/8cefd2fb22d7cf355e6923aab6c99a5b5330b2a5). |
| Startup work | Verified imports reuse file identities and a committed marker, with full verification and recovery when needed. The menu archive cache checks effective inputs and revalidates the mounted guest routes. Bundled controller artwork is decoded when selected, and guest checksum retargeting batches its scan. These avoid repeated import I/O, decoding and guest memory scanning on a warm launch. [Android runtime record](../plans/finished/2026-12-12-android-runtime-optimization-plan.md), [import validation](../../src/platform/android_importer.cpp), [menu payload preparation](../../src/hooks/settings_payload.cpp). |

### Android Vulkan experiments and supporting measurements

These switches are opt-in unless a row identifies an Android default. Quest
experiments use the ordinary Android ARM64 application with explicit settings.
Eligibility checks and the generic pipeline keep the same guest behavior when
a variant cannot be used.

| Patch | Mechanism and evidence |
| --- | --- |
| 0115 compact RGBA8 | Uses verified attachment bounds and grows behind fences. The same-build Quest trial reported 14.8 MB less raw allocation before promotion and sampled mean GPU time of 29.08 → 27.31 ms. The promotion limits the steady-state memory saving. |
| 0150 bounded draw render areas | Uses an aligned scissor union when existing draw and attachment rules permit. Roughly halved area in the Quest trial without a throughput gain, and the device override was disabled. |
| 0151 read-only attachment stores, 0153 reciprocal transfer pitch | Dynamic rendering can omit stores for provably unwritten, unaliased attachments when supported. Depth/stencil preserve coupled operations. The reciprocal variant uses exact integer addressing with existing geometry and pipeline keys. A combined candidate measured 30.24 → 28.50 ms mean GPU time at the same extent and clock. Other settings also differed, leaving individual effects open. |
| 0155 static pixel registers | Emits scalar storage for statically addressed pixel shader registers. The Quest throughput comparison did not justify keeping the device override on. |
| 0156 unsigned pixel textures | Uses an unsigned path for audited live, native-swizzle 2D bindings. An eligible slot can specialize while another slot, such as the cube texture in the measured shader, retains generic sampling. |
| 0157 direct shared-memory loads | Uses nonuniform storage-buffer indexing for split Vulkan shared memory where supported. Out-of-range reads retain zero behavior, and unsupported devices retain the switch-based lookup. |
| 0159 native multimesh, 0160 vertex input | Audited shaders can use native indexed instancing for validated CPU-owned index streams. Two packed vertex attributes can move exact fetches into native vertex input while preserving shader decode. Unsupported inputs or unavailable variants use the existing fetch path. Quest v17's native multimesh trial recorded 43.69 FPS and 21.46 ms sampled GPU time versus 35.62 FPS and 26.52 ms in v16. Packed vertex input arrived in a later trial. |
| 0164 unsigned vertex textures | Specializes 11 audited vertex shader families while preserving LOD and metadata. Compatible variants can combine only when ready. Quest v22 deployed with the opt-in on 2026-12-23. Physical speed and visual equivalence remain open. |
| 0161 optional pipeline warmup, 0162 compiler scheduling, 0165 audio pressure | Bounded warmup admits only plausible enabled variants, prioritizing required and live requests over speculative work. Optional workers request lower priority. Android guest priority mapping preserves the intended ordering of audio and other work. A recent mixer queue of at most two frames defers new speculative requests and leaves required work running. Same-build Quest v20 reused 422/422 native pipeline entries on warm launch and reduced post-A preparation from about 48.7 s to 2.178 s. v21 logged 39 cold-start starved frames versus 380 in the earlier v20 run with differing workloads. |
| 0146–0148, 0152, 0154, 0158, 0163 timing and attribution | Creation feedback identifies pipeline-cache hits. Android can opt into real presentation timestamps on supported drivers and normally samples GPU time once per 60 frames where supported. Optional sparse GPU scopes and selected draw-pass probes attribute expensive work. Multimesh and indexed-vertex receipts reuse retained CPU snapshots without extra GPU readback. These are diagnostic paths. |

The 2026-12-21 Quest queue comparison went from 15.48 to 28.14 FPS across
different render extents and modes. The subsequent upload candidate measured
35.85 FPS. The ring-event comparison reduced one post-Pause thread's CPU use
from 99.89% to 1.66% of a core. That sample represents a paused wait, and active
song CPU savings remain unquantified. Quest v21 measured 45.79 FPS on first play
and 49.26 FPS on a same-process restart, with sampled mean GPU time around 19.8
ms. Quest 60 FPS, physical display cadence, sustained thermals, visuals on all
variants, phone and single-queue coverage, and x86-64 gameplay remain open.
Android guest PGO needs NDK-trained data after a macOS profile produced hash
mismatches. [Quest captures and patch links](../plans/in-progress/2026-12-21-android-quest-performance-plan.md), [mobile PGO evidence](../plans/finished/2026-12-15-mobile-workload-plan.md), [AND-PERF-01 through AND-PERF-05](../../scripts/acceptance/android_performance_coverage.json).

## Xbox Dev Mode

| Path | Analysis |
| --- | --- |
| UWP renderer and audio (0105) | The WindowsStore target fixes D3D12 and presents through CoreWindow. Native Windows.Gaming.Input and the fixed XAudio2 callback ring use console-compatible APIs. XAudio2 primes and refills three existing 256-sample blocks at 48 kHz with stereo or 5.1 channels. The package checks for Game classification before starting the runtime so it can use the console's Game memory allowance. Native audio performance remains unmeasured. [UWP runtime patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/54d9ff9c6dc50ca508c84e5a865c39d456f5d516), [Xbox startup](../../src/main.cpp). |
| GPU allocation (0105, 0123) | The title disables tiled shared memory, so the 512 MiB shared mirror uses a committed allocation. Scaled resolves separately use committed segments for accessed ranges, with a 768 MiB actual backing limit including fence-retired ranges. This avoids the Series X tiled-mapping failure and permits differently sized targets within the budget. Rejection enters graphics recovery. [Xbox Dev Mode record](../plans/finished/2026-11-25-xbox-dev-mode-release-plan.md), [scaled resolve patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/152d3b830f923a7793449ba13cc1dbeb7831a8f8). |
| Shader preparation | Xbox disables native PSO blobs after a Series X driver failure and reuses portable shaders and recipes. One run prepared 437 required pipelines in 31.726 s. A later warm-data run took 45.525 s after native content completed. Xbox now starts the same pipeline work during native song loading and releases the menu after content and the matching graphics generation are ready. XBOX-PREP-01 tracks the physical-device timing. The x86-64 upload snapshot and known-zero stencil defaults retain their own console timing checks. [Xbox Dev Mode record](../plans/finished/2026-11-25-xbox-dev-mode-release-plan.md), [preparation loading](../../src/graphics/preparation_loading.cpp), [title defaults](../../src/rb_blitz_app.h). |
| Model-specific dynamic scaling | With at least 4 GiB of Game Mode allowance, preferred start/ceiling pairs before the HDMI limit are Series X 1440p/2160p, Series S 1080p/1440p, One X 1080p/1080p and other devices 720p/1080p. Lower budgets use 720p/720p. Promotions estimate the active frame's additional D3D12 allocations against 75% of live shared app headroom. Performance+ admits the adaptive ceiling during normal and graphics recovery startup, so mode changes apply in the same session. HDMI output, adaptive target and FPS Limit are independent. [Xbox tier policy](../../src/settings/resolution_profiles.h), [resize admission](../../src/hooks/render_settings.cpp), [Xbox renderer policy](../../installer/xbox/README.md). |
| Startup heap commitment (0144) | Reserves the two unaliased virtual heaps privately while preserving guest addresses and shared physical or executable aliases. On Series S, a mapped commit of 160,038,912 bytes failed and an equivalent private commit succeeded. The console confirmed private heap backing in importer 1.0.10.0. A separate D3D12 reset still occurred on the first UI-only paint. Patch 0143 adds diagnostic checkpoints for it. [Startup crash investigation](xbox-startup-crash-2026-12-20.md). |

The 2026-12-20 Series S capture (importer 1.0.6.0, 5 GiB Game memory, 4K HDMI)
recorded 25 submission-fence warnings of about one second, a 5.14 s first
guest-frame span, and 30.9 s for 437 pipeline preparations. The first adaptive
resize occurred after the startup stalls. During gameplay the target rose from
1080p to 1440p, with individual CPU resize spans of 7.35–44.99 ms and later
58.84 guest and UI-present FPS. Long active-song frames and reported visual
corruption still need a synchronized recording. The newer December 25 capture
confirms the private heap route and leaves the first-paint reset open. Sustained
4K on Series X, One X behavior, and cold/warm Xbox importer acceptance remain
unqualified. [Series S capture in `out/diagnostics/xbox-series-s/`](xbox-series-s-2026-12-20.md), [December 25 crash record](xbox-startup-crash-2026-12-20.md).

## Evidence and coverage

| Targets and player journeys | Current evidence |
| --- | --- |
| All targets, menu and Pause mode selection, persistence, upgrade and relaunch | Host settings fixtures cover the defaults, migration and policy. `ADAPTIVE-01/02` track the native player journeys. `DESKTOP-ADAPTIVE-01` and `OVERLAY-01` have opt-in Windows menu and Pause adapters. [Adaptive video inventory](../../scripts/acceptance/adaptive_video_coverage.json). |
| Android and Quest, cold/warm launch, restart, resize, sustained play and audio | Historical Quest captures qualify specific code paths with the documented configurations. Physical phone, single-queue, x86-64, thermal and broader visual gates remain open. [Android performance inventory](../../scripts/acceptance/android_performance_coverage.json). |
| macOS and iOS, Retina and native resize, rotation, app resume and full sets | Historical M1 and iPhone evidence includes headless output checks, device logs and limited game runs. Intel Mac, repeated native orientation and resume, and sustained matched full-set results remain open. [Apple performance record](../plans/finished/2026-11-26-apple-performance-plan.md), [iOS resize plan](../plans/finished/2026-12-04-ios-adaptive-resize-admission-plan.md). |
| Xbox Series S and X, first paint, full song, resize and visual parity | `XBOX-RENDER-01/02` track the first-paint failure, matched boot and full-song visual/cadence acceptance. [Adaptive video inventory](../../scripts/acceptance/adaptive_video_coverage.json). |
| Linux and Steam Deck, package, boot, audio, input and full song | Host settings checks and historical configuration probes cover structure. Native GPU, audio and package evidence remains open. [Linux release record](../plans/finished/2026-11-09-linux-release-plan.md). |

For comparisons, hold content version, song, cache warmth, orientation, output
extent, internal extent, FPS/V-Sync, AA and filtering constant. Guest cadence,
present-call timing, distinct display timestamps, GPU execution time, process
memory and thermal state answer different questions. The referenced captures
identify which measurements were available. This source audit changes
documentation only, so it adds no E2E cases and runs no game or device tests.
[E2E plan](../plans/todo/2026-12-13-end-to-end-testing-plan.md), [diagnostics](../engine/diagnostics.md).

