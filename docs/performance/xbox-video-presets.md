# Xbox video preset review, 2027-01-02

The [installer guide](../../installer/xbox/README.md#video-presets) describes
the current controls. Manual preferences retain their original tokens.
Automatic preferences follow the console model.

## What Series S measurements support

The title renders internally, presents through a CoreWindow swap chain, and
the console sends an HDMI signal. Those three sizes can differ. On Series S,
the Guide triggered a device reset with 1440p buffers. Even 720p internal
rendering had recurring waits with the larger buffers. A 1080p surface
survived the Guide while rendering internally at 1440p. Keep that surface
for both settings. [Guide and fixed preset trials](xbox-series-s-2026-12-20.md#guide-and-fixed-presets-2027-01-02)

| Lycanthrope on Series S | Internal size | After Guide return | Whole song including interruptions |
| --- | --- | --- | --- |
| Performance, 1.0.34.0 | 1920×1080 | 58.82 FPS over 90.1 s | 14,276 frames in 244.73 s, 58.33 FPS |
| Quality, 1.0.32.0 | 2560×1440 | 58.67 FPS over 180.2 s | 14,188 frames in 243.37 s, 58.30 FPS |

These are guest frames. The runs used different builds, Guide activity and
capture attempts. Neither establishes a visible frame rate advantage. The
menu sample was a separate scene. There was no equivalent 720p song run.
The [guest limiter](../../src/diag/framerate_probe.cpp) uses the separate
[FPS Limit](../../src/settings/runtime_settings.h) and rebases on wake.
58.82 FPS corresponds to 17.00 ms per frame. A 60 FPS target allows 16.67 ms.
Measuring work and wake times separately would establish how much of the
difference comes from timer overshoot, GPU work or presentation.

1440p renders 78% more pixels, which can soften stair-stepping after
downsampling. 1080p avoids that work. The two uncapped discovery samples
averaged 119.48 FPS at 1080p and 79.37 at 1440p on different builds.
Discovery has different CPU and I/O work from a song. It gives a reason
to test headroom, without predicting unlocked gameplay or load times.

## Fixed choices and remaining checks

On Series S, importer 1.0.40.0 applied 1440p, 1080p, 720p (Safe) and
1440p in that order in Video on a UHD signal. Three Guide cycles in
the 1440p menu produced two long guest intervals (452 and 466 ms).
The next 30 seconds averaged 58.82 FPS with no 250 ms gaps, long
presents or submission fence warnings. The [DLC comparison](xbox-dlc-2027-01-02.md)
separates startup timings from frame pacing.

The Resolution row lists each admitted height once. FPS Limit remains
separate. The existing recovery setting appears as 720p (Safe) when a
higher preset is recommended. If several tokens map to one height, the
selected token wins so changing displays preserves the preference.

| Hardware | Starting point | Next test |
| --- | --- | --- |
| Series S | 1440p supersampling, 1080p for more headroom | Compare edge quality and slow frames under native AA. Check a 1080p HDMI signal separately. |
| Series X | 1440p, with 1080p and experimental 2160p | Qualify 2160p with and without native AA. Check the 4K swap chain at lower internal heights on UHD, since boot selects backing from the ceiling. |
| One X | 1080p default | Compare 720p and 1080p on the same song before considering 1440p. |
| One and One S | 720p starting point, 1080p candidate | Record results separately for each model. Check whether 720p actually recovers missing frame time. |

The [earlier Series X run](../plans/cancelled/2026-12-27-xbox-results-and-4k-headroom.md#importer-10250-extended-gameplay-2026-12-28)
finished six songs at 1440p and averaged 66.34 guest FPS with a 120 FPS
limit. The first song had a 335 ms gap and the renderer rejected all 56
attempts to move gameplay to 1530p. A fixed 4K cold start has different
allocation overlap from a live promotion and needs its own evidence.

## Estimating without the hardware

Start with [model identity](https://learn.microsoft.com/en-us/windows/win32/api/gamingdeviceinformation/nf-gamingdeviceinformation-getgamingdevicemodelinformation),
HDMI mode and the process memory allowance. [UWP resource limits](https://learn.microsoft.com/en-us/previous-versions/windows/uwp/xbox-apps/system-resource-allocation)
make installed RAM a poor proxy for usable memory. The
[model policy](../../src/settings/resolution_profiles.h) currently groups
One, One S and unknown IDs. The same fixed-mode code runs on all Xbox models.
Only Series S gets the specific 1080p presentation workaround.

The [live resize estimate](../../src/settings/mobile_render_budget.h) gives
a useful first check. The multiplier is reserved for the highest admitted
preset at startup. The following estimates round the minimum free app
memory up to whole MiB, allowing the replacement to spend 75% of headroom.

| Requested internal height | Multiplier | Without native AA | With native AA |
| --- | ---: | ---: | ---: |
| 1080p | 2× | 408 MiB | 635 MiB |
| 1440p | 2× | 485 MiB | 712 MiB |
| 1440p | 3× | 767 MiB | 1,277 MiB |
| 2160p | 3× | 984 MiB | 1,494 MiB |

These figures cover incremental allocation during a live increase. They
cannot certify startup, total resident memory, driver stability or FPS.
For example, the same nominal 1440p costs more to admit on the 3× path
used by Series X with a UHD signal than on Series S at 2×.

Use a shared opt-in test on each available console or collect the same
logs from testers. Keep the build, library, song, scene, AA, HDMI mode
and cache state matched. Repeat in both orders. Use unlocked FPS with
V-Sync off to measure spare capacity, then restore the normal settings
and compare frame times at the 95th and 99th percentiles, missed refreshes,
GPU waits and minimum free app memory. Include a heavy song, two trips
through Results, controller reconnect and three Guide cycles. Record
first-open hitches separately from recovery. Pair the log with display
capture to judge image detail, black frames and actual output cadence.
The [pacing checker](../../scripts/acceptance/check_xbox_frame_pacing.py)
covers preset changes, long intervals, focus returns and submission waits.
Percentiles require per-frame timings beyond the periodic log summaries.
