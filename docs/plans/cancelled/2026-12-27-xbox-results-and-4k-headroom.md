# Xbox Results recovery, resize cadence, and 4K headroom

> **Cancelled 2027-01-02.** [DEVICE-02](../todo/2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md) replaces the remaining work. Preserve Results, allocation and Guide recovery as Xbox blockers. Qualify 4K separately. Earlier status and tasks below are historical.

**Status (2026-12-27)** — Code, Windows Release, and isolated validation are
complete. Console qualification is pending. This follow-up
supersedes the pending console qualification in the
[previous resize study](../finished/2026-12-27-xbox-render-memory-and-resize.md).

| Work | Acceptance |
| --- | --- |
| Results | Complete two songs through stable Results on Xbox. Ensure an optional texture override can run out of memory without terminating the GPU thread or publishing partial replacement data. |
| Resize cadence | Capture guest and HDMI intervals across preparation, commit, and the first published frames at the new size. Keep the old frame path running while the replacement is prepared. |
| GPU memory | Reduce temporary resolve allocations and the backing needed for Xbox MSAA attachments. Quantify headroom at a sustained 2160p menu tier on Series X and record the highest sustainable gameplay tier. |

## Importer 1.0.21.0 evidence, 2026-12-27

Device Portal reported build `20261227_1751` and a 5 GiB game-process limit.
The in-song 1440p to 1530p commit took 0.23 ms on the guest and 248 ms elapsed
before the frontbuffer published. The 1530p to 1440p return took 0.39 ms and
209 ms respectively. Each change encountered a 1440×8208 four-sample depth
allocation refusal. A menu resize earlier in the session retried a 221,446,144
byte merged resolve with a 20,709,376 byte compact allocation.

The final cadence sample reported 363 MiB of application headroom. The
Results transition then refused a 125,829,120 byte four-sample depth target
and an 18,874,368 byte resolve buffer. The GPU thread threw a C++ exception.
Disassembly of the installed build maps the stack to
`TextureCache::GetTextureOverride`, the controller-font base probe, and
`rex::memory::detail::NewBlock` throwing `std::bad_alloc`. The probe allocated
a 1 MiB untile scratch vector for an ordinary 1024×1024 BC3 texture. The
candidate guest address also appears earlier in the capture as a font mismatch.
Selected log and symbol receipts are in
`out/_scratch/xbox-results-resize-2026-12-27/importer-1.0.21.0-receipt.txt`.

## Implementation, 2026-12-27

- The font and calibration matchers compare canonical BC3 blocks in place.
  An aligned atlas probe exits at its first mismatch. The shared override registry
  discards a partial replacement on `std::bad_alloc` so the original texture
  can render and remain eligible for a later reload. Xbox scaled-resolve
  pressure after first publication keeps the last complete image and triggers
  frame-boundary reclamation.
- Xbox stages budgeted presenter images on a worker during the existing guest
  resize preparation. The current profile continues producing frames while
  the worker prepares exact-size images for the new tier. Fence retirement
  still covers the outgoing images. Preparation can yield to normal image
  creation when memory is tight or the work does not finish in time.
- Xbox color and depth MSAA targets can use a common compact height that
  covers raster bounds and EDRAM ownership. Growing a target copies existing
  samples through the EDRAM transfer shaders and retires its backing by fence.
  Direct3D requires whole-subresource copies for depth/stencil and MSAA
  images. [Microsoft CopyTextureRegion documentation](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-copytextureregion).
- Disproportionate resolve merges choose compact backing before allocating.
  In the captured merge case this avoids 200,736,768 bytes of temporary
  allocation. Under pressure, fence-complete staging pages older than the
  previous frame also become eligible for release.

## Host and target checks, 2026-12-27

The complete SDK stack replayed 144 patches and one nested FFmpeg patch with
zero files needing updates. Xbox UWP syntax checks passed for the changed
title, graphics module, presenter, upload, and render target translation
units. The corresponding Windows AMD64 translation units passed syntax
checks with the configured release flags. The standalone host
allocation-failure test confirmed partial texture override output is cleared
and the provider can return a valid override again.
Fresh Windows test executables passed `button_scheme`, `gpu_memory_retention`,
`mobile_render_scale_policy`, `scaled_resolve_segments`, and `present_resize`.
The Results checker accepted synthetic sustained 2160p output and rejected the
captured crash, insufficient sample count or headroom, and missing Results.
The shared Windows Release tree stayed occupied by another CMake build, so
the full Windows preset could not be verified in this run. Run it after that
build releases the tree. The documentation checker reported the same 66
existing errors as the baseline.

[XBOX-RENDER-07](../todo/2026-12-13-end-to-end-testing-plan.md) requires two songs
through stable Results in a single Xbox session, with native AA and the Xbox
Series controller layout. Capture frontbuffer timing and HDMI through an
in-song resize and the transition into Results. Compare measured headroom at
the highest sustained menu and gameplay tiers, including 2160p on Series X
when admitted. Physical Series X and Series S behavior and the Xbox package
remain unverified.

## Importer 1.0.22.0 resize follow-up

Device Portal reported build `20261227_2000`. The 1440p to 1530p gameplay
commit took 0.20 ms on the guest and 381 ms to publish. D3D12 tried twice to
create a 247,463,936-byte depth attachment before the first complete frame.
The reverse change took 234 ms to publish. These timings measure the progress
of the renderer through output publication.

The interface dropped from 1710p straight to 720p twice. Cadence fell to 45.67
and 47.32 FPS while D3D12 repeatedly allocated compact resolve buffers. Both
cases exercised the controller's shortcut to its lowest tier. The first
return from 720p to 810p took 201 ms to publish, including two attachment
allocation retries and a 37.5 ms helper pipeline compile. The DVR recording
shows a 217 ms black interval beginning at 11.011 seconds, with the FPS
overlay still visible and reporting the new tier.

Xbox now steps to the adjacent menu tier on slow cadence and prepares the return
to interface resolution once the menu route is stable. It requests reclamation
during preparation and bounds eligible MSAA attachments by the actual raster
extent. D3D12 coalesces already-backed resolve slices so alternating requests
can reuse the same buffer.

Before an adaptive commit, D3D12 collects attachment layouts from a complete
frame at the current tier. A worker prepares the expected attachment extents
and mailbox images within current headroom. While the worker runs, the guest
keeps drawing fresh frames at the installed resolution. If preparation cannot
finish, the controller retries later. The renderer checks that prepared native
attachments match the actual draw or resolve before using them. A resource shape
that was absent from the sampled frame can still need first-use allocation.

[XBOX-RENDER-07](../todo/2026-12-13-end-to-end-testing-plan.md) checks both
in-song resize directions, the staged return to Results, and a live library
resize. The log checker checks downshift steps, preflight readiness, reuse of
prepared attachments, and commit-to-publication time.
Synchronized HDMI capture on Series X and Series S is still needed to verify
display cadence and the absence of black frames.

The patches change Xbox UWP AMD64 D3D12 behavior. The changed Xbox translation
units passed syntax checks. The SDK audit replayed 146 patches and one nested
FFmpeg patch with zero files needing updates. The log checker accepted a clean
synthetic session and rejected missing readiness, missing native attachment
reuse, allocation after commit, and late publication. The native attachment
height checks passed. The Windows application rebuild stopped before completion.
The available Windows executable predates the preflight change. Xbox packaging
and Series X and Series S frame-pacing measurements remain pending. Linux,
macOS, iOS, Android, and Windows ARM64 were outside this validation run.

## Importer 1.0.23.0 extended gameplay, 2026-12-28

The 49-minute Series X session recorded two synchronous DLC MOGG reads of
221.67 and 222.26 ms on the guest frame thread. They fell within 238.38 and
236.82 ms guest frame intervals during active songs. The audio queue reported
zero starved frames. A previous Windows AMD64 capture reported the same class
of read stall with a 785 ms MOGG read. The trace measures the entire read call,
including any file lock, scheduling and backing-store wait.

The same Xbox session logged 466 failed resize preflights after creating output
images and some attachments. The four committed adaptive changes were in the
interface. During one failed gameplay downshift, a nearby shared-memory upload
took 51.35 ms. The first gameplay entry also took a separate allocation retry
path and remains part of console qualification.

- Windows and Xbox STFS streaming now reads ahead after a large or sequential
  request on a large file. A filesystem-owned worker reads ahead without
  holding the guest file lock. Two 1 MiB windows and one in-flight buffer are
  shared by the mounts. An uncached read retains the usual positioned path.
- Xbox checks the full attachment footprint before allocating any replacement
  GPU resources. Guest allocation starts only after host preflight succeeds.
  The guest claims the staged graphics resources at commit.

The updated [adaptive video coverage](../../../scripts/acceptance/adaptive_video_coverage.json)
includes `XBOX-RENDER-08` for a rejected plan and `STFS-PLAYBACK-01` for the
storage route. Xbox UWP AMD64 and Windows AMD64 translation units passed
syntax-only checks. The I/O checker rejected the recorded long read. Synthetic
receipts exercised the cache-hit requirement, read budget and rejection before
allocation. Runtime qualification on Series X, Series S, Windows AMD64 and
Windows ARM64 is pending.

## Importer 1.0.25.0 extended gameplay, 2026-12-28

Device Portal reported build `20261228_1709` on Series X. The 39-minute,
30-second session reached Results on all six songs. Performance mode kept
active gameplay at 2559×1440 with a 60 FPS adaptive target and a 120 FPS cap.
The final counters recorded 84,264 guest intervals across 21 minutes and
10 seconds of active gameplay, averaging 66.34 guest FPS. Five intervals
reached 50 ms and two exceeded 100 ms. The active gameplay cadence samples
had a 66.49 FPS median on the host present path. One of the 299 sample
windows reported less than 60 FPS.

Three slow intervals followed first song entry at 19:35:44, peaking at
335.49 ms. The renderer retried three render-target allocations of 236,
100, and 124 MiB, retried a scaled resolve, and compiled helper pipelines.
A second cluster at 19:54:57 peaked at 126.97 ms during active gameplay.
DXGI Present and execution on the shared D3D12 direct queue took 123.08
and 111.90 ms and returned within 18 µs of one another. CPU call timings
leave the driver, GPU work, and scheduling contribution unverified. The
STFS check found cache hits and no active-song MOGG read at or above the
50 ms trace threshold.

Four staged menu swaps published, from 1440p to 1530p, to 1620p, to
1710p, and back to 1620p. Publication took 198, 85, 61, and 83 ms from
commit. Every swap logged attachment allocations after commit. The
1620p-to-1440p song-entry frontbuffer published 377 ms after the gameplay
profile log. No adaptive swap committed during gameplay. The renderer
rejected 56 attempts at 1530p gameplay and 106 at 1620p interface
resolution before allocating GPU resources. The interface continued at
1440p after Results. HDMI continuity and black frames remain unverified.

### Follow-up in priority order

1. During a loading screen that precedes a profile-size change, request
   fence-complete graphics backing reclamation before the first gameplay
   draws. Request cold texture eviction for the estimated headroom deficit
   left after reclaiming idle backing. Keep bound textures and use a fence
   cutoff that preserves the previous frame. Compare first-second guest and
   HDMI cadence and allocation retries against the 335 ms baseline in
   XBOX-RENDER-09.
2. Coalesce adaptive reclaim requests per route and candidate tier from both
   initial budget admission and D3D12 preparation. Retry admission with fresh
   memory and attachment observations and rearm reclamation when a profile
   commits. The baseline logged 405 staging releases, including 280 during
   gameplay totaling 3,208 MiB of cumulative release traffic. Record the
   exact attachment footprint on each preflight. In XBOX-RENDER-08, verify
   repeated rejections show no GPU allocations or repeated cache eviction
   requests and that an admitted swap still publishes.

The affected configuration is Xbox UWP AMD64 D3D12 on Series X and Series S.
The source changes and coverage are in place. Syntax-only checks passed for
the changed title and renderer files with the Xbox UWP AMD64 and Windows
AMD64 Release flags. The existing STFS checker and the preflight
zero-allocation check passed against the Series X capture. The new log
checks passed six synthetic tests. The existing Windows memory retention,
present resize, and mobile render scale policy executables also passed.
The documentation checker reported the same 76 errors as the baseline.
The active Xbox package predates these changes. The build and
XBOX-RENDER-07 through XBOX-RENDER-09 remain pending for physical consoles
and synchronized HDMI.
Session evidence is retained in
`out/_scratch/xbox-gameplay-1.0.25/session-receipt.txt`.
