# Mobile installer parity

**Status** — Implementation delivered, 2026-12-04. Android APK and device
acceptance are deferred.

## Scope

Use the Xbox setup sequence and frame on the mobile importers. Keep each
platform's document picker and app-owned DLC storage. Offer the same restore
presets through the app icon shortcut.

| Step | Implementation | Acceptance |
| --- | --- | --- |
| 1 | [iOS importer](../../../src/platform/ios_importer.mm). The offer displays Download Ultimate, Play without Ultimate, Install Ultimate manually, and Back. The manual menu offers ZIP, folder, and Back. | Both iOS release builds linked and the packager audited both current IPAs. Back, picker cancellation, and a local install remain unverified on iPhone. |
| 2 | [Android setup](../../../installer/android/app/src/main/java/org/rbblitz/android/SetupActivity.java) uses the same menu order, a shared frame, retail source recognition, progress, retry, and Start Game. A completed setup supplies its edition on first boot. Warm startup uses the saved import and preferences. | Source inspection checked the menu routes and startup handoff. Six portable import tests and eight Android APK audit tests passed. An Android APK with the new flow remains unbuilt. |
| 3 | [Android Advanced activity](../../../installer/android/app/src/main/java/org/rbblitz/android/AdvancedActivity.java) exposes the two portrait restore presets via the launcher. The [shared queued restore](../../../src/settings/store.cpp) writes settings at startup. | Shortcut XML, localized labels and variant targets passed source checks. The host settings store passed 182 checks, including interrupted claims and one-time consumption. Launcher entry, both restores, and save/DLC retention remain unverified on Android hardware. |

## Validation

- Both iOS builds and unsigned IPAs passed on 2026-12-04. Build and package logs
  are under `out/ios/mobile-installer-*-{build,package}.log`. The current IPAs are
  in `out/ios/packages/`.
- Six portable tests, 19 iOS packaging tests, and eight Android APK audit tests
  passed. See `out/ios/mobile-installer-host-tests.log`. The settings store and
  source check logs use the same prefix. The settings store passed 182 checks.
- The docs checker reports 17 existing link errors outside this plan and no
  new errors. See `out/ios/mobile-installer-docs-check.log`.
- The Windows AMD64 Release preset could not run because its build directory
  was unavailable on the Mac. The separate portable Mac launcher target also
  failed to link existing catalog references. The focused host import and
  settings targets were validated independently.
- Device acceptance should exercise Back from each Ultimate menu, cancellation
  in the manual picker, retry following a failed import, and direct launch
  after completion. On Android, also check Advanced before startup and while
  the game is open, and confirm each preset takes effect on startup with saves
  and DLC intact.
