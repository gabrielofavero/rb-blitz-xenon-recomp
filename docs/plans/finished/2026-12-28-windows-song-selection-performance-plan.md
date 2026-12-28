# Windows song-selection performance

Status as of 2026-12-28. The desktop resolution safeguard and Windows main-archive read-ahead are in source. Release compilation and matched live captures are pending.

## Measured baseline

The 2026-12-28 Windows AMD64 D3D12 session used a GeForce GTX 970, an i5-4690K, a 2560×1080 60 Hz display, Performance mode and VSync. The game and DLC were on the same mechanical drive. Evidence is in `out/build/win-amd64-release/logs/rb_blitz_096.log`.

| Observation | Evidence |
| --- | --- |
| The library dropped from 53.8 to 25.9 guest swaps per second across separate ten-second windows at the same 720p internal height. | Stable song-selection spans following lines 17008 and 17370. Frame totals around lines 17410–17899. |
| 48 of 89 logged song-selection gaps of at least 100 ms overlapped a file read. | Stable `song_select_screen` spans and monotonic `file_read` and `guest_frame` timestamps. The trace logged 45 main-archive, 15 preview-audio and five artwork reads of at least 50 ms in those spans. |
| A 700 ms frame included 189 ms spent reading album art and 494 ms reading preview audio. A 64 KiB main-archive read separately took 547 ms. | Lines 17435–17437 and 17528–17529. |
| One resize to 720p was followed by an 804 ms guest frame gap. The guest-side commit itself took 23 ms. | Lines 15278–15288. |
| VSync was disabled for about four seconds in Framerate settings and re-enabled before returning to the library. | Lines 16662–16676 and 17008. A matched library run with VSync off is still needed. |

## Implementation and follow-up

| Step | Scope | Acceptance |
| --- | --- | --- |
| WIN-MENU-01 | Keep the selected interface detail in Quality and Performance until cadence stays below 30 FPS. Keep the existing sustained sampling and promotion rules. Performance+ fixes the desktop interface at 720p and uses the Performance policy for gameplay. Off uses each selected ceiling. | In menus and Pause settings, check 30–60 FPS at an internal height above 720p, then exercise a sustained sub-30 FPS sample. Switch into and out of Performance+ and verify 720p, recovery above 720p, and the saved ceilings. Resume a song with the same FPS limit. |
| WIN-MENU-02 | Warm the main archive's next 512 KiB on one Windows background worker after successive successful 64 KiB reads advance through it in song selection. Use the existing read-only VFS path and a separate handle. A missing prediction, a cold read and a worker failure use the regular guest read. | Compare fixed-resolution runs using the same build, save, storage, renderer, scroll route and waiting periods. Confirm worker receipts only in the enabled run, fewer archive reads of at least 50 ms, and no regression in guest/display frame tails, preview continuity or exit. |
| WIN-MENU-03 | Measure first-use DLC artwork and preview audio independently of the archive. If they still dominate, use the native highlight-change route to preload the selected song's art and bounded initial preview ranges off the guest thread. Cancel stale work as selection moves and reuse the existing STFS cache where it can answer the actual offsets. | Compare cold and repeated visits to the same DLC rows. Measure first-read latency, frame gaps and time to first art/audio. Exercise rapid scrolling, a preview seek, leaving the library and starting the selected song. Preserve package/source identity and prioritize foreground reads. |
| WIN-MENU-04 | Isolate residual scheduling and D3D12 tier-publication stalls after qualifying fixed-resolution I/O. Use the existing Windows guest pacing CSV and matched display capture to separate work, limiter sleep, UI presentation and resize publication. | Compare VSync on/off at the same 60 FPS limit and resolution first. Repeat with the guest cap uncapped while VSync remains on. Re-enable adaptive scaling and correlate the first resized frame with guest and display intervals. Use the stock preference snapshot between runs. |

WIN-MENU-02 targets the main archive through the mounted guest path. That path can resolve to the base archive even when the settings overlay supplies a separate patch archive. The worker warms the Windows file cache without changing the archive layout, bytes or guest file position. The prediction resets on jumps and stays within the file size. It uses a dedicated background thread, a single pending offset and a 512 KiB buffer. WIN-MENU-03 and WIN-MENU-04 remain follow-up work.

2026-12-28 validation. The capture checker reproduced the historical 45 archive reads of at least 50 ms and 89 guest gaps of at least 100 ms. Synthetic samples passed both adaptive modes at the threshold and caught an above-threshold downshift. The coverage JSON parses and `git diff --check` passed. The repository documentation checker reported the same 66 errors as the baseline. The new C++ tests require a release build.

## Manual qualification

1. On Windows AMD64 D3D12, warm the large DLC library and enter song selection. Use the same fixed interface resolution above 720p, edition, monitor, FPS limit and VSync in both archive runs. Repeat the same scroll, highlight and wait sequence on both cold and warm passes. Repeat on Vulkan and record ARM64 results when a Windows ARM64 fixture is available.
2. For the control, set `$env:RBBLITZ_MENU_ARCHIVE_READ_AHEAD = '0'` in the shell that launches the game. Before the candidate launch, run `Remove-Item -LiteralPath Env:RBBLITZ_MENU_ARCHIVE_READ_AHEAD` in that shell. For attribution runs, enable `--shader_compile_trace=true --log_level=debug` and save a separate log for each pass. Use `--probe_frame_timing=true` in cadence runs and keep the tracing configuration matched across compared runs.
3. Compare the script's archive, DLC and guest-gap counts. Treat those counts as the traced slow events. Report full-capture p95 and p99 guest and display intervals separately. Hold candidate and control to the same input route and capture time.

   ```powershell
   python scripts/acceptance/check_desktop_menu_performance.py candidate.log --baseline baseline.log
   python scripts/acceptance/check_desktop_menu_performance.py cadence.log --cadence performance --expect-downshift
   ```

4. Repeat the cadence test in Quality. Toggle Performance+ while the interface is above 720p, then return to Performance and watch it promote when cadence permits. Repeat from Pause settings and resume the song. Verify the existing Overlay values and capture the interface before and after a tier change. Check both resolution ceilings at 720p, where the selector keeps displaying Off.

The [adaptive video coverage inventory](../../../scripts/acceptance/adaptive_video_coverage.json) lists the cases and targets. Windows AMD64 Release, Windows ARM64, Vulkan live rendering and player-driven menu qualification remain pending for the new changes. The existing release binary predates them.
