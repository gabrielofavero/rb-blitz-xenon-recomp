# Changelog

This log covers downstream SDK changes. The [upstream release history](https://github.com/rexglue/rexglue-sdk/releases)
covers upstream ReXGlue.

## Unreleased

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
