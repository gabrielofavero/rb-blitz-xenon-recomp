# Enhancement toggles

`kernel.user_language` (Blitz default **0**, applied at launch) follows the
system at 0 or selects an XLanguage ID. Help & Options → Game → Startup stores
Auto or a locale token in the profile. Changing it there reloads the game's
locale immediately and refreshes the settings page. Auto uses the system
language detected at launch. File, environment, and command-line settings
have precedence. See the
[translation plan](../plans/finished/2026-11-29-translation-plan.md).

| Setting | Behavior | Default and scope | Implementation |
| --- | --- | --- | --- |
| `blitz.diagnostics.mobile_rotation_preview` | Publish the macOS window through the mobile geometry path | Off by default. Requires `blitz.diagnostics.mobile_preview` and applies for the current launch. | [Runtime settings](../../src/settings/runtime_settings.cpp) and [window policy](../../src/ui/gameplay_presentation.cpp) |

`gpu.xenos.direct_host_resolve` (SDK default **true**) enables the fused
single-owner RGBA8 resolve on D3D12 RTV and Vulkan FBO. Disable it to compare
the general EDRAM dump and copy route. SDK patch 0106 owns eligibility and
dispatch. Patch 0104 supplies the scaled edge-fill policy.

`gpu.xenos.skip_unchanged_shader_constants` (SDK default **true**, startup-only)
keeps current D3D12 and Vulkan shader bindings after bit-identical bulk ALU,
bool and loop writes. Disable it for matched testing of constant upload work.
SDK patch 0109 owns the comparison.

`blitz.performance.pace_gpu_ring_wait` (Android default **true**, otherwise **false**, startup-only)
paces repeated polls of the same guest graphics ring cursor at the verified
ring-space call site. The guest watchdog and non-ring calls retain their
original logic. Windows desktop uses a thread-local high-resolution timer
when available. The matched Shader Run workflow can enable it explicitly.

`blitz.performance.event_gpu_ring_wait` (Android default **true**, otherwise **false**, startup-only)
allows ring pacing to wake on the exact Xenos shader event write. It requires
`blitz.performance.pace_gpu_ring_wait`. The original watchdog and cursor
recheck run after the bounded wait. SDK patch 0111 owns event publication.
Android graphics recovery disables ring pacing; unsupported event addresses
use the original polling path when event pacing is enabled.

`gpu.vulkan.direct_rgba8_texture_load` (SDK default **false**, startup-only)
writes qualifying tiled RGBA8 texture reloads into a typed storage image.
Eligible images use the same guest layout and texture invalidation rules as
the scratch-and-copy path. Patch 0110 owns the Vulkan capability and fallback
checks.

`gpu.d3d12.resolve_direct_to_texture` and `gpu.vulkan.resolve_direct_to_texture`
(SDK default **false**, startup-only) refresh a matching cached RGBA8 image
during the fused resolve. The dispatch also writes canonical guest bytes.
Eligible paths are scaled D3D12 RTV and Vulkan FBO. Patch 0112 owns the
write-through dispatch and exact texture watch retention.

`gpu.xenos.native_2x_msaa` requests native host backing for guest 2× MSAA on
capable attachment paths. In a backing comparison, keep `gpu.xenos.swap_post_effect`
identical in both launches. The Windows AMD64 and Xbox Dev Mode
`msaa_2x_backing` receipts show the actual host sample count and allocation
for the first guest 2× color and depth/stencil targets. Vulkan FBO uses
existing 4× emulation when 2× integer sampled views are unavailable and the
corresponding 4× views are supported.

`gpu.vulkan.resolve_direct_to_texture_windows_integrated` (Windows desktop,
SDK default **false**, startup-only) selects automatic write-through resolves
on an integrated adapter with the effective Vulkan framebuffer path. Normal
Windows AMD64 Blitz startup enables this policy. An explicit
`gpu.vulkan.resolve_direct_to_texture` value takes precedence. Direct host
resolve, typed storage and texture eligibility still govern each dispatch.

`gpu.vulkan.bounded_transfer_render_area` (SDK default **false**, startup-only)
bounds Vulkan FBO ownership-transfer and resolve-clear render areas to the
affected rectangles. Patch 0113 owns the pass bounds and pass reuse checks.

`gpu.vulkan.bounded_draw_render_area` (Android Vulkan, default **false**, restart)
bounds eligible ordinary host-target passes by the aligned union of emitted draw
scissors, preserving the full area for uncertain draws, commands and transfer
reuse. It has an independent opt-in for device comparisons. Patch 0150 owns the
ordinary draw-pass admission and deferred render-area amendment.

`gpu.vulkan.omit_read_only_attachment_stores` (Android Vulkan, default **false**,
restart) omits the dynamic-rendering store operation for attachments proven
unwritten across an eligible ordinary pass. Combined depth/stencil is handled
jointly. Aliased images, unknown draws and transfer reuse keep STORE. Patch 0151
owns the deferred store amendment.

`gpu.vulkan.android_reciprocal_transfer_pitch` (Android Vulkan, default **false**,
restart) uses the same exact 0127 integer reciprocal source-pitch calculation for
ownership transfers on Android host targets. Patch 0153 owns Android admission.

`gpu.vulkan.defer_scaled_rgba8_resolves` (SDK default **false**, startup-only)
keeps eligible 2× RGBA8 resolves in their cached image until an overlapping
guest-layout access needs the deferred pixels. It requires `resolve_direct_to_texture`.
Patch 0114 owns the native backing lifetime and materialization.

On Android, Blitz supplies title defaults for direct RGBA8 loads, write-through
resolves and deferred resolves during regular startup. Vulkan format support,
the storage image layout and texture eligibility determine which operations use
these paths. The existing graphics recovery preset uses the SDK defaults.
Physical-device qualification is tracked in the
[Android runtime optimization plan](../plans/finished/2026-12-12-android-runtime-optimization-plan.md).

`gpu.vulkan.separate_present_queue` (Android Vulkan, default **true**, startup-only)
uses a second graphics-family queue for WSI presentation when available. Game and paint
submissions still use queue 0. Same-build comparisons can turn the option off.
Patch 0145 owns queue admission, semaphore lifetime and presentation retirement.
See the [Android performance plan](../plans/in-progress/2026-12-21-android-quest-performance-plan.md).

`gpu.vulkan.android_display_timing_capture` (Android Vulkan, restart-scoped) writes a bounded host paint and surface-presentation CSV. The setting is activated by `blitz.diagnostics.probe_frame_timing` with the diagnostics directory path, and can be explicitly configured. It admits `VK_GOOGLE_display_timing` only where exposed. SDK patch 0147 owns the Android capture.

`gpu.vulkan.gpu_timing_sample_interval` (Android Vulkan, defaults to **60** guest
frames, restart-scoped) records sparse native submission timestamps. Set it to
`0` to disable sampling. Full GPU timing takes precedence, and the recovery
profile disables ordinary sampling by default. SDK patch 0148 owns sampling.

`gpu.vulkan.gpu_timing_sample_scopes` (Android Vulkan, default **false**, restart)
extends those sampled frames with native draw-pass, attachment, resolve and
present scope timestamps. The full-timing mode takes precedence. If the larger
query pool is unavailable, submission-only sampling continues. SDK patch 0152
owns sparse scope attribution.

`gpu.vulkan.gpu_timing_sample_draw_pass` (Android Vulkan, default **0**, restart)
selects a 1-based ordinary draw-pass ordinal for shader, recipe and draw workload
receipts on sampled scope frames. `gpu.vulkan.gpu_timing_sample_draw_groups` enables
additional timing for a bounded set of contiguous pipeline groups within that
pass. `gpu.vulkan.gpu_timing_sample_draw_group_first = 0` rotates the timing window
between samples; a positive value selects a fixed starting group. Group timings
are diagnostic and may affect tile scheduling. SDK patch 0154 owns this mode.

`gpu.vulkan.android_static_pixel_registers` (Android Vulkan, default **false**,
restart) emits individual SPIR-V function variables for pixel GPRs with only
absolute register accesses. Dynamically addressed pixel registers and vertex
shaders retain the existing array representation. SDK patch 0155 owns this trial.

`gpu.vulkan.android_unsigned_pixel_textures` (Android Vulkan, default **false**,
restart) admits a pixel pipeline variant when the current texture bindings are
valid, unsigned, ordinary 2D and support native image-view swizzle. The generic
pipeline remains available for unsupported bindings or a pending optional variant.
SDK patch 0156 owns the admission and optional variant compilation. The audited mixed cube/2D
shader additionally admits an unsigned 2D slot with a separate valid cube slot,
retaining the cube sampling path.

`gpu.vulkan.android_unsigned_vertex_textures` (Android Vulkan, default
**false**, restart) specializes ordinary 2D vertex texture fetches for eleven
audited shader families when the active image views are valid and unsigned.
It combines with the native multimesh and packed vertex-input variants and
the selected pixel pipeline. Pending combinations retain a ready older
packed, native or ordinary pipeline. SDK patch 0164 owns this variant.


`gpu.vulkan.android_direct_shared_memory_loads` (Android Vulkan, default **false**,
restart) uses native nonuniform storage-buffer descriptor indexing for split
guest shared-memory loads on capable Vulkan 1.2+ devices. The existing split
descriptor layout and out-of-range zero behavior are preserved. SDK patch 0157
owns the capability-gated load path.

`gpu.vulkan.android_native_multimesh` (Android Vulkan, default **false**, restart)
uses native indexed instancing for six audited multimesh vertex shaders when the
whole mesh, shader-specific guest constants and CPU-owned uploaded index stream are proven.
Incomplete, invalid or GPU-owned buffers and pending optional pipelines retain
the software-instanced draw. SDK patch 0159 owns this candidate.

`gpu.vulkan.android_native_multimesh_vertex_input` (Android Vulkan, default **false**,
restart) uses two raw integer vertex attributes for proven native multimesh draws.
It requires the native multimesh option and supported Vulkan formats and buffer
usage. The shader retains guest endian and format decoding; unavailable packed
pipelines retain the native shader-fetch path. SDK patch 0160 owns this candidate.
SDK patch 0161 independently prepares enabled Android optional variants from
successful generic recipes during ordinary loading and menu submissions. Live
binding and geometry checks still govern selection, and optional preparation
uses background workers outside the required readiness barrier.

`gpu.vulkan.gpu_timing_sample_multimesh` (Android Vulkan, default **false**,
restart) adds bounded exact multimesh vertex shader state and CPU-uploaded index
prefix diagnostics to the selected sampled ordinary draw pass. Enable sampled
scopes and select a draw pass to collect receipts. SDK patch 0158 owns this mode.

`gpu.vulkan.shared_memory_fine_cpu_write_watches` (Android Vulkan, startup-only)
uses smaller CPU write-watch groups to reduce repeated shared-memory validation.
Blitz enables it for regular startup. Set it to `false` for a same-build
comparison with the existing 64-page groups. SDK patch 0149 owns the policy.

`gpu.xenos.gpu_timing` (SDK default **false**, startup-only) enables native
graphics queue timestamps on D3D12 and Vulkan, shared Xenos packet counters
and logical host-attachment work by destination EDRAM owner.
`gpu.xenos.pm4_capture` (SDK default empty, startup-only) selects a decoder
capture output path. `pm4_capture_phase`, `pm4_capture_skip_swaps` and
`pm4_capture_frames` choose its bounded frame interval under `gpu.xenos`.
SDK patch 0116 owns these diagnostics.

`gpu.vulkan.apple_time_draw_passes` (Apple Vulkan, default **false**,
restart-scoped) adds ordinary draw-pass timestamp spans to
`gpu.xenos.gpu_timing` captures. Frame reports keep submission totals
separate from the inclusive draw, resolve and attachment spans. Use
short captures because MoltenVK timestamp sampling can add Metal work.
[SDK patch 0120](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/e4f430f0068bded110b31577ab79612a64f3dbe8)

`gpu.vulkan.windows_time_draw_passes` (Windows desktop Vulkan, default
**false**, restart-scoped) adds ordinary draw-pass timestamps to
`gpu.xenos.gpu_timing` captures. Use short attribution runs. The Windows song
report includes pass timing by guest submission position and reports
incomplete timing coverage.

`gpu.vulkan.apple_name_fragment_shaders` (Apple Vulkan, default
**false**, restart-scoped) names MoltenVK guest fragment entry points
by microcode hash and translation key. Use Metal GPU Counters in
Instruments to sample the named programs. `gpu.xenos.dump_shaders`
can save the matching guest microcode and Vulkan translation.
[SDK patch 0120](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/e4f430f0068bded110b31577ab79612a64f3dbe8)

`gpu.vulkan.apple_static_transfer_pitch` (Apple MoltenVK, default
**false**, restart-scoped) specializes ownership transfer shaders using
the bound source image's EDRAM tile pitch. This lets Metal optimize the
integer division in source coordinate calculation. Each used pitch can
create a shader variant. Set `apple_static_transfer_pitch = true` under
`[gpu.vulkan]` in `rb_blitz.toml` or pass
`--gpu.vulkan.apple_static_transfer_pitch=true` at launch.
[SDK patch 0127](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/80e5febf2a6be2f2ec8816a535259db782576355)

`gpu.vulkan.apple_reciprocal_transfer_pitch` (Apple MoltenVK, default
**false**, restart-scoped) replaces the primary source tile division and
remainder with exact integer multiply, shift and subtract. Source pitches
share the same pipelines, including the ones prepared by the iOS live
resize warmup. Blitz enables this on iOS outside safe graphics. The static
pitch setting takes precedence when enabled.
[SDK patch 0127](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/80e5febf2a6be2f2ec8816a535259db782576355)

`gpu.vulkan.apple_share_paint_fence` (Apple MoltenVK, SDK default **false**,
restart-scoped) retires overlay resources on the same submission fence as
the paint. This removes the empty submission used solely to signal the UI
fence. Blitz enables this on iOS outside safe graphics. Set it to false
for a matched comparison with the separate UI fence.
[SDK patch 0133](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/f86182b2be6e8001ee22ebf26d2b63a14c114332)

`gpu.vulkan.apple_blitz_unsigned_filter` (Apple MoltenVK, default **false**,
restart-scoped) removes component conversion branches from the Blitz 15-tap
fragment when its current texture view supplies four unsigned components.
The variant uses the same sample coordinates, gradients, sampler and view
swizzle. It is available with asynchronous Vulkan pipeline creation. The
generic pipeline handles signed, biased and gamma bindings and serves draws
while the variant compiles or if creation fails. Set
`apple_blitz_unsigned_filter = true` under `[gpu.vulkan]` in `rb_blitz.toml`
for a matched capture. The opt-in variant stays out of portable pipeline
storage. The M1 fixture measures the eligible fragment in isolation. Whole-song
performance and iPhone thermal behavior still need device measurements.
[SDK patch 0139](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/fdbf4020c09baab02237b08a8edc8338bb57cb12)

`gpu.vulkan.apple_display_timing_capture` (Apple Vulkan, default empty,
restart-scoped) accepts a CSV output path. It records the drawable and
mailbox extents and host paint timing for fence wait, image acquisition,
command recording (including overlays), submission and queue presentation.
On supported devices the patched MoltenVK runtime also records completed
drawable presentation times. Missing native times are recorded as zero.
The presenter retains a bounded set of observations and writes them on
shutdown or when iOS backgrounds the app. On iOS, set the path to
`Diagnostics/apple-display.csv` to write under the app's Documents folder.
`matched_performance.py guest-song` can align those receipts to a song
window with `--apple-display`. Record the loaded MoltenVK binary's hash
before using these rows for displayed-frame qualification. [SDK patch 0126](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/33ad92a430d76f1e34bd9366eb9a2d66e624cf27)

`gpu.vulkan.ios_moltenvk_perf_log` (iOS MoltenVK, default **false**,
restart-scoped) enables native driver performance tracking. The
`ios_moltenvk_queue` rows in `Diagnostics/game.log` report interval counts
and mean durations for Metal command buffers, command encoding, drawable
acquisition and asynchronous queue waits. `ios_moltenvk_shaders` reports
shader translation, library and pipeline compilation, and cache activity
when observed. Metal commit-to-completion time includes waits and can
overlap other submissions. Compare tracking on and off for capture overhead.
[SDK patch 0134](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/12854edeaae64d1a1f7ad79c1a6df9790a4f399b)

`gpu.xenos.compact_rgba8_render_targets` (SDK default **false**, restart)
starts eligible single-sample RGBA8 targets with fewer physical rows.
A larger draw, transfer or clear promotes the target to full size and
retires the prior backing at the submission fence. Patch 0115 owns the
allocation and growth policy. D3D12 requires mixed output dimensions.

`gpu.xenos.skip_known_zero_stencil_transfers` (SDK default **false**, startup-only)
keeps the destination stencil clear and omits per-bit copy draws when the entire
depth source tile range is proven to contain zero stencil. Blitz defaults it to
**true** on Windows x64 desktop for D3D12 and Vulkan. The SDK applies the skip
only to eligible transfers on host render targets, including RTV and FBO.
Patch 0119 owns the transfer logic.

`gpu.vulkan.resolution_scale_strict` (SDK default **false**, startup-only) refuses
unsupported draw multipliers and dense scaled-resolve allocations that exceed a
conservative device budget, including sparse-to-dense fallback. Off retains the
SDK's warning-and-clamp policy. Blitz requires true while resolution profiles are
active so native labels cannot silently describe a reduced backend scale.
SDK patch 0097 owns admission; D3D12 keeps its existing path. See
[render scale and recovery](../settings/graphics.md).

`gpu.vulkan.shared_memory_snapshot_cache_mb` and
`gpu.d3d12.shared_memory_snapshot_cache_mb` (SDK, restart-scoped) bound private
CPU copies of recorded uploads for their respective backends. Exact
comparisons skip unchanged GPU copies while retaining frame refresh and
write tracking. The SDK defaults each budget to 0 (disabled) and accepts 0
to 128 MiB. Blitz defaults the selected Windows x64 desktop D3D12 or Vulkan
backend and the Xbox UWP D3D12 backend to **32 MiB**. Android Vulkan also
defaults to **32 MiB** when the payload and page maps fit within half of the
uncommitted portion of the mobile application memory budget. The budget
covers CPU copies and applies across the selected backend's render-target paths.
GPU writes and explicit cache
invalidation retire matching snapshots. Allocation failure falls back to
ordinary uploads. SDK patch 0101 introduces the Vulkan trial and 0121 owns
the shared policy and D3D12 integration.

Safe graphics leaves the title defaults unset. Explicit file, environment and
command-line settings take precedence. To roll back the defaults on the next
launch, set the selected backend's
`shared_memory_snapshot_cache_mb` to `0` and
`gpu.xenos.skip_known_zero_stencil_transfers` to `false`.

`gpu.vulkan.host_memory_backing` (SDK, default **true**, restart-scoped) imports
aligned anonymous host pages for large buffers on Apple MoltenVK when supported.
Off retains the original private allocations. Logical addresses, resolution,
upload snapshots and synchronization stay the same. Unsupported drivers/imports
fall back to private allocation. SDK patch 0098 owns the helper and lifetime.
See the [memory study](vulkan-performance.md#apple-gpu-memory-retention-2026-11-26).

`MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM` (MoltenVK environment variable, restart-scoped)
defaults to **1 (LZFSE)** on macOS and iOS. It compresses retained shader source
for pipeline-cache export. Explicit **0** keeps uncompressed source; any explicit
value is preserved. SDK patch 0098 applies the default in both Apple loader routes.
See the [memory study](vulkan-performance.md#apple-gpu-memory-retention-2026-11-26)
for cache budgets, retention limits and validation.

`MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS` (MoltenVK environment variable,
restart-scoped) now defaults to **0 on macOS** when absent. Metal command encoding
and drawable acquisition run on MoltenVK's ordered dispatch queue, preventing
those CPU waits from holding the app's shared Vulkan queue mutex. Explicit **1**
retains the driver's synchronous caller-thread path. Both paths preserve Vulkan
semaphore/fence ordering. SDK patch 0073 implements the default in the Mac loader;
the [frame-pacing study](vulkan-performance.md#native-scale-frame-pacing-and-queue-serialization-2026-11-15)
records the confirmed blocking path and the pending manual performance check.

`blitz.gpu.fps_limit` (default **60**) paces completed guest iterations in menus
and gameplay. The settings screen offers 30, recommended 60, 120 and Unlocked.
Unlocked stores `uncapped` and bypasses the guest limiter. V-Sync on the same
page controls standard guest vblank pacing and D3D12/Vulkan presentation policy.
Turn V-Sync off to exceed the standard 60 Hz guest pacing. The SDK presenter
cap `gpu.frame_limit` defaults to `0`, which leaves its own limiter off.

`blitz.diagnostics.probe_framerate` (default **false**, restart-scoped) writes one
bounded line per wall-clock second with completed guest main-loop draw counts,
guest present-routine call counts, and the sample count and latest input/output
of Blitz's song-clock filter. The probe has no on-screen UI and does not change
the guest refresh or limit. These counts do not measure physical display
scanout. See the [framerate expansion plan](../plans/finished/2026-10-25-framerate-expansion-plan.md)
and [framerate_probe.cpp](../../src/diag/framerate_probe.cpp).

`blitz.diagnostics.probe_frame_timing` (default **false**, restart-scoped)
records completed guest draw and swap calls with elapsed draw time, route and
song attempt. A 4 MiB rolling buffer holds about nine minutes at 60 draws and 60
swaps per second. The diagnostic writes `Diagnostics/guest-frame-timing.csv`
under the user data root at title stop and when iOS enters the background.
Guest timestamps share a clock with the SDK compile trace. Display delivery
and GPU execution can be collected separately with the native renderer diagnostics.

`audio_stream_catchup` (Audio, default **true on macOS and iOS**, **false elsewhere**,
restart-scoped) uses bounded original guest polls, paired 128 KiB compressed reads
and missed half-ring refill handling to prevent audio DMA replay after long
render frames. Off retains the title's original buffering cadence; it does not
change the audio device's latency setting or replace the song clock. Implemented
in [audio_stream.cpp](../../src/hooks/audio_stream.cpp); verified addresses and
measurements are in the [Mac performance follow-up](vulkan-performance.md#root-cause-follow-up-rendering-cost-and-audio-rewind-2026-11-15).

`gpu.vulkan.shared_memory_upload_batching` (GPU/Vulkan, hot-reload) enables
dependency-checked upload batching on MoltenVK and Android Vulkan. The SDK
default is true on Apple and false on Android. Normal Android Blitz startup
enables it. Android graphics recovery and explicit opt-out retain immediate
ordered transfers. Windows integrated Vulkan also requires the startup opt-in
below, which Blitz supplies as a title default on Windows AMD64.
SDK patch 0070 and
the same [performance study](vulkan-performance.md#root-cause-follow-up-rendering-cost-and-audio-rewind-2026-11-15)
record its barriers, alias checks and measured limits.

`gpu.vulkan.shared_memory_upload_batching_windows_integrated` (Windows desktop,
SDK default false, restart-scoped) admits a Vulkan framebuffer path on a selected
integrated adapter to the same upload batching. It requires the master setting
above. Normal Windows AMD64 Blitz startup enables it. The regular path
applies when the device, renderer or draw is ineligible. The startup log
records adapter, framebuffer and enablement checks. An explicit `false`
restores ordered transfers on Windows. [SDK patch 0070](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/5e46ff0b9b2bf761587f09756e0df4d72ed934a1).

`gpu.d3d12.isolate_presentation_queue` (Windows AMD64, default false,
startup-only) gives swap-chain painting and DXGI presentation their own direct
queue. Guest rendering and readback use the guest queue. With V-Sync, busy
presents retry the same frame outside DXGI, with a blocking fallback. The shared queue
is used if initialization of the second queue fails. The startup log reports
the effective topology. [D3D12 presenter](../../rexglue-sdk/src/gpu/xenos/host/d3d12/d3d12_presenter.cpp).

The menu-return refresh is part of every boot and has no diagnostic toggle. After a durable
settings commit, the guest rebuilds the splash rows and authored library header using current
visibility. The header has routes for all eight Messages, Recommendations and RhythmVerse
combinations. The RhythmVerse master is still boot-seeded; these settings retain their restart
strategies until the full route is verified. See [hot-apply plan](../plans/finished/2026-10-24-settings-hot-apply-plan.md)
P6 and [menu payload](../../src/settings/menu_payload.cpp).

`settings_ultimate_refresh_trial` (default false) enables guarded guest assignments after durable
Ultimate commits. The provider must be active and compatible. Timer's song-entry and Personal
Best's next-selection assignments run in production without this flag and have measured
hide/show effects. The remaining song-entry HUD/visual and construction assignments are trials;
their visible consumers or reversals are unverified, so those rows retain restart strategy.
Gold Star Progress also retains restart strategy without a live assignment receipt. See
[hot-apply plan](../plans/finished/2026-10-24-settings-hot-apply-plan.md)
P5 and [settings screen](../../src/ui/settings_screen.cpp).

`song_load_crash_recovery` (Runtime, default **true**, restart-scoped) enables
the Windows external monitor that restarts a fatal process exit during an active
song load, returning through normal discovery to the native main-menu crash
dialog. Off disables fatal-exit recovery; the independent optional-MIDI-track fix remains
active. `song_load_recovered` is an internal one-shot reason; development-only
`song_load_test_crash` defaults false and is removed from replacement arguments.
Recovery automatically starts discovery with the local user and skips offline
prompts for that boot. It preserves the DLC Menu Songs setting and its launch
overrides, so enabled background songs still prepare through the normal path.
See [Load Guard part 4](../plans/finished/2026-10-13-load-guard.md),
[crash_recovery.cpp](../../src/loading/crash_recovery.cpp) and
[song_load_monitor.cpp](../../src/platform/song_load_monitor.cpp).

**Load Guard** (General → Launch) adds the separate
`general.load_guard` / `song_load_guard` enum: **Off / 30s / 60s**, default 60s.
A successful settings commit applies to the next song attempt without restarting.
At expiry the external monitor ends the unfinished process, waits for exit and
fast-boots to the main menu with a timeout-specific native dialog. Completion,
manual departure and window close retire the deadline; waiting for A after load
completion does not count. System sleep/hibernate is excluded, focus loss is not.
Intentional debugger/process suspension needs Off. The helper starts even with
both recovery controls Off so a later live timeout change works.
`song_load_timeout` is the consumed internal 30/60-second reason;
`song_load_test_stall` is a default-false, one-attempt diagnostic removed on
recovery. See [part 5 of the evidence](../plans/finished/2026-10-13-load-guard.md).

The contract for the customization features in
[plans/customization-plan.md](../plans/finished/2026-10-03-customization-plan.md) (R1–R9, plus R10 below, which a
follow-up request added). **The original default-off policy has deliberate exceptions:** R3
ships on, because the two questions it answers can no longer be answered on an install with no Rock
Central to reach, R10 ships on, because its subject is the Ultimate mod's own screen and it does
nothing without that mod installed, R6 ships on for native menu mouse support, and **R9 ships on
since 2026-10-14** — the menu's DLC background music became an in-game setting on that date
(`general.dlc_menu_songs`, "DLC Menu Songs" on Help & Options → Downloadable Content), and both its
row default and this cvar's default are `true`, so a boot that has chosen nothing keeps today's
behaviour. This page is the table the plan's contract 1 promises: what each
toggle gates, what the faithful (off) behaviour is, and which prompt implements it — or, for the
remaining planned ones, what will. R3, R5, R6, R9 and R10 are implemented; R7's persisted
cache was retired on 2026-10-28 after the [comparison](../performance/dlc-cache-comparison-2026-10-27.md).
R3, R5 and R10's evidence is [main-menu-flow.md](main-menu.md), R7's historical
implementation is described in [dlc.md](../tech-guides/dlc.md) §4.1, and R9's is
[menu-music.md](main-menu.md).

R6 uses `mouse_ui_nav`, outside the `[enhancements]` table; the old `enhancements_native_mouse` placeholder was removed.

The other cvars live in [src/enhancements.cpp](../../src/enhancements.cpp); the names are asserted by the
boot log, not by this page.

`gpu.xenos.present_source_aspect` defaults off in the SDK. Resolution profiles enable it to follow the live frontbuffer aspect in D3D12 and Vulkan; see `src/hooks/render_settings.cpp` and SDK patch 0094.
`gpu.xenos.clear_caches_on_present_resize` also defaults off. Live profiles enable it to prune unused GPU resources after a size change, using GPU-idle frame-end cleanup; owned EDRAM and compiled pipelines are retained (SDK patch 0095).


## How to set one

The runtime reads `<exe name>.toml` beside the executable (`out\build\win-amd64-release\rb_blitz.toml`
on this machine — see [build-and-run.md](../tech-guides/build-and-run.md)). Its own rule joins a nested table's
path with `_` (`ApplyTomlTable` in `rexglue-sdk/src/core/cvar.cpp`), so the table below is the cvar
name split at its underscore:

```toml
[enhancements]
skip_offline_dialog = true
```

The same value can be given on the command line (`--enhancements_skip_offline_dialog=1`) or in the
environment (`REX_enhancements_skip_offline_dialog=1`), which is how a test drives one toggle without
touching the machine-local profile. Every toggle carries `kRequiresRestart`: what they gate is guest
behaviour decided at load, so the runtime records a change as pending until the next boot. An
implementing prompt that can apply its toggle live relaxes that lifecycle and updates this page.

## The boot line

`LogToggles()` runs once at boot, from `RbBlitzApp::OnPostLoadXexImage`, after the boot identity and
before the Ultimate and DLC layers:

```text
[info] enhancements: 10 toggle(s), off by default except R3, R6, R9 and R10 (docs/engine/toggles.md)
[info] enhancements: enhancements_expand_resolution = off (default) - R1 custom resolutions
...
[info] enhancements: enhancements_skip_offline_dialog = on (default) - R3 skip the offline prompts
[info] enhancements: enhancements_rename_mod_settings = on (default) - R10 rename the mod's settings row
[info] enhancements: enhancements_controller_scheme = "" (R8 scheme; empty means unnamed)
[info] enhancements: enhancements_hidden_menu_options = "splash_leaderboard,splash_achievements,splash_dlc" (R5 rows; the three offline-dead entries by default)
[info] enhancements: enhancements_menu_dlc_songs = on (default) - R9 main-menu DLC songs (the in-game DLC Menu Songs row)
[info] enhancements: enhancements_menu_dlc_song_count = 3 (R9 pool size; drawn at random from the loaded DLC library)
```

The value and the **source** are both stated (`default`, `config`, `environment`, `command line`,
`runtime`), because every toggle is off by design: without the source, "the toggle was never on" and
"the toggle did nothing" are the same log.

## The toggles

| Toggle (cvar = `enhancements_` + key) | Feature | Faithful (off) behaviour | Implemented by |
| --- | --- | --- | --- |
| `enhancements_hide_achievements` | Hide achievement unlock notifications immediately. Help & Options → Game → Achievements & Unlocks → Achievement Alerts (`general.hide_achievements`, default Visible). | Display the SDK's achievement unlock toast. Earning and saving achievements works in either state. | [src/rb_blitz_app.h](../../src/rb_blitz_app.h), [src/ui/settings_screen.cpp](../../src/ui/settings_screen.cpp) |
| `enhancements_unlock_powerups` | Enable free offline selection of all 16 normal powerups on supported full retail boots. Help & Options → Game → Achievements & Unlocks → Unlock Powerups (`general.unlock_powerups`, default On). Changes apply at the next selection or pause restart. | Use the retail offline route and retail restrictions. | [offline_powerups.cpp](../../src/hooks/offline_powerups.cpp), [menu_payload.cpp](../../src/settings/menu_payload.cpp) |
| `expand_resolution` | R1 custom resolutions: expand the guest's own layout (menu background, HUD, 3D, song selection, power-up menu) for a non-16:9 video mode | the guest's 16:9 layout is drawn as authored; the presenter's letterbox/safe-area path handles the window | R2, R3 (research R1) |
| `ui_scale` | R2 UI accessibility: scale guest text and the main-menu logo through the game's own font/layout metrics | the design's text and logo sizes | U2 |
| `skip_offline_dialog` | R3 skip the offline prompts: answer both of the title's failed-connect questions - "Cannot connect to Rock Central" and "Proceed in Offline Mode?" - as they arrive, so a start goes straight to the menu in offline mode | both questions are asked and the player answers them | [main-menu-flow.md](main-menu.md) § "the offline prompts" |
| `icon_schemes` | **On by default.** Help & Options → Controls → Layout opens Xbox, PlayStation, Nintendo Switch and Others; confirming a named choice saves `controller.scheme` in `settings.toml` and refreshes the button/pad art without restart. The ten authored choices and their Controller Presets diagrams have live D3D12 captures; P10 action hints use the effective input binding. | the art the title ships; the Layout row is omitted | [texture_override.cpp](../../src/assets/texture_override.cpp), [settings_screen.cpp](../../src/ui/settings_screen.cpp), [hot_apply_runtime.cpp](../../src/hooks/hot_apply_runtime.cpp) |
| `hide_menu_options` | R5 hiding categories: remove named entries from the main menu's option list (the list the guest navigates, not only the drawing). Needs `enhancements_hidden_menu_options` to name them; the compiled default is the three rows that only ever worked online | every shipped entry is present | U1 ([main-menu-flow.md](main-menu.md)) |
| `mouse_ui_nav` (no prefix) | R6 native menu hover, A/B clicks and wheel navigation. In a song the pointer and the wheel are off (the cursor stays hidden), and a `[remap]` or Keyboard + Mouse table `mouse:` source reads the raw button state instead (P2/P3) - a bound mouse button acts on the song, a menu click never does. Off blocks every mouse path: the pointer and all mouse bindings. Since P7 it has an in-game row (Controls -> Input Types -> Mouse) and applies to the next poll. | keyboard/controller navigation | [input-flow.md](input-flow.md) |
| `refresh_music_library` | **Off by default since 2026-10-28.** Help & Options → Downloadable Content → Refresh Songs controls the main-menu shortcut. On shows `splash_dlc`, which enters the title's native discovery screen. A later native discovery pass starts a worker rescan and waits before creating guest enumerators. Off hides the shortcut, but boot scans still run. The retail Download Content row is separate (`splash_dlc_store`) and controlled by `interface.hide_download_content`. | No Refresh Songs shortcut; DLC still scans at boot. | [dlc_refresh.cpp](../../src/hooks/dlc_refresh.cpp), [dlc.cpp](../../src/hooks/dlc.cpp), [menu_options.cpp](../../src/ui/menu_options.cpp) |
| `dlc_uncap_enumeration` | On by default: temporarily free V-Sync throughout content discovery, including post-enumeration finalization; request restoration of the player's original value at the verified usable main menu. Independent of the retired host cache. The title's own discovery bar follows the actual aggregate enumerators, host-pushed per whole percent (2026-10-15); the historical last-item/idle restoration is superseded by P6 and the overlay by the native bar. | Keep the player's frame-pacing setting throughout loading; the title's own bar remains the title's own. | [content_progress.cpp](../../src/hooks/content_progress.cpp), [content_progress.h](../../src/ui/content_progress.h), [native_menu.cpp](../../src/input/native_menu.cpp), [dlc.md](../tech-guides/dlc.md) §4.4 |
| `force_controller_scheme` | R8 force a predefined controller scheme on load (needs `enhancements_controller_scheme`, a string; empty means unnamed and leaves the saved layout alone) | the player's saved layout is used untouched | D3 |
| `menu_dlc_songs` | R9 change the main menu's songs for loaded DLC ones — **the carrier of an in-game setting since 2026-10-14**: the visible row is Help & Options → Downloadable Content → "DLC Menu Songs" (`general.dlc_menu_songs`), and the boot writes that row into this cvar at the config rank ([src/settings/cvars.cpp](../../src/settings/cvars.cpp), [src/settings/boot.cpp](../../src/settings/boot.cpp)), so a flag or environment value still outranks it. The menu's background pool is the title's own three streamed tracks (the `shellmusic` block of `config/synth.dtb`), and with this on every track it plays is a loaded DLC song instead - a rolling session drawn from the whole library, with three upcoming songs and two recent songs kept warm and an eight-package residency ceiling; a discovered package contributes every eligible `.mogg` to a lightweight catalog rather than only its first (a merged pack is one container with a disc's worth of songs in it, and taking only the first pinned the menu to the same track every boot; the old `enhancements_menu_dlc_song_count` size row is retired and ignored). Streamed read-only from the package it came from and walked as a **rotation**: every song of the pool is heard once before any of them is heard again, no song ever follows itself — including across a reshuffle, a menu re-entry or a pool rebuilt by a library refresh, because the order is remembered by song *identity* rather than by position — and a pool that can only offer the song that just played (a one-song library) plays it once and then hands the menu back to the title's own tracks — one of the three, played with the title's own loop, as the title plays its music — instead of repeating the DLC song. A song whose load fails sits out the pass it failed in, is tried again in the next, and is retired after repeated failures. The follow-up feature **Play Current Song** (2026-10-14) rides the same switch: with it on and a pool, the main menu gains a second entry that starts the song the menu is playing - the power-up screen with Ultimate, the loading screen on the offline base target ([main-menu.md](main-menu.md) part 1 §7.2) - and with the switch off the entry is not built and its settings row reads unavailable. Needs a DLC library: without one the menu is unchanged | the title's own three tracks, one chosen at random per menu visit and looped | [menu-music.md](main-menu.md) part 2 ([src/hooks/shell_music.cpp](../../src/hooks/shell_music.cpp), [src/ui/settings_screen.cpp](../../src/ui/settings_screen.cpp)) |
| `rename_mod_settings` | R10 rename the mod's settings row: the Ultimate mod's own screen is drawn as "Ultimate Settings" instead of the "Mod Settings" it ships with (needs the payload installed; the in-game menu hides the row without it) | the mod's own label | [main-menu-flow.md](main-menu.md) § "the label" |
| `background_music_nav` | Default **On**; General → Interface → **Menu Music Navigation** (`interface.background_music_navigation`, id 53, restart). P2 connects Next/Previous, native pause/resume, pad/media input, persistent `[menu_music]` action bindings and playback snapshots, independently of DLC Menu Songs. Pause has owner listening acceptance and a measured frozen-cursor/same-position resume; no trial flag is required. P3 retains the retail A/B footer and adds a clickable player sharing the search theme, exact local covers, bounded asynchronous decoding and explicit mouse routing. The owner accepted the full navigator on 2026-10-26. | No navigator input/commands/player work. All Controls pages remain visible; R9 retains its own automatic playback. | [shell_music.cpp](../../src/hooks/shell_music.cpp), [menu_music_bindings.h](../../src/input/menu_music_bindings.h), [navigator plan](../plans/finished/2026-10-22-background-music-navigator-plan.md) §22 |
| `settings_help_overlay` (no prefix) | **the help captions, and the carrier of an in-game setting since 2026-10-14**: a one-or-two-line description of the highlighted settings row, drawn as a host overlay over the presented frame while Help & Options (or a page it routes into) is open. The visible row is Help & Options → Interface → "Settings Labels" (`interface.settings_labels`, default On), which the boot writes into this cvar at the config rank and the P9 live applier writes when the row is committed, so flipping it hides or shows the caption **on the next draw, with no restart prompt** ([docs/settings/status.md](../settings/status.md) § "Row descriptions"). Off is invisible rather than "drawn and empty": the dialog returns before `Begin()`, so nothing is drawn at all | no caption is drawn; every row's description is still authored and still published over the settings channel | [src/ui/help_overlay.cpp](../../src/ui/help_overlay.cpp) (the drawing and the font), [src/ui/settings_screen.cpp](../../src/ui/settings_screen.cpp) (the texts and the guest-side publishing), [src/hooks/help_observer.cpp](../../src/hooks/help_observer.cpp) (the retail pages), [docs/settings/status.md](../settings/status.md) § "Row descriptions" |

**R3, R6, R9 and R10 are the toggles that ship on.** R7's cache was retired on
2026-10-28; `refresh_music_library` now defaults off independently. The independent
`enhancements_background_music_nav` also defaults on
since navigator P1 (2026-10-26); Next/Previous, bindings and owner-accepted native pause
are enabled. P3 adds the independent player, local covers and mouse routing;
the owner accepted the full navigator after the earlier RB skip crash. The caption overlay's own
`settings_help_overlay` also ships on: it is a display aid rather than a deviation from the title, its effect is
purely additive to what is on screen, and it now has a visible row which is the honest control for
it (Help & Options → Interface → Settings Labels). R10's row belongs to the Ultimate mod, so a run without
that payload has neither the file nor the label and the toggle has nothing to do — the faithful path
and the feature are the same boot. Its switch in the in-game menu is shown only where the mod is
installed (`visible = "ultimate_installed"`), and turning it off is what passes
`--enhancements_rename_mod_settings=false`. R9 ships on because its feature is no longer a hidden
toggle but a setting with a row of its own: the menu's DLC music has been on since 2026-10-13, the
row was added on 2026-10-14 with both defaults `true`, and the honest control is that row (Help &
Options → Downloadable Content); the cvar stays as its carrier so a command line or environment value
can still outrank it. R3 is on because the failure it handles is not a
preference: with no Rock Central to reach, the title's connect attempt can only fail, so the two
questions have one answer each and asking them is a dead end. It edits a file of the title's own,
which is why the in-game row can also ship it on, and turning it off is what passes
`--enhancements_skip_offline_dialog=false` — the switch for the two questions, for anyone who wants
to see them again.

**Historical R7 cache behavior (before 2026-10-28).** It removed repeated package-header reads
from the *host's* large-library work (a fingerprint walk remained). Mount latency is now zero
independently of the retired cache setting. What remains of a
warm boot is the title's own enumeration, which advances one item per presented frame and which
neither a cache nor a host-side batching trick shortens: the guest's own 512-byte reply buffer takes
one item per call however many the enumerator offers
([dlc.md](../tech-guides/dlc.md) §4.3, [song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §13). The one lever on
that is the frame rate, and the *V-Sync* row (Graphics ▸ Window) is the player's: R7 sets no value for
it at boot and recommends none. What R7 offers instead is `dlc_uncap_enumeration`, which moves it for
the loading phase and requests restoration when the usable main menu is observed
([song-cache-plan.md](../plans/cancelled/2026-10-10-song-cache-plan.md) §14); the SDK fault that once made a V-Sync-off
boot unsafe to suggest is fixed separately ([bringup-log.md](../history/bringup-log.md) B-016).

`enhancements_controller_scheme` is the one non-boolean cvar here: R8's parameter, not a toggle of
its own. R5's `enhancements_hidden_menu_options` is the same shape and now exists, because U1 had to
decide what a "named entry" is: the name the title gives the row (`splash_leaderboard`,
`splash_achievements`, `splash_dlc`), which is what the menu's own file carries. R9's
owned `enhancements_menu_dlc_song_count` **is retired** (2026-10-13): the 2026-10-26 rolling session has no fixed 50-song cap, and the cvar is read only so a boot can say the legacy value is
ignored ([src/settings/menu_compat.h](../../src/settings/menu_compat.h)).
R10 needs no key: what it renames is the mod's
own row, and the two labels it moves between are the module's constants
(`src/ui/menu_options.h`) rather than a user's list.

## Graphics cvars (not enhancement toggles)

The in-song HUD re-anchor of [graphics.md](../settings/graphics.md) part 3 §9 lives in
[src/hooks/hud_layout_runtime.cpp](../../src/hooks/hud_layout_runtime.cpp), not `src/enhancements.cpp`.
Its five cvars (including the retired scan flag) are registered here:

| Cvar | Default | What it does |
| --- | --- | --- |
| `hud_reanchor` | on | Re-anchors the six measured HUD anchors during the guest's WorldXfm evaluation, with pre-draw resolution for clean cached anchors (including directly submitted comparison groups via ownership/transform ancestry, graphics.md §9.2.8) and change-triggered descendant invalidation. Independent of element visibility; no present pass, scene search, guest heap queries or retained object cache. 16:9 returns before inspecting metadata. See graphics.md part 3 §9.2.7; earlier capture timings belong to §9.2.6's superseded implementation. |
| `hud_reanchor_apply` | on | Places `band_meter_hud`, `letter_collect_hud` and `remedial_help.grp` on the left, `score.lbl`, `star_board` and `dynamic_leaderboard` on the right. Their children inherit the shift; named children compensate for an already shifted ancestor. Authored local transforms stay intact. The six sides/offsets were measured in graphics.md §9.2.5; the WorldXfm implementation's gameplay validation is pending (§9.2.7). |
| `hud_reanchor_hud_half_height` | 240 | The HUD scene's half-height in its own units, measured 2026-10-17: the left block authors `x = -298.537` and sits 335.9 px left of centre on a 540-line frame, i.e. 1.125 px per unit, so 270 px (half of 540) is 240 units. 2560x1080 shifts by 142.2 units = 160 guest px = 320 px on a 1080p frame. The 180 it carried before was derived from the payload anchors and was wrong. |
| `hud_reanchor_probe` | off | Logs a bounded sample (eight placements per anchor per thread) of original/placed world x during WorldXfm. No container inventory or present timer remains. |
| `hud_reanchor_scan` | off | Retired 2026-10-24: accepted for configuration/command-line compatibility, performs no work. The heap sweep and its page cache were removed with the present-pass finder (graphics.md §9.2.7). Historical sweep costs remain in §9.2.6. |

## Input switches (gameplay mapping)

Three cvars registered by `src/input/remap.cpp` for
[the gameplay-mapping plan](../plans/finished/2026-10-17-gameplay-input-mapping-plan.md). They are
declared and stored as of P1 (2026-10-18); P2 made the two device gates real, P3 (2026-10-18)
built the direct dispatch, so a gameplay table's switch now selects the routing its name
describes (`kGameplayDispatchReady` in `src/input/remap.cpp` is `true`), and P7 (2026-10-18) gave
all three an in-game row in Help & Options -> Controls, where an edit is saved through the profile
and applied on the next poll.

| Cvar | Default | Reads it today | Notes |
| --- | --- | --- | --- |
| `keyboard_support` | on | **P2's source gates** ([input-flow.md](input-flow.md) § Source gates): off blocks every keyboard-to-game path - General Mapping's `key:` sources, both gameplay tables' `key:` sources, and the SDK's legacy keyboard/mouse emulation driver. Since P7 it is the in-game **Controls -> Input Types -> Keyboard** row and applies live. | A device gate: the in-game row can still re-enable it (and so can the recovery path below). Its one exception is the recovery path (P8a): a profile with **both** host gates off and no pad leaves no menu route at all, so one 2 s hold of F10 reopens this switch through the same store the row writes (plan §18; `input recovery:` in the log). A pad once you plug one in, and one held key on a pad-less machine, are the two ways back. |
| `gameplay_mapping_controller` | **retired 2026-10-20** | Was P3's controller dispatch selector. **Removed** by P2 of [the interface/gameplay mapping restructure plan](../plans/finished/2026-10-19-interface-gameplay-mapping-restructure-plan.md) (D3/D15): the Controller table acts exactly when it has a custom row, and the native preset drives the pad otherwise (D4). An old profile's row is preserved untouched and decides nothing. | — |
| `gameplay_mapping_keyboard_mouse` | **retired 2026-10-20** | Same change: the Mouse & Keyboard table is always active in a song, so the switch stopped selecting anything. Preserved in an old profile, never applied (the allowlist no longer names it). | — |

All three are written by the in-game Controls menu through the same profile the game reads
(the allowlist in `docs/settings/contracts.md` §8), so a standalone boot reads them from that file.
The in-game rows apply
live: `InputStore::Commit` saves the profile, writes the cvar on the host thread, reads it back
and publishes a new `EffectiveInput`, and the state filter builds its gates from that snapshot on
the next poll (plan §16.2). The Controller switch defaults off because its
physical-pad arm is unmeasured on this machine; the Keyboard + Mouse switch ships on because its
dispatch is measured live (plan §13.3). `kGameplayDispatchReady` is the one place a build can hold
both switches' routing off again without deleting the code path.

## Music-library and store headers

**Current (2026-10-23, independent switches):** General ▸ Interface ▸
Music Library & Store has two native booleans, both restart-scoped. The owner's
final defaults (2026-10-23) are **Messages On / Recommendations Off**:

| Row | Settings key | Stable id |
| --- | --- | --- |
| Show Messages | `interface.show_messages` | 87 |
| Show Recommendations | `interface.show_recommendations` | 88 |

Show Messages controls whether the tab appears. The built-in feed fetch and version check still run
at boot when the tab is hidden; there is no separate Messages feed toggle.

The retired combined id 86 is never reused. Its old key seeds an absent new
key, while explicit new keys win; loading does not rewrite the profile.
`src/settings/store.cpp` uses the same fallback for optimistic conflict checks.

`src/settings/menu_payload.cpp` authors a single tab ring: Your Songs →
RhythmVerse → Messages → Recommended. Every trigger case skips disabled tabs,
retaining the retail preview cleanup and store highlight saves. The shared
background handler chooses the full header Flow whenever any optional tab is
enabled, independently hides each disabled label, and hides the badge only
when Messages is Off. Both arrows disappear only when all three optional tabs
are Off. This also hides RhythmVerse while its master is Off. The eight-state
matrix is checked on synthetic and extracted records.

**Animation/layout correction (2026-10-23):** the owner's split-control tests
showed RT from Songs to Messages swiping left with the store Off, and hidden
tabs leaving holes. Header-only transition wrappers now carry the pressed
direction; ordinary transitions reset that override before entering a cached
transition object and retain retail's index-based fallback. Background entry
rewrites the enabled labels' `TextShift.anim` endpoint X keys into consecutive
retail positions in cyclic order, including the new-message badge; unused space
stays at the right. All four tabs enabled preserves the original position keys.
`menu_payload` and the eight-state extracted-record check pass (1,550 checks),
and the release build succeeds. The owner manually confirmed the corrected swipes
and compact layout work.
See RhythmVerse plan P9-4 for record paths, native handler and evidence.
**Search follow-up (2026-10-23):** a subsequent owner screenshot shows a disabled
Recommended caption overlapping compacted Your Songs around Search. The shared
background now reapplies the disabled-label mask on entry and poll, covering the
browser entry that skips the front menu's header setup. Poll only hides disabled
labels; it does not restart animations. All eight configurations pass the updated
host check (1,982 checks); visual confirmation remains pending.

**Earlier combined implementation (superseded by the split above):**

RhythmVerse owner pass **P9-4** (2026-10-22) adds a native settings boolean rather
than a cvar. **General ▸ Interface ▸ Music Library & Store ▸ Show Headers** stores
`interface.show_messages_recommendations` (id 86), default **On**, and requires
a restart. On preserves retail's shared `background_panel` record. Off appends
`set_showing FALSE` for `main_Home.lbl` (RECOMMENDED), `main_inbox.lbl` (MESSAGES)
and `main_new_msg.lbl` after `set_offline_mode_headers`, and suppresses the badge
after `update_inbox_header`. Both the store and Your Songs call that same panel.
The boot reads the effective setting in `src/hooks/settings_payload.cpp`;
`src/settings/menu_payload.cpp` edits `ui/background/gen/background.dtb`.
**2026-10-23 correction:** hiding uses direct scene-object commands, matching
retail's badge handler; the initial nested `$this find` form is retired after
the owner reported an Off crash. An in-game retest remains pending. The song
list's trigger cases now bypass their offline gate. With headers Off, both
triggers go to the enabled store, and the store menu/browser's RT skips Inbox
for Your Songs. With the store master Off and headers On, song-list RT goes
to Inbox; with both Off, triggers only pulse their arrows. Header positions
and the other labels retain their retail behavior. The payload tests cover
all four switch combinations on synthetic and extracted retail records.

**Header presentation correction (2026-10-23):** the owner's screenshots showed
Your Songs retained dim tabs and no LT/RT. Its screen-entry call still chose the
offline header Flow based on sign-in, independently of the button handlers.
`RouteSongSelectHeaders` now sends FALSE to `set_offline_mode_headers` whenever
Show Headers or the store master is On (the same value the store sends), and TRUE
only when both switches are Off. The tests assert this argument in both synthetic
and generated retail records. The visual change awaits the owner's retest.

## Adding a toggle

1. Add the `REXCVAR_DEFINE_BOOL/STRING` to [src/enhancements.cpp](../../src/enhancements.cpp) with the
   faithful behaviour in the description and `.lifecycle(kRequiresRestart)`, and add its row to
   `kToggles` — a toggle missing from that table is a toggle nobody sees.
2. Add the row to the table above, naming the prompt that implements it.
3. State in the implementing prompt's change what the faithful path is and why the feature deviates
   from it ([project change rules](../README.md#project-change-rules)'s rule, applied to a flag).


P2 diagnostics: `background_music_nav_probe` (empty by default; `next`, `previous`,
`play_pause`) posts once after `background_music_nav_probe_delay` seconds (default 5)
on the splash option list. It cannot bypass the switch or unavailable capabilities.


## Portrait gameplay fallback diagnostic (2026-11-26)

`blitz.diagnostics.portrait_render_cutoff` (default true, restart) limits hidden
main-frame pixels only when portrait gameplay still uses a cropped landscape
fallback, such as before compact target publication or after a replacement
allocation refusal. It does not disable compact targets or restore the old wide
rendering path for comparisons. `src/ui/gameplay_presentation.cpp` owns the
fallback scissor request; `src/hooks/render_settings.cpp` owns compact targets.

## Song management (2026-11-29)

| Setting | Default | Behavior | Implementation |
| --- | --- | --- | --- |
| `interface.hidden_songs_in_search` | On | My Songs search includes hidden library songs. Ordinary lists, random picks and background music exclude them. | [Guest provider hook](../../src/library/song_management_guest.cpp) |
| `interface.auto_hide_failed_songs` | On | A Windows load-guard restart can hide the failed song when its exact source is known. Off keeps the normal recovery message and consumes the attempt. | [Load recovery](../../src/loading/crash_recovery.cpp) |

Unhide All Songs clears manual and recovery hides. The two preferences use the
normal settings defaults and the hides live in the local song-management file.
