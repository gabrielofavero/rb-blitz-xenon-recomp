# Changelog

This log covers downstream SDK changes. The [upstream release history](https://github.com/rexglue/rexglue-sdk/releases)
covers upstream ReXGlue.

## Unreleased

- Xbox UWP AMD64 D3D12 preparation uses up to six below-normal creation
  workers, reserving two logical processors in the worker budget. Queueing
  at most one extra batch lets synchronous startup draws request later
  pipelines directly. A draw that races an already queued pipeline waits
  for that state to finish. Compile tracing records first draw demand by
  phase separately from speculative creation. Early draws and demand after
  cancellation reuse matching stored descriptions without appending a
  duplicate portable recipe. Translation, gameplay pools,
  desktop D3D12 and Vulkan keep their existing budgets.

- All targets read package headers directly and retry failed STFS
  mappings with positional reads. Both paths parse the same directory and
  hash chains. A file-backed image supports reads and extraction without
  a contiguous memory view. STFS metadata scans can defer block chains
  of files at least 1 MiB until the first read or view. Validated external
  content mounts use this path. Read-ahead and playback share each resolved
  chain for the lifetime of the mount.

- Mount validators can supply a same-size, immutable copy of an exact
  read-only file before publication. Reads, views and overlay opens use
  that copy for the lifetime of the mount. The source stays unchanged.

- Xbox Dev Mode D3D12 uses two CoreWindow buffers above 1080p on Series S
  to reduce GPU stalls at 1440p. The three paint allocators, output
  dimensions, V-Sync and guest render settings are unchanged. Xbox V-Sync
  changes reuse same-size buffers unless presentation requested a refresh.
  CoreWindow logs focus transitions for Guide and resume diagnostics.

- Windows AMD64 D3D12 RTV submits two adjacent rectangles for full-width partial
  clears of guest 2x floating-point depth on Intel Iris Xe (8086:9A49). This
  prevents stale depth from hiding later draws.
- Read-only host directory mounts and external XAM content sources can
  append a host file slice to one file. Reads, size queries and views expose
  the combined file. The source is checked for changes at open.

- Vulkan keeps the framebuffer path when guest 2x targets lack 2x integer
  sampled views and compatible 4x backing is available. D3D12 and Vulkan
  report the first actual guest 2x color and depth/stencil allocations on
  Windows AMD64. D3D12 also reports those allocations in Xbox Dev Mode.
- Windows desktop Vulkan supports an automatic RGBA8 write-through resolve
  setting for integrated framebuffer paths. Explicit resolve settings take
  precedence and the normal transfer path handles ineligible textures.
- Windows desktop Vulkan can record ordinary draw-pass timestamps in detailed
  GPU captures. The opt-in reuses the existing query pool and submission receipts.
- Windows AMD64 D3D12 can put swap-chain painting and DXGI presentation on a
  separate direct queue. GPU-side fences order shared guest output reads and
  writes. With V-Sync, this path retries the same frame outside DXGI when
  a nonblocking present reports backpressure. The shared queue is the default
  and is used if the separate queue cannot be initialized.
- Windows desktop D3D12 reports fence waits lasting at least 16 ms with wait
  results, observed completion values and per-call wall timings. Fence queries,
  event registration, timeout and device-removal handling retain their behavior.
- Windows desktop D3D12 and Vulkan report changed guest output and resolve
  extents at Info level for performance captures without per-draw debug logging.
- Windows desktop D3D12 reports its effective attachment path and native 2x
  backing capability independently of optional GPU timing.
- Windows and Xbox Dev Mode read ahead on large sequential STFS streams with a
  shared, bounded background cache. The normal read handles an uncached range.
- Xbox D3D12 validates the full replacement attachment budget before allocating
  resources and reports readiness independently of releasing resources to the
  guest's first resized frame.
- Xbox D3D12 accepts a song-entry reclamation request at the GPU frame boundary
  and releases cold, fence-complete graphics backing during loading. Resize
  preflight reports the planned attachment bytes and the available budget.

## v0.11.0 downstream baseline

Based on [ReXGlue v0.11.0](https://github.com/rexglue/rexglue-sdk/commit/a3e1d82678ca20d68d4837a8e9ee4652ff073745).

- **Platform support** — Xbox Dev Mode and UWP storage, Android runtime and
  Vulkan surfaces, iOS and macOS lifecycle and MoltenVK presentation.
- **Graphics** — D3D12 and Vulkan preparation and caches, scaled resolves,
  dynamic resolution and resize continuity, render-target memory management,
  texture overrides, and backend diagnostics.
- **Runtime and title integration** — code generation, scheduling and
  audio, content sources, input and lifecycle, title UI interfaces, and
  achievement notifications.
- **Third-party sources** — MoltenVK keeps its pinned drawable lifetime
  fix. The SDK selects an FFmpeg logging wrapper on UWP while retaining
  the upstream FFmpeg pin.

The 146 imported SDK changes retain their original order and have
a `Blitz-Patch` commit trailer with the legacy filename. The import includes the
Xbox resize continuity and allocation preflight work through patch 0177.
The FFmpeg wrapper
has its own trailer. The MoltenVK patch is included in the pinned Vulkan source
stack and documented in the upgrade guide.
