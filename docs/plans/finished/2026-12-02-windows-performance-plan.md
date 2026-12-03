pl

# Windows x64 performance delivery

Status on 2026-12-02. The Windows x64 desktop release uses the qualified upload
and stencil defaults. Windows gameplay evidence comes from the GTX 970 on
D3D12 RTV and Vulkan FBO. The [shared performance plan](../in-progress/2026-11-29-cross-platform-performance-plan.md)
retains the historical measurements and the work for other platforms.

## Automatic settings

| Setting                                                                                         | Windows x64 desktop default      |
| ----------------------------------------------------------------------------------------------- | -------------------------------- |
| `gpu.d3d12.shared_memory_snapshot_cache_mb` or `gpu.vulkan.shared_memory_snapshot_cache_mb` | 32 MiB for the selected renderer |
| `gpu.xenos.skip_known_zero_stencil_transfers`                                                 | true on D3D12 and Vulkan         |

The title applies the defaults before the selected backend registers its
settings. Explicit TOML, environment and command-line values take precedence.
Safe graphics skips both automatic choices. The SDK cache budget applies
across the selected backend's render-target paths and allocation failure
falls back to ordinary uploads. The stencil optimisation requires eligible
host render targets and a proven-zero source stencil range. Set the cache
budget to 0 and the stencil setting to false to roll back on restart.
[Toggle definitions](../../engine/toggles.md)

## Why these defaults

In six matched 1080p comparisons the combination reduced median GPU time by
44.6–54.6%. On Vulkan, enabling 32 MiB with stencil skip held on reduced
median GPU time from 22.72 to 12.37 ms and upload-triggered pass exits from
479.44 to 27.55 per frame. With 32 MiB held fixed, enabling stencil skip moved
the Vulkan median from 17.05 to 12.37 ms. On D3D12, the isolated cache trial
at the same stencil setting reduced the full-song median from 17.06 to
9.47 ms. Native readback and production stencil replay cover the correctness
of both mechanisms. The 64 MiB Vulkan trial added 32.34 MiB peak working set
with similar GPU timing to 32 MiB.

## Release verification

The final Windows Release build and all 17 focused CTest registrations passed.
The warm pairs used 1080p internal rendering, the 60 Hz guest cap, default AA and
*One Week* seconds 15–30 on Ultimate. Each backend used a common application
shader seed. The automatic arm omitted both settings. D3D12 used two explicit
command-line rollback settings. Vulkan used a TOML cache budget and an
environment stencil override. Runtime receipts verified 32 MiB and stencil
skip on the automatic route, and 0 MiB and skip off on both rollback routes.
PresentMon recorded host display observations with native GPU and scheduler
stack logging off.

| Windows backend | Host displays/s, rollback → automatic | Display interval p99 (ms) | Peak process working set (MiB) | Lifetime audio-starved quanta |
| --------------- | -------------------------------------: | ------------------------: | -----------------------------: | ----------------------------: |
| D3D12 RTV       |                         47.39 → 59.53 |            33.37 → 16.71 |           1,255.18 → 1,266.92 |                        0 → 1 |
| Vulkan FBO      |                         35.95 → 59.67 |            33.40 → 16.71 |           3,141.21 → 3,159.17 |                        0 → 0 |

The D3D12 automatic arm's one starved quantum occurred before gameplay.
An archived D3D12 seed with both features off also recorded one startup
quantum. The Windows scheduling investigation traced a larger reproduced
menu dropout to D3D runtime and driver CPU contention. It also traced three
gameplay gaps to synchronous writes from detailed GPU timing logs. Use low
overhead for acceptance and bounded timing captures for attribution.

The final D3D12 Retail run played *One Week* to verified 500-point Results
with the automatic settings. Across active gameplay and the Results transition
it recorded 59.55 host displays/s, a 16.76 ms p99 interval and a 100.00 ms
maximum at song entry. Its only starved quantum was before gameplay.
The short pairs and the Retail run shut down cleanly.

Evidence is under `out/performance/windows-delivery/`. The matched receipts
are `winship-d3d12-matched.json` and `winship-vulkan-matched.json`. Retail is
recorded in `winship-d3d12-retail.json`, with build and test logs alongside.

## Remaining work

| Area                                                            | Decision                                                                                                                                                                                            |
| --------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| R2 allocation limits and R4 compact attachments                 | Keep the prototypes for a measured memory constraint. Compaction has allocation evidence and mixed gameplay timing.                                                                                 |
| R3 and R4 resolve, transfer area and sample backing experiments | Retain existing defaults. Write-through, deferred materialization and bounded transfer areas lack a repeatable gameplay gain on this host. Native 2× and FXAA remain quality choices.              |
| R5 additional residency and pass exits                          | Pursue the remaining upload-triggered exits only if they limit a Windows target. Identify the page consumers before changing residency.                                                             |
| R6, R7 and R8 CPU, pacing and audio                             | Retain the existing draw preparation and PGO settings. Keep the tested guest ring pacing trials opt-in. D3D12 startup audio contention and distinct displayed guest-frame pacing remain follow-ups. |
| R9–R11 quality tiers, higher rates and native renderer         | Defer to a dedicated target and workload.                                                                                                                                                           |

Windows x64 delivery closes with the measured gains and the two supported
rollback settings. Comparative timing on ROV and FSI, broader devices and
drivers, Windows ARM64, and other platforms remain outside this validation.
