# Xbox render memory and adaptive resize

**Status (2026-12-27)** — Code and host validation complete. The Xbox package
and hardware run are pending.

| Work | Acceptance |
| --- | --- |
| Series X crash | Identify the failing allocation and frame, keep recoverable allocation failures local to the frame, and continue through song entry and Results. |
| Resize cadence | Keep gameplay and the presenter advancing through admitted tier changes. Measure both the preparation window and the first frames at the new size. |
| Memory headroom | Reclaim completed backing and reduce overlapping allocations while retaining adaptive modes, anti-aliasing, and model ceilings. Verify the highest sustained tier on each console. |

## Console evidence, 2026-12-27

Device Portal reported importer `1.0.20.0` installed. Its last log identifies
SDK build `20261227_1452`. Before the crash, GPU Commands repeatedly failed
requests for 720×8208 four-sample attachments with `E_OUTOFMEMORY`. After an
admitted 1440p to 1530p gameplay change, a 1440×8208 four-sample depth target
requested 247,463,936 bytes. The retry reclaimed 81,657,856 bytes and still
returned `E_OUTOFMEMORY` while `GetDeviceRemovedReason()` returned `S_OK`.
The GPU command thread then faulted on a null write in the Xbox graphics
driver stack. The exact private driver operation is unverified.

The earlier importer `1.0.17.0` quit through the title's graphics recovery
handler after a scaled-resolve quota rejection in a 2070p menu trial. That
failure has a separate receipt and differs from the GPU thread access
violation in `1.0.20.0`.

In two menu transitions from `1.0.20.0`, guest commit took 10.80 and 19.06 ms.
The first resized GPU frame took 70.696 and 118.481 ms. These are traced CPU
spans around the frame work. Display cadence needs synchronized HDMI capture.
Evidence is in `out/_scratch/xbox-crash-2026-12-27/series-x-importer-1.0.20.0.txt`.

## Implementation, 2026-12-27

- Xbox D3D12 protects live texture bindings while reclaiming completed
  textures for an attachment retry. An attachment OOM preserves the previous
  complete frame, schedules reclaim, and leaves the target eligible for
  allocation on the next frame. Command allocator and list errors go through
  graphics-loss handling before invalid replay or submission can proceed.
  D3D12 can report allocation failures from both list reset and close.
  [Microsoft Reset documentation](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-reset),
  [Microsoft Close documentation](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-close).
- The guest commits the new targets before retiring the old ones. It checks
  the same command-ring cursor as the native release and queues in-flight
  resources for a later frame reset. Performance+ changes now use staged
  preparation on the same native frame boundary as adaptive changes.
- An Xbox promotion deferred by headroom, or an unrecovered attachment OOM,
  can release old, unowned attachments once their fences complete. The cache
  keeps the previous frame's attachments available for reuse. Scaled-resolve
  allocation tries the smaller overlapping range after driver OOM as well as
  quota exhaustion before evicting sampled textures. The console must still
  demonstrate the resulting memory headroom and sustained tier.
- The [Xbox E2E inventory](../todo/2026-12-13-end-to-end-testing-plan.md)
  records the same-session two-song regression and a published in-song tier.
  The checker accepts a complete synthetic promotion and rejects incomplete
  publication, a missing Results screen, and the captured console crash.

## Validation and console handoff, 2026-12-27

The Windows AMD64 Release preset built with both D3D12 and Vulkan enabled.
Eight focused CTest cases passed: `scaled_resolve_segments`,
`gpu_memory_retention`, `xbox_guest_view_backing`, `d3d12_fence_sync`,
`texture_conversion`, `present_resize`, `mobile_render_scale_policy`, and
`settings_graphics`. The Xbox Clang configuration passed syntax checks for
the title hook and four SDK translation units. The SDK audit replayed 142
patches and the nested FFmpeg patch with zero files needing updates. The two
log checkers passed synthetic acceptance and rejection cases for same-session
publication and both reclaim paths. Linux, macOS, Android, iOS, and Windows
ARM64 were outside this validation run. The documentation checker reported
the same 66 existing errors before and after the plan move.

Run the importer on Series X with a warm library, Performance, and native AA.
Play two songs through Results, including the 1440p to 1530p in-song change,
then repeat in Quality. Check Pause and resume and watch the first frames
around the tier change. Compare headroom and the highest stable tier with the
previous run at the same HDMI setting. On Series S use an admitted tier within
its model ceiling. No hardware run, package build, or Xbox deployment was
performed for this change.
