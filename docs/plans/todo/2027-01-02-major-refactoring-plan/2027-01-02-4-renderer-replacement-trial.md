# Renderer replacement trial

**2027-01-02 · Planning.** Find out whether replacing one costly group of
Xenos operations can materially improve complete frames. A negative result
can close this experiment. It cannot qualify a device or claim a speedup.
Use the [READY-01 protocol](2027-01-02-1-public-test-readiness.md) and
[engine boundaries](2027-01-02-2-engine-boundaries.md). No public setting.

## Devices and test locations

| Where | Required equipment |
| --- | --- |
| RENDER-01 profiling | ROG Xbox Ally Z2 A on AC/Turbo, 60 Hz. Use Vulkan FBO and D3D12 RTV on the same handheld. |
| RENDER-02 and RENDER-03 replay | Develop on the GTX 970 PC or Ally. Measure live savings on the Ally against its own baseline. |
| RENDER-04 decision | Ally for local adoption or retirement. Use the existing GTX 970 for cross-adapter validation before widening eligibility. |

No newer discrete GPU is required. If the Ally is unavailable, run the same
protocol on the GTX 970, first establishing a new cost ranking there. Keep
Ally results open. A negative trial or a device-specific decision can close
this plan without cross-adapter expansion.

## RENDER-01 · Find a removable cost

The [November R11 inventory](../../finished/2026-11-29-cross-platform-performance-plan.md#L1063)
identified packets, with semantic purpose and resource snapshots still open.
The [December Ally evidence](../../cancelled/2026-12-25-windows-integrated-performance-plan.md#L733)
left ordinary Vulkan draw-pass attribution open. The 10.08 ms residual in
the batching trial includes unclassified work. It is not a shader measurement.

1. Reuse WIN-UMA-02-DRAW from the [Windows inventory](../../../../scripts/acceptance/windows_integrated_performance_coverage.json).
   Begin on the Z2 A Ally (GTX 970 fallback above), Vulkan FBO fixed 1080p,
   Retail One Week seconds
   15–30. Verify effective batching, write-through, sample backing and
   timestamps for every submission, including the first. Repeat on a dense
   section and a second song. Capture a D3D12 RTV control on the same device.
2. Group consecutive draws and copies by shader pair, target ownership,
   resolve destination and resource lifetime. Link to a title-side caller
   and identify visual purpose by isolated replay. Record CPU recording,
   GPU interval union, draw count, bytes copied, barriers, pass breaks and
   unmeasured time. Avoid double counting nested timestamps or parallel queues.
3. Publish a ranked top-ten table by exclusive cost and frequency with a
   waterfall for median and slow frames. Require ≥95% complete frame groups
   and ≥90% assigned execution time. Compare timing overhead separately.
   Repeat incomplete captures before selecting a candidate.

**Decision:** pick one group consuming ≥15% of median GPU time on both
songs with a credible route to save ≥1.5 ms after interop. Prefer eliminating
a round trip or reusing a proven native resource. If no group qualifies,
document the upper bounds and stop the rewrite. Investigate distributed
overhead only with a measured common cause. Do not guess based on visuals.

## RENDER-02 · Build a deterministic replay boundary

Capture original inputs, draw order, alias ranges, registers, texture and
shader identities, sample state, depth/stencil, blend, viewport, dirty pages,
fences and downstream reads for the selected group. Keep game-derived traces
local. Commit synthetic fixtures and hashes. Reproduce at least 100 frames
across both songs, transitions, 720p/1080p and one scaled route. Verify
reference replay against the original before comparing an alternative.

Put title recognition and eligibility in Blitz. Provide the narrowest generic
SDK resource interface needed for borrowing, invalidation and publication.
Specify ownership at entry and return. Unknown shader variants, unsupported
formats, overlapping writes and device resets must execute the original path
exactly once. Reject before side effects or stage privately until commit.
Fault-inject every rejection. Verify mixed original/replacement frames,
readback, the next consumer and subsequent frame. No persistent duplicate
resource set or unconditional CPU readback on the production path.

## RENDER-03 · Compete against the simplest solution

Implement the cheapest equivalent change first, such as removing a proven
redundant transfer. Compare a direct native pass only when the remaining
measured cost still qualifies. Reuse the existing Vulkan backend initially.
No full engine fork, duplicate scene graph or speculative D3D12 port.
Use the same original material and geometry. Preserve precision, sample
coverage, clipping, effects and ordering. Compare color, depth, stencil,
guest-visible bytes and later reads. Require exact integer and ownership
results. Predeclare any floating tolerance from reference variability and
inspect difference images, moving footage, HUD and note boundaries. Any
unexplained mismatch rejects the path.

Calculate total savings including detection, conversion, synchronization,
fallback, canonical write-back and later stalls. Keep separate numbers for
isolated replay, live GPU time and delivered gameplay. Repeat three alternating
full-song pairs per song. The reciprocal of FPS measures total frame interval,
not GPU execution cost. The Ally's historical 52 FPS needs about 2.56 ms of
interval reduction just to average 60, with additional margin for slow frames.

## RENDER-04 · Adopt, revise once or retire

- **Adopt** only if all pairs improve, median full-frame GPU cost falls ≥10%
  and ≥1.5 ms per song, GPU p95 improves, CPU time and peak memory increase
  ≤5% each, and display p99, long gaps, audio and input stay within the
  baseline noise envelope established before the trial. Require a player
  benefit on a constrained device, either ≥5% more distinct frames/s at
  equal quality or ≥10% less energy per frame at the same delivered rate.
  Without calibrated energy data use the frame-rate criterion on a measured
  GPU-bound route. If neither is demonstrated, do not adopt.
- **Revise once** only for a measured interop cost with enough recoverable
  time to meet the threshold. If it still fails, retire the prototype from
  production sources and retain the replay, results and reason. Keep the
  smaller solution if it wins under the same checks.
- **Expand** only after two scenes pass and an independent adapter confirms
  parity and benefit. Validate D3D12 separately before sharing any default.
  Run applicable SDK tests, fallback fixtures, E2E and rollback. Keep other
  platforms on their existing behavior pending device qualification.
  Publish changed files, ownership, maintenance cost and full-song results.

The first trial ends at this decision. A wholesale rendering replacement
requires measured coverage of the remaining frame and its own cost estimate.
A successful microbenchmark is insufficient.
