# Graphics and display settings without a game restart

Status on 2026-12-13 — In progress.

| Setting | Work | Status |
| --- | --- | --- |
| Anti-Aliasing | Submit None, FXAA or FXAA Extreme through the existing swap pipeline. Entering or leaving Native 2x still needs a restart. | Implemented for swap filters |
| Texture Filtering | Publish the saved sampler policy to the active backend before new draws. | Implemented |
| Depth of Field | Update the variable used by Ultimate's native depth-of-field draw. | Implemented |
| Force 16:9 | Switch the desktop render basis and resolution labels within the active backend capacity. | Implemented within active capacity |
| Desktop orientation | Switch the independent Interface and Gameplay layouts at frame setup. | Implemented for the compatible layout records |

Reuse the existing settings commit and renderer handoffs. Preserve the saved resolution tiers,
current renderer capabilities, profiles without the optional Ultimate payload, and mobile window
orientation. Acknowledge a render or layout change after the owning subsystem accepts it.

Track current build and test results here and qualify the player journeys against the
[end-to-end plan](../todo/2026-12-13-end-to-end-testing-plan.md).

## Verification record

- 2026-12-13. The compositor receipt follows a successful GPU submission with the requested
  swap filter. The D3D12 and Vulkan caches capture the Native 2x attachment layout at startup,
  and Vulkan's translator uses that sample configuration when compiling shaders. Desktop
  resize preserves those caches. Entering and leaving Native 2x retain the restart path.
- The full 109-patch SDK stack replayed. All six changed SDK translation units passed Windows
  Release syntax checks. The configured SDK still carries pre-existing differences in
  `shader_constant_write.h` and the register metadata dispatch in `command_processor.cpp`.
- 2026-12-13. D3D12 and Vulkan pick up Texture Filtering when binding their samplers. A Windows
  SDK harness checked the seven value mappings, reversals and invalid values.
- 2026-12-13. The Ultimate depth-of-field post-processor reads the preference at every pass.
  Twelve native assertions against Retail and Ultimate verified that the selected branch skips
  the effect before modifying scene state.
- 2026-12-13. Amending a desktop aspect updates the available choice list and keeps each saved
  resolution tier. A transition beyond the active allocation retains the previous frame and
  the restart path. The desktop orientation route uses the existing dual-layout records,
  preserves fullscreen bounds and leaves mobile devices on window-driven rotation.
- The desktop-layout payload test passed 1,110 checks against the Retail records and 1,110
  against the installed Ultimate record set. The installed Ultimate adapter passed 1,074 checks.
- The Windows Release build compiled the changed title sources and linked both SDK graphics
  backends. The initial game link stalled. The Windows Release preset build completed with both
  validation fixes after the in-game checks on the independently linked Release executable.
- The Windows `settings_hot_apply`, `settings_bridge_service`, and `menu_payload` CTest cases
  passed. Independent Windows Release builds of the updated `settings_service`,
  `settings_graphics`, and `settings_screen` suites passed 1,656, 1,297, and 186,426 checks.
- The [Windows acceptance inventory](../../../scripts/acceptance/live_achievements_coverage.json)
  defines `DISPLAY-01` through `DISPLAY-07` for both D3D12 and Vulkan.
- A Windows x86-64 Release build with Ultimate confirmed the swap-filter, texture sampler, and
  depth-of-field receipts on both backends with the same host and guest process throughout each
  run. D3D12 exercised all five selectable filtering entries on the fixture. Native 2x was
  unavailable on the fixture. Fixed-camera image comparisons remain unverified.
- D3D12 rotated the Interface client from 448×252 to 252×448 and back. The Force 16:9 menu now
  binds its basis before filtering options and uses the visible rows for keyboard navigation.
  A repeat run confirmed 1707×720 → 1280×720 → 1707×720 in both resolution labels and the caption
  of the highlighted row. The settings screen suite passed 186,452 checks.
- Both graphics backends initially faulted while opening Ultimate's Power-Ups scene. The archive
  now includes the portrait action footer on every dual-layout boot because the scene loads its
  hidden footer in landscape too. The updated D3D12 build reached Power-Ups and the song loading
  screen. The desktop-layout fixtures passed 1,114 checks each with Retail and Ultimate records.
  The mobile dual-layout fixture passed 1,114 checks against the Retail records.
- The previous and updated Ultimate D3D12 builds hit the same separate guest null read when
  starting One Week from the loading screen. The updated build acknowledged Gameplay orientation
  before song entry. Retail D3D12 started These Days with a 252×448 portrait HUD, changed Gameplay
  orientation from the pause settings, and resumed the same attempt with a 448×252 landscape HUD
  on the original host and guest processes. Ultimate gameplay, Vulkan display routes, packaged
  Windows, other desktop architectures, gamepad input, and non-Windows targets remain open.

## Remaining restart boundaries

- Native 2x needs an owned transition for live guest attachments and EDRAM contents, followed
  by rebuilding sample-dependent host translators and pipelines. The live swap filter keeps
  the existing layout.
- Expanding beyond the boot allocation needs a safe live backend multiplier transition. The
  current guest frame resize keeps the existing multiplier and admits both desktop profiles
  against it before applying Force 16:9.
