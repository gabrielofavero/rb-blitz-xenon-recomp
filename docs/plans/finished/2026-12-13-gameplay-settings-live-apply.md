# Gameplay settings without a game restart

Status on 2026-12-13 — Implemented and built. Live gameplay acceptance remains open.

The Gameplay page has eight settings that still require a process restart. Apply a saved change
at the first safe gameplay boundary, including a new attempt started from the pause menu.
Keep the settings available through their existing menus and preserve provider values and overrides.

The [previous settings delivery](../finished/2026-10-24-settings-hot-apply-plan.md) left
several Ultimate consumers behind guarded trials. A guest assignment alone does not prove that
the game rebuilt its track, scenery or timing state.

| Setting | Work | Status |
| --- | --- | --- |
| Note Precision | Initialize the native beatmatch window from the selected mode and the installed scoring table. | Implemented |
| Camera Angle | Read the durable camera choice at game entry before the provider constructs its camera. | Implemented |
| Game Speed | Stage at loading, activate on game entry, and let the original beat callback apply the speed to audio. | Implemented |
| Stop Track Wiggles | Evaluate the committed toggle at the native track geometry configuration lookup. | Implemented |
| Gems | Stage before `load_gems`, clear released asset references, and acknowledge after game entry. | Implemented |
| Disable Plots | Refresh the native plot cache from the saved palette preference during song loading. | Implemented |
| Force Plot | Resolve the installed plot token and refresh the cache. Decode legacy plot positions. | Implemented |
| Force Skybox | Resolve the installed choice position and refresh the native skybox cache. | Implemented |

## Decisions

- D1. Keep timings, scores, and audio synchronized. Changes that affect construction take effect
  on the next song or retry in the same process.
- D2. Validate the installed Ultimate records and their choice ordering. Keep a restart fallback
  on installations whose applicable runtime route cannot be verified.
- D3. Acknowledge a setting after its guest apply point consumes the durable value. A saved
  setting stays pending until that point.

## Verification

- 2026-12-13. Traced song selection, the power-up chooser, and both pause retry branches to the
  shared loading screen. Resume keeps the existing attempt. The scenery sequence follows the
  title's native cache loader. The speed change follows the provider's existing audio callback.
- Built the Windows x86-64 Release game and the focused test targets with the
  `win-amd64-release` preset. The executable is `out/build/win-amd64-release/rb_blitz.exe`.
  The default all-target build was narrowed to the game and relevant tests after configuration.
- Passed all six CTest suites: `settings_hot_apply`, `settings_screen`, `settings_bridge_service`,
  `menu_payload`, `offline_powerup_records`, and `song_management_records`.
- The Windows installed Ultimate adapter check passed 1,074 assertions, and the installed runtime
  menu-record check passed 184. The opt-in runner listed all eight Gameplay cases without opening
  the game.
- Covered by `GAME-01` through `GAME-08` in the [Windows settings acceptance inventory](../../../scripts/acceptance/live_achievements_coverage.json).
  The opt-in keyboard cases cover Windows x86-64 D3D12 and Vulkan, menu and pause, Retail and
  Ultimate as applicable. They assert the durable revision and consumer receipt on the same PID.
  Audio synchronization, fixed-song visual comparisons and timed judgement inputs require a live
  fixture. Packaged Windows, ARM64, controller, touch, and non-Windows target paths remain
  unverified. See the [end-to-end plan](../todo/2026-12-13-end-to-end-testing-plan.md).
