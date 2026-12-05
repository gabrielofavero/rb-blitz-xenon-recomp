# Mobile performance modes

**Status** — Implementation delivered, 2026-12-04. iOS builds and IPA audits
passed. Android APK compilation and device acceptance are deferred.

## Implementation and acceptance

| Step | Behavior | Acceptance |
| --- | --- | --- |
| 1 | Video opens with Mode. Quality caps at 30 FPS and adapts rendering. Performance is uncapped and targets 60 FPS through adaptive rendering. Performance+ is uncapped with fixed 720p rendering. | Mode defaults to Quality, replaces legacy Manual, and applies live. Interface and gameplay tiers adapt while in use and retain the 720p floor. |
| 2 | Display offers Performance Overlay with Off and the four corners. | Verify both FPS and active internal frame dimensions in menus and gameplay. |
| 3 | The mobile Advanced shortcut can enable Performance+. | Confirmation changes only the graphics mode when returning to an open game or starting it. Restore default settings remains available. |

## Validation

- Both iOS release variants linked and the audited unsigned IPAs were refreshed
  under `out/ios/packages/`. Build and packaging evidence is in
  `out/ios/mobile-performance-{importer,bundled}-{build,package}.log`.
- The 19 iOS packaging and eight Android APK audit fixture tests passed. See
  `out/ios/mobile-performance-packaging-tests.log`.
- The six focused host suites passed, including 213 cadence and budget checks,
  207 settings-store checks, and the settings-screen checks for immediately
  committing the three modes. See
  `out/ios/mobile-performance-host-tests.log`. The headless menu-payload
  suite passed 5,447 checks. See `out/ios/mobile-video-menu-payload-host.log`.
- Android uses the same native settings, scaling and overlay code. Its launcher
  uses the existing foreground path to apply the request when the game resumes.
  Android APK compilation and device tests are deferred.
- The Windows AMD64 release build directory was unavailable on the Mac. The
  docs checker reports existing broken links outside this plan.

Device acceptance covers hot mode changes during interface and gameplay,
including a warm Advanced selection. Verify the frame cap on steady and
heavy sections, the return to 720p in Performance+, and the internal
dimensions on the overlay in portrait and landscape.
