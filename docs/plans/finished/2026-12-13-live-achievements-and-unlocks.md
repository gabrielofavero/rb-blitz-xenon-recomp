# Live Achievements & Unlocks

Date 2026-12-13. Implementation and host validation complete. Windows game acceptance is partial.

## Scope

Apply the Achievements & Unlocks controls in the running session. Keep the
retail offline powerup switch separate from Ultimate’s broader Unlock All
preference. Preserve the confirmation and the native grant route for the
four offline substitutes for online achievements.

## Delivery and checks

| Work | Acceptance | Status |
| --- | --- | --- |
| Achievement Alerts and Achievement Size | The notification service uses the active preference in the current process. | Code and host checks passed |
| Ultimate Unlock All | A committed setting reaches song routing and the participating offline user. Switching off restores the normal unlock rules. | Code and host checks passed |
| Unlock Online Achievements | Confirm runs the native guest grant for all four tokens. Cancelling grants nothing, and the native manager deduplicates repeated confirmations. | Code and host checks passed |
| Retail Unlock Powerups | Toggle both ways in one process and use current costs and eligibility at the next selection boundary. | Code and host checks passed |
| Windows build and handoff | Build the release, run the focused checks, and record the remaining game checks. | Windows release build and focused suites passed |

## Evidence

- 2026-12-13 [static] The app already subscribes to the Achievement Alerts
  preference and passes changes to the notification service. The setting
  lifecycle currently delays activation until launch.
  [App subscription](../../../src/rb_blitz_app.h) ·
  [Setting lifecycle](../../../src/settings/runtime_settings.cpp)
- 2026-12-13 [static] Ultimate seeds Unlock All into its guest variables at boot.
  Song choice and restart read that variable. The main menu also calls the
  native unlock setter for the participating offline user.
  [Provider integration](../../../src/hooks/settings_payload.cpp) ·
  [Previous inventory](../finished/2026-10-24-settings-hot-apply-plan.md)

- 2026-12-13 [tree] Achievement Alerts is applied through the notification
  service's synchronous UI subscription. Achievement Size reads the current
  preference during drawing. Unlock All updates the guest script variable
  and offline AppUser flag after the preference is saved. The menu entry
  synchronizes that flag using Ultimate's existing offline predicate.
  [Live commit](../../../src/hooks/settings_bridge_hooks.cpp) ·
  [Notifications](../../../src/rb_blitz_app.h)
- 2026-12-13 [tree] Retail powerup records are mounted on eligible boots even
  when the preference is Off. Both selection routes consult the live policy.
  The loading record captures whether the selector launched that song so
  switching the setting on pause preserves the Results destination.
  [Native rules](../../../src/hooks/offline_powerups.cpp) ·
  [Guest routes](../../../src/settings/menu_payload.cpp)
- 2026-12-13 [static] The opt-in Windows inventory lists ACH-01 through ACH-06.
  The PowerShell parser, case listing and sample evidence matchers passed.
  The game was left for owner acceptance. Consumer OCR for the selector,
  Results and achievement toasts still needs automated fixtures. Windows
  D3D12 and Vulkan cases have not run. Other architectures, input routes and
  device targets require their own adapters.
  [Cases and remaining coverage](../../../scripts/acceptance/live_achievements_coverage.json)

- 2026-12-13 [host] Nineteen focused Windows x86-64 suites passed, including
  installed Retail and Ultimate menu records, the native powerup policy,
  achievement persistence, settings strategies, and both generated settings
  contexts. The provider fixture variants passed when run in sequence because
  they use shared temporary paths. The corrected screen and service tests
  passed through the Windows test runner using freshly built test executables.
  Logs are in `out/_swap/live-achievements-payload-tests.log`,
  `out/_swap/live-achievements-settings-tests.log`,
  `out/_swap/live-achievements-adapter-tests.log` and
  `out/_swap/live-achievements-verification/`.
- 2026-12-13 [static] Local Segoe UI measurements kept the six Retail Unlock
  Powerups captions within the reserved strip at all three Settings Labels
  sizes. Window and device rendering of those captions remains unverified.

- 2026-12-13 [build] `cmake --build --preset win-amd64-release` succeeded.
  The current `out/build/win-amd64-release/rb_blitz.exe` includes these
  changes. After rebuilding the updated screen and service test targets, the
  final serial CTest run passed all 19 suites. The complete run is in
  `out/_swap/live-achievements-ctest.log`. The documentation checker found the
  same 37 broken links and stale paths before and after the plan move.


## Windows game session (2026-12-13)

[measured] Windows x86-64 D3D12, 1280×720 window, keyboard input, and disposable
Retail and Ultimate profiles. The batched UI driver and captured views are in
`out/_swap/hot-settings-live-20261213-041437/`. The opted-in cases below were exercised through the shared UI driver.
Vulkan, other devices, and other input paths remain unverified.

| Case | Result |
| --- | --- |
| ACH-01 Achievement Alerts | Visible and Hidden edits applied in the running sessions. The Ultimate grant displayed a toast with Visible selected. A fresh award with Hidden selected remains unverified. |
| ACH-02 Achievement Size | Normal to Big and Big to Small both applied live. The Ultimate grant displayed a toast with Big selected. The relative rendered dimensions remain unmeasured. |
| ACH-03 Ultimate Unlock All | Off went straight to loading, and a live Off-to-On change opened the chooser. Both states crashed when One Week entered gameplay. Off also returned to On on relaunch. |
| ACH-04 Retail Unlock Powerups | The paused game accepted On and the enabled profile opened the selector. After toggling Off from pause, Restart bypassed the chooser in the same process and returned to gameplay. The new Results return route remains unverified. |
| ACH-05 Unlock Online Achievements | Close held initial focus, Escape left the save untouched, Unlock saved four awards, and confirming again left the award count and file hash unchanged. |
| ACH-06 Achievement reload | The next Ultimate session loaded all four award IDs from the same disposable profile. |
| Ultimate HUD | Blocked before gameplay. Both Ultimate song launches raised `0xC0000005` reading guest address zero at executable RVA `0x1316C9D`. |
| Hot language switch | Startup crashed from both the main menu and pause, before the Language row was available. Both reads faulted at guest address `0x00000008` at executable RVA `0x19EDBE5`. |

Screenshot names include `retail-11-powerups-on.png`,
`retail-18-restart-powerups-off.png`, `ultimate-02-confirm-default-close.png`,
`ultimate-03-confirmed-toast.png`, `ultimate-18-on-chooser.png` and
`retail-23-before-startup-main.png` under the session's `screens/` directory.
Crash reports and dumps are in each disposable profile's `cache/crash-dumps/`.
