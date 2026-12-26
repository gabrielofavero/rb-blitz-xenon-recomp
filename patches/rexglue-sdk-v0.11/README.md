# ReXGlue v0.11.0 production stack and migration ledger

Status: registered production stack. **137 SDK patches** target exact
upstream v0.11.0 commit `a3e1d82678ca20d68d4837a8e9ee4652ff073745`.
The production gitlink and title integration now use this release and patch set.

[0154](0154-android-vulkan-sampled-draw-pass-attribution.patch) adds a separate
targeted sampled draw-pass receipt and bounded group timestamps on Android,
using 0152's sample-only query activation. [0155](0155-android-vulkan-static-pixel-registers.patch)
adds a restart-scoped Android Vulkan opt-in for per-register function variables
when pixel GPR addressing is statically analyzed. Dynamic-addressed shaders and
vertex shaders continue to use the register array. Shader arithmetic is unchanged.

[0156](0156-android-vulkan-unsigned-pixel-textures.patch) independently specializes
ordinary 2D pixel texture fetches for proven valid unsigned bindings on Android
Vulkan with native image-view swizzle. Signed, mixed, unsupported or unknown
bindings retain generic pipelines, including while optional pipeline creation is
pending. The portable recipe store and MoltenVK-specific 0139 admission are preserved.
The audited mixed cube/2D pixel shader can specialize its unsigned slot-0 fetch
only with distinct valid 2D and cube slot-4 bindings; the cube sampling stays generic.
[0157](0157-android-vulkan-direct-shared-memory-loads.patch) uses a guarded
nonuniform descriptor load in place of the per-dword split-buffer switch when
Android Vulkan 1.2 enables native storage-buffer array nonuniform indexing.
Out-of-range descriptor indices still return zero; stores and other configurations
retain their existing paths. Both options default off and require restart.

[0158](0158-android-vulkan-sampled-multimesh-receipts.patch) extends targeted
Android draw-pass diagnostics with bounded software-multimesh shader state,
CPU-owned upload snapshot index-prefix evidence and modeled index reuse.
It leaves rendering and upload behavior intact, observes only already-retained
snapshot bytes under the watch lock, and rejects missing, invalid or GPU-owned
pages. It defaults off and requires restart.

[0159](0159-android-vulkan-native-multimesh.patch) adds a restart-scoped Android
Vulkan native indexed-instancing candidate for six exact vertex shader hashes.
Whole mesh intervals, shader-specific constants, all endian-decoded index values, fetch
bounds and retained CPU upload ownership are checked before using the variant.
Frame-owned converted indices and the optional pipeline queue preserve draw order
and the existing generic fallback. The variant stays out of portable recipes.

[0160](0160-android-vulkan-native-multimesh-vertex-input.patch) adds the independent
Android Vulkan packed hardware vertex-input variant nested under 0159. The exact
raw slot-95 attribute layout preserves the guest endian/format decode, bounds and
instance/index semantics. It adds optional vertex-buffer usage and read dependency
to shared memory while retrying ordinary usage within each existing backing mode.
Optional pipeline admission retains the native shader-fetch fallback.

[0161](0161-android-vulkan-optional-pipeline-warmup.patch) schedules enabled
optional variants after successful generic preparation on Android. Bounded
background recipe warmup precedes gameplay when loading time permits. Live
optional and required work take priority, and only required work participates
in readiness and synchronous submission completion. Ready packed variants may
be selected independently of native shader-fetch creation.

[0162](0162-android-audio-compiler-scheduling.patch) aligns Android optional-enabled
runtime compiler worker priority with ordinary preparation and fixes the Android
guest creation flags to use named host priorities. Audio/decoder and pipeline
worker receipts record actual effective priorities. Worker counts and the
required completion rules remain the same.

[0163](0163-android-vulkan-sampled-indexed-vertex-receipts.patch) adds bounded
ordinary indexed shader receipts within Android selected-pass samples. Five
audited layouts record authoritative snapshot coverage, effective index remapping
and bounds, and sampled vertex texture binding eligibility. Issuance is unchanged.

[0164](0164-android-vulkan-unsigned-vertex-textures.patch) adds exact transient
vertex texture specialization for eleven audited ordinary VS hashes. All live
ordinary 2D bindings must be valid and unsigned; the existing explicit LOD and
descriptor layout are preserved. Optional preparation combines this with native
multimesh and pixel variants, retaining ready-only fallback during compilation.

[0165](0165-android-audio-queue-pressure-warmup.patch) reports the latest active
low-audio-queue observation and temporarily defers new speculative warmup
enqueue within the existing deadline. Audio latency, demand compilation and
required readiness are preserved.

[0151](0151-android-vulkan-read-only-attachment-stores.patch) admits STORE_OP_NONE
for proven unwritten Android ordinary dynamic-rendering attachments, with
conservative color/depth/stencil, image alias and uncertain-command checks.
[0152](0152-android-vulkan-sampled-gpu-scopes.patch) adds a separate sparse GPU
scope timing control atop 0148's submission sampler and 0116's query machinery.
[0153](0153-android-vulkan-reciprocal-transfer-pitch.patch) extends 0127's exact
reciprocal source-pitch arithmetic and existing layouts to independently admitted
Android Vulkan host targets. All three settings default off and preserve the
previous paths on other platforms.

[0150](0150-android-vulkan-bounded-draw-render-area.patch) owns Android Vulkan
ordinary host-target draw bounds, reusing 0113's aligned render-area union.
Deferred begin arguments use a stable offset compatible with 0070 upload hoisting.
Unknown draws, commands, and transfer-pass reuse admit the original full area.
The independent restart setting defaults off, and 0148 sampled GPU receipts add
pass counts, exit reasons and effective versus full render-area pixels.

[0148](0148-android-vulkan-gpu-timing-sampler.patch) adds sparse Android Vulkan submission timing using the 0116 query machinery. Full timestamp tracing and draw accounting retain their existing mode.
[0149](0149-android-fine-shared-memory-write-watches.patch) introduces Android Vulkan 8-page write-watch group admission with an independent restart setting and callback/page receipts. The existing 64-page mode, exact notifications and GPU-owned page boundaries remain available.

[0147](0147-android-vulkan-display-timing.patch) extends 0126’s opt-in surface timing capture to Android; the same CSV format and 0145 presentation fence chain are preserved. Android timing extension use is capability gated.

[0145](0145-android-vulkan-presentation-queue.patch) requests a separate presentation queue
on qualifying Android Vulkan graphics families. Guest rendering and paint stay on queue 0.
Presentation-only queue 1 uses per-image semaphores and maintenance1 fences where supported,
with the conventional queue-idle retirement path when unavailable. The startup-only setting
permits same-build A/B testing and the single-queue fallback preserves device admission.
Patch 0068 retains stall attribution, and 0122 retains Android platform surface support.
[0146](0146-vulkan-pipeline-preparation-feedback.patch) adds preparation-time driver pipeline
creation feedback on Android Vulkan 1.3 and cache-open diagnostics on Vulkan. Cache identity,
worker policy and required preparation remain owned by the existing implementation.
The [Android performance plan](../../docs/plans/in-progress/2026-12-21-android-quest-performance-plan.md)
tracks implementation and hardware qualification.

[0144](0144-xbox-private-virtual-heaps.patch) owns Xbox virtual heap backing.
Only unaliased views become private reservations; executable/physical aliases
remain shared. It pairs allocation and release helpers, clears released view
pointers and leaves private-view teardown to GuestAddressSpace instead of
releasing a whole reservation from an individual heap allocation. The title's
`xbox_guest_view_backing` test exercises those helpers on headless Windows.
Patch 0105 retains Xbox API integration and allocation-failure logging; its
temporary commit probe/setting are retired. Patch 0143 retains GPU diagnostics.

[0143](0143-d3d12-startup-device-diagnostics.patch) owns opt-in D3D12 fault
capture shared by Windows desktop and Xbox UWP. It adds early validation/DRED
setup, a validation-message sink, named paint resources and device-removal
reporting from both the presenter and guest command processor. Unsupported
diagnostic interfaces are logged without preventing startup. Normal D3D12
behavior and other renderers keep their defaults. Patch 0105 retains Xbox
runtime integration and patch 0142 retains iOS Vulkan attachment diagnostics.
The fresh Windows AMD64 production source-SDK release build passes.
Formal performance and native-platform/package gates remain open after adoption.

0036 owns the portrait keyboard layout and the optional touch shortcut
visibility callback. The title provides its last-input state. Portrait dialogs
scale text and fields from the available width, place the action buttons across
the content area, and reserve space below for the platform keyboard. 0037 owns
controller handling and tests for the themed prompt. 0063 owns automatic
keyboard activation. The opt-in layout is shared by every rendering backend
and host architecture. All 74 production patches replay cleanly. macOS and iOS
arm64 Vulkan release builds pass, along with the headless prompt tests on macOS.
In-game device testing, Windows, Linux and other architectures remain unverified.

The [historical 71-patch baseline](../README.md) at
`c94f5ebdcb3c9d1a460ca48e04f9758448f8d518`, including its nested MoltenVK patch,
is retained for rollback. The
[migration plan](../../docs/plans/finished/2026-11-17-rexglue-v0.11-migration-plan.md)
owns current delivery gates and validation.

The ledger covers all **71 original SDK patch IDs**, the retained nested
MoltenVK patch, the nested FFmpeg patch, and responsibilities **0089–0141**. Sixty original IDs have candidate
files; eleven use an upstream/title replacement or fold into an owning candidate.
Original IDs retain their responsibility even when filenames or implementation
layers change. Corrections are folded into the owning candidate; 0089 is separate
because filesystem provider composition is distinct from validation and residency.
0090 separately fixes modular workspace interface lifetime across image selection
and reload, preserving the upstream heap-flag decoding that replaces original 0007.
0091 separately rolls back a failed modular graphics attach before the kernel waits
for title-context borrowers; 0021 retains preparation lifecycle ownership.
0092 independently synchronizes upstream shutdown-test launch readiness; it changes
no production behavior or runtime timeout.
0093 separately orders write publication after queued ring setup and retires the
previous pointer while preserving nonblocking memory-wait callers; 0018 retains
malformed-packet recovery.
0094 adds optional live frontbuffer aspect selection, separate from viewport
instrumentation (0015) and native window/display modes (0016). It preserves the
startup video-mode default and all existing interfaces. The setting is shared
by D3D12 on Windows and Vulkan on Windows, Linux, macOS and iOS (including
MoltenVK), independent of host architecture. Windows AMD64 compilation and
full-stack replay are checked locally; native Linux/macOS/iOS/Android and
Vulkan/MoltenVK runtime transitions remain unverified.
No removed SDK API shim or second runtime is introduced.

[0141](0141-runtime-swap-anti-aliasing.patch) owns the optional live swap
post effect request and its completion receipt. The renderer commits None,
FXAA or FXAA Extreme after submitting the matching D3D12 or Vulkan output.
If an FXAA request reaches gamma-only fallback, it retains the previous
mode and reports a refusal to the title. Vulkan attachment, transfer and
shader caches still capture the Native 2x sample layout during initialization,
as do the D3D12 render-target and transfer caches. Changes into or out of
Native 2x require a restart. Shader preparation remains under patch 0021.
The null Xenos backend declines requests because it has no swap presenter.

[0137](0137-vulkan-transfer-rectangle-reuse.patch) reuses ownership-transfer
rectangles across Vulkan pass bounds, stencil clears and draw geometry while
preserving the guest tile mapping and command order. The renderer uses the
scratch storage only within a destination's transfer batch. The optimization
also applies with 0113's render-area option disabled.

[0138](0138-vulkan-clipped-viewport-attachment-bounds.patch) bounds compact
Vulkan draw attachments by the actual clipped triangle raster extent and
the existing EDRAM ownership coverage. 0115 and 0131 retain their existing
color/depth format and sample admission. The iOS Vulkan path already enables
attachment compaction. Other Vulkan paths can opt in through the same setting.

[0139](0139-moltenvk-blitz-unsigned-filter.patch) adds an opt-in MoltenVK
variant for an identified Blitz 15-tap fragment with unsigned sampling
and native swizzle. Shader and pipeline keys separate the variant.
Generic draws cover ineligible bindings and asynchronous creation.

[0140](0140-audio-mix-finite-check.patch) uses a finite-sample scan without a
peak reduction in the shared mixer when the peak limiter is disabled. Positive
thresholds retain the existing peak filter.

[0136](0136-xenos-register-write-dispatch.patch) owns the shared PM4
register dispatch optimization. In-range writes use a register membership
bitmap generated from the existing metadata. Consecutive Type-0 shader
constant writes reuse backend range handling across ring wrap. Ordinary
registers and repeated writes keep their per-write path. Patch 0018 retains
packet validation and recovery. Patch 0109 owns identical shader constant
reuse, including the bitwise NEON comparison on iOS and macOS arm64.
The iOS arm64 importer builds and the macOS arm64 register regressions pass.
iPhone thermals and Windows, Linux and Android runtime coverage remain unverified.

[0128](0128-vulkan-resize-target-retirement.patch) adds an optional submission-fence
retirement path for unused attachments after a Vulkan frontbuffer resize.
The iOS title trims after publishing the resized output and keeps attachments
used by the published frame even if they no longer own any EDRAM tiles. This
avoids reallocating those attachments while their original backing is in
flight. After three guest frames, the follow-up retires unowned attachments
that only the resize frame used. Mailbox replacement remains independent
under 0130. The policy for other Vulkan and D3D12 configurations is unchanged.

[0129](0129-ios-resize-transfer-warmup.patch) prepares the measured resize
transfer variants before gameplay on iOS MoltenVK with dynamic source pitch.
The title opts in independently of Vulkan resize retirement.

[0130](0130-ios-vulkan-output-retirement.patch) owns the Vulkan presenter's
mailbox image lifetime on iOS arm64. When resize retirement is enabled, it
retains outgoing output images until their write fences complete. The bounded
retirement slots and allocation fallback preserve the prior lifetime guarantees.
0128 retains ownership of EDRAM attachment retirement and 0126 retains display
timing ownership. D3D12 and non-iOS Vulkan paths keep their existing behavior.

[0131](0131-ios-compact-depth-stencil.patch) extends 0115 to supported iOS
MoltenVK depth/stencil images at one sample per pixel. The physical height
covers both the draw or clear and the rows it owns. Growth copies the depth
and stencil aspects and retires the former image and framebuffers behind the
submission fence. iOS compact targets grow in row classes. Other Vulkan and
D3D12 backends keep 0115's existing growth policy.

[0132](0132-ios-vulkan-resize-memory.patch) observes dedicated iOS Vulkan
render target, scaled resolve and mailbox allocations from creation through
free. Its optional Xenos interface reports active and retired bytes and the
submission of the first mailbox write at the current guest size. Lifecycle and
allocation policies remain in 0102, 0128, 0130 and 0131. The implementation is
guarded to iOS, and existing graphics interfaces retain their versions.

[0135](0135-vulkan-window-geometry-receipts.patch) transports opt-in window
geometry through the synthetic Xenos swap packet. Vulkan reports the
version of a mailbox frame after a successful present at its expected
drawable size. On iOS, 0132's resize receipt also includes the version of
the first successful guest submission. This distinguishes rapid reversals
that reuse target dimensions. SDK transport is architecture-independent.
The title enables it on iOS ARM64, Android ARM64 and x86-64, and the macOS
rotation preview. macOS ARM64 is the preview qualification target. Normal
desktop and Xbox sessions keep the existing untagged packet and paint paths. D3D12 parses the common packet format but
does not consume geometry tags.

[0134](0134-ios-moltenvk-performance-log.patch) owns opt-in native driver
activity counters on the direct iOS MoltenVK route. It enables tracking
through instance layer settings and reads the pinned statistics ABI.
Periodic rows summarize deltas for the queue and shader compiler.
Patch 0126 retains presentation attribution and 0116 owns Vulkan GPU
timestamps. The settings and statistics ABI are confined to iOS.

[0133](0133-ios-vulkan-overlay-paint-fence.patch) owns shared paint completion
for the MoltenVK presenter. UI setup and drawing already belong to the same
Vulkan submission as the paint. UI resources can retire on that submission's
fence, saving a separate fence-only Metal command buffer. UI-thread waits
retain the presenter lock when guest-thread painting owns the timeline.
Blitz enables this path on iOS outside safe graphics. macOS can opt in for
comparison. Non-Apple Vulkan and D3D12 keep their existing fence paths.

The complete patch stack replays cleanly, and arm64 macOS and iOS release
builds pass. Device playback, other architectures, Windows, Linux and Android
runtime validation remain open for these changes.

[0142](0142-ios-vulkan-attachment-coverage-diagnostics.patch) adds draw coverage
receipts to iOS Vulkan GPU timing captures. It reports conservative guest-pixel
bounds, physical area and multisampled versus compact uses. 0138 owns sizing
and 0116 owns timing setup. The new counters do not affect allocation or other
platforms. Physical iOS playback and non-iOS build validation remain open.

[0127](0127-moltenvk-ownership-transfer-pitch.patch) owns opt-in MoltenVK
ownership transfer source address lowering on macOS and iOS. The static
path binds the source tile pitch to the fragment shader key. The reciprocal
path uploads a multiplier and uses exact unsigned address math with the
existing pitch-independent keys, including the 0129 iOS warmup. Attachment
bounds, stencil proof and pass attribution remain in 0113, 0119 and 0120.

[0122](0122-android-runtime.patch) owns Android ABI selection, host codegen,
Bionic thread and fiber services, APK module loading, Android shared memory,
the shared C++ allocator and logcat routing, and SDL/Vulkan surface creation
and replacement. ARM64 is the intended release
ABI and x86-64 supports emulator testing. See the [patch index](../README.md)
for the Android branch scope.

### Apple native display timing (2026-12-04)

[0126](0126-apple-drawable-display-timing.patch) owns opt-in macOS and iOS
host paint timing and physical drawable observation. On MoltenVK devices that expose
`VK_GOOGLE_display_timing`, it associates the painted guest swap ID with
the completed Metal presentation timestamp. A bounded in-memory capture
reads completed timings periodically and before swapchain retirement.
It writes the CSV when presentation shuts down or iOS backgrounds the app.
The same records include the drawable and mailbox dimensions and the
host time spent waiting, acquiring, recording and submitting each paint.
This host timing also works without the display-timing extension. Patch
0116 retains GPU execution timing and Windows present-call receipts.

The nested drawable patch in 0064 preserves Metal's zero timestamp for a
tagged timing request on physical hardware. These rows record unobserved
presentation times. Untagged and simulator presentations retain MoltenVK's
runtime-clock fallback. Qualify distinct displayed frames with the hash
of the loaded, patched MoltenVK binary recorded in the run receipt.

### Shared rendering and guest CPU work (2026-11-30)

- [0106](0106-fused-rgba8-host-resolves.patch) replaces the direct-resolve
  scaffold with a single compute dispatch for a qualifying RGBA8 host
  attachment and selected sample. The original dump/resolve route serves
  mixed owners, depth, array destinations, other formats and sample
  averaging. D3D12 RTV and Vulkan FBO, including MoltenVK, share eligibility,
  coordinate rules and the existing 0104 half-pixel edge policy.
- [0107](0107-batched-vertex-residency.patch) batches changed vertex fetches
  and guest DMA index residency for ready draws on D3D12 and Vulkan. The
  shared mirror merges whole-page spans and keeps single-range requests
  allocation-free. MoltenVK hoisting records the exact range read by native
  index fetch or the vertex shader. Existing write notifications and Vulkan
  upload snapshots still apply.
- [0108](0108-host-vector-fma.patch) uses native fused add and negated subtract
  for eligible Clang x64 and NEON ARM64 builds. Host capability checks and
  per-lane fallbacks preserve guest rounding, special values and NJ behavior.
  The helper is shared independently of the graphics backend.
- [0109](0109-unchanged-shader-constant-writes.patch) skips dirtying a current
  shader binding when a pure bulk ALU, bool or loop write exactly repeats the
  registers. Fetch and side-effecting register paths retain their write logic.
  The comparison is shared by D3D12 and Vulkan and retains byte-order rules.
- [0110](0110-direct-rgba8-texture-load.patch) writes eligible tiled single-mip
  RGBA8 Vulkan reloads into a typed storage view of the destination image.
  Normal texture residency, invalidation and hazards still drive the reload.
  The startup opt-in keeps the buffer-and-copy path as the default.
- [0111](0111-xenos-event-write-wait.patch) publishes successful Xenos shader
  event stores to a bounded exact-address wait. The shared packet processor
  retains guest byte order and releases waiters only after the store.
  The title enables and consumes the observer as a startup opt-in.
- [0112](0112-resolve-write-through.patch) optionally refreshes a matching cached
  RGBA8 texture in the existing fused resolve dispatch. It preserves canonical
  guest bytes and the exact cache watch through GPU publication. Scope is
  scaled D3D12 RTV and Vulkan FBO.
- [0113](0113-vulkan-bounded-transfer-render-area.patch) optionally bounds
  Vulkan FBO transfer and resolve-clear render areas to the touched region,
  in dynamic rendering and legacy passes. It keeps existing attachment
  formats, allocation and load/store operations.
- [0114](0114-vulkan-deferred-scaled-resolves.patch) defers logical RGBA8
  tiled writes at Vulkan 2× scale. Native images stay pinned until an
  exact superseding resolve or materialization. Padded groups are written
  immediately. Overlapping reads and partial writes consume the latest
  materialized bytes, and cache clears flush pending images first.
- [0115](0115-compact-rgba8-render-targets.patch) allocates physical rows for
  eligible single-sample RGBA8 targets based on verified accesses. One-way
  growth copies the existing rows before ownership changes and retains the
  prior backing through the submission fence. Vulkan FBO and supported
  D3D12 RTV devices use the shared policy.
- [0116](0116-xenos-frame-diagnostics.patch) measures graphics queue work on
  Vulkan and D3D12 using bounded query storage and existing submission fences.
  The same query spans carry logical attachment coverage by destination EDRAM
  owner. Vulkan also counts actual transfer render-pass starts and their area.
  Shared opt-in Xenos diagnostics count frame work and capture decoder input
  and the initial register file. On Windows desktop, Vulkan also carries the
  observed guest swap ID through the presenter mailbox and records the QPC
  bounds of native present calls that draw that output. This patch owns
  execution measurement.
  Compilation and pipeline preparation diagnostics stay in 0020 and 0021.
- [0117](0117-shared-viewport-state-cache.patch) shares the last host viewport
  calculation across D3D12 and Vulkan using a complete value key. It also
  removes the repeated rasterization predicate in draw preparation.
- [0118](0118-xenos-idle-worker-waits.patch) parks the shared empty-ring
  worker on its existing event when shader preparation is inactive.
  It retains the preparation polling interval and incomplete-packet retry.
- [0119](0119-known-zero-stencil-transfers.patch) omits fallback stencil-bit
  redraws for wholly proven-zero depth-to-depth ownership transfers while
  retaining the destination preclear and depth transfer. The shared opt-in
  policy applies to D3D12 RTV and Vulkan FBO where stencil requires per-bit
  transfer draws. It adds logical skip coverage and sample/pass diagnostics.
  The Vulkan depth-to-stencil-bit fallback tests the sampled stencil aspect
  and discards fragments for clear bits.
- [0120](0120-vulkan-draw-pass-exit-diagnostics.patch) attributes ordinary
  draw-pass exits to uploads, draw-entry barriers, draw-target changes,
  attachment work, texture work, submission close and other callers. It
  attributes the operation that closed the pass and uses the existing 0116
  timing opt-in and 0119 pass-start definition. The counter extension has
  separate ownership because it spans multiple Vulkan subsystems and works
  at every upload-cache budget and stencil setting. Apple Vulkan can also
  opt into GPU timestamps at ordinary draw-pass boundaries and stable
  guest fragment entry-point names in Metal traces.
- [0121](0121-d3d12-shared-memory-upload-snapshots.patch) extends 0101's exact
  upload comparison to D3D12. Shared memory owns snapshot filtering and
  invalidation while each backend retains its native copy recording. 0101
  introduces the Vulkan trial and 0121 owns the shared policy and D3D12
  integration. The per-backend budgets default to zero.

The [core performance plan](../../docs/plans/finished/2026-11-29-cross-platform-performance-plan.md)
records measured validation and outstanding hardware coverage.

### Scaled resolve outer-edge half-pixel fill (2026-11-29)

[0105-xbox-uwp-runtime.patch](0105-xbox-uwp-runtime.patch) adds the WindowsStore
x64 runtime. It keeps the existing provider interfaces, selects CoreWindow and
its D3D12 presenter, installs the Windows.Gaming.Input and XAudio2 modules, and
uses packaged DLL loading, app-compatible files and fibers, and per-guest-stack
SEH. Guest host threads reserve stack space and commit it as needed on Xbox.
It coexists with 0104 in the shared D3D12 backend. Vulkan and Metal source
paths retain their own surfaces and providers. In the shared Win32 file code,
file-size lookup uses `GetFileSizeEx` on both Windows targets. The companion
[FFmpeg patch](thirdparty/FFmpeg/0001-uwp-log-without-terminal.patch) applies to
submodule `0604b464c7cb4ebc94940cf1f324a3b26b87717c` and gates only terminal
detection in app builds. Xbox hardware acceptance and build evidence are in
the [release plan](../../docs/plans/finished/2026-11-25-xbox-dev-mode-release-plan.md).

[0125](0125-xbox-picker-file-access.patch) uses title-supplied Xbox user grants
when ordinary read-only host file opens and listings fail. It connects the same
files to mapped containers and XAM content discovery without changing native
write paths or device access on other platforms.

[0104-scaled-resolve-outer-edge-fill.patch](0104-scaled-resolve-outer-edge-fill.patch)
controls which scaled resolve edges receive a copy of the neighboring pixel.
The policy has separate X and Y masks and undoes the enabled window translation
to recover the aligned guest resolve origin before the tile was rebased.
Blitz enables it at the title layer to retain the outer fill while keeping the
interior tile samples. SDK consumers retain the existing per-rectangle default.
The master fill switch and explicit overrides remain effective. The nine scaled
copy shaders per backend are regenerated from the exact matching Xenia source.
Clear and unscaled shaders keep their existing bytecode. This patch is distinct
from 0102's scaled resolve backing management and applies to D3D12, Vulkan and
MoltenVK on supported host architectures. See the
[investigation](../../docs/plans/finished/2026-10-29-ui-pixel-imperfections-investigation-plan.md)
for the capture results and platform coverage.

### Watched Vulkan guest draws (2026-11-28)

[0103-vulkan-watched-ready-draws.patch](0103-vulkan-watched-ready-draws.patch)
records the first successfully submitted guest draw for each watched portable recipe and trace
phase. It observes frame and submission numbers and excludes pending or retained fallback
pipelines. The optional bounded watch is owned here. Compilation timing stays in 0020 and startup
preparation stays in 0021. The code is shared by Vulkan and MoltenVK hosts. The Windows AMD64 FBO
pilot is the live coverage target.

### Range-backed scaled resolves (2026-11-26)

[0102-vulkan-range-backed-scaled-resolves.patch](0102-vulkan-range-backed-scaled-resolves.patch)
adds compact range mapping for non-sparse MoltenVK, separately from 0098's host
import/retention and 0097's dense admission. Range-relative descriptors preserve
resolve, texture-load and CPU-readback addressing without shader changes.
Overlapping buffers migrate through ordered GPU copies, with superseded storage
retained until its submission completes. Per-block device limits and actual
allocation bytes, including import alignment, count against peak limits. Allocation
failure leaves mappings intact and latches presentation failure through graphics
detachment. Presentation interface version 2 prevents old-plugin ABI mismatches.
Native sparse and other Vulkan drivers and D3D12 retain their storage policies.
The shared observation API requires matching modules on all platforms.

An independent delayed-copy oracle and native Apple GPU copies cover aliases,
nonzero/high addresses, overlap migration, old descriptors, rollback and fence
retirement. Exact full-stack replay passes; the official live audit still reports
pre-existing unrelated `src/ui/prompt.cpp` drift, which is preserved. Details and
platform validation are in the
[delivery record](../../docs/plans/finished/2026-11-26-interface-render-memory.md).

2026-12-04. Segment barriers exclude buffers retired in earlier submissions.
The migration submission still retains and synchronizes its source buffers
through its fence. Later work uses the live mapping, preventing a freed buffer
from reaching asynchronous MoltenVK barrier encoding. This correction is
specific to compact scaled-resolve backing. See the
[Apple device validation record](../../docs/plans/finished/2026-11-26-apple-performance-plan.md#8-implementation-record).

### Exact guest upload snapshots (2026-11-26)

[0101-vulkan-unchanged-upload-snapshots.patch](0101-vulkan-unchanged-upload-snapshots.patch)
uses a fixed-capacity CPU snapshot cache to omit unchanged Vulkan uploads. Exact
page comparisons preserve the normal per-frame refresh that catches unwatched
host writes. Snapshots feed the upload staging copy, so both versions agree;
no live guest pages are aliased by the GPU and no GPU mapping is read on the CPU.
GPU writes, cache clear and explicit invalidation discard matching snapshots.
Write watches are armed before comparisons, partial-upload failures invalidate
the corresponding validity state, and allocation failure disables this optional
cache. Existing copy barriers and 0070's hoisting hazards remain authoritative.

The scope is Vulkan on all hosts, disabled by default. Explicit budgets
(0-128 MiB) enable this experimental upload policy; changing system pressure in
the Apple measurements prevents a repeatable FPS claim.
D3D12 is unchanged. The separate 0098 allocator/retention policy remains intact.
The queued-copy oracle exercises pending uploads, overlapping GPU writes, exact
last-byte changes, private snapshot ownership, bounded replacement and reset.
Builds and gameplay measurements are in the
[performance study](../../docs/engine/vulkan-performance.md).

### Shared localized register state (2026-11-26)

[0100-codegen-shared-local-register-state.patch](0100-codegen-shared-local-register-state.patch)
corrects the ABI of shared-register calls under register localization. A cleanup
funclet may receive its parent frame in volatile r12; synchronizing only ABI
nonvolatiles leaves that pointer in a caller local while the callee reads zero.
Shared bodies retain context storage for every register family. Callers copy all
enabled localized registers through context at shared-call and setjmp boundaries.
The code-generation behavior stamp advances to 5 so old outputs regenerate.

This is a shared v0.11 code-generation correction for Windows, Linux, macOS and
iOS, across supported architectures and D3D12/Vulkan/MoltenVK. All localization
flags remain opt-in SDK settings. It does not replace 0005's discovery/stamp
implementation or the title's explicit function annotations. Two regressions
fail against the original generator; 51 focused cases (385 assertions) pass
against the correction. All 73 production patches replay in isolation; the
pre-existing live prompt mismatch remains preserved. Native game validation is
recorded in the [performance study](../../docs/engine/vulkan-performance.md).

### MoltenVK foreground compilation priority (2026-11-26)

[0099-moltenvk-foreground-pipeline-priority.patch](0099-moltenvk-foreground-pipeline-priority.patch)
prioritizes pipelines needed by a current frame over preparation jobs before
entering MoltenVK's serial shader-library cache. One preparation conversion may
finish, then waiting foreground work takes precedence over queued background
jobs. Other Vulkan drivers keep parallel driver calls. The scope includes macOS
arm64/x86-64 and iOS arm64 using MoltenVK; D3D12 is unchanged. Preparation
lifecycle (0021), persistence (0028) and pending draws (0069) retain their owners.
The patch maps the POSIX `ThreadPriority` constants to Darwin QoS classes.
Lowest uses background, below-normal uses utility, normal uses default,
above-normal uses user-initiated, and highest uses user-interactive. A zero
initial request uses the default native attributes. The mapping applies to
thread creation on macOS and iOS independently of the renderer. The host
test covers driver-work priority and exception-safe release in eight checks.
The native test observes the class inside each new worker and passes 15
checks on arm64 macOS. Native iOS scheduling and Intel macOS remain untested.

### Apple GPU memory retention (2026-11-26)

[0098-apple-gpu-memory-retention.patch](0098-apple-gpu-memory-retention.patch)
owns cache and allocator residency. Demand-paged imported host backing for the
512 MiB guest mirror and scaled resolves, smaller VMA blocks, LZFSE-retained shader
source, completion-gated upload-page retirement and an eight-pool idle command
reserve apply on Apple MoltenVK. Host import validates support/alignment/types,
keeps CPU pages alive until Vulkan memory is freed and falls back to private
allocation. `gpu.vulkan.host_memory_backing=false` restores private backing. Texture-cache defaults are smaller on macOS/iOS,
including Intel macOS; explicit settings retain precedence. No allocation-size
cap, rendering-resolution change, or removed API is introduced. Other drivers,
Windows/Linux architectures and D3D12 retain their defaults. Existing owners
0070/0073/0074/0097 still control ordering, submission, mapping and resolve limits.
The shared upload-pool constructor defaults to retaining all pages, so current
D3D12 and non-MoltenVK Vulkan consumers keep their behavior.

The [memory study](../../docs/engine/vulkan-performance.md#apple-gpu-memory-retention-2026-11-26)
records the native Apple M1 allocator comparison (288 to 40 MiB retained blocks),
CPU lifetime/override tests, builds and remaining platform/runtime limits.

### Vulkan resolve allocation limit (2026-11-21)

[0097-vulkan-resolve-allocation-limit.patch](0097-vulkan-resolve-allocation-limit.patch)
queries `maxMemoryAllocationSize` with the existing Vulkan 1.1 properties query.
Before either cache is constructed, it reduces both effective resolution axes
until the non-sparse scaled resolve allocation fits. The saved preference stays
unchanged and the fallback is logged. This prevents a saved 3x3 scale from
requesting a single 4.5 GiB buffer on a device with a lower allocation limit.
Descriptor range limits are intentionally not used as allocation limits.
This distinct responsibility has no prior owning patch; texture format
conversion, memory upload scheduling and platform memory mapping retain their
existing owners. The change is shared by all Vulkan platforms/architectures,
including macOS/iOS MoltenVK. D3D12, sparse residency and Vulkan 1.0 devices with
unknown limits keep their existing behavior. Memory pressure can still cause
allocations below a reported limit to fail.

Validation: macOS arm64 Release game/importer/controller builds and the affected
iOS arm64 Release Vulkan library compile pass with Xcode 26.0.1. Strict replay
passes all 69 patches with zero updates. `vulkan_resolve_scale` passes 655 checks
covering scale pairs, allocation boundaries, sparse residency and unknown limits.
The headless native check reports Apple M1's 4 GiB allocation limit, selects 2x2
from 3x3, and successfully allocates/binds the resulting 2 GiB storage buffer.
The development app and expanded pkg audits pass (1,241 files, 22 Mach-O images).
Evidence is under `out/macos/crash-fix/`; the package and hash inventory are under
`out/macos/packages/resolve-allocation-fix/`. Game launch/gameplay, Intel macOS,
Windows, Linux and native iOS device execution remain untested for this change.

### Portable AES schedule extent (2026-11-21)

[0096-portable-aes-schedule-extent.patch](0096-portable-aes-schedule-extent.patch)
derives the AES conversion buffer's fixed extent from its member type. Apple
Clang 17 rejects `std::size(title.words)` as a template argument because `title`
is a function parameter. The type-based extent preserves the same buffer size,
byte conversion and copy operations on every platform and architecture,
independently of the graphics backend. No earlier patch changes these helpers;
this compiler portability responsibility is separate from the iOS runtime route.
Native Apple builds validate the affected helpers; Windows and Linux builds are
not available in this session.

The native iOS build also folds unused-parameter handling into its owning 0074
patch: the sandbox backing-file branch explicitly ignores the shared API's path
and access arguments. Other platform branches retain their existing behavior.
The same patch uses the supported `vm_region_64` API for the new process-resource
region counter on iOS; macOS retains `mach_vm_region`. Port deallocation and
region iteration remain unchanged.
The owning 0077 drawable-size patch explicitly links the Objective-C runtime on
iOS for its Metal surface messages; other platforms retain their existing links.
The following 0078 CMake hunk is adjusted for the added lines.

On iOS, 0077 rebuilds the Vulkan swapchain at MoltenVK's concrete native extent
when the SDL resize event has not arrived. The 0064 nested MoltenVK patch checks
the same geometry before selecting an image and signaling its acquisition. This
keeps a mismatched drawable on the normal out-of-date recovery path without
adding a second Metal status check. Queued presents, deliberate scaling,
headless rendering and macOS acquire behavior retain their existing paths.

### Live frontbuffer cache lifecycle (2026-11-18)

[0095-present-resize-cache-lifecycle.patch](0095-present-resize-cache-lifecycle.patch)
adds `gpu.xenos.clear_caches_on_present_resize`, default false. This is a distinct
resource-lifetime responsibility from 0094's presentation aspect: the command
processor observes dimension changes and queues existing backend cache cleanup
once per valid transition. First/stable/invalid frames do not request cleanup.
Cleanup waits for GPU completion at frame end. Existing ownership checks retain
EDRAM data still owned by a target; compiled pipelines remain cached. No SDK API,
old patch, dependency, GPU scale default or other title behavior is removed.

The setting is shared by Windows D3D12 and Vulkan on Windows, Linux, macOS, iOS
and Android, including MoltenVK where applicable, independent of architecture.
Only Windows AMD64 compilation and SDK-free tracker tests are available locally;
native cross-platform transitions and recovery of runtime performance remain
unverified. The title enables this only for its live resolution profiles.
Windows AMD64 release compilation and 15 focused title tests pass. Full replay
passes all 67 patches with zero files needing updates
(`out/live-profile-performance-sdk-audit.log`). Build/replay evidence is recorded in the
[performance delivery record](../../docs/plans/finished/2026-11-18-live-profile-performance-and-aspect-tiers.md).

### Live frontbuffer aspect (2026-11-18)

[0094-live-frontbuffer-aspect.patch](0094-live-frontbuffer-aspect.patch) adds
`gpu.xenos.present_source_aspect`, default false. When enabled, both swap paths
publish the current frontbuffer aspect to the presenter. Other titles retain
the startup video-mode aspect. No backend scale setting, platform dependency
or existing patch is superseded. Full replay: 66 patches, zero files needing
updates (`out/display-settings-sdk-audit.log`). Visual transitions are unverified.

The ignored validation prototype is `out/rexglue-migration/worktree/`; its title
integration is now promoted. `src/` paths below describe the title or, for SDK
internals, `rexglue-sdk/`. Historical candidate links identify the exact
implementation and regression sources used for each recorded checkpoint.
Shared scope means applicable Windows, Linux, macOS and iOS paths, with existing
architecture/backend guards preserved. D3D12 is Windows-specific; Vulkan uses
MoltenVK on supported Apple routes. Windows amd64 evidence does not establish
Windows ARM64, native Linux, macOS, iOS, Retina or MoltenVK correctness.

## Validation checkpoints (2026-11-18)

The table preserves chronological evidence, including superseded counts and gates.
Later final-suite results appear below; current acceptance is tracked in the migration plan.

| Evidence | Measured result and limits |
| --- | --- |
| E1: final SDK integration | `out/rexglue-migration/sdk-preflight-final-sixtyfour-r1.log`: **64 replayed, 0 files need updating**. ALL build passes (`sdk-sixtyfour-all-build-r1.log`); the integrated lifetime/frame/shutdown selection passes 642 assertions/16 cases (`sdk-sixtyfour-focused-tests-r1.log`). The final full SDK suite **passes all 4,078 registrations: 4,067 actual passes, 11 skips, 0 failures in 343.69s** (`sdk-sixtyfour-full-ctest-r1.log`). Corrected thread-launch shutdown passes in 0.14s; `codegen_first_build` passes in 9.02s; opt-in native D3D12/Vulkan preparation/cache/texture checks pass. Independent D3D12-only ALL/install/consumer, 19-DLL PE closure, 22-notice inventory and before/after source/vendor audits pass (`d3d-only-validation.md`); tests-only 0092 leaves its production inputs unchanged. Earlier full title BUILD_TESTING passes 118 registrations in 133.00s (`title-full-ctest-r2.log`). All log paths are under `out/rexglue-migration/`. Historical failed runs remain recorded in E19; functional game and outstanding platform/performance gates are separated in E12. |
| E2: earlier checkpoint measurements | Preserve the earlier Windows measurements: 2,100,304 native conversion words; 80 App/title-app cases; 36 null-driver packet assertions; a 4,011-case complete SDK checkpoint; 14,130 descriptor/binding assertions; 40 D3D12 fence/readback assertions including a real GPU copy without skip; 101,492 clipping checks. The earlier fifteen-patch trace checkpoint also passed its full SDK suite. These precede the 61-patch stack; their original dated run details remain in the migration plan. |
| E3: aggregate enumeration | `out/rexglue-migration/sdk-aggregate-tool-fix-test-r2.log`: 32 checks pass, including exact counts, consumption/exhaustion/close, nonaggregate handles and tool mode with no executable. |
| E4: upstream replacements | `out/rexglue-migration/sdk-upstream-retirement-tests-r1.log`: 1,158 assertions/39 cases for workspace/object-table/base/XEX. `sdk-upstream-object-retirement-tests-r1.log` in the same directory: 431 assertions/36 handle/object/identity cases. These are focused upstream tests, not a complete 61-patch pass. |
| E5: settings compatibility | `out/rexglue-migration/preparation-settings-registry-maintained-r9.log`: 18 real-registry subprocess scenarios pass, including historical logging table, invalid scalars and current-category spelling precedence. The latest fixture also covers actual kernel title-root/update-root and UI-title default layers plus consumed host/restart CLI transport arguments, preserving explicit user option/positional semantics. Current Windows retail launches pass E12; the complete settings interaction matrix remains unproven. |
| E6: public title consumers | Release fixtures against installed modular SDK: load trace 77 checks (`title-test-load-trace-release-r1.log`); refresh discovery 6,041 (`title-test-refresh_discovery-release-r1.log`); HUD 26,112 / iOS HUD 26,122 (`title-test-hud_layout_runtime-release-r2.log`, `title-test-touch_hud_runtime-release-r2.log`); actual SDL physical keyboard/controller 28 (`title-test-keyboard_controller_driver-release-r2.log`); actual public audio 6,218 including 20,000 periods (`title-test-audio_stability-release-r1.log`); achievement persistence 17 (`title-test-achievement_persistence-release-r1.log`). All paths are under `out/rexglue-migration/`. Old frame-queue/concrete manager test dependencies are ported. |
| E7: startup pixels | `tests/unit/ui/window_size_test.cpp`: 109 assertions reported for raw/1080p/4K, 1x/2x/3x density, rounding and invalid density; actual SDL object compile in `out/rexglue-migration/window-size-sdl-object-r1.log`. Latest combined test execution and native Retina round trip remain open. |
| E8: display transitions | `out/rexglue-migration/title-display-trial-tests-r1.log`: actual hidden SDL/host fixture exercises nine transitions, acknowledgement/save/marker/dispatch failure, timeout without guest frames, stale-generation/destruction callbacks, and unchanged settings/source/files. `title-app-display-trial-compile-r1.log`: actual main object builds. `d3d12-present-result-stage-test-r1.log`: 8 assertions/two actual classifier cases; `display-status-stage-compile-r1.log`: actual D3D12 object builds. |
| E9: bounded public shader trace | `out/rexglue-migration/title-test-shader-default-release-r1.log`, `title-test-shader-enabled-release-r1.log`, `title-test-shader-disabled-release-r1.log`: each registered variant passes 50 checks; enabled route includes 2,400 concurrent events, thresholds/budgets and escaped identities. |
| E10: native cache | `out/rexglue-migration/native-cache-native-regressions-r1.log`: 81 assertions; `native-cache-store-probe-tests-r1.log`: 86 public-store checks. Both are earlier focused evidence; final resource-locked native preparation/cache checks and full SDK suite pass (E1). |
| E11: async state | `out/rexglue-migration/async-pipeline-state-stage-test.log`: 18 assertions/four cases execute production state transitions, including failure, active-job async toggle and canceled preload requeue. Both backend objects build in `gpu-performance-stage-compile-r2.log`. Native MoltenVK driver execution remains unproven. |
| E12: game/platform gates | Windows amd64 retail **One Week** completes pause/resume, named results and clean exit on both D3D12 (`upgraded-song-smoke-r6-ui.log`, `upgraded-d3d12-functional-manifest-r1.json`) and Vulkan (`upgraded-vulkan-song-r2-ui.log`). The baseline D3D12 control also completes (`baseline-song-r3-ui.log`, `baseline20-functional-manifest.json`). These are functional runs with private user/cache and explicit empty DLC, **not performance comparisons**. Ultimate, the remaining game/UI acceptance matrix, matched loading/cache/render/input/audio captures and default-on/disabled trace overhead remain **pending**. Native Linux/macOS/iOS, Retina, MoltenVK and affected non-amd64 builds/runs remain **unproven**. |
| E13: explicit video intent | `out/rexglue-migration/title-video-intent-tests-r1.log`: 20 actual public UI checks cover preset fallback, explicit default/nondefault dimensions and reset. |
| E14: texture watch ownership | Smoke4 dump `out/rexglue-migration/upgrade-smoke-cache/crash-dumps/rb_blitz_12940_134394617949491272.dmp` records `std::system_error` / `resource deadlock would occur` in generation invalidation. The old recursive global lock became a nonrecursive v0.11 physical-watch mutex. Owning 0043 reuses its existing guard. Actual cache/watch fixtures pass 103 assertions in four cases both isolated and integrated (`texture-watch-stage-tests-r1.log`, `sdk-texture-watch-fix-integrated-tests-r1.log`); the original-cache negative control fails both branches (`texture-watch-negative-tests-r1.log`). Independent D3D12-only ALL rebuild/install, consumer runtime, 19-DLL byte/PE audit and 22-notice inventory pass after the fix (`d3d-only-validation.md`). Smoke5 advances into discovery and exposes separate 0090 lifetime failure, rather than proving complete gameplay. |
| E15: stable workspace lifetime | Smoke5 dump `out/rexglue-migration/upgrade-smoke-cache/crash-dumps/rb_blitz_22880_134394630118013085.dmp` faults in workspace `XamAlloc(0x10000000, 0x30)` after the 2.5 MiB XEX workspace replaces the initial 384 KiB heap. XAM retained the freed interface; all 21 staged game DLLs hash-match the installed SDK (`smoke5-game-runtime-hashes.json`). New 0090 forwards XAM/public allocations through a stable runtime interface. The ALL rebuild/install passes. Actual synthetic-XEX allocation/cross-free/enumerator/reload regressions pass 595 assertions/13 workspace cases in an isolated executable after re-registering the fixture callback on reload (`workspace-binding-reload-fixture-positive-tests-r2.log`). A coherent-layout negative control restores both old workspace bindings and fails both nondefault-header identity checks without reading freed memory (`workspace-binding-reload-fixture-negative-tests-r1.log`). The earlier integrated reload-fixture failure remains recorded. Final combined focused execution passes in the 642-assertion/16-case selection (E1). The final full SDK suite passes E1 and retail game routes pass E12; Ultimate/remaining acceptance and non-Windows execution remain open. |
| E16: failed graphics attach | The real null command processor starts its host thread, then an injected `GPU VSync` start failure exercises actual kernel attach rollback. The isolated regression passes 14 assertions (`failed-graphics-attach-positive-tests-r1.log`); the same test with the original `TitleState` reaches its five-second watchdog/abort (`failed-graphics-attach-negative-tests-r1.log`). Both actual objects compile (`failed-graphics-attach-stage-compile-r1.log`). New 0091 calls existing graphics detach before clearing the failed attachment, releasing real title-context guards before teardown. Combined ALL build/install and the 642-assertion/16-case focused selection pass (E1). The final full SDK suite passes E1; native D3D12/Vulkan/MoltenVK or non-Windows fault injection remains unproven. |
| E17: shutdown fixture readiness | `shutdown-launch-barrier-positive-tests-r1.log`: 22 assertions pass for normal and 60 ms delayed launch; ten independent repeats also pass (`shutdown-launch-barrier-repeat-1.log` through `-10.log`). The original fixture with only a 60 ms spawner delay reproduces exactly the full-suite nonempty-handles failure, with 8/9 assertions passing (`shutdown-launch-barrier-negative-tests-r1.log`). Both executables use identical production objects. 0092 preserves 2,000 alternating running/suspended attempts, the original less-than-one-second termination budget and all stop/child-exit assertions. Actual object compile and the final integrated 642-assertion/16-case selection pass (E1); final full execution passes E1 (the corrected case completes in 0.14s). Shared test source, Windows amd64 execution proven; native other hosts unproven. |
| E18: final maintained probes | `maintained-probes-sixtyfour-build-r1.log`: all four installed-package executables relink/stage with one build job. `maintained-probes-sixtyfour-ctest-r1.log`: trace, preparation, normal registration and empty registration all pass in 0.31s; unchanged rebuild reports no work (`maintained-probes-sixtyfour-noop-r1.log`). Both probe staging directories contain 21 DLLs SHA-256-identical to current install (`maintained-probes-sixtyfour-runtime-hashes.json`). Preparation explicitly selects graphics/UI/input/audio driver `none`; no native GPU or game/UI execution is claimed. |
| E19: historical failures and corrections | Preserve earlier runs: full SDK 4,073 registrations/11 skips in 370.97s passes (`sdk-full-ctest-r2.log`); after 0043, the 4,074-registration run retains a frame-fixture failure (`sdk-full-ctest-r3.log`). Selecting a 1 Hz test vblank gives real idle intervals above 50 ms independently of scheduling; ten focused reruns pass (`sdk-frame-vblank-fixture-repeats-r1.log`). Initial 0090 integration passes 557/558 assertions but loses the synthetic start callback on reload; re-registering it in the new generation yields 595 isolated workspace assertions/13 cases. The 63-patch ALL/install and 620-assertion/15-case selection pass (`sdk-final-corrections-{all-build,install,focused-tests}-r1.log`), but the following 4,078-registration full run fails the upstream shutdown fixture's nonempty-handle precondition (`sdk-final-full-ctest-r1.log`). Its fixed 20 ms sleep did not establish first launch; tests-only 0092 replaces it with bounded readiness/release barriers while retaining termination and 2,000-attempt race checks (E17). The initial four-failure run remains in `sdk-sixtyone-full-ctest-r1.log`. Unit-tests-only builds once left a stale tool after public settings layout changed: build every SDK target before tests/install. E1 records the final corrected full pass; none of these historical failures is erased. |
| E20: ring publication | Original stale-pointer regression fails (`ring-reconfiguration-negative-tests-r1.log`). D3D12 and Vulkan reproduce Ultimate startup failure at verified 1280x720 (`post-smoke-ui-final-r5/`). Temporary diagnostic D3D12 run reaches named One Week results and clean exit, 188 seconds (`post-smoke-ui-final-r6/`). Initial synchronous proposal passes 48 assertions/five cases and strict replay but violates the upstream nonblocking contract and is rejected. Current 0093 queues publication behind setup: 110 assertions/12 cases pass, including both unchanged upstream memory-wait fixtures (`ring-publication-ordered-tests-r1.log`); strict replay passes 65 patches with zero updates (`sdk-preflight-ordered-ring-r1.log`). Complete suite and final game acceptance pending. |

Ancillary tooling also retains public modular ownership: synthetic XEX key-source
parser/output tests pass four cases, trace inventory/report tests pass eleven,
and the distributable audit PowerShell parses cleanly. Evidence and exact commands:
`out/rexglue-migration/ancillary-tooling-port-ledger.md`. Linux SONAME and macOS
framework cases there use synthetic layouts; native packaging is unproven.

## Complete original responsibility ledger

Every retained candidate is linked below. A replacement row retires only its old
patch mechanism; its original behavior and stated proof gap remain accounted for.
All measurements in this ledger are recorded on 2026-11-18 or explicitly identified
as earlier checkpoints in E2/the migration plan.

| Original ID | Candidate or replacement | Scope and current consumer | Focused proof and open gate |
| --- | --- | --- | --- |
| [0001](../rexglue-sdk/0001-xthread-log-once-core-count-warning.patch) | No standalone candidate. Upstream warning gate replaces patch. | Shared kernel: `src/kernel/kernel_thread.cpp::SetActiveCPU` uses static `OncePerKey<1>` / `REXSYS_WARN_ONCE` for the same low-core warning. | Source equivalence; exact low-core log-count scenario unproven. |
| [0002](../rexglue-sdk/0002-32-bit-fixed-point-texture-conversion.patch) | [0002-32-bit-fixed-point-texture-conversion.patch](0002-32-bit-fixed-point-texture-conversion.patch). Port conversion and checked spans. | Shared fixed-point format/key semantics; D3D12 CPU spans/upload pool and Vulkan GPU conversion. | Earlier native Windows 2,100,304-word conversion pass (E2); upgraded gameplay and other native hosts unproven. |
| [0003](../rexglue-sdk/0003-trace-ntwritefile-and-scatter-reads.patch) | [0003-trace-ntwritefile-and-scatter-reads.patch](0003-trace-ntwritefile-and-scatter-reads.patch). Port bounded I/O producers. | Shared kernel `NtWriteFile` and scatter-read diagnostics feed the module-neutral 0020 trace export. | Actual producers retained; final integrated SDK suite passes (E1). |
| [0005](../rexglue-sdk/0005-codegen-skip-stamp-and-gapfill-refinement.patch) | [0005-codegen-skip-stamp-and-gapfill-refinement.patch](0005-codegen-skip-stamp-and-gapfill-refinement.patch). Port graph, stamp and gap-fill corrections. | Host codegen on Windows/Linux/macOS, generated target architectures: incoming/tail-call edges, deterministic fingerprints and unchanged manifest stamp; title generated registration consumes output. | Focused upstream regressions retained; maintained codegen fixture below. Full title address-coverage acceptance remains a separate gate. |
| [0006](../rexglue-sdk/0006-content-container-packages-and-extra-content-root.patch) | [0006-content-user-identity.patch](0006-content-user-identity.patch). Port through public content services. | Shared XAM identity, immutable content sources and aggregate enumeration metadata; title `content_progress`, DLC and shell-music consumers use public services. | E3: 32 aggregate checks, including tool mode without an executable, consume/exhaust/close and nonaggregate handles. Content package/provider native checks passed earlier; final combined SDK suite passes E1. |
| [0007](../rexglue-sdk/0007-xamalloc-heap-flag-word.patch) | No standalone candidate. Upstream allocator replaces workaround. | Shared `src/xam/xam_info.cpp::AllocHeapBlock`, `XamAlloc_entry` / `XamFree_entry`: flags 0 and 0x10000000 select title workspace; system/physical/no-zero paths remain distinct. | E4: workspace/allocation/free/failure tests, including 0x10000000 exhaustion. No obsolete heap shim retained. |
| [0008](../rexglue-sdk/0008-xex-image-bounds-checks.patch) | [0008-xex-container-bounds-regressions.patch](0008-xex-container-bounds-regressions.patch). Retain focused tests for upstream bounds. | Shared XEX filesystem loader already validates container/image bounds; candidate adds `tests/unit/base/xex_test.cpp` regressions rather than reinstating old loader code. | E4 covers upstream XEX/base tests; candidate integration passes in the final E1 suite. |
| [0009](../rexglue-sdk/0009-log-levels-table-not-cvars.patch) | No standalone candidate. Replace cvar exclusion with typed ownership and title compatibility. | Shared SDK `src/base/logger.cpp::CategoryEntry` owns `log.categories`; title `src/settings/legacy_logging.cpp` maps historical `[log.levels]`, with current spelling taking precedence. | E5: 18 actual-registry scenarios, installed SDK55; current retail launch integration passes E12; exhaustive settings UI acceptance remains open. Invalid scalars and current-name precedence are covered. |
| [0010](../rexglue-sdk/0010-input-system-state-filter.patch) | [0010-input-system-state-filter.patch](0010-input-system-state-filter.patch). Port public scoped input filter. | Shared optional title input service preserves `IInputSystem`; title `src/input/` remap, physical sampling, activity filters and modal suppression retain defaults. | E6: actual SDL physical keyboard/controller tests pass; native device/touch acceptance remains open. |
| [0011](../rexglue-sdk/0011-deferred-overlapped-delay-cvar.patch) | [0011-deferred-overlapped-delay-setting.patch](0011-deferred-overlapped-delay-setting.patch). Port typed deferred-overlapped delay. | Shared kernel dispatcher reads live typed delay, default 100 ms; zero bypasses delay. Title legacy setting aliases retain the route. | Actual dispatcher regression registered; final integrated execution passes E1. |
| [0012](../rexglue-sdk/0012-stale-native-object-handles.patch) | No standalone candidate. Upstream object identity replaces stale-handle reconstruction. | Shared `src/kernel/object/{object,object_table}.cpp` and `xboxkrnl_ob.cpp` use registered guest-body address and typed reference/open/dereference lifecycle. | E4: 431 assertions/36 cases cover closed/reused handles, guest-initialized bodies and reference lifetime. Arbitrary guest metadata is no longer a native pointer source. |
| [0013](../rexglue-sdk/0013-cvar-config-source.patch) | [0013-settled-settings-initialization.patch](0013-settled-settings-initialization.patch). Port settled settings boundary. | Shared `App::OnSettingsLoaded` runs after file/environment/CLI layers and before driver selection; title `runtime_values`, boot/path policy and logging use typed settings. | Earlier 80 app/title-app cases (E2), E5 compatibility matrix; final App suite passes E1; retail launch integration passes E12. |
| [0014](../rexglue-sdk/0014-resolution-preset-window-pixels.patch) | [0014-window-startup-pixel-size.patch](0014-window-startup-pixel-size.patch). Port startup backing-pixel contract. | Shared window API; desktop Cocoa SDL converts selected-monitor backing pixels to window coordinates once. Windows/Linux/iOS preserve pixel sizing. Title `src/settings/boot.cpp` passes `fit.client` directly. | E7: 109 window-size assertions; native Retina monitor selection/backing-pixel round trip unproven. |
| [0015](../rexglue-sdk/0015-render-resolution-instrumentation.patch) | [0015-render-resolution-instrumentation.patch](0015-render-resolution-instrumentation.patch). Port render-resolution attribution. | D3D12 viewport/scissor/render-target and Vulkan swap dimensions feed bounded diagnostics; title resolution/capture analysis consumes them. | Production producers retained; final combined tests pass E1; matched game captures remain pending E12. |
| [0016](../rexglue-sdk/0016-desktop-display-mode.patch) | [0016-d3d12-mode-change-status.patch](0016-d3d12-mode-change-status.patch). Split desktop behavior; retain D3D status correction. | Windows D3D12 presenter classifies DXGI mode-changed as connection-outdated and mode-in-progress as not-presented. Shared title `display_runtime.cpp`, `display_hotkey.h`, `display_trial.h` own transactions, full Alt+Enter consumption and Ctrl+Alt+F11 three-mode/15-second rollback without persistence. 0053/0058/0086 retain presentation/host/recovery seams. | E8: actual hidden-SDL/host acknowledgement, timeout, stale generation and failure rollback; 8 classifier assertions/2 cases. Native geometry/focus captures remain open. |
| [0018](../rexglue-sdk/0018-gpu-packet-recovery.patch) | [0018-gpu-packet-recovery.patch](0018-gpu-packet-recovery.patch). Port bounded packet recovery. | Shared primary/indirect Xenos packet processing: one-second progress deadline, physical spans, zero-length safety and consumed arguments across ring wrap. | Earlier 36 null-driver assertions and both Windows backends built (E2); final aggregate suite passes E1; retail game routes pass E12, with remaining acceptance open. |
| [0019](../rexglue-sdk/0019-trace-frame-swaps-and-input-polls.patch) | [0019-trace-frame-swaps-and-input-polls.patch](0019-trace-frame-swaps-and-input-polls.patch). Port frame/input producers. | Shared real swap-frame and input-poll counters feed 0020; `tests/unit/gpu/frame_trace_test.cpp` drives a null Xenos processor through SWAP/idle. | Actual production-path regression registered; final execution passes E1. |
| [0020](../rexglue-sdk/0020-bounded-shader-compilation-trace.patch) | [0020-bounded-shader-compilation-trace.patch](0020-bounded-shader-compilation-trace.patch). Port core trace and compilation producers; absorb 0060. | Shared single exported `rexbase` trace clock/phase/budget, typed default-on setting and legacy alias; both backend translation/creation/drain/wait and helper compilation producers. | E9: public default/enabled/disabled variants each pass 50 checks; 2,400 concurrent events exercised when enabled. Default-on/off timing captures remain open E12. |
| [0021](../rexglue-sdk/0021-graphics-preparation-lifecycle.patch) | [0021-graphics-preparation-lifecycle.patch](0021-graphics-preparation-lifecycle.patch). Port public preparation lifecycle. | Shared modular graphics service accounts processor dispatch, barriers and both cache generations; title `src/graphics/preparation_loading.cpp` consumes progress/accounting. | Earlier native empty/nonempty cache and reuse checks, earlier 4,011-case suite (E2); latest integrated launch/catalogue and native other hosts unproven. |
| [0023](../rexglue-sdk/0023-vulkan-texture-descriptor-cache.patch) | [0023-vulkan-texture-descriptor-cache.patch](0023-vulkan-texture-descriptor-cache.patch). Port immutable descriptor cache. | Vulkan on supported hosts, Apple via MoltenVK: immutable texture identity and submission/frame/pool invalidation; typed default-on control/legacy aliases. | Earlier 14,130 descriptor/binding assertions (E2); upgraded game and native Linux/Apple unproven. |
| [0024](../rexglue-sdk/0024-vulkan-descriptor-binding-reuse.patch) | [0024-vulkan-descriptor-binding-reuse.patch](0024-vulkan-descriptor-binding-reuse.patch). Port binding reuse. | Vulkan binding cache after lookup, compatible-prefix invalidation and nonblocking fence polling; Xenos draw submission consumes it. | Focused cases retained with 0023; final aggregate suite passes E1; retail game routes pass E12, with remaining acceptance open. |
| [0025](../rexglue-sdk/0025-d3d12-fence-and-resolve-readback.patch) | [0025-d3d12-fence-and-resolve-readback.patch](0025-d3d12-fence-and-resolve-readback.patch). Port checked fence/readback lifetime. | Windows D3D12 checked fence sequencing, device-loss handling, completion-gated resolve readback and deferred slot retirement. | Earlier 40 assertions include real headless GPU copy without skip (E2). Latest suite and Windows ARM64 unproven. |
| [0026](../rexglue-sdk/0026-helper-pipeline-key-identity.patch) | [0026-helper-pipeline-key-identity.patch](0026-helper-pipeline-key-identity.patch). Port current helper identities. | Shared stable recipe identity for 32 compute recipes and 11 native helper sites; trace/cache consumers retain fixed-point conversion. Removed intermediate presentation pass stays removed. | Native trace checks passed at earlier checkpoint; final combined suite passes E1; matched title capture remains pending E12. |
| [0028](../rexglue-sdk/0028-native-pipeline-caches.patch) | [0028-native-pipeline-caches.patch](0028-native-pipeline-caches.patch). Port native pipeline caches. | D3D12 and Vulkan: public build identity plus device/driver/translator fingerprints, persistence/rejection/fallback; Vulkan cache external synchronization and loader function coverage. Title preparation uses the caches. | E10: 81 native assertions and 86 public-store checks passed earlier. Resource-locked native regressions retained; final full run passes E1. |
| [0029](../rexglue-sdk/0029-application-loading-preparation.patch) | [0029-defer-shader-storage-preparation.patch](0029-defer-shader-storage-preparation.patch). Port deferred loading into module/title lifecycle. | Shared generic default remains automatic preparation; explicit deferred policy rejects late changes and survives relaunch. `TitleApp::OnTitleStopping` closes title readers before unmap on unload, failure and shutdown. | Earlier backend/title-app cases passed; actual title loading wired. Final combined lifecycle suite passes E1; retail game routes pass E12, with remaining acceptance open. |
| [0030](../rexglue-sdk/0030-required-loading-payload.patch) | No standalone candidate. Replace removed launch hook with result-bearing public gate. | Shared title `RbBlitzApp::OnTitleLaunch` rejects failed `settings::InstallMenuPayload`; SDK `LaunchTitle` calls the hook after load and before guest launch, then fails/stops/unloads on rejection. | Authored payload validation tests and source-order review. Focused App case forcing this precise payload failure remains unproven. |
| [0031](../rexglue-sdk/0031-audio-loading-scheduling.patch) | [0031-audio-loading-scheduling.patch](0031-audio-loading-scheduling.patch). Port worker budgets/audio priority; remove obsolete test dependency. | Shared preparation caps each pool at four with CPU headroom; relocated kernel APU/XMA workers request audio priority. Title audio tests use public `IAudioSystem` and an actual driver fixture. | E6: 6,218 audio checks include 20,000 actual public queue periods. Earlier Windows APU priority check passed; native POSIX worker priority/title playback unproven. |
| [0032](../rexglue-sdk/0032-bounded-audio-device-handoff.patch) | [0032-fixed-pcm-handoff-and-audio-diagnostics.patch](0032-fixed-pcm-handoff-and-audio-diagnostics.patch). Port fixed owned PCM handoff. | Shared APU mixer and SDL on Windows/Linux/macOS/iOS: 64-frame storage, configured 4..64/default 8; fixed callback chunks, bounded starvation/gap reporting and callback lifetime ordering. | E6 public full-queue/wrap/producer-consumer stress passed, including planar/interleaved samples in valid mixer range. Native playback parity and other hosts remain open. |
| [0033](../rexglue-sdk/0033-vulkan-presenter-reuse-paint-pipeline.patch) | No standalone candidate. Upstream Vulkan paint reuse replaces patch. | Vulkan presenter reuses non-null same-format pipeline, retires mismatch after wait, retries null/failure, and records format only after successful creation. | Exact source semantics inspected. Shared presenter recovery test does not prove Vulkan PSO identity; native repeated-paint/format-change creation-count measurement remains open. |
| [0034](../rexglue-sdk/0034-nonblocking-async-pipeline-submission.patch) | [0034-nonblocking-async-pipeline-submission.patch](0034-nonblocking-async-pipeline-submission.patch). Port nonblocking asynchronous publication. | D3D12/Vulkan worker completion publishes paired pipeline handle/layout on processor, defers destruction and retains preparation/EndSubmission synchronization. Title preparation consumes readiness. | Earlier queue regressions passed; 0069 E11 state tests retain pending/failure/toggle interaction. Final combined SDK suite passes E1; native Apple stress remains unproven E12. |
| [0036](../rexglue-sdk/0036-keyboard-dialog-theme.patch) | [0036-keyboard-dialog-theme.patch](0036-keyboard-dialog-theme.patch). Port keyboard theme via public style. | Shared UI opt-in prompt styling with borrowed dialog lifetime; title keyboard factory/configuration uses public values. | Focused UI checks passed earlier; actual in-game appearance/input acceptance pending E12. |
| [0037](../rexglue-sdk/0037-keyboard-controller-navigation.patch) | [0037-keyboard-controller-navigation.patch](0037-keyboard-controller-navigation.patch). Port keyboard controller navigation. | Shared prompt physical controller sampling, queued keyboard edges/repeats/cancel; title keyboard/dialog consumer. | Focused UI and E6 physical sampling checks; native game navigation pending E12. |
| [0038](../rexglue-sdk/0038-achievement-toast-theme.patch) | [0038-achievement-toast-theme.patch](0038-achievement-toast-theme.patch). Port theme, notification policy and browser override. | Shared UI public achievement style and notification service: enable policy, preview without unlock/save, persistent title browser toggle override. Achievement manager persistence remains independent. | E6: 17 actual-manager persistence checks; UI-focused checks passed earlier. Native toast/browser presentation pending E12. |
| [0039](../rexglue-sdk/0039-host-dialog-controller-state.patch) | [0039-host-dialog-controller-state.patch](0039-host-dialog-controller-state.patch). Port dialog and consumed input state. | Shared UI dispatch skips handled mouse-down/motion/wheel before HID; releases always clear held state. Scoped physical modal sampling suppresses guest input until dismissal/release. | Production paths and regressions retained; final SDK integration passes E1; remaining dialog/game acceptance is pending E12. |
| [0040](../rexglue-sdk/0040-device-open-file-accounting.patch) | [0040-mount-residency-diagnostics.patch](0040-mount-residency-diagnostics.patch). Replace private device peeks with mount residency service. | Shared public exact mount open-count diagnostics retain lifetime across retirement; title content/cache decisions use optional service. | Filesystem/content focused regressions retained; final E1 run passes. No removed Device API shim. |
| [0041](../rexglue-sdk/0041-media-keys.patch) | [0041-media-keys.patch](0041-media-keys.patch). Port media-key translation. | Shared SDL UI events map media virtual keys; title shell-music listener retains key route and guards. | Compilation/source checks; actual host media-key delivery unproven. |
| [0042](../rexglue-sdk/0042-imgui-image-textures.patch) | [0042-imgui-image-textures.patch](0042-imgui-image-textures.patch). Port owned ImGui textures. | Shared public owned texture API in exported base layer: context generations, retirement and renderer re-upload. Title icons/controller artwork consume it. | Focused UI checks and title source compilation passed earlier; native rendered context replacement unproven. |
| [0043](../rexglue-sdk/0043-texture-override.patch) | [0043-texture-override.patch](0043-texture-override.patch). Port scoped texture override providers; fold guard-aware watch removal into this owner. | Shared GPU code for D3D12 and Vulkan/MoltenVK on Windows, Linux, macOS and iOS: public registry owns BC3 mip chains and invalidates by generation. Invalidation passes its existing physical-watch guard to range removal; the one-argument destructor route still acquires its own lock. Title `src/assets/` providers remain alive through guest unload, then reset. | E14: actual cache/watch regression passes 103 assertions; original cache reproduces the recursive-lock failure. Combined SDK rebuild/full suite pass E1; upgraded retail song routes pass E12. Native rendered replacement/lifetime acceptance and non-Windows execution remain open E12. |
| [0045](../rexglue-sdk/0045-distinct-sdl-extra-buttons.patch) | [0045-distinct-sdl-extra-buttons.patch](0045-distinct-sdl-extra-buttons.patch). Port distinct extra buttons. | Shared SDL input exposes seven distinct extra buttons through physical mask, preserving Xbox mappings; title remapping keeps distinct identities. | Regression/source coverage retained; native extra-button hardware acceptance unproven. |
| [0047](../rexglue-sdk/0047-content-device-validation.patch) | [0047-content-validation-before-exposure.patch](0047-content-validation-before-exposure.patch). Port validation before exposure. | Shared filesystem/XAM validates exact indexed duplicate-node bytes over immutable provider view before publication; title DLC configuration rejects service failure. | Content/package native tests passed earlier (81 assertions across seven cases); final combined SDK validation passes E1. No deferred post-exposure validation substitution. |
| [0052](../rexglue-sdk/0052-boot-stage-timings.patch) | [0052-boot-stage-timings.patch](0052-boot-stage-timings.patch). Port boot timings. | Shared SDL controller initialization and image function registration report elapsed boot stages through bounded diagnostics; startup trace consumer retained. | Producer source retained; latest integrated startup captures pending E12. |
| [0053](../rexglue-sdk/0053-startup-paint-and-guest-output-signal.patch) | [0053-startup-output-observation.patch](0053-startup-output-observation.patch). Port startup/output observation and capture. | D3D12/Vulkan public presentation service provides frame-task-only startup pumping, guest-output refresh, successful-present sequence and owned RGBX capture; title loading, screenshot, display confirmation and gameplay preview use it. | Actual title consumers compile; E8 uses display acknowledgement. Final backend suite passes E1; matched game capture behavior remains pending E12. |
| [0056](../rexglue-sdk/0056-app-session-logging.patch) | [0056-session-log-file-bounds.patch](0056-session-log-file-bounds.patch). Port optional session log limits. | Shared typed `log.max_file_size_bytes`/`log.max_files`, defaults retain unbounded upstream logging. Title sets 2 MiB/one backup, absolute prepared session path/header. POSIX crash descriptor follows sink replacement. | Focused Windows cases passed earlier; final integrated SDK run passes E1. Native POSIX crash-during-rotation remains unproven. |
| [0058](../rexglue-sdk/0058-native-window-host.patch) | [0058-native-window-host.patch](0058-native-window-host.patch). Port registered native window host. | Windows SDL embedding uses shared public host, attach/title/focus and acknowledged display mode; weak per-window callback lifetime. Other platforms retain default SDL route. Title `platform::window_host` adapter owns registration. | E8 actual host-mode acknowledgement/rollback; native embedded geometry/focus/game capture pending E12. No persistent window integration removed. |
| [0059](../rexglue-sdk/0059-preserve-touch-mouse-source.patch) | [0059-preserve-touch-mouse-source.patch](0059-preserve-touch-mouse-source.patch). Port touch-origin identity. | Shared SDL motion/button/wheel translation preserves `SDL_TOUCH_MOUSEID` as `InputEvent::is_touch`; title mouse navigation filters touch appropriately. | Event/source checks retained; native touch/iOS acceptance unproven. |
| [0060](../rexglue-sdk/0060-default-shader-compilation-trace.patch) | [0020](0020-bounded-shader-compilation-trace.patch). Fold default-on setting into owning 0020. | Shared canonical `diagnostics.shader_compile_trace` remains true by default with typed legacy alias; no redundant candidate. | E9 verifies registered default/enabled/disabled route. Matched overhead remains pending E12. |
| [0061](../rexglue-sdk/0061-long-d3d12-operation-trace.patch) | [0061-long-d3d12-operation-trace.patch](0061-long-d3d12-operation-trace.patch). Port long D3D12 operation spans. | Windows D3D12 noncompilation work reports bounded long-operation attribution into 0020; stutter capture consumer retained. | Actual production producers retained; final SDK tests pass E1; matched game capture attribution remains pending E12. |
| [0062](../rexglue-sdk/0062-stutter-attribution.patch) | [0062-stutter-attribution.patch](0062-stutter-attribution.patch). Port stutter attribution. | Shared actual Read/Scatter, processor idle and presentation; DXGI/Vulkan operations follow backend guards, trace limits remain in 0020. Kernel I/O test executes delayed real calls. | `tests/unit/kernel/io_trace_test.cpp` registered; final integrated execution passes E1. Matched game stutter captures pending E12. |
| [0063](../rexglue-sdk/0063-auto-open-search-keyboard.patch) | [0063-auto-open-search-keyboard.patch](0063-auto-open-search-keyboard.patch). Port automatic search keyboard. | Shared public prompt lifecycle opens search keyboard; title search route preserves automatic behavior. | Focused UI checks passed earlier; game acceptance pending E12. |
| [0064](../rexglue-sdk/0064-macos-vulkan-icd-stage.patch) | [0064-pinned-vulkan-source-stack.patch](0064-pinned-vulkan-source-stack.patch). Port pinned Vulkan source/runtime stack; retain nested patch. | Vulkan supported hosts: source-built headers/loader/VMA/MoltenVK, relocatable install/runtime staging, fail-closed nested-patch fingerprint. macOS loader/ICD route; iOS direct framework route remains distinct. | Dependency identities and nested evidence below. Windows objects/source preparation checked; native Apple/Linux packaging and execution unproven. |
| [0065](../rexglue-sdk/0065-moltenvk-shader-lowering.patch) | [0065-moltenvk-shader-lowering.patch](0065-moltenvk-shader-lowering.patch). Port MoltenVK shader lowering. | MoltenVK-only precise SPIR-V operations use explicit FMA, signed-zero and NoContraction handling; translator version 14 invalidates native caches. Fragment gradient coverage retained. | Builder regressions/Windows backend object compilation passed; native MoltenVK output correctness/performance unproven. |
| [0067](../rexglue-sdk/0067-portable-vulkan-shader-storage.patch) | [0067-portable-vulkan-shader-storage.patch](0067-portable-vulkan-shader-storage.patch). Port portable Vulkan shader records. | Vulkan explicit record-layout assertions and valid-record truncation accounting preserve unsupported recipes; native-cache identity remains in 0028. | Focused storage/native fixture retained; final integrated suite passes E1; native Apple ABI/storage behavior unproven. |
| [0068](../rexglue-sdk/0068-vulkan-stall-attribution.patch) | [0068-vulkan-stall-attribution.patch](0068-vulkan-stall-attribution.patch). Port Vulkan stall attribution. | Vulkan acquire/fence/submit/replay and driver/queue wait spans remain bounded by 0020; 0073 retains these producers. | Actual producers compiled; final integrated tests pass E1; matched captures remain pending E12. No queue-wait attribution discarded with Apple policy move. |
| [0069](../rexglue-sdk/0069-moltenvk-nonblocking-pending-pipelines.patch) | [0069-moltenvk-pending-pipelines.patch](0069-moltenvk-pending-pipelines.patch). Port MoltenVK pending pipelines. | MoltenVK emits null pending pipeline without synchronous placeholder driver call. Failure clears pending state, keeps failure flag, allows valid requeue; changing async setting cannot duplicate an active job. 0034 drain/publication remains paired. | E11: 18 assertions/four production state-transition cases; both backend objects compiled. Native MoltenVK compile/stop behavior unproven. |
| [0070](../rexglue-sdk/0070-moltenvk-shared-memory-upload-batching.patch) | [0070-moltenvk-upload-batching.patch](0070-moltenvk-upload-batching.patch). Port MoltenVK upload batching. | The shared read-only-pass upload hoist uses conservative 4 KiB read/write hazards. Every draw includes vertex/index reads even on cache hits. Helper draw/clear and memexport/alias paths preserve order. MoltenVK admits the master switch by default. Android's SDK default stays off and Blitz opts in during regular startup. Windows desktop requires an explicit opt-in, an integrated Vulkan adapter and the framebuffer path. | Headless upload hazard checks and exact stack replay. Windows integrated gameplay qualification remains open. |
| [0072](../rexglue-sdk/0072-explicit-native-video-mode.patch) | No standalone candidate. Upstream typed intent replaces duplicate patch. | Shared `src/ui/video_mode.cpp::GetVideoMode` falls back only when both guest dimensions are default layer; explicit default values remain explicit. Guest video exports consume public UI mode. | E13: 20 actual public UI checks for preset fallback, explicit default 1280x720, explicit 1152x720 and Reset. Native high-DPI sizing is separate 0014 proof. |
| [0073](../rexglue-sdk/0073-moltenvk-asynchronous-queue-submissions.patch) | [0073-moltenvk-ordered-queue-submissions.patch](0073-moltenvk-ordered-queue-submissions.patch). Port Apple queue environment policy. | Apple Vulkan sets `MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0` only when absent, before both macOS/iOS loader branches; explicit overrides survive. Vulkan wait/driver trace stays in 0068. | Chronological 0073/0074 replay checked E1; native queue ordering/latency unproven E12. |
| [0074](../rexglue-sdk/0074-ios-runtime.patch) | [0074-ios-runtime.patch](0074-ios-runtime.patch). Port iOS runtime boundaries. | iOS platform/toolchain/memory/library/UIKit and direct MoltenVK framework loader; non-Apple routes retain guards/defaults. Title preinit importer/bootstrap remains in `main.cpp`/App. | iOS conditional title main object compiled; no native iOS build/importer/runtime proof. |
| [0075](../rexglue-sdk/0075-table-function-registration.patch) | [0075-table-function-registration.patch](0075-table-function-registration.patch). Port table-based registration. | Host codegen on Windows/Linux/macOS, generated target architectures including iOS: public `IFunctionRegistrar` traverses exact sentinel `kPPCImageConfig.func_mappings` order/filter. | Maintained actual registration fixture below; address-coverage acceptance remains a separate gate. |
| [0076](../rexglue-sdk/0076-ios-presentation-diagnostics.patch) | [0076-ios-presentation-diagnostics.patch](0076-ios-presentation-diagnostics.patch). Port iOS present diagnostics. | iOS Vulkan/MoltenVK bounded present/drawable logs support resume/presentation attribution; non-iOS behavior preserved. | Source/guard inspection and Windows cross-branch build evidence; native iOS capture unproven. |
| [0077](../rexglue-sdk/0077-moltenvk-replacement-drawable-size.patch) | [0077-moltenvk-replacement-drawable-size.patch](0077-moltenvk-replacement-drawable-size.patch). Port replacement drawable dimensions. | MoltenVK rechecks actual `CAMetalLayer` replacement drawable dimensions and recreation; D3D12/Linux Vulkan paths unchanged. | Source/guard inspection; native Apple resize/orientation/drawable proof open. |
| [0078](../rexglue-sdk/0078-ios-application-lifecycle.patch) | [0078-ios-application-lifecycle.patch](0078-ios-application-lifecycle.patch). Port coordinated iOS activity lifecycle. | iOS public UI-thread activity service synchronously pauses graphics/audio/clock and queue waits; BeginStop resumes waiters before joins and rejects late pause. Title UIKit callback calls directly, fails/shuts down on wrong thread; no blocking lifecycle marshal. | Conditional title object compiled; source lifetime review. Native background/foreground/shutdown tests open. |
| [0079](../rexglue-sdk/0079-chainable-application-initialization.patch) | No standalone candidate. Public lifecycle replaces protected coordinator exposure. | Shared title `RunEntry`: importer/PrepareLaunch preflight, `Init`, `LaunchTitle`, `Run`, `Shutdown`; hooks own configuration, settled settings, UI and launch phases. Idempotent init rollback covers incomplete OnInit. | Actual main/iOS branch objects compile. SDK unload precedes OnShutdown while services remain alive; native importer retry/relaunch and full game failure handling remain open. |
| [0080](../rexglue-sdk/0080-ios-resume-swapchain-retention.patch) | [0080-ios-resume-swapchain-retention.patch](0080-ios-resume-swapchain-retention.patch). Port iOS swapchain retention. | iOS Vulkan retains suspended same-size swapchain to avoid resume churn, rebuilding when required; desktop paths unchanged. | Source/guard inspection; native background/resume/orientation proof open. |
| [0081](../rexglue-sdk/0081-ios-accelerometer.patch) | [0081-ios-accelerometer.patch](0081-ios-accelerometer.patch). Port iOS accelerometer enablement. | iOS SDL sensor dependency/enablement only; other platform defaults preserved. Title touch/input consumer retained. | Native sensor delivery, orientation and lifecycle behavior unproven. |
| [0082](../rexglue-sdk/0082-forward-unhandled-posix-faults.patch) | No standalone candidate. Upstream POSIX forwarding replaces patch. | Linux/macOS `exception_handler_posix.cpp::ForwardUnclaimed` and `crash_posix.cpp` preserve prior handlers/masks, macOS SIGBUS, SA_SIGINFO/SA_RESETHAND, bounded repeat and default re-raise. | Title `tests/posix_exception_forwarding_tests.cpp` uses real child-process faults. Cannot execute on current Windows host; native POSIX run remains open. |
| [0083](../rexglue-sdk/0083-runtime-presentation-crop.patch) | [0083-runtime-presentation-crop.patch](0083-runtime-presentation-crop.patch). Port live crop/dither settings. | Shared D3D12/Vulkan presenter snapshots refresh typed settings when consuming guest output, including overlay-only paints; title runtime presentation controls consume it. | Both Windows backend modules compiled earlier; native game hot-apply/capture proof pending E12. |
| [0084](../rexglue-sdk/0084-portrait-achievement-position.patch) | [0084-portrait-achievement-position.patch](0084-portrait-achievement-position.patch). Port portrait achievement positioning. | Shared public toast style bounds retain portrait positioning; title achievement notifications use the style. | Focused UI checks passed earlier; native iOS portrait appearance open. |
| [0085](../rexglue-sdk/0085-visible-gameplay-region.patch) | [0085-visible-gameplay-region.patch](0085-visible-gameplay-region.patch). Port visible gameplay region. | Shared opt-in conservative D3D12/Vulkan scissor policy and public presentation geometry; title HUD/touch positioning consumes visible region. | Earlier 101,492 clipping checks E2; E6 HUD/touch tests pass. Actual backend game rendering pending E12. |
| [0086](../rexglue-sdk/0086-macos-skipped-paint-recovery.patch) | [0086-macos-skipped-paint-recovery.patch](0086-macos-skipped-paint-recovery.patch). Port skipped-paint recovery. | macOS skipped/occluded paint/expose/reconnect recovery in shared presenter and Apple paths; separate from D3D12 status correction 0016. | Actual fake-presenter connection recovery test retained; native MoltenVK occlusion/expose behavior unproven. |
| [0088](../rexglue-sdk/0088-windows-core-socket-dependency.patch) | No standalone candidate. Shared rexbase owns Windows socket dependency. | Windows `src/base/CMakeLists.txt` links shared `rexbase` privately to `winmm ws2_32`; shared import consumers replace old static-core transitive workaround. | Standalone public-service title fixtures link/run. Latest ALL-target SDK build passes E1; earlier 118-test title BUILD_TESTING integration passes E1; other platform dependencies unchanged. |
| **New 0089** | [0089-composable-filesystem-overlays.patch](0089-composable-filesystem-overlays.patch). New distinct filesystem composition responsibility. | Shared public immutable provider backing/redirect overlays retain open handles across mount replacement. Title payload/messages/runtime-art consumers replace private Device subclasses through public FileSystem routes. | Earlier actual SDK/title overlay checks passed; final SDK integration passes E1. Not folded into unrelated content validation/residency responsibilities. |
| **New 0090** | [0090-stable-workspace-bindings.patch](0090-stable-workspace-bindings.patch). Preserve workspace interface lifetime across image selection and reload. | Shared kernel/XAM, all supported hosts and architectures: `TitleState` forwards `ITitleWorkspace::Allocate/Free` to the currently selected heap; XAM and public `TitleRuntime::GetGuestWorkspace()` use that stable interface. Default/header size selection, zeroing, flags and allocation failure behavior remain upstream-owned. | E15: ALL build/install and isolated 595-assertion/13-case workspace pass; coherent-layout old-binding negative control fails both nondefault headers. Synthetic default/minimum/2.5 MiB XEX tests cover actual guest/public allocation and cross-free, enumerator cleanup, unload and reload. Final combined focused selection passes (E1); full suite passes E1 and retail song routes pass E12; Ultimate/remaining acceptance pending. Distinct from original 0007 flag decoding and the 0089 filesystem responsibility. |
| New 0091 | [0091-failed-graphics-attach-rollback.patch](0091-failed-graphics-attach-rollback.patch). Roll back a failed modular graphics attach. | Shared kernel on all supported hosts/architectures and applicable D3D12/Vulkan/MoltenVK/null paths: `TitleState::AttachSystems` calls existing `DetachTitle` after failed attach and before destroying the title context. Partially started command threads and memory-watch guards release before teardown waits. No backend or Apple-specific guard, public API addition or changed successful-attach default. | E16: actual null command processor plus forced second host-thread failure, 14 assertions; original-kernel negative control reaches the bounded watchdog. Distinct from 0021 preparation/storage generations and 0078 Apple activity. Combined ALL build/install and focused selection pass (E1); full suite passes E1; native-backend fault injection and non-Windows validation unproven. |
| New 0092 | [0092-shutdown-test-first-launch-barrier.patch](0092-shutdown-test-first-launch-barrier.patch). Synchronize first launch in upstream shutdown fixture. | Shared native kernel test on all supported platforms/architectures; no production/backend/default change. `tests/unit/kernel/shutdown_test.cpp` waits for a real first child and releases a live creator before termination, rather than assuming a 20 ms sleep suffices. | E17: actual object compile, 22-assertion isolated pass and ten independent repeats; original fixture plus delayed scheduling reproduces the sole full-suite failure. Retains 2,000-attempt/alternating-suspend race and original termination/exit budgets. Integrated focused selection passes (E1); final full SDK validation passes E1. Distinct from 0011 overlapped-fixture lifetime and 0062 diagnostics; D3D testsOFF production proof unaffected. |
| New 0093 | [0093-ordered-ring-publication.patch](0093-ordered-ring-publication.patch). Order new publication behind setup and retire the previous write pointer. | Shared Xenos/null/D3D12/Vulkan paths across supported platforms and architectures. Preserve nonblocking setup and upstream memory-wait tests. No settings/default changes. | E20: original stale-publication failure reproduced. Initial synchronous proposal rejected; ordered revision passes 110 assertions/12 cases and strict replay. Full suite and final game checks pending. |

| [Nested MoltenVK 0001](thirdparty/moltenvk/0001-retain-presentation-drawable.patch) | Retained by [0064](0064-pinned-vulkan-source-stack.patch). | Apple MoltenVK drawable acquisition, release and callbacks. Keeps unknown timestamps for tagged physical-device observations used by 0126. | Exact source preparation and replay evidence below. |

## Vulkan source and runtime identity

On Windows, the dependency preparer runs its Git commands without new console
windows. This affects host tooling only.

Patch 0064 owns source dependency preparation, staging/install aliases and the
nested patch audit. The versioned SDK manifest `cmake/rexglue_vulkan_stack.json`
selects Vulkan SDK dependency version `1.4.357.0` and these exact source identities:

| Source | Commit / canonical patch identity |
| --- | --- |
| Vulkan-Headers | `e3b1eec08173d6b825cd3ac88c885a63b621504a` |
| Vulkan-Loader | `5f157b62e333c63260d05d81bf66faa216ab0fb8` |
| VulkanMemoryAllocator | `1d8f600fd424278486eade7ed3e877c99f0846b1` |
| MoltenVK | `db445ff2042d9ce348c439ad8451112f354b8d2a` |
| Retained drawable patch SHA-256 | `e869ffbf2c1cab4addfcc44516735eae68295a3f340f696af757bd0cd8da7` |

The SDK-bundled `cmake/patches/moltenvk/0001-retain-presentation-drawable.patch`
must match the canonical repository patch; mismatch fails preparation. Windows
uses relocatable loader/runtime staging; desktop macOS retains loader/ICD routing;
iOS loads its MoltenVK framework directly. 0073 sets the absent-only queue policy
before either Apple loader branch. `out/rexglue-migration/apple-nested-moltenvk-replay-r1.log`
and `dependency-stack-moltenvk-prepare.log` record nested replay/preparation. No
native Apple source build or execution is claimed.

## Public title lifecycle replacement

The title now uses `rex::app::TitleApp` and public modular services. Native restart
bootstrap and iOS importer preflight precede `Init`; configuration/settings/UI
hooks run at their public lifecycle boundaries. `OnTitleLaunch` installs required
payload/services and rejects failure before guest launch. `OnTitleStopping` closes
content-progress, probe, display-trial and reader workers before unmap; retained
asset/provider lifetimes are released after guest unload. `Shutdown` is idempotent.
Incomplete `OnInit` performs explicit rollback because SDK OnShutdown is called
only after OnInit completed. SDK title stop/unload precedes OnShutdown while
services are still available. This source call-order audit replaces 0030/0079
mechanisms; native importer/relaunch/failure captures remain open.

## Replay and maintained probes

Validate or apply only in an independent SDK checkout:

```powershell
python scripts/setup/check_sdk_migration.py --sdk-checkout out/rexglue-migration/worktree/rexglue-sdk --windows-compatible --apply
python scripts/setup/check_sdk_migration.py --sdk-checkout out/rexglue-migration/worktree/rexglue-sdk --windows-compatible
```

On POSIX omit `--windows-compatible` for exact-byte and untracked-source audits.
The checker uses the production replay engine, refuses the production SDK path
and enforces the full release commit. Replay proves application/context and final
source agreement; it does not certify game behavior or migration completeness.
Regenerate dependent contexts chronologically and retain corrections in their
owning ID. Production adoption is complete as an integration step; the migration
plan retains the unverified formal performance and native-platform/package gates.

The maintained registration/trace/preparation fixture builds against an installed
v0.11 SDK with Clang 20 or newer. Supply absolute paths for local inputs:

```powershell
cmake -S tests/sdk_migration -B out/sdk-migration-probe -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH=<installed-sdk> -DRBBLITZ_MIGRATION_XEX=<default.xex> -DRBBLITZ_WINDOWS_TEST_RUNNER=<rb_blitz_windows_test_runner.exe>
cmake --build out/sdk-migration-probe
ctest --test-dir out/sdk-migration-probe --output-on-failure
cmake --build out/sdk-migration-probe
```

On POSIX omit the Windows runner argument. The final unchanged build should report
no work. The fixture generates the supported title in its build tree and compiles
its actual registration implementation against controlled image tables. It does
not launch the game. Additional probes check installed public trace exports,
legacy alias/two-session reset and the public preparation service without starting
a graphics driver. Address coverage remains a separate migration gate. Run Windows
payload executables through `rb_blitz_windows_test_runner.exe` so faults stay in
the console/CTest log. Keep Release fixtures matched to the installed Release SDK.

The final 0093 worker-reentrant refinement preserves FIFO when a guest interrupt
publishes while older setup is queued. Focused 114-assertion/13-case coverage and
strict 65-patch replay pass (`ring-worker-order-tests-r1.log`,
`sdk-preflight-worker-fifo-r1.log`). The complete final SDK suite passes 4,069
executed tests out of 4,081 registrations with 12 skips and zero failures; the
filesystem-link skip passes separately with native permissions. All 119 title
tests pass. The preceding ordered revision passes Ultimate One Week on D3D12 and
Vulkan, 185 seconds/results/clean exit each (`post-smoke-ui-final-r8/`). Final
title window/artwork acceptance, matched performance and adoption were open at
that checkpoint. Production now uses this registered stack; see the migration
plan for subsequent acceptance and the still-open formal gates.
