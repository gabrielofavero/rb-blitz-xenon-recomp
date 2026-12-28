# General and Gameplay Mapping

**Status: finished, 2026-10-19. Every package that was to ship has shipped.** P0-P4 landed
(§10, §11, §12, §13, §15), P5 and P6 are cancelled by the 2026-10-18 change of course (§6.1),
P7 landed (§16), P8a landed (§18) and **P8b landed on 2026-10-19 (§19)** — the external
Controller Settings executable is gone, every player setting is an in-game Help & Options row,
and `rb_blitz.exe` is the only program the build and the installer produce. The plan is kept
in `finished/` because its measurements and its §17.1 parity inventory are the record of how
the retirement was decided and verified.
Sections 1-8 describe the requested behaviour and the P0-P4 evidence unless explicitly
qualified; §14 defines the in-game menu, capture, apply, and retirement contracts that supersede
the external-utility parts of §4, §5, §6.1 and §7.

This document records the requested behavior, a source review
at `ca8fa2a`, proposed implementation decisions, and the investigation required before choosing
guest hooks. Configuration and its settings surface exist as of P1, P2 samples every source
behind the two device gates, and P3 dispatches the six actions through the title's own validated
boundary: with the Keyboard + Mouse switch on (the shipping default) a key or mouse binding plays
the game, and with the Controller switch on the saved native preset is bypassed and its pad
controls are taken out of the delivered state. The Controller switch still ships **off**, so a
player who never enables it keeps the native preset exactly as before.

Planning pass 2 (2026-10-17) added the supersession record (§2), the settings-schema and
focus-ring constraints, the build-target registration, the development sequencing guard, the
pad-axis vocabulary gap, and the named documentation/script obligations. It added no runtime
measurements; every new claim is a `[tree]` reading of the file cited beside it.

Planning pass 3 (2026-10-17) split the single Gameplay Mapping switch into two per-input-type
switches, **Controller** and **Keyboard + Mouse**, each owning its own hidable action table and
accepting only its own source kinds. Native-preset bypass and native Controller-category hiding
now follow the Controller switch alone; the Keyboard + Mouse switch leaves the preset and its
category untouched. This pass also added no runtime measurements.

Planning pass 4 (2026-10-18) added P7-P8 and §14 at the user's request: replace the native
Control/Controller category with a nested **Controls** menu, move the native presets under it,
bring the external app's settings and mapping functionality into the game, and remove the app
after parity and migration acceptance. Pass 5 supersedes its sequencing: P1-P6 are no longer the
first delivery milestone.

Planning pass 5 (2026-10-18) is a change of course requested after P4 landed: there is no
external-utility delivery to finish. P5 (hide the native category) and P6 (integrated utility
acceptance and docs) are cancelled with named successors — P7 takes the user-visible rule (Controls
stays visible; Default Presets is disabled while Controller Custom is On) and P8 takes the
acceptance and documentation — because building them only to remove the executable in P8 would
produce no shipped state. The next package is P7, then P8. This is planning only; no new runtime
behaviour or measurement is claimed.

## 1. Requested behavior

Separate two mappings in Controller Settings:

- **General Mapping** is the existing button mapping: one or more physical inputs emulate a
  controller button. It continues to operate the UI. When the matching Gameplay Mapping switch
  is off, it also feeds the game's native controller preset during play.
- **Gameplay Mapping** binds physical inputs directly to gameplay actions. It is split into two
  independent switches, one per input type:
  - **Controller** (default off). When enabled, physical controller input drives the six actions
    directly, the saved native controller preset is bypassed for gameplay (including Pause), and
    the native Controller category in Help & Options is hidden. When disabled, controller input
    feeds the native preset as today and the category stays visible.
  - **Keyboard + Mouse** (default on). When enabled, keyboard and mouse sources drive the six
    actions directly. The native controller preset and its category are preserved and remain
    authoritative for controller input, because the two are different input types. When disabled,
    keyboard and mouse keep their existing General Mapping path.

Each switch owns its own action table. The gameplay rows, in display order within each table, are
**First Note**, **Second Note**, **Move Lane Right**, **Move Lane Left**, **Powerup**, and
**Pause**. Multiple enabled input devices remain usable together; there is no exclusive keyboard,
mouse, or controller mode.

| Requirement | Acceptance condition |
| --- | --- |
| R1. Input switches | Mouse Support and Keyboard Support both default to on. Keyboard Support is new. Turning either off blocks that source throughout the game's menus and gameplay. |
| R2. General Mapping | Keep the current controller-button vocabulary, multiple bindings, table styling, capture, and reset behavior. |
| R3. Gameplay switches | Controller Gameplay Mapping defaults to off; Keyboard + Mouse defaults to on. Each enabled table accepts multiple inputs per action, independently of General Mapping and of the saved native preset. |
| R4. One gameplay authority per input type | Controller on: only the Controller table produces controller gameplay actions; the native preset cannot also act. Controller off: the native preset interprets controller input as today. Keyboard + Mouse on: only its table produces keyboard/mouse gameplay actions, and General Mapping no longer feeds keyboard/mouse input to gameplay. Keyboard + Mouse off: General Mapping feeds the native preset as today. The two input types may act simultaneously. |
| R5. Preserve native preferences | Enabling controller Gameplay Mapping neither changes nor clears the saved controller preset; disabling it restores use of that same preset. The Keyboard + Mouse switch never touches the preset. |
| R6. Native menu visibility | Hide the native Controller/Controls category in Help & Options whenever controller Gameplay Mapping is effective, in both main-menu and paused-game entry paths. With only Keyboard + Mouse enabled, keep the category visible and functional. **Superseded 2026-10-18:** P5 is cancelled and no build hides the category; P7 replaces it with the Controls menu and disables Default Presets while Controller Custom is On (§14.2). |
| R7. Disabled sources stay visible | In either gameplay table, strike through each disabled keyboard/mouse binding and render it with the subtitle color. Keep enabled bindings in the same row normal. Do not delete bindings. |
| R8. Disabled tables | Each switch hides its own table when off, retains its bindings, and removes hidden controls from navigation/capture. The section, description, both switches, and help remain visible. **Superseded for the shipped in-game surface 2026-10-18:** the external app keeps this behaviour until P8 removes it; the in-game menu keeps Custom Mapping visible and editable while its Custom switch is Off (§14.2). |
| R9. Utility isolation | Disabling Keyboard Support or Mouse Support does not disable Controller Settings' own navigation or binding capture. The utility stays operable with any device and can re-enable the source. |
| R10. Vocabulary completeness | P0 proves the six actions cover every gameplay input the native preset produces. Any additional native gameplay path is listed and given an explicit inert-or-bind decision before direct mode ships. |
| R11. Input-type separation | The Controller table accepts only `pad:` sources; the Keyboard + Mouse table accepts only `key:` and `mouse:` sources. A captured or hand-written source of the wrong type is refused and reported, never silently stored or applied. |

Here, “Controller” means the game's preset configuration category (or, in the switch name, the
controller input type); the current merged menu routes the category under the symbol `controls`.
“Gameplay Mapping” is separate from the existing in-game **Gameplay** category for Ultimate
features. No additional modifier-key/chord feature is specified by this request; the two mode
switches and their action bindings are the scope of this plan.

## 2. What the source establishes

These are **[tree] findings from 2026-10-17**, not new runtime measurements. Paths below are the
implementation owners; function names identify the inspected portions.

| Area | Evidence and consequence |
| --- | --- |
| Binding model | [src/profile/remap.h](../../../src/profile/remap.h) and [remap.cpp](../../../src/profile/remap.cpp), `Target`, `DefaultSources`, `Table::Effective`, and `Apply`: 16 targets excluding Guide; `pad:`, `key:`, and `mouse:` sources; absent rows use defaults and explicit empty rows bind nothing. Pad sources read the pre-remap state. Reuse source parsing per table, but give gameplay its own action vocabulary and restrict each gameplay table to its input type (Controller: `pad:` only; Keyboard + Mouse: `key:`/`mouse:` only). |
| Runtime filter | [src/input/remap.cpp](../../../src/input/remap.cpp), `InstallPadRemap`: rewrites merged buttons/triggers through `SetStateFilter`, then merges fixed native-menu mouse pulses and updates packet identity. It has no gameplay-action dispatch or native-preset bypass. Its no-readable-profile branch preserves SDK input rather than applying the table's keyboard defaults. |
| Existing mouse behavior | [src/input/mouse_ui.cpp](../../../src/input/mouse_ui.cpp) defines `mouse_ui_nav=true`; [src/input/native_menu.cpp](../../../src/input/native_menu.cpp), `Context`, distinguishes `game_screen` from its focused `pause_panel`. `RemapContext::SourceDown` currently rejects all raw `mouse:` bindings when Mouse Support is on, including in songs. Conversely, switching it off permits raw mouse bindings. This must change to satisfy R1 and direct mouse gameplay input. |
| Keyboard bypass risk | [SDK input_system.cpp](https://github.com/rexglue/rexglue-sdk/blob/c94f5ebdcb3c9d1a460ca48e04f9758448f8d518/src/input/input_system.cpp), `CreateDefaultInputSystem`, adds the optional MnK driver. [mnk_input_driver.cpp](https://github.com/rexglue/rexglue-sdk/blob/c94f5ebdcb3c9d1a460ca48e04f9758448f8d518/src/input/mnk/mnk_input_driver.cpp) has `mnk_mode=false` by default, but when enabled produces keyboard/mouse-derived buttons, triggers, sticks, and keystrokes. A `key:` check in the title's remapper alone cannot disable that path. |
| Connection dependency | SDK `InputSystem::GetState` returns disconnected before calling the filter if no device contributes. The title's `MousePad::EnumerateDevices` only publishes a synthetic device when Mouse Support is on. Keyboard-only play with mouse off and no pad needs a connection independent of native mouse navigation. |
| Settings UI | [controller_tab.cpp](../../../controller-settings/src/controller_tab.cpp), `ControllerTab::Draw`, renders a single button table; `BindingText` flattens all sources to one string. The `?` currently shows a hover tooltip. [shell.cpp](../../../controller-settings/src/shell.cpp) draws schema rows first (`DrawTab`) and the custom mapping block after them. `ControllerTab::kRowCount` is a compile-time count and `Shell`'s constructor sizes `rings_` once (`shell.cpp:191-206`). Consequence: neither gameplay switch can be a schema row and land between the tables, and a hidden table keeps dead focus entries unless the ring is rebuilt. |
| Profile storage | [profile.h](../../../src/profile/profile.h) and [profile.cpp](../../../src/profile/profile.cpp) model `[settings]`, `[remap]`, and `[nav]`, preserving unrelated data. [profile_session.cpp](../../../controller-settings/src/profile_session.cpp), `MergeRows`/`RebaseOntoDisk`, merges concurrent edits by table. New gameplay bindings need full read/write/merge/reset support, not only a parser. |
| Runtime setting ownership | [src/settings/cvars.h](../../../src/settings/cvars.h), `kControllerCvarAllowlist`, currently permits `mouse_ui_nav` and `input_backend`. New switches must enter this allowlist or they can save successfully without reaching a standalone game launch. |
| Native category | [src/ui/settings_screen.cpp](../../../src/ui/settings_screen.cpp), `AllPanels`, routes `controls` to `controller_config_screen`. `PauseRootRows` and `MergePauseListRows` populate the paused game's inline list using `pause_controls`. Hiding only the main-menu row is incomplete. P5's planned hiding was cancelled on 2026-10-18; P7 replaces the route with Controls. Until P7 lands the category stays visible even while the Controller switch bypasses its preset — an interim development state that must not be released (§14.2). |
| Menu configuration | [settings_screen.h](../../../src/ui/settings_screen.h), `MenuConfiguration`, and [settings_payload.cpp](../../../src/hooks/settings_payload.cpp) already pass boot configuration into menu generation. Carry the effective Controller switch through this seam rather than modifying the user's installed menu files; the Keyboard + Mouse switch does not affect menu visibility. P5's sole use of this seam is cancelled; P7 builds the replacement route through it instead. |
| Preset forcing is not a solution | [src/enhancements.cpp](../../../src/enhancements.cpp) declares `enhancements_force_controller_scheme` / `enhancements_controller_scheme`, explicitly marked not implemented. Neither disables native interpretation or provides direct actions. |
| Prior rules this supersedes | [controller-settings/config/settings.toml](../../../controller-settings/config/settings.toml) line 652 says "Keyboard support is always on and is not a setting (R13)", and [docs/plans/finished/2026-09-27-launcher-plan.md](2026-09-27-launcher-plan.md) R13 binds it. [docs/engine/toggles.md](../../engine/toggles.md) line 72 calls the mouse "hidden and inactive during gameplay"; [docs/reference/known-issues.md](../../reference/known-issues.md) line 23 says clicks and wheel are "disabled during gameplay and restored on pause"; [input-flow.md](../../engine/input-flow.md) says raw mouse sources are suppressed "including during gameplay". This plan supersedes those current-state statements. The finished plan is not edited; the live documents and schema text are the ones to update. |
| Build registration | The game's source list is `RBBLITZ_SOURCES` in [CMakeLists.txt](../../../CMakeLists.txt); [controller-settings/CMakeLists.txt](../../../controller-settings/CMakeLists.txt) compiles `src/profile/profile.cpp`, `profile_path.cpp` and `remap.cpp` directly, and [installer/CMakeLists.txt](../../../installer/CMakeLists.txt) compiles `profile.cpp`/`profile_path.cpp` too. A new `src/profile/gameplay_remap.*` must be registered in the game and Controller Settings targets; keep `Profile` a storage-only row table so the installer's copy needs no new dependency. |
| In-game settings spec | [docs/settings/plan.md](../../settings/plan.md) §3.2 and its row-position statement say the Controls page keeps its inventory and "nothing about them changes". P5's conditional removal is cancelled; P7 replaces that inventory with the nested Controls menu (§14.1), so the owning spec, not only `menu.md`, must record the replacement when P7 lands. |

The existing mouse timing and packet-delivery constraints are documented in
[input-flow.md](../../engine/input-flow.md). Preserve them. A successful UI-only mapping test is
not evidence that note timing, native gameplay suppression, or Pause are correct.

## 3. Implementation decisions

The decisions below are the proposed implementation contract. P0 resolves the guest ABI and
action semantics before P3 is implemented; it must not replace them with guessed addresses.

### D1. Three independent destinations, one physical source layer

Reuse the existing source grammar and source labels. Introduce an SDK-free gameplay action enum
with stable serialized names:

| Label | Stored action id |
| --- | --- |
| First Note | `first_note` |
| Second Note | `second_note` |
| Move Lane Right | `move_lane_right` |
| Move Lane Left | `move_lane_left` |
| Powerup | `powerup` |
| Pause | `pause` |

General Mapping continues to use `[remap]`. Gameplay actions live in two sibling tables whose
source vocabularies are disjoint:

| Table | Switch | Accepts | Rejects |
| --- | --- | --- | --- |
| `[gameplay_remap_controller]` | Controller | `pad:` targets | `key:`, `mouse:` |
| `[gameplay_remap_keyboard_mouse]` | Keyboard + Mouse | `key:`, `mouse:` | `pad:` |

Both tables use the same six action row names. Never reinterpret an existing button target as an
action or feed gameplay from the output of General Mapping. For example, changing `a = "key:K"`
must not change First Note in either table. The two tables may use the same physical input only
in the sense that a key and a pad control are different devices; a source of the wrong type is
refused by its table (R11).

Within one gameplay table, one source may also name two actions. Allow it: both actions fire,
matching General Mapping's OR semantics, and the table shows a non-blocking note listing the
shared actions. Do not silently drop the second binding. If P0 finds an action pair that must not
co-fire, enforce that at the native consumption boundary rather than rejecting the user's binding.
The same physical input in General Mapping and in a gameplay table is not a conflict because the
contexts differ.

The current pad vocabulary is the 16 `Target` names; it has no directional stick source such as
`pad:lstick_left`. P0 must state whether lane movement or a note action needs an analog direction.
If it does, extend `Source` with stable directional stick names, pin one threshold constant, and
add capture for it; if it does not, state that only the listed discrete pad controls are bindable
and refuse an axis name rather than guessing. Do not silently accept a vocabulary the game cannot
apply.

Read physical pad state before remapping or synthetic input merging. A `pad:` source must not
become active because an SDK keyboard binding synthesized the same pad bit, and a `key:`/`mouse:`
source must not become active because General Mapping or the native preset synthesized a pad
button. Neither General Mapping's pad remaps nor its keyboard emulation may transform a physical
control into a different `pad:` source for the Controller table. Keyboard and mouse gameplay
sources are sampled from raw device state and events, never from the remapped pad state. Preserve
simultaneous pad/keyboard/mouse use and existing player-slot assignment. Host keyboard/mouse
actions belong to the active single-player input slot; do not inject them into every polled guest
slot.

### D2. Source gates precede all interpretation

Use `keyboard_support=true` and retain `mouse_ui_nav=true` as the compatible stored mouse switch,
with **Mouse Support** as its label. Expand that switch to gate every mouse-to-game path. Avoid
introducing a second user-facing mouse toggle that disagrees with it.

The two gameplay switches are routing selectors, not device gates. **Keyboard + Mouse** off keeps
keyboard and mouse usable for UI navigation, General Mapping, and Controller Settings; it stops
only the direct gameplay actions. **Controller** off keeps the pad available to the native menu,
the native preset, and Controller Settings; it stops only the direct controller actions. Turning
a gameplay switch off must never disable a device for the utility or the UI.

Both gates are runtime cvars read at poll time, like `mouse_ui_nav` in
[native_menu.cpp](../../../src/input/native_menu.cpp), not profile booleans read once by one
consumer. The profile feeds them through the controller allowlist, so config/env/CLI precedence
still wins and the input filter, the menu generator, and the Controller Settings preview observe
one effective value. Log the effective switch values and their sources at boot.

The source gates apply to default bindings, explicit bindings, direct Keyboard + Mouse gameplay
actions, native menu pointer input, legacy SDK emulation, and guest-facing text/keystroke paths if
the title uses them. The gameplay switches apply only to their own direct action table, with the
Controller switch additionally selecting the native-preset bypass and category visibility.
Audit in-process game-control hotkeys too; disabling keys must not leave a second keyboard route
to Pause or a gameplay action. OS shortcuts and input to the separate Controller Settings utility
remain available so the user can edit and re-enable support.

Do not clear a disabled source's corresponding button bits after devices have merged: that would
also erase an enabled controller pressing the same button. Prefer title-owned physical-source
sampling and exclusion of SDK MnK synthesis from this title's input factory. If a narrow SDK seam
is necessary to preserve provenance, deliver it through the existing patch workflow under
[patches/](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md), with SDL and XInput coverage. Do not silently allow
`mnk_mode`/`keybind_*` to bypass the gates; explicitly define and log their compatibility handling.

Generalize the synthetic connection currently supplied by `MousePad`: keyboard-only and
mouse-only configurations must remain connected without a physical pad. A synthetic connection
contributes no unrequested gameplay actions and must not displace the physical controller's slot
or change rumble ownership.

### D3. Context decides which mapping can act

| Controller switch | Keyboard + Mouse switch | Context | Action source |
| --- | --- | --- | --- |
| Off | Off | Menus, pause menus, and dialogs | General Mapping plus the existing native pointer navigation when mouse support is enabled. |
| Off | Off | Playing a song | General Mapping -> native saved controller preset, as today. No direct actions. |
| Off | On | Menus, pause menus, and dialogs | General Mapping plus native pointer navigation. Both gameplay tables are inactive. |
| Off | On | Playing a song | Controller input -> native saved preset. Keyboard/mouse -> Keyboard + Mouse table. General Mapping no longer feeds keyboard/mouse input to gameplay. |
| On | Off | Menus, pause menus, and dialogs | General Mapping plus native pointer navigation. Both gameplay tables are inactive. |
| On | Off | Playing a song | Controller -> Controller table; the native preset is bypassed. Keyboard/mouse keep only their General Mapping path, which cannot reach gameplay while the Keyboard + Mouse switch is off. |
| On | On | Playing a song | Controller -> Controller table; keyboard/mouse -> Keyboard + Mouse table. The native preset is bypassed. |
| Either | Either | Unfocused window, input captured by a host modal, or a transition without an input destination | Release/reset the affected input state; discard queued actions that belong to the previous context. |

Use an authoritative guest gameplay state and ownership of the focused UI, not a test for
`game_screen` alone. Pause menus, nested settings, loading/start prompts, countdowns, tutorials,
and end-of-song screens must each be classified in P0. Keep context observation independent of
Mouse Support: turning the mouse off must not freeze gameplay routing.

With mouse support on, keep native menu hover/left-click/right-click/wheel behavior. Those gestures
have one owner in menu contexts and cannot also activate a custom general binding there. During
active gameplay, mouse buttons are eligible for the Keyboard + Mouse table when that switch is on
(and for General Mapping when it is off); cursor navigation and queued menu clicks are inactive.
Document this context rule in help. With Mouse Support off, both native navigation and bound mouse
buttons are inert.

Keep the OS cursor hidden during active gameplay: [mouse_ui.cpp](../../../src/input/mouse_ui.cpp)
shows it only when a native menu is available or ImGui wants pointer capture. A gameplay `mouse:`
source is sampled from SDL button state, not from the native-menu queue, so the click cannot hover,
press, or scroll a menu on its way to the action.

Pause is a gameplay action while playing. Once paused, General Mapping handles Resume, Back,
and navigation. A held pause input must not immediately resume or select an item after that
context change. Require release before rearming a source that crosses such a boundary.

### D4. Replace the native input producer, preserve the gameplay consumer

Find the point where the selected native preset translates controller input into the six actions.
When the Controller switch is enabled, bypass that translation and supply the Controller table's
action state or events to the same validated downstream action handlers. Keyboard and mouse
actions enter at that same validated action boundary without altering the controller path, so the
Keyboard + Mouse switch composes with (rather than replaces) the native preset. Keep the engine's
note judgement, calibration, lane animation, powerup eligibility, and pause lifecycle intact.

The bypass must cover digital buttons, analog sticks/triggers, held input, repeat paths, and any
separate Start/Pause handler. Disabling only one button-down listener or clearing only button
bits is insufficient. Do not force a “neutral” preset or synthesize a fixed preset's buttons as the
permanent architecture: either approach still couples the custom scheme to native interpretation.

Suppression is scoped to gameplay consumers. Do not blank all controller state globally, because
menus, system connectivity, calibration, and paused UI still need input. Controller switch off
must call the original path without injecting direct controller actions. Keyboard + Mouse switch
off must not inject keyboard/mouse actions but must leave the native preset path untouched. When
the Controller switch is on, General Mapping's synthesized pad bits must not be mistaken for
physical pad input and must not reach either gameplay table. Never write the saved preset field as
part of enable/disable or hide the native category as a substitute for disabling its behavior.

Dispatch guest actions on the appropriate guest execution thread using the established hook/call
conventions. Window callbacks only publish input. Do not call guest routines from SDL events or
assume the SDK input poll and UI update share a thread.

### D5. Preserve action timing and multiple-source semantics

Use one synchronized source snapshot/event stream for every mapping evaluator. Define ownership
and consumption so polling the guest state twice cannot dispatch an action twice, and a short
press/release between render frames cannot disappear. Retain ordered edges needed by the native
action consumer; do not implement gameplay through the menu mouse's multi-frame button pulses.

P0 must determine, per action, whether the game consumes a press edge, held state, release, or
native repeat. The action evaluator then follows that contract:

- Within each table, action bindings keep the existing OR behavior across that table's enabled
  sources. The two tables are unioned at the action boundary.
- Held action state stays down until every contributing source releases, including a pad source
  and a key source bound to the same action. Disabling one source or one table cannot release an
  action still held by another enabled source.
- Strike actions must preserve intentional repeated presses from different bindings, including
  alternating keyboard/controller presses across the two tables. Do not lose them by applying
  one aggregate held bit if the native consumer requires individual strike edges.
- Simultaneous bindings for the same action must not accidentally double-trigger it, including
  one pad binding and one key binding pressed together. Establish deterministic coalescing at
  the native consumption boundary without merging distinct rapid taps; verify this against the
  measured consumer.
- First Note and Second Note can act together. For simultaneous opposite lane directions, define
  and test a deterministic policy after measuring native behavior; proposed fallback is neutral
  while both are held, with no replay of stale movement on release.

Clear pending gameplay edges and held/repeat state on focus loss, disconnection, context changes,
and shutdown. No key repeat, stalled frame, or reconnect may leave a stuck action or replay a
burst. Keep packet identity based on the final delivered general pad state; add an independent
action sequence/consumption identity if the chosen guest hook requires it.

### D6. Configuration, defaults, and migration

Store `keyboard_support`, `gameplay_mapping_controller`, and
`gameplay_mapping_keyboard_mouse` in the Controller Settings profile's `[settings]` table.
Compiled defaults: `keyboard_support = true`, `gameplay_mapping_controller = false`,
`gameplay_mapping_keyboard_mouse = true`. Keep `mouse_ui_nav` there too. Add the new switches to
the runtime controller allowlist and apply the existing config/env/CLI precedence. The gameplay
resolvers and menu generator must use the **same effective switch values**, including overrides.

Proposed profile shape; bindings here illustrate serialization and per-table source kinds, not
finalized defaults:

```toml
[settings]
mouse_ui_nav = true
keyboard_support = true
gameplay_mapping_controller = false
gameplay_mapping_keyboard_mouse = true

[remap]
a = "pad:a, key:K"

[gameplay_remap_controller]
first_note = "pad:left_trigger, pad:a"
second_note = "pad:right_trigger, pad:b"
move_lane_right = "pad:right_shoulder, pad:dpad_right"
move_lane_left = "pad:left_shoulder, pad:dpad_left"
powerup = "pad:x"
pause = "pad:start"

[gameplay_remap_keyboard_mouse]
first_note = "key:J"
second_note = "key:K"
move_lane_right = "key:D"
move_lane_left = "key:A"
powerup = "key:Space"
pause = "key:Return"
```

Missing action rows use one compiled default table per gameplay table; explicit empty strings mean
unbound. The Keyboard + Mouse table ships enabled, so its keyboard defaults must be complete
before the default flips to on. The Controller table ships disabled but still needs a complete pad
scheme so enabling it is useful without first editing the table. P0/P1 must publish and test the
actual defaults; the user has not specified those keys. Prefer a recognizable native layout for
controller defaults, translated once into explicit action sources, and an ergonomic keyboard
scheme. Do not dynamically follow the saved native preset while the Controller switch is enabled.
Mouse bindings in the Keyboard + Mouse table should be opt-in (a click in gameplay should not
strike a note by default) even though Mouse Support itself defaults to on.

Old profiles retain their existing `[remap]` and explicit Mouse Support value. Missing
`keyboard_support` and `gameplay_mapping_keyboard_mouse` resolve to on; missing
`gameplay_mapping_controller` resolves to off, which preserves the native preset for existing
players. Enabling a feature is not contingent on first opening Controller Settings. Explain in
help that General Mapping customizations continue to control menus, while each enabled gameplay
table supplies its own scheme for its input type; turning the Controller switch off restores use
of the saved preset, and turning the Keyboard + Mouse switch off returns keyboard/mouse input to
General Mapping. The old behavior in which Mouse Support off allowed raw mouse bindings is
intentionally superseded by the new global source gate.

The UI ownership follows the schema's draw order: **Mouse Support** and **Keyboard Support** are
rows in the existing `Input` group, while the **Controller** and **Keyboard + Mouse** switches are
drawn by the custom block. [shell.cpp](../../../controller-settings/src/shell.cpp) draws schema
rows first (`DrawTab`) and the block after them, so a schema row for either switch would land
above the General table. P4 either keeps that split or adds ordered group interleaving; it must
not leave the switches at the top.

The schema's own note at line 652 ("Keyboard support is always on and is not a setting (R13)") is
superseded here, as is the finished launcher plan's R13. Rewrite the note and the `mouse_ui_nav`
tooltip when P4 lands; do not edit the finished plan. The unbuilt `Keyboard` group's note ("Keyboard
mapping is not editable in this build") stays true: it is about General Mapping, not this
Keyboard + Mouse gameplay table; P4 should keep the two distinct in help.

Sequencing guard (historical, 2026-10-18): P3's acceptance passed and P5 is cancelled, so no build
has ever hidden the native Controller category; the Controller switch still defaults off. Until
P3's keyboard/mouse dispatch passed acceptance, the Keyboard + Mouse switch was held off in
development builds even though its compiled default is on. Shipping defaults are Controller off
and Keyboard + Mouse on once P7's parity acceptance passes.

Implement both `[gameplay_remap_controller]` and `[gameplay_remap_keyboard_mouse]` across parsing,
surgical serialization, fresh-file serialization, dirty comparison, rebased saves, profile-wide
reset, and table-scoped resets. `Profile` gains one row vector per table (the profile parser
matches section names literally). Preserve unknown tables/rows and malformed or future binding
syntax without silently converting it into valid actions. A syntactically valid source of the
wrong kind for its table is an invalid row for that table: report it, keep it verbatim for a
round trip, and do not apply it. Distinguish invalid input from a deliberately empty binding.
The reader and UI must agree on the fallback used for a rejected row. Additive tables should not
require a profile version bump if older readers preserve them; verify that rather than assuming.

Use compiled input defaults when no profile exists, without creating a profile merely to play.
Handle an unreadable profile consistently with the existing non-fatal boot policy and diagnostics.
Do not silently disable controller Gameplay Mapping for missing data while still hiding the native
category.

### D7. Apply on the next game launch; preview edits immediately

Proposed first implementation: keep input configuration launch-scoped, matching the current
Mouse Support row and the remapper's one-time profile read. Save persists changes; Play Game
saves and launches with them. A game already running keeps its current configuration until restart,
including the native category's visibility. State this in the settings help/status rather than
implying an immediate runtime change.

Within Controller Settings, edited switch values immediately update strikethroughs, per-table
visibility, and focus layout. The currently running game uses one immutable effective configuration
for routing and menu visibility. No profile watcher or mid-song reconfiguration is required for
this first implementation. If live application is added later, update both consumers atomically
at a safe boundary and flush input before switching.

## 4. Controller Settings presentation (external app, P4)

**Superseded for delivery (2026-10-18):** this is the external app's surface as built in P4. It
remains available until P8 removes it, but no further work is planned here. §14 defines the
in-game surface that replaces it.

Render exactly these sections in this order:

```text
Input
  Mouse Support                         [On]
  Keyboard Support                      [On]

General Mapping
  Map inputs to controller buttons. When a gameplay mapping is on,
  these bindings control menus only.     [?]
  [existing controller-button table]

Gameplay Mapping
  Bind inputs directly to gameplay actions. Each table accepts only
  its own input type.                    [?]
  Controller                            [Off]
  [six-action table, pad sources only, visible only when Controller is on]

  Keyboard + Mouse                      [On]
  [six-action table, key:/mouse: sources only, visible only when Keyboard + Mouse is on]
```

Both `?` controls open a persistent explanation on click or keyboard/controller activation;
hover may also preview it. Add them to the focus model and support Back/Escape to close without
editing bindings. The explanations cover:

| Help | Content |
| --- | --- |
| General Mapping | Inputs emulate controller buttons; several sources may be bound; while a gameplay mapping switch is on, these bindings control menus only; with the matching switch off they also feed the saved native preset during play; native pointer gestures own menu mouse interaction; Assign/Reset/Save behavior. |
| Gameplay Mapping | Two independent switches. Controller: pad input triggers the six actions directly, and native presets are inactive while it is on; the saved preset is retained and restored when it is off. The planned category-hiding sentence was cancelled with P5; P4's built help omits it, and P7 replaces the category with Controls. Keyboard + Mouse: key/mouse input triggers the six actions directly while the native preset remains authoritative for the controller. Each table accepts only its own input type; disabled device bindings are kept and crossed; Pause changes context to General Mapping; changes take effect on next game launch. |

Extract a shared table/binding renderer instead of copying `ControllerTab::Draw`; instantiate it
once per gameplay table with a source-kind filter. Keep the three-column arrangement, wrapping,
Assign, Reset, and a table-scoped Reset all. Use unique ImGui IDs across the three tables and one
capture session across all of them, owned by the table that started it: the capture accepts only
that table's source kinds and ignores a wrong-type press with a visible hint, staying armed until
a valid source or cancel. Capture adds a source to the effective existing list, deduplicates it,
and does not steal the activation click/press. Check the current `CommitCapture` use of
`Bindings()` versus `Effective()` so first assignment does not unexpectedly drop displayed
defaults.

Both `BindingText` and `ImGui::TextUnformatted` flatten a row into one string; replace them with a
span renderer that measures every source and draws the strike per wrapped line. There is no strike
helper in `row_ui`/`schema_view` today, so add one and unit-test its width and line arithmetic. The
current `?` is a `SmallButton` plus an `IsItemHovered` tooltip outside the focus ring; the
persistent help needs real ring entries and a modal owner in the shell.

Render bindings as individually styled spans with measured text widths and strike lines, including
wrapped lines. In the Keyboard + Mouse table, use `ImGuiCol_TextDisabled`, the subtitle color, for
a source gated off by Keyboard Support or Mouse Support. The Controller table has no device gate,
so its rows render normally. Separators and enabled sources must remain readable. A multi-source
row becomes normal enabled text plus a crossed disabled source, not one wholly disabled string. A
short tooltip can name the disabled source switch. Binding presence and input availability are
separate facts; keep editing/capture available in the utility even when that source is disabled
for the game. Each table refuses the other type's sources at capture and at parse time (a
hand-written `pad:` row in the Keyboard + Mouse table is reported, kept verbatim, and not
applied).

Build the focus entries and draw order from one visible layout model. Hiding either gameplay
table must cancel capture in that table, move focus to its switch if necessary, and preserve
bottom-bar navigation. The switch that hides a table stays focusable while the table is hidden.
Add help-modal ownership to the shell's existing modal/listening checks. Test small windows, long
binding lists, both app surfaces, and all three navigation devices.

`ControllerTab::kRowCount` is a compile-time count and `Shell` sizes `rings_` once in its
constructor (`shell.cpp:191-206`), so a hidden table would keep dead focus entries. Replace that
with a runtime row count and a `Shell::RebuildRings()` (or equivalent) called on either switch's
change, Reset/import, and profile reload; move focus to the switch before removing the row it
occupied. `Escape` closes help before it closes the window, through the existing modal/listening
checks. Keyboard Support off affects only the game runtime: Controller Settings' own `[nav]`
keys and capture stay usable, and both gameplay tables stay editable.

## 5. Hide the native controller category (cancelled 2026-10-18)

**P5 is not built.** No build hides the native Controller/Controls category. P7 replaces the
category with the nested **Controls** menu and disables **Default Presets** while Controller
**Custom** is On (§14.2). Until P7 lands, the category stays visible even while the Controller
switch bypasses its preset; the row is misleading in that interim development state, which must
not be released. The rest of this section is the cancelled design, kept with its source findings
so the decision is not lost.

Add the effective **Controller** switch value to `MenuConfiguration`, supplied before menu
records are built. Filter the `controls` route from the merged root and `pause_controls` from the
paused inline list using that value alone. Apply it to both provider-active and base lists, and to
generated in-song counterparts. The **Keyboard + Mouse** switch never changes menu visibility:
the native preset still owns controller input in that mode, so its category stays visible and
functional. Keep the pause panel's existing focus-based Help & Options route; the historical
reasons are recorded in [settings/menu.md](../../settings/menu.md), part 1.

This is an automatic ownership rule, independent of Hide Items and Ultimate availability. Do not
remove the controller configuration assets, mutate installed archives, or change the saved preset.
Turning the Controller switch off regenerates the original category in its original order. Update
help observations/navigation assumptions that depend on fixed row indices, and test reopening the
list, Back, selection clamping, and returning to gameplay. If an alternate retail/provider route
can still expose controller presets, cover it in the same visibility policy.

`docs/settings/plan.md` §3.2 and its row-position statement ("Controls at index 1; nothing about
them changes") describe the always-visible case and must be updated with this rule. The route-driven
scripts that assume fixed indices (`New-UiHelpRoute 1|2|3`) keep their calibration and audio/video
targets, but a run with the Controller switch on must not assume the Controls row exists.

## 6. Work packages and dependencies

### 6.1 Closed external-utility milestone — P0-P4 landed, P5-P6 cancelled (2026-10-18)

P0-P4 landed; their evidence is in §10-§13 and §15. P5 and P6 are kept as records with their
successors named, but neither is a prerequisite for P7. There is no external-utility delivery
boundary: the executable is an interim tool that P8 retires.

| Package | Work and likely owners | Completion evidence |
| --- | --- | --- |
| P0. Prove the gameplay seam | Trace native presets and all six consumers from local guest code/assets. Record address, calling convention, owning object/thread, context, timing, and press/hold/release semantics. Exercise buttons, triggers, sticks, and Start through both source types. Check base and Ultimate, tutorial gameplay, and Pause separately. Prove the six-action vocabulary is complete and list every extra input path (tutorial skip, calibration confirm, song end) with an inert-or-bind decision. Prove that direct keyboard/mouse actions can be merged while the native controller preset remains active (the shipping Keyboard + Mouse default), and that a bypassed native preset cannot be reached by synthesized pad bits. Decide whether an analog stick direction is needed as a bindable `pad:` source. Owners: `src/input/`, prospective `src/hooks/gameplay_input.*`, `config/functions.toml` only for justified symbol names, `docs/reference/symbols.md` for newly named symbols. | A per-action evidence table including vocabulary completeness, before/after traces proving a candidate bypass suppresses every native gameplay producer, a keyboard/mouse-only trace proving the native controller path still works beside it, and a prototype direct action that preserves native judgement. Record unresolved paths explicitly; P3 cannot ship on an unproven bypass or an unproven coexistence path. |
| P1. Add shared configuration | Add the two gameplay action tables/parsers and per-table defaults, the two switches with their allowlist entries, profile round trips and rebased save/reset, wrong-type row rejection, diagnostics, and old-profile behavior. Likely new `src/profile/gameplay_remap.*`; extend `src/profile/profile.*` (one row vector per table), `src/settings/cvars.h`, `src/profile/profile_apply.*`, `controller-settings/src/profile_session.*`. Register the new source in `RBBLITZ_SOURCES` and `controller-settings/CMakeLists.txt`; keep `Profile` storage-only so the installer's `profile.cpp` copy needs no new file. Add `keyboard_support` as a schema row in the `Input` group beside the existing Mouse Support row (`argv = "flag"`), draw both gameplay switches in the custom block, rewrite the R13 note, and log the effective switches with the binding count per table. | SDK-free tests for absent/empty/invalid/unknown rows, wrong-kind sources per table, multi-source bindings, independence of the three tables, defaults, explicit false values, concurrent saves, and a no-profile boot configuration. Freeze actual default bindings after P0. A standalone boot's log names the effective switches and each table's binding count. |
| P2. Unify physical input and gates | Share physical snapshots/edges, focus and capture policy, player ownership, and synthetic connectivity; classify every event by source kind so each gameplay table sees only its own; isolate legacy MnK. Extend `src/input/remap.*`, `mouse_ui.*`, `native_menu.*`, and input-factory wiring in `src/rb_blitz_app.h`. Add an SDK patch only if needed; `patches/README.md` gains its row when one lands. | Keyboard-off and mouse-off tests across all producers, mixed device input, no-controller startup, SDL/XInput, final packet identity, source provenance, wrong-kind exclusion per table, no stale input after boundaries, the OS cursor stays hidden in gameplay, and a gameplay mouse press never reaches the native-menu queue. |
| P3. Dispatch direct gameplay actions | Implement the P0-proven guest adapter, the controller native bypass (only when the Controller switch is on), the keyboard/mouse action injection that composes with the native preset, action-specific edge/hold behavior, pause routing, and context lifecycle. Keep each switch's off path on the original behavior. Integrate with `CMakeLists.txt`; do not edit generated recompiler output. | All six actions work through both tables with arbitrary per-type bindings; the controller table never leaks through a conflicting native preset while enabled; the Keyboard + Mouse table coexists with the native controller preset; simultaneous sources and rapid notes behave correctly; saved preset remains unchanged. |
| P4. Build the settings surface | Add the Keyboard Support schema row and the ordered sections with two per-table switches; share rendering/capture with per-table source filters; add clickable help; strike gated sources; hide each table independently; rebuild focus layout. Owners: `controller-settings/config/settings.toml`, `controller_tab.*`, `shell.*`, `schema_view.*`, `row_ui.*`, and shared UI helpers as needed. Replace the one-time ring sizing with a runtime layout, add the help modal to the shell's focus model, and update `--dump-layout` plus the capture/acceptance scripts that assert old rows. | Screenshots and navigation traces for all four switch combinations and all device-support combinations; wrong-type capture is refused visibly; capture/reset/Save/Play persists exactly what runtime reads; hidden rows are never focusable; the utility stays navigable with a source disabled. |
| P5. Apply native category visibility — **cancelled 2026-10-18; successor P7/§14.2.** | Pass the effective Controller switch into menu generation; filter both `controls` and `pause_controls` on that value, keeping provider gating independent and leaving the category visible when only Keyboard + Mouse is on. Owners: `src/ui/settings_screen.*`, `src/hooks/settings_payload.cpp`, `docs/settings/plan.md` §3.2, relevant help observers/tests. | Generated menu-tree tests and live main-menu/pause screenshots across the Controller switch on/off for base and Ultimate, plus a Keyboard + Mouse-only arm proving the category is preserved; preset value and Back routes preserved; the row-position spec and its scripts agree with the conditional list. |
| P6. Integrated acceptance and docs — **cancelled 2026-10-18; successor P8/§14.5-§14.6.** | Build game and utility, run targeted suites and live song checks, verify launch/restart/profile behavior and installed payload, then update owning docs. | Acceptance matrix below passes with evidence under `out/gameplay-mapping/`. Update, as behavior lands: `docs/engine/input-flow.md` (raw-mouse paragraph, keyboard line, per-device gameplay-table rules, a new live-acceptance section), `docs/engine/toggles.md` (`mouse_ui_nav` row: no longer "hidden and inactive during gameplay"; add the gameplay switches and `keyboard_support` if they join the toggle registry), `docs/reference/known-issues.md` (R6 row), `docs/settings/contracts.md` §8 (allowlist), `docs/settings/plan.md` §3.2 and the row-position rule, `docs/settings/menu.md` and `docs/settings/status.md`, `docs/reference/symbols.md` (P0 names), `docs/README.md` (index), `controller-settings/README.md`, and `patches/README.md` if a patch lands. |

Order (historical): **P0 -> P1 -> P2 -> P3** landed, with **P4 after P1**. P5 and P6 are cancelled,
so the external-utility milestone ends at P4 and there is no P6 delivery boundary. The sequencing
guard in P2/P3 is historical: dispatch is enabled and the Controller switch still defaults off.
The shipping defaults (Controller off, Keyboard + Mouse on) are confirmed by P7's parity
acceptance; until P7 lands, the external app is an interim tool, not a release. The next package
is **P7**, then **P8** (§6.2).

P0 status (2026-10-18): **closed for the action seam, with named residuals** — §10.6 measures live
native presses for all six actions, the full four-producer bypass with before/after pairs, a
direct-dispatch judgement proof, the track repeat's owner and stop path, and the Pause/song-end/
Ultimate/no-pad/tutorial-menu/calibration-menu contexts. Guest keystrokes are closed statically (the
title imports no keystroke API). Four items stay open and belong to later packages: per-action edge/hold
semantics (O2, P3), the tutorial's and calibration's interactive segments (O4, P3), raw SDL source
provenance (O5, P2), and a direct pause (O10, P3). Do not claim those. **P1 can start.**
P1 status (2026-10-18): **landed, and P2 can start** — §11 records the two tables, the frozen
defaults, the stick-direction vocabulary, the profile storage and reset/merge rules, the three
switches and their allowlist, the settings surface's first half, and the boot log that names them.
P1 added no consumer: the switches gate nothing and dispatch nothing until P2 (source gates) and P3
(direct dispatch), so the sequencing guard above stays in force — a build must not act on either
gameplay switch before its acceptance passes.
P2 status (2026-10-18): **landed, and P3 can start** — §12 records the source gates, the physical
snapshot and its provenance, the title input system and the legacy-MnK policy, the synthetic
connectivity, the action edges and boundary rule, the cursor rule, and the live arms that close O5.
P2 dispatches nothing, and the sequencing guard now has a name in code (`kGameplayDispatchReady` in
`src/input/remap.cpp`): the stored values of both gameplay switches are read and logged, but the
routing they select is held off, so General Mapping and the native preset behave exactly as before.
P3 status (2026-10-18): **landed, and P4 can start** — §13 records the guest adapter, the boundary
suppression of all native producers, the pad overlay that carries Pause and hides the Controller
table's controls, the edge/reconcile model, the axis leak it found and fixed, and four live arms
(keyboard play, held track repeat and stop, direct pause, and the Controller table's bypass with no
physical pad). `kGameplayDispatchReady` is now `true`; the Controller switch still defaults off, and
the pad arm, the analog stick under a real thumb and the tutorial/calibration interactive segments
stay unmeasured (§13.4).
P4 status (2026-10-18): **landed; it is the last external-app package** — §15 records the three
binding tables, the shared renderer and span layout, the per-table capture and source-kind
refusal, the crossed device-gated bindings, the two `?` pages, the runtime ring rebuild, the
`--dump-layout` block rows, and the live arms for all four switch combinations, both
device-support arms, the hidden rows and Save. The Controller switch still defaults off, so the
shipping behaviour is unchanged.
P5/P6 status (2026-10-18): **cancelled by the change of course** — no build hides the native
category; P7's Controls menu replaces it and disables Default Presets while Controller Custom is
On, and P8 owns the integrated acceptance and documentation. P7 landed (§16), P8a landed (§18)
and P8b **landed on 2026-10-19 (§19)**: nothing in this plan remains to build.

### 6.2 Remaining delivery — in-game controls, recovery, and executable retirement (P7-P8b)

This was the last milestone, and all of it is delivered: P7 built the in-game Controls menu
(§16), P8a finished the recovery surface and the parity inventory (§18), and P8b removed the
executable (§19). P7 also absorbed P5's user-visible intent: Controls always stays visible, and
Default Presets is disabled while Controller Custom is On — no build hides the category.

| Package | Work and likely owners | Completion evidence |
| --- | --- | --- |
| P7. Move settings and mappings into the game — **landed 2026-10-18 (§16)** | Implement §14's nested Controls menu in both main-menu and paused Help & Options, including Input Types, General Mapping, both Gameplay Mapping branches, native Default Presets, per-row Assign/Reset, table resets, help, and the pause-frame listening dialog. Reuse shared profile/source/capture logic and extend the settings service/bridge for binding edits and safe runtime application. | Generated menu and service tests plus live base/Ultimate main-menu and pause routes; capture, reset, disabled states, safe apply, persistence, native-preset preservation. The external executable remains available until P8b. |
| P8a. Recovery and parity (§17) — **landed 2026-10-18 (§18)** | Finish the in-game recovery path for a saved profile with no usable route (the `RecoveryNeeded`/`RecoveryHold` seam started in `src/input/source_gates.h`), wire it into the filter and the caption, test it, and drive it live. Close P7's remaining live arm (the in-song Controls entry), verify the §17.1 parity inventory row by row against the build, and classify every host-only app row. No build, packaging, or installer change. Owners: `src/input/`, `src/ui/help_overlay.cpp`, `scripts/acceptance/acceptance_controls.ps1` (or a second tracked harness), the docs §18 names. | The recovery arm passes live (a profile with both host gates off and no pad reopens the keyboard on one held key, changes one stored switch, and says so); the in-song route reaches Input Types and a bind page and returns to the song; §17.1 has no row without a destination or a written classification; all suites green; `check_docs.py` clean. |
| P8b. Retire Controller Settings and finish acceptance (§17) — **landed 2026-10-19 (§19)** | After P8a parity, remove the external executable target and obsolete app-only UI, launch entry points, packaging requirements and shortcuts; move any still-shared code/schema/tests to their owning game modules first (`tests/controller_settings_profile_tests.cpp` and `controller_settings_remap_tests.cpp` keep their checks under game-owned names). Preserve existing profiles and configuration precedence. Update installer upgrade/repair behavior, scripts, and live documentation; run §14's migration and release matrix. | A clean build/install/upgrade/repair launches the game directly with all settings available in game, retains existing user configuration, and neither requires nor ships `rb_blitz_controller_settings.exe`. No supported setting workflow starts a second settings process. Evidence lives under `out/gameplay-mapping/in-game/` and `out/p8b-install/`; old utility acceptance is replaced by equivalent in-game checks. |

Order: **P4 -> P7 -> P8a -> P8b**. P5 and P6 are cancelled, not prerequisites. P7 **landed**
on 2026-10-18 (§16), P8a on 2026-10-18 (§18) and P8b on 2026-10-19 (§19). **All three are
delivered; the plan is finished.**

## 7. Validation and release criteria

This section is the external-utility milestone's validation matrix, recorded while P5-P6 were
planned; those packages are cancelled (§6.1), so it is not a release gate. Its P0-P4 arms remain
valid evidence and become P8's gameplay-regression baseline. The shipped release matrix is §14.6,
including the Controls replacement in §14.2.

### 7.1 Automated checks

Extend meaningful existing tests for `controller_settings_profile`, `controller_settings_session`,
`controller_settings_remap`, `controller_settings_nav`, `settings_service`, `settings_screen`,
`menu_payload`, and `native_mouse`. Add a focused pure gameplay evaluator/source-gating suite
for the new semantics. Register it in CMake. Include:

- Per-table sources: a source of the wrong kind is refused at parse and capture; a pad control
  and a key bound to the same action fire per the context table; one source on two actions in
  one table fires both and is reported; simultaneous note strikes, rapid alternating sources,
  opposite lanes, and repeated guest polls.
- Keyboard/mouse gates on defaults and explicit bindings; physical pad input survives a disabled
  keyboard mapped to the same button; legacy MnK cannot impersonate `pad:` and cannot reach the
  Controller table.
- A General Mapping remap cannot affect either direct table. A native preset cannot fire any of
  the six actions while the Controller switch is on; an unused physical stick cannot fire them
  in either switch state. Each switch's off state never calls its direct dispatcher.
- Default configuration: fresh profile, no pad, Keyboard + Mouse on and Controller off; keyboard
  actions work while the native controller path and category remain untouched.
- Focus loss, host capture, disconnection, and pause/resume clear pending events and require
  appropriate rearming. UI acceptance cannot leak into the first gameplay frame or vice versa.
- Profile defaults, explicit empty bindings, unknown/malformed rows, wrong-table rows, old
  profiles, no profile, concurrent edits, table-scoped resets, and ordinary direct launch without
  the utility.
- Utility isolation: with keyboard or mouse support off, Controller Settings' own keys and capture
  still work, and Save persists the rows. Both tables stay editable with either gameplay switch
  off.
- Layout/focus: hidden rows are never focusable; toggling either switch rebuilds the ring; the
  help modal owns Escape; the bottom bar stays reachable.
- Sharing policy: one source on two actions in one table fires both and is reported; the same
  physical key in General Mapping and a gameplay table follows the context table.
- Cursor/pointer: a gameplay mouse press does not enter the native-menu queue and the cursor stays
  hidden in gameplay.
- Schema/launch: `--dump-layout` names the new rows, both switches round-trip through the profile,
  and a standalone boot receives them through the allowlist.
- Main and pause category lists across controller-switch state x provider state, including a
  Keyboard + Mouse-only arm where the category must remain; valid Back and selection behavior.
  Profile/CLI override tests prove menu visibility and input use one switch value.

Run the configured build and targeted CTest suites using
[build-and-run.md](../../tech-guides/build-and-run.md). Confirm the chosen build tree actually registers
tests with `ctest --test-dir <build-dir> -N`; [input-flow.md](../../engine/input-flow.md) records a
Vulkan-enabled configure that disabled `BUILD_TESTING`. P7/P8 also require real gameplay; passing
pure evaluator or generated-menu tests alone cannot validate the guest hooks.

### 7.2 Live acceptance matrix

The utility rows below describe the external app as built in P4; they remain valid until P8
retires it. The menu-visibility row is superseded (see its note).

| Scenario | Required observation |
| --- | --- |
| Fresh profile, no physical pad | Keyboard + Mouse defaults are on and Controller defaults off, so keyboard can boot, navigate, play all six actions, pause, resume, and exit without opening Controller Settings; the native controller category remains visible. |
| Controller mapping off with a pad | The saved native preset plays, exactly as before this change; the Controller table is inert and its bindings are retained. |
| Controller mapping on | Custom controller bindings deliberately conflict with each saved native preset in turn; only the custom actions occur, including with sticks/triggers/Start; the native category is hidden; turning the switch off restores the same saved preset and category. |
| Keyboard + Mouse only on | Keyboard/mouse direct actions work while the pad still plays through the native preset; the native category stays visible and editable; saved preset remains unchanged. |
| Keyboard + Mouse only off | Keyboard/mouse return to General Mapping and the native preset path; the Keyboard + Mouse table is inert and retained. |
| Both gameplay switches off | Native controller play and General Mapping behave as before; no direct action is possible. |
| Wrong-type binding | A hand-written `pad:` row in the Keyboard + Mouse table (and a `key:` row in the Controller table) is reported, preserved verbatim, and not applied; capture in either table ignores the wrong device and stays armed. |
| Mouse off, keyboard on, no pad | Keyboard remains connected and usable; all mouse buttons, motion, and wheel have no game effect, including mouse rows in the Keyboard + Mouse table. |
| Keyboard off, mouse/pad on | Keys cannot navigate, strike, move lanes, trigger powerup, or pause; equivalent physical pad inputs and mouse gameplay actions still work. |
| Both keyboard and mouse off | Controller gameplay and UI remain usable; every keyboard/mouse binding is retained and crossed in the Keyboard + Mouse table. |
| Mixed inputs | Pad, keyboard, and mouse can perform different actions together, and alternative sources for one action obey the measured edge/hold rule without duplicates or stuck releases. |
| Pause boundary | A custom Pause binding from either table pauses once. General Mapping controls the menu. Holding/clicking across Pause/Resume does not fire a note, powerup, menu confirm, or second pause. |
| Menu visibility | Native Controller/Controls is absent in main-menu and paused Help & Options when the Controller switch is on, present in both when it is off, on base and Ultimate; a Keyboard + Mouse-only arm keeps it present. Other categories and Back still work. **Superseded 2026-10-18:** P5 is cancelled and no build hides the category; P7 keeps Controls visible and disables Default Presets while Controller Custom is On (§14.2). |
| Utility editing | Three tabs/sections, both help buttons, two switches, mixed crossed/normal bindings, independent table hide/show, per-table capture with wrong-type refusal, reset isolation, wrapped text, keyboard/controller focus, and Save/Play all behave as specified. |
| Utility with a source disabled | Controller Settings navigates and captures with Keyboard Support off (a separate process); Save persists; the game ignores those keys. |
| Mouse in gameplay | With support and the Keyboard + Mouse switch on, the cursor stays hidden, a bound mouse button performs its action without moving a menu selection, and native hover returns on pause. |
| Layout and help | Hiding/showing either table while focused, opening/closing both help modals, and `--dump-layout` row counts all behave; no hidden row receives focus; each switch stays reachable. |
| Runtime boundaries | Alt-tab, modal capture, controller unplug/replug, loading, song end, and repeated songs leave no held inputs or stale queued actions. |
| Save and launch | Explicit false values and custom rows in both tables survive restart; direct launch and utility launch agree; existing General Mapping and native save data remain intact. |
| Timing | Compare the native preset and each direct table using the same song/calibration and reproducible input sequence; log sampling/dispatch timing and note outcomes. No added frame wait, lost short taps, extra repeats, or altered calibration. |

Use [drive_ui.ps1](../../../scripts/diagnostics/drive_ui.ps1),
[capture_controller_settings.ps1](../../../scripts/capture_controller_settings.ps1), and
[acceptance_controller_settings.ps1](../../../scripts/acceptance_controller_settings.ps1) where
they fit. Extend tooling for the new mapping/focus rows and action traces rather than relying
on old menu indices. Keep source events, guest consumption traces, screenshots, configuration,
game variant, preset, and build revision beside each live result; use an isolated test profile/save.

## 8. Open investigation items

| Id | Unproven item | Required resolution |
| --- | --- | --- |
| O1 | Exact action consumers and full native-preset bypass | P0 supplies concrete ABI and live evidence for every action and alternate analog/pause path. No implementation address is assumed here. |
| O2 | Meaning and event semantics of First/Second Note | Confirm their relationship to the two note positions, press/hold/release needs, simultaneous strikes, and alternating source behavior before freezing the action evaluator. |
| O3 | Initial action bindings | P0/P1 publishes complete defaults for both tables: a pad scheme for the Controller table and a keyboard scheme for the Keyboard + Mouse table (mouse bindings opt-in). The sample TOML is not a default recommendation or evidence of a native preset. |
| O4 | Context coverage | Classify tutorials, countdown/loading prompts, nested pause screens, calibration, song end, and Ultimate behavior from guest state; confirm no UI-only route can trigger gameplay. |
| O5 | Source provenance and backend compatibility | P2 proves how physical pad state stays separate from SDK MnK and fixed menu pulses on SDL/XInput, with keyboard-only connectivity. |
| O6 | Guest keystrokes and alternate controls | Trace whether any gameplay/UI consumer uses `GetKeystroke`, direct keyboard input, or a separate pause shortcut; gate or reroute every observed consumer. |
| O7 | Vocabulary completeness | P0 confirms the six actions cover every native gameplay input and records any extra path with an inert-or-bind decision. |
| O8 | Analog direction sources | P0 decides whether a stick direction must be bindable; if yes, the vocabulary, threshold, capture, and serialization are designed before P1 freezes defaults. |
| O9 | Native-preset coexistence | The default configuration keeps the native controller preset active beside direct keyboard/mouse actions. Prove with a live song that a held native pad action and a simultaneous direct key action neither double-fire nor starve each other, and that General Mapping's synthesized pad bits cannot be read as physical pad input. |
| O10 | Direct-table interaction at Pause | Confirm that a pause from either table enters the same pause context, that General Mapping alone owns the paused UI, and that releasing a held pause binding after resume cannot immediately pause again or leak a note. |

The per-input-type split, each table accepting only its own source kinds, and the six-action
vocabulary are requested behavior. The external-utility visibility rule (hide the native
category) and the utility's table-hiding behavior were requested for that surface, then
superseded on 2026-10-18: P5/P6 are cancelled, and the shipped surface is §14's Controls menu,
where Controls stays visible and Default Presets is disabled while Controller Custom is On. The
launch-scoped apply policy (D7) is replaced by P7's safe-apply policy; the exact binding defaults,
the duplicate-source policy (allow and note), and the UI-only General Mapping rule while a direct
table is on remain. The development sequencing guard is historical (dispatch is enabled and the
Controller switch still defaults off). All other decisions above implement the requested
separation, source toggles, native-preset preservation, and the in-game visibility rules.

## 9. Planning-pass verification

Source inspection only; no game build, song run, or timing measurement was performed for this
document. The pass-2 run on 2026-10-17 reported 0 errors and 29 known warnings (the allowlisted
historical links) after the plan was normalized to CRLF and added to the index; the pass-3 edit
changed no evidence claim, so re-run the same checks after editing:

```powershell
python .github/skills/documentation/scripts/check_docs.py
git diff --check
```

P0 implementation started on 2026-10-17, so this file lives in `in-progress/`. Maintain P0-P4
evidence and P5-P8 records here without treating planned checks as passed. P5/P6 are cancelled;
P7/P8 are planned.

## 10. P0 evidence — the gameplay seam (2026-10-18)

P0 is **closed for the action seam and open in four named places** (§10.5): the boundary, both source
types, the lookup bypass, native/direct coexistence, the full producer bypass, a judgement proof and
the alternate contexts are proven live; what remains is listed beside each item and belongs to P2/P3. The
instrument is `src/diag/gameplay_probe.cpp` (cvars `probe_gameplay`, `probe_gameplay_bypass`,
`probe_gameplay_inject`, `probe_gameplay_inject_track`; each has the `REX_<UPPERCASE>` environment
override). The live arms are driven by `out/_swap/p0/run.ps1` on the release build with
`--mnk_mode=1`, which maps Space to pad A, L to X, P to Y, and Return to Start.

### 10.1 Native model (static, 2026-10-17)

`assets/game/360/config/gen/macros.dtb` defines the gameplay vocabulary: `kBMAction_None 0`,
`Lane0 1`, `Lane1 2`, `Lane2 3`, `TrackUp 4`, `TrackDown 5`, `UsePowerUp 6`, `Swing 7`,
`AwardJackpot 8`. `assets/game/360/config/gen/beatmatch_controller.dtb` holds four joypad presets
and three keyboard presets (decoded 2026-10-17 in `out/_swap/p0/defs/beatmatch_controller.txt`);
every preset row uses only `Lane0`, `Lane1`, `TrackUp`, `TrackDown`, and `UsePowerUp`. No shipped
preset row references `Lane2`, `Swing`, or `AwardJackpot`. The joypad block also carries
`delay_until_repeat_ms` and `repeat_rate_ms` (both `#1`), which is consistent with the held-action
repeat observed in §10.3.
The physical button ids come from the `kPad` enum in
`assets/game/360/dotdot/dotdot/system/run/config/gen/macros.dtb`: LT0, RT1, LB2, RB3, Y4, B5, A6,
X7, Back8, LS9, RS10, Start11, DUp12, DRight13, DDown14, DLeft15, LStickUp16, LStickRight17,
LStickDown18, LStickLeft19, RStickUp20, RStickRight21, RStickDown22, RStickLeft23.

Preset 0 (the live configuration, `cfg=0xd`) resolves to: LT/LB → TrackDown, RT/RB → TrackUp,
X → UsePowerUp, any LStick or D-pad direction → Lane0, A or any RStick direction → Lane1. Start
(button 11) resolves to no `kBMAction`; Pause is a separate game-screen path (§10.3).

### 10.2 Seam (all guest functions take `(PPCContext&, uint8_t* base)`)

| Symbol | Role and register use | Evidence |
| --- | --- | --- |
| `sub_82435EB0` | Controller factory (`NewController`): reads `beatmatcher.controllers.beatmatch_controller_mapping`, builds `sub_82443A70` (112-byte joypad) or `sub_82442EC8` (120-byte keyboard) | `out/_swap/p0/native/native.log` — `NewController -> 0x… (cfg=0xd)`; lookups for buttons 15 and 13 are logged in the same tick |
| `sub_82443A70` | JoypadController constructor; vtable `0x820874C4`; overrides +20 `sub_82443710`, +88 `sub_82443440`, +92 `sub_82443A30`, +96 `sub_82443400`, +104 `sub_82443A04` | static |
| `sub_82443A30` | JoypadController vtable +92, per-frame update; called during a song at roughly 30 ms cadence | probe timer seam, §10.3 |
| `sub_82443478` | ButtonDown: button at `[msg+4]` → `sub_824432A0` → `sub_824364B0(controller, action, 0)` | `native.log` down/dispatch pairs |
| `sub_82443528` | ButtonUp: button → `sub_824432A0` → `sub_824367E0(controller, action)` | `native.log` up/release pairs |
| `sub_824432A0` | Button→action lookup over `[this+84]` index and `[this+88]` mapping vector; 0 for unmapped | bypass point, §10.3 |
| `sub_824364B0` | **Gameplay action boundary** (`r3`=controller, `r4`=action, `r5`=arg): returns unless `[this+52]`; lanes 1/2/3 send lane `action-1`; 4 sends +1 track, 5 sends −1, 6 power-up, 7 swing, 8 jackpot. For 4/5 also calls `sub_8243F298(target, ±1)` and `sub_82396D40(target, arg)` | live dispatch/release, §10.3 |
| `sub_824367E0` | Release (`r3`=controller, `r4`=action): handles lanes 1/2/3, swing 7, power-up 6; **no case for 4/5/8** | static; direct release of tracks has no effect |
| `sub_82436A28` | Message-event producer: resolves a symbol and calls `sub_824364B0(controller, action, 0)` | static — a second producer into the same boundary |
| `sub_82442B30` | Keyboard controller ButtonDown analogue; resolves a symbol and reaches the boundary through `sub_82442718` | static |
| `sub_82436BF8` | Held-action auto-repeat: `[+68]` action (0 = idle), `[+56]/[+60]` interval, `[+64]` rate, `[+72]` accumulator, `[+76]` active; calls `sub_824364B0(this, action, 1)` when the accumulator passes | static; matches the 108 ms live repeat, §10.3 |
| `sub_8238A0F0` | `Game::update_controls` (Game vtable `0x82063310` +0x68), called once at song start, not a frame seam | `native.log` — logged once |

### 10.3 Live arms (2026-10-18, base song, release build)

| Plan action | kBMAction | Producer seen | Consumer call | Release | Verdict |
| --- | --- | --- | --- | --- | --- |
| First Note | Lane0 = 1 | preset maps LStick/D-pad directions; no live native press yet | direct `sub_824364B0(…,1,0)` | `sub_824367E0(…,1)` | direct path proven; native edge is static-only |
| Second Note | Lane1 = 2 | live A (button 6) | native `dispatch action=2 arg=0`, then direct `action=2` | native and direct `release action=2` | proven both ways |
| Move Lane Right | TrackUp = 4 | preset maps RT/RB | direct `action=4`, arg 0 then 1 | no release case | consumer reached; held/repeat semantics unresolved |
| Move Lane Left | TrackDown = 5 | preset maps LT/LB | direct `action=5`, arg 0 then 1 | no release case | consumer reached, then a native repeat ran for the rest of the arm |
| Powerup | UsePowerUp = 6 | preset maps X; no live native X yet | direct `action=6 arg=0` | direct `release action=6` | direct path proven |
| Pause | none (`kAction_Start`) | live Start (button 11) | none — `lookup … button=11 -> 0` | n/a | Start paused the game (`pause-shots/05-pause.png`); Pause is a game-screen DTA path, not a `kBMAction` |

Evidence files: `out/_swap/p0/native/native.log` (native A → Lane1), `inject/inject.log` (native press
and direct 1/2/6 in one session), `bypass/bypass.log` (lookup suppressed, direct 1/2/6 still land),
`track/track.log` (native repeat), `pause/pause.log` (button 11 → 0), with shots under
`inject-shots/` and `pause-shots/`.

The direct calls are emitted by the probe's timer on `sub_82443A30`: Lane0 at tick 60 (release 70),
TrackUp at 120 (`arg=1` at 125, gated by `probe_gameplay_inject_track`), Lane1 at 180 (release 190),
TrackDown at 240 (`arg=1` at 245, same gate), UsePowerUp at 300 (release 310). Consecutive injected
actions measured ~26 ms of probe time per tick in both arms, so the sequence spans about 8 s; the
tick numbers are a probe clock, not a game contract.

**Bypass.** With `probe_gameplay_bypass=true`, both the down and up lookups for button 6 log
`bypass lookup` and return 0; no native dispatch or release follows, while the direct 1/2/6 actions
still dispatch. The bypass is therefore sufficient for the lookup consumer, but it is **not** a full
producer bypass: `sub_82436A28`, `sub_82442B30`, and the repeat `sub_82436BF8` reach
`sub_824364B0` without going through `sub_824432A0`. P3 must suppress all four producers (or replace
the controller object) and prove it.

**Coexistence.** `inject/inject.log` contains the native `down button=6 → dispatch action=2 arg=0` and
its `release`, plus direct `action=1` and `action=6` dispatches/releases in the same song. Each press
produced exactly one dispatch; no double-fire and no starvation. This is the shipping Keyboard +
Mouse shape (native preset authoritative for the pad, direct actions beside it) at probe fidelity.

**Track repeat (important).** `track/track.log` shows the direct action-5 dispatch at 00:36:59.5,
then 208 native-originated `dispatch … action=5 arg=1` calls from 00:37:04.5 to 00:37:26.8
(~108 ms apart, ~9.3/s), continuing until the process ended. Action 4 did not start a repeat. The
cadence matches `sub_82436BF8`; `sub_824367E0(5)` is not a stop path. Direct mapping must model
Move Lane Left/Right as a held/repeating source and own the stop, or the native repeat outlives the
binding. Whether the repeat is the controller's own held-state object or the game's track-scroll
state is **not resolved**; the live trace only proves the handler is re-entered natively.

*Superseded by §10.6 (still measured, better understood): the repeat **is** the controller's own
held-action slot, and the release **is** the stop path — `sub_824364B0` stores the action at `[+68]`
on `arg == 0`, `sub_82436BF8` re-dispatches from `[+64]`, and `sub_824367E0` clears `[+68]`. The
`track` arm's slot trace reads `0 → 4 → … → 0` around the press/release pair. This arm's 208
repeats ran because its TrackDown dispatch was never released.*

### 10.4 Verdicts for the open items

Updated 2026-10-18 by the second evidence pass (§10.6). An item is *closed* only where a live arm
shows the thing it asked for; the reason for each still-open item is written beside it.

- **O1 (consumers/bypass). CLOSED.** The consumer set is named (§10.2) and the boundary is proven.
  The full producer bypass is proven by the `challenge-block` arm: one run suppresses all four
  producers — `from=button_down`/`button_up`, `from=message` (reached by the guest-stack fixture
  through `sub_82436A28`), `from=keyboard_down`/`keyboard_up` (through `sub_82442B30`) — and the
  `block` arm adds `from=repeat` (`sub_82436BF8`, `lr=0x82443a48`). The same arm shows the
  *unblocked* control run reaching the boundary from every one of those producers
  (`challenge`), so each suppression has its before/after pair.
- **O3 (initial bindings). CLOSED for the vocabulary, open for the final spelling.** Native preset 0
  gives the Controller defaults: First Note = `pad:lstick_up/down/left/right` +
  `pad:dpad_up/down/left/right`; Second Note = `pad:a` + `pad:rstick_up/down/left/right`; Move Lane
  Right = `pad:rt`, `pad:rb`; Move Lane Left = `pad:lt`, `pad:lb`; Powerup = `pad:x`; Pause =
  `pad:start`. §10.6 confirms every one of those six on a *live* native press. For the keyboard
  table, the shipped keyboard preset 0 (`out/_swap/p0/defs/beatmatch_controller.txt`) is the
  evidence-based proposal: First Note = 1/7/a/f/l; Second Note = 2/8/s/j/;; Move Lane Right =
  Right/k/x/.; Move Lane Left = Left/d/z/,; Powerup = Space; Pause stays the host's Start binding.
  P1 freezes the final spelling and defaults.
- **O7 (vocabulary). CLOSED.** The five preset-produced actions plus Pause cover every gameplay input
  the native preset produces. `Lane2`, `Swing`, and `AwardJackpot` are defined but not reachable from
  any shipped preset: **inert** (no row, no default). Tutorial skip, calibration confirm, and song-end
  inputs stay **inert for the gameplay tables** and owned by the game/General Mapping: the tutorial
  and calibration *menus* were reached and produced no dispatch at all (§10.6), and the end-of-song
  screen is a UI screen reached after the song controller is gone.
- **O8 (analog direction). CLOSED.** Stick directions are native bindable `kPad` values 16–23, preset
  0 binds them, and the `dpad` and `ultimate3` arms show them arriving as live native presses
  (button 16 → `lane0`, button 12/13–15 → `lane0`). The vocabulary needs `pad:lstick_left/right/up/down`
  and `pad:rstick_*`; the Controller default reproduces preset 0 by binding all four directions, even
  though the native preset treats any direction as the same action.
- **O9 (coexistence). CLOSED at probe fidelity.** Proven in §10.3 and repeated in `ultimate3`. The
  synthesized-pad provenance question (a `pad:` source must not fire because the SDK's keyboard
  emulation set the same bit) is **not** answered by a pad-only run: it stays P2 work, and the
  `sources` arm that would have measured raw SDL sampling never ran (§10.6).
- **O6 (guest keystrokes). CLOSED.** The import table has no keystroke API at all (§10.5), so no guest
  consumer exists to gate; the keyboard producer is unreachable without fabricated messages.
- **O10 (pause). OPEN.** Start is not a `kBMAction`; the live pause came through the game-screen path,
  and in the `pause` arm the `Start` press resolves to `action=0 (none)` on both the down and the up.
  Pause routing is therefore a context rule, not a dispatch action: P3 must route a direct Pause
  binding into the same pause screen and prove that a held binding cannot pause again on resume.
  Nothing in this pass measures a *direct* pause.

### 10.5 What P0 still owes

Closed by §10.6 (2026-10-18): every item this list carried on the first pass.

1. **Live native presses** — proven for all six: Lane0 (button 16 = LStickUp, and 12–15 = the D-pad
   directions, `dpad`), Second Note (button 6 = A), TrackUp (button 3 = RB, button 1 = RT),
   TrackDown (button 2 = LB, button 0 = LT), Powerup (button 7 = X). `native-hold`, `dpad` and
   `ultimate3`.
2. **Judgement proof** — `spam` dispatches alternating Lane0/Lane1 directly for ~50 s and the HUD
   score rises 0 → 470 → 1,760 → 2,720 (`spam-shots/score-sheet.png`), so a direct dispatch is judged
   by the game's own note pipeline, not merely accepted by the handler.
3. **Track stop and repeat owner** — the repeat is the *controller's own held-action state*:
   `sub_824364B0` stores the action at `[+68]` when a track press arrives with `arg == 0`, the action
   is re-dispatched by `sub_82436BF8` after `[+60]` and then every `[+64]`, and
   `sub_824367E0` clears `[+68]` on release. The `track` arm logs the slot `0 → 4 → … → 0` around a
   press/release pair, and the `ultimate`/`ultimate3` arms show the native repeat stopping when the
   button is released. A direct track action must therefore be **released**, not abandoned.
4. **Full bypass of all four producers** — `challenge-block` + `block` (§10.4 O1).
5. **The alternate contexts** — measured except the tutorial's and calibration's *interactive*
   segments: `Pause` (`pause`, `pause-block`), song end (`song-end`, the results screen),
   `Ultimate` (`ultimate3`), no pad (`no-pad`, 25 dispatches with `--input_backend=none`), and the
   two context menus (`tutorial3` → *How to Play*, `calibration` → *Calibrate System*, both with
   zero dispatches).

What this pass does **not** close, and P3 must carry:

- **O2, action edge/hold semantics per action.** The probe dispatches with an explicit release and
  the judgement proof shows score, but no arm measures press-edge vs held-state per action, nor the
  double-fire question for a pad binding and a key binding on one action.
- **O4, the tutorial's and calibration's interactive segments.** Their menus are measured; entering
  *Basic Tutorial* and playing it, and running the *Calibration Wizard*, were not.
- **O5, source provenance.** The `sources` arm ran on 2026-10-18 (`out/gameplay-mapping/p0/sources/`, argv
  carries `--probe_gameplay_sources=true`) and produced **no** `source=` and no direct-action lines, so
  raw SDL sampling is still unmeasured: "a `pad:` source cannot fire because the SDK's keyboard emulation
  set the same bit" stays unproven, and the first question for P2 is why the sampler saw no edges (keyboard
  focus, or the SDL keyboard state read from a non-video thread). `no-pad` proves a keyboard-only boot is
  *connected* and can play, which is the connectivity half only.
- **O6, guest keystrokes. CLOSED (static).** The title's import table
  (`generated/default/rb_blitz_init.cpp`) carries **zero** `XamInputGetKeystroke` (or any keystroke)
  imports; the only keyboard-named import is `XamShowKeyboardUI`, the on-screen text-entry dialog, which
  is not a gameplay path. There is no guest keystroke consumer to gate, and the keyboard controller's
  ButtonDown (`sub_82442B30`) stays reachable only if key messages were delivered - nothing in this port
  delivers them, which is why the `challenge` fixture had to fabricate one.
- **O10, a direct pause.** See §10.4.
- **The analog stick under a real thumb.** The native presses came from the host's keyboard
  emulation mapping a key to a pad bit (that is how `drive_ui` works), so analog *magnitude* and the
  deadzone of a physical stick were not exercised.

P0's action-seam question is answered: the six actions have one validated boundary, every native
producer into it is named and can be suppressed, a direct dispatch is judged by the game, and the
track repeat is owned by the controller's own slot. P3's "all six actions work" acceptance is now
reachable, but it must still show the score response *through a real binding* and close O2/O5/O6/O10
before it can claim live acceptance.

### 10.6 Second evidence pass (2026-10-18) — the arms that closed §10.5, and a picture freeze

All releases at build time 10:15–10:36 on 2026-10-18, base song unless the arm says otherwise. The
harness is `scripts/diagnostics/probe_gameplay.ps1` (the deliverable) with the scratch arm driver
`out/_swap/p0/run.ps1` for the later switches; evidence under `out/_swap/p0/<label>/` (combined log)
and `<label>-shots/`.

| Arm | What it measured | Evidence |
| --- | --- | --- |
| `native-hold` | Native presses for A (button 6 → `lane1`), LStickUp (16 → `lane0`), X (7 → `use_powerup`), RB (3 → `track_up`), LB (2 → `track_down`), LT (0 → `track_down`), RT (1 → `track_up`), each with its release; RT held 7 s exercises the controller's own repeat | `native-hold/native-hold.log` |
| `dpad` | The four D-pad ids (12–15) each resolve to `lane0` under preset 0, with the arrows rebound to plain keys first | `dpad/dpad.log`, `dpad-shots/09-dpad.png` |
| `bypass` / `block` / `pause-block` | The lookup bypass suppresses the preset (`bypass lookup … return 0`) while direct actions still land; the dispatch block suppresses every producer including `from=repeat`; the block holds across a pause | `bypass/`, `block/`, `pause-block/` |
| `challenge` / `challenge-block` | The message producer (`sub_82436A28`) and keyboard producer (`sub_82442B30`) reached the boundary in the control run and were blocked in the second, using guest-stack fixtures built by the probe rather than a fabricated `lr` | `challenge/`, `challenge-block/` |
| `track` | `track slot before track_up action=0` → `after track_up press action=4` → native repeats → `after track_down release action=0 (none) repeating=0`: the release clears `[+68]` and the repeat stops. The §10.3 statement that `sub_824367E0` has no case for 4/5/8 was wrong about the *slot*; the release is the stop path | `track/track.log` |
| `spam` | 50 s of alternating direct Lane0/Lane1 dispatches raise the HUD score 0 → 470 → 1,760 → 2,720: a direct dispatch is judged by the game's own pipeline | `spam-shots/score-sheet.png` |
| `no-pad` | `--input_backend=none` boots, is connected, plays, and dispatches 25 actions (keyboard-only connectivity, no physical pad) | `no-pad/no-pad.log` |
| `song-end` | The results screen is reached (`THESE DAYS`, `Finale 400`, `A CONTINUE`) after the song controller is torn down | `song-end-shots/08-song-end.png` |
| `pause` | Start pauses the game through the game-screen path and resolves to `action=0 (none)`; `05-pause.png` / `11-resume.png` | `pause/pause.log` |
| `ultimate3` | The Ultimate payload plays a song: all six native presses, plus the payload's own SELECT POWER-UPS screen on the way in | `ultimate3/ultimate3.log`, `ultimate3-shots/01b-powerups.png` |
| `tutorial3`, `calibration` | *How to Play* and *Calibrate System* reached; the same physical controls that map to gameplay actions produce **zero** dispatch lines in either menu | `out/gameplay-mapping/p0/tutorial3-shots/03-tutorial.png`, `.../calibration-shots/03-calibration.png` |

**The freeze, its cause, and its fix.** `ultimate2` (the same route as `ultimate`, same flags) showed
every one of its eight screenshots byte-identical, the first being the title's "Discovering
Downloadable Content" screen, while the guest kept running behind it. The boot log ends with
`ExecutePacketType0 overflow (read count 00007C44, packet count 00007EF8)` and
`**** PRIMARY RINGBUFFER: Failed to execute packet.`; two earlier ad-hoc Ultimate boots
(`ultimate-nocache`, `ultimate-manual`) stalled the same way with no log kept. The cause is in the
SDK's command processor, not in the probe or the payload: the ring's write pointer is a separate
store from the packet data, so a packet header can be readable before its payload lands. That packet
is *incomplete*, but `ExecutePrimaryBuffer` treated any failed packet as the end of the frame and
returned the write index, discarding every remaining packet — including the frame's `XE_SWAP`. With
the swap gone nothing was presented again, which is the frozen picture.

Patch `0018-command-processor-incomplete-packet-recovery.patch` makes that packet a retry instead:
the read pointer does not advance, `WorkerThreadMain` reloads the write pointer and calls back in,
and the same packet executes once the payload is visible. A packet still incomplete after 64 retries,
or a handler that failed after consuming payload, resynchronises past its header so the rest of the
frame (in particular its swap) still runs, bounded at 8 resyncs per boot. `ExecutePacketType1` gained
the length check its siblings already had — it read two payload words unconditionally.

Measured recovery, same boot shape that froze before (`hunt104006-1`, 2026-10-18):
`ExecutePacketType0 overflow (read count 00002DDC, packet count 00007A30)` followed by
`**** PRIMARY RINGBUFFER: packet at 00000054 is incomplete (11740 byte(s) published); retrying (1 of 64)`,
**no** `Failed to execute packet`, and the picture keeps updating (`after.png` ≠ `after-move.png`;
`after-move.png` is the song list with the Ultimate SELECT POWER-UPS screen behind it). Ten Ultimate
boots on the fixed build (that one plus `hunt*`/`observe*`/`ultimate3`) presented normally.
`docs/reference/known-issues.md` carries the row.

**Harness changes this pass needed** (`scripts/diagnostics/probe_gameplay.ps1`): the window is no longer started
`-WindowStyle Hidden` (a hidden window cannot be captured or driven); the guest's own title is waited
for by OCR before any key is sent, because input during the boot or the content discovery is what the
packet desync was first seen with; and every menu tap carries its own `wait:1`, since the guest drops
a run of taps with no wait between them.

**Still open** (unchanged by this pass): the tutorial's and calibration's interactive segments (O4), raw
SDL source provenance (O5 - the `sources` arm ran and logged no edges; P2 owns the next question),
per-action edge/hold semantics (O2), a direct pause (O10), and the analog stick under a real thumb.
Guest keystrokes (O6) closed statically: the title imports no keystroke API. See §10.5.

## 11. P1 evidence — shared configuration (2026-10-18)

**P1 landed; P2 can start.** The two gameplay tables, their frozen defaults, the profile storage,
the three switches and the first half of the settings surface exist and are tested. P1 has no
runtime consumer: no input is sampled for a gameplay table and no action is dispatched, so the
sequencing guard in §6 stays in force — a build must not act on either gameplay switch before P2/P3
pass acceptance.

### 11.1 What landed

| P1 item | Where it landed | Evidence |
| --- | --- | --- |
| Action vocabulary and the two tables | New [src/profile/gameplay_remap.h](../../../src/profile/gameplay_remap.h) / [.cpp](../../../src/profile/gameplay_remap.cpp): six actions (`first_note`, `second_note`, `move_lane_right`, `move_lane_left`, `powerup`, `pause`), `Table::FromRows`/`ToRows`/`Bindings`/`Effective`/`Set`/`Reset`/`ResetAll`, and `Rejected()` as the diagnostic list | `tests/gameplay_remap_tests.cpp`, `TestVocabulary` and `TestSourceKinds` |
| Per-table source kinds (R11) | `AcceptsSourceKind`: `[gameplay_remap_controller]` takes `pad:` only, `[gameplay_remap_keyboard_mouse]` takes `key:`/`mouse:` only. A wrong-kind row is kept verbatim, reported with the reason, and not applied — never half-applied | same suite, `TestSourceKinds` |
| Frozen defaults (O3) | `DefaultSources`. Controller reproduces the measured native preset 0: all four LStick and D-pad directions → `first_note`; `pad:a` plus all four RStick directions → `second_note`; `pad:right_trigger`/`right_shoulder` → `move_lane_right`; `pad:left_trigger`/`left_shoulder` → `move_lane_left`; `pad:x` → `powerup`; `pad:start` → `pause`. Keyboard + Mouse reproduces the shipped keyboard preset 0: `1/7/A/F/L`, `2/8/S/J/Semicolon`, `Right/K/X/Period`, `Left/D/Z/Comma`, `Space`, `Return`, with **no mouse binding** (plan D6: opt-in) | same suite, the two default cases |
| Pad vocabulary for directions (O8) | [src/profile/remap.h](../../../src/profile/remap.h)/[.cpp](../../../src/profile/remap.cpp): `PadDirection` (`lstick_up/down/left/right`, `rstick_*`), one pinned `kStickThreshold = 0x4000`, `PadState` gains the four stick axes, `Apply` answers a direction from them, and the axes are copied through untouched. `ParseSourceList`/`FormatSourceList` are public so both tables read one grammar | `tests/controller_settings_remap_tests.cpp`, the direction case |
| Profile storage | `Profile::gameplay_remap_controller` / `gameplay_remap_keyboard_mouse`; reader, surgical patching writer, fresh-document renderer, drop-on-empty, `ResetPlan` + `ResetToDefaults`, and the rebased-save merge in [profile_session.cpp](../../../controller-settings/src/profile_session.cpp) | `gameplay_remap` suite `TestProfileStorage`; `controller_settings_session` `TestGameplayTablesMerge` |
| No schema-version bump | The tables are additive; a `schema_version = 1` document carrying both loads, and the profile module leaves a table it does not model untouched | `gameplay_remap` suite, the version case |
| Switches and allowlist | `keyboard_support` (on), `gameplay_mapping_controller` (off) and `gameplay_mapping_keyboard_mouse` (on) defined in [src/input/remap.cpp](../../../src/input/remap.cpp); all three added to `kControllerCvarAllowlist` in [src/settings/cvars.h](../../../src/settings/cvars.h); `ReadGameplaySwitches()` is the one reading of them | `gameplay_remap` suite `TestSwitchesAreAppliedByABoot`; `TestExplicitValues` |
| Settings surface, first half | Schema row **Keyboard support** in the `Input` group ([settings.toml](../../../controller-settings/config/settings.toml)); the R13 note rewritten; the **Controller** and **Keyboard + Mouse** switches drawn by the Controller tab's custom block under the mapping table, with their own ring rows (`ControllerTab::FocusRows`, which the shell now sizes the ring from), bottom-bar help, and a status line that says the change applies the next time the game starts | generated `controller-settings/out/generated/settings_table.h`; `controller_settings_nav` suite |
| Boot log (D2) | `gameplay mapping: keyboard_support=… (source) mouse_ui_nav=… (source) gameplay_mapping_controller=… (source) gameplay_mapping_keyboard_mouse=… (source)` and `gameplay mapping: [<section>] N user row(s), M action(s) firing of 6; …`, plus a warning per refused row and one for an all-empty table | `[tree]` — see the unproven item below |

### 11.2 What this pass does not claim

- **No consumer.** The switches gate nothing and dispatch nothing: source gating is P2 and the
  direct dispatch is P3. A boot today behaves exactly as it did before P1.
- **No gameplay is exercised.** §11.4 records a short 2026-10-18 boot that printed the two lines;
  it reaches the menu only, so no song, note, lane, power-up or pause path was driven.
- **No table UI.** The six-action tables, per-table capture, the strike-through of a gated source,
  the help modal and the per-table visibility are P4; the native-category hiding was P5 (cancelled
  2026-10-18; P7 replaces the category instead — §14.2). P1 draws the switches only.
- **No `--dump-layout` row for the switches.** They are custom-block rows, not schema rows; the
  new schema row (`keyboard_support`) does appear there.

### 11.3 How the tests were run

The release tree in this checkout was configured with `REXGLUE_USE_VULKAN=ON`, whose
`thirdparty/CMakeLists.txt` forces `BUILD_TESTING` off (the hazard [input-flow.md](../../engine/input-flow.md)
records), so `ctest --test-dir out/build/win-amd64-release` cannot register the suite. Each affected
suite was therefore compiled with the preset's own compiler and run directly; the files and flags
are the ones the CMake targets use:

```powershell
clang++ -std=c++23 -O1 -I src tests/gameplay_remap_tests.cpp src/profile/profile.cpp `
  src/profile/gameplay_remap.cpp src/profile/remap.cpp -o out/_swap/p1/tests/gameplay_remap_tests.exe
clang++ -std=c++23 -O1 -I src tests/controller_settings_remap_tests.cpp src/profile/profile.cpp `
  src/profile/remap.cpp -o out/_swap/p1/tests/controller_settings_remap_tests.exe
clang++ -std=c++23 -O1 -I src -I controller-settings/src `
  tests/controller_settings_session_tests.cpp controller-settings/src/game_config.cpp `
  controller-settings/src/prefill.cpp controller-settings/src/profile_session.cpp `
  src/profile/profile.cpp src/profile/profile_path.cpp -o out/_swap/p1/tests/session.exe
clang++ -std=c++23 -O1 -I src tests/controller_settings_profile_tests.cpp src/profile/profile.cpp `
  src/profile/profile_path.cpp -o out/_swap/p1/tests/profile.exe
clang++ -std=c++23 -O1 -I src -I controller-settings/src -I controller-settings/out/generated `
  tests/controller_settings_pad_nav_tests.cpp tests/controller_settings_help_tests.cpp `
  tests/controller_settings_keys_tests.cpp controller-settings/src/pad_nav.cpp `
  controller-settings/src/nav_bindings.cpp controller-settings/src/schema_view.cpp `
  src/profile/profile.cpp -o out/_swap/p1/tests/nav.exe
```

Results on 2026-10-18: `gameplay_remap` 397 checks passed, `controller_settings_remap` 323,
`controller_settings_session` 310 (including the new merge/reset case), `controller_settings_profile`
165, and the nav/help/keys suite 398. The release game and Controller Settings targets build clean
(`cmake --build --preset win-amd64-release`, exit 0); the new source is registered in
`RBBLITZ_SOURCES`, `controller-settings/CMakeLists.txt`, and the `gameplay_remap` test target.

The same suites run under CTest in the **debug** tree, which is the configure this checkout has that
keeps tests on (`-DREXGLUE_USE_VULKAN=OFF -DBUILD_TESTING=ON`; the preset alone forces Vulkan on and
the SDK turns `BUILD_TESTING` off again): `ctest --test-dir out/build/win-amd64-debug` — **39/39
tests pass**, `gameplay_remap` among them (test #27), in 26.1 s. Log:
`out/_swap/p1/p1-ctest-debug.log`.

### 11.4 A live boot names the switches (2026-10-18)

One 20-second release-build boot from `out/build/win-amd64-release`, killed after the input system
was built, with an isolated profile at `out/_swap/p1/boot/launcher.toml` (the three switches written
explicitly; one row in each gameplay table) and `--game_data_root=<checkout>/game
--input_backend=none`. The game reached the menu and the log printed, in this order:

```text
[info] remap: 0 user rebind(s) from the profile; every other control answers to its default pad button and keyboard key (--launcher_profile <path> names another file)
[info] gameplay mapping: keyboard_support=on (config) mouse_ui_nav=on (default) gameplay_mapping_controller=off (config) gameplay_mapping_keyboard_mouse=on (config)
[info] gameplay mapping: [gameplay_remap_controller] 1 user row(s), 6 action(s) firing of 6; [gameplay_remap_keyboard_mouse] 1 user row(s), 6 action(s) firing of 6
```

That is P1's acceptance line: a standalone boot names the effective value of each switch **and where
it came from** (`config` for the three profile rows, `default` for the absent `mouse_ui_nav`), plus
each table's binding count. Source: `out/build/win-amd64-release/logs/rb_blitz_003.log`.

The same boot also proves the profile path end to end for the new keys: the two gameplay rows in the
file were read by the game's own profile apply, the switches beside them arrived as cvars, and the
counts show the compiled defaults filling the five actions the file did not mention. A table with no
rows at all is `gameplay_remap`'s no-rows case: 6 of 6 actions firing in both tables from the
compiled defaults, pinned without a process.


## 12. P2 evidence — physical input and source gates (2026-10-18)

**P2 landed; P3 can start.** Every producer that can deliver a keyboard or mouse input now reads one
physical snapshot behind the two device gates, and `pad:` gameplay sources read the physical pad
instead of the merged state the SDK hands the guest. P2 dispatches nothing: the sequencing guard in
§6 is now a named constant in code (`kGameplayDispatchReady` in `src/input/remap.cpp`) and holds
both gameplay switches' *routing* off, so General Mapping and the native preset behave exactly as
before. The live arms below close P0's O5 (raw source provenance) by measuring the sampler.

### 12.1 What landed

| P2 item | Where it landed | Evidence |
| --- | --- | --- |
| Source-gate rules, SDK-free | New [source_gates.h](../../../src/input/source_gates.h) / [.cpp](../../../src/input/source_gates.cpp): `SourceGates`, `DeviceOf`/`MouseMaskFor`, `PhysicalInput`, `SourceHeld`, `HeldSource`/`ActionHeld` (each table's kind filter is enforced again at the point of use), `TableActive`, `GeneralSourceAllowed`, `ActionHold` (edges, invalidation, release-before-rearming), player-one ownership, `HostDeviceConnected`, `CursorVisible` | New [tests/input_gates_tests.cpp](../../../tests/input_gates_tests.cpp), ctest `input_gates` = **116 checks**, registered in [CMakeLists.txt](../../../CMakeLists.txt) |
| Title-owned input system | New [title_input.h](../../../src/input/title_input.h) / [.cpp](../../../src/input/title_input.cpp): the SDK's drivers with the legacy MnK emulation installed only while Keyboard Support is on (boot-logged), and the physical drivers remembered so `SamplePhysicalPad` merges **only** their state (synthetic devices excluded) | `title_input:` boot lines in every arm below |
| One physical snapshot per poll | `SamplePhysicalInput` in [remap.cpp](../../../src/input/remap.cpp): pad from `SamplePhysicalPad`, keys from the window's key-event latch (`HostKeyDown`), mouse mask from the button-event latch (`HostMouseButtons`), focus from the window thread | `input source: sampler ...` heartbeat and per-action edges |
| Gates in General Mapping | `SourceDown` now `GeneralSourceAllowed` + `SourceHeld`: keyboard gate, focus, mouse gameplay-only (the old inverted rule is gone), and the direct-table routing rule (held off by the guard until P3) | `input_gates` gate/context matrix |
| Synthetic connectivity | `MousePad` (now "Host input") enumerates while **either** host gate is open and contributes no pad state; the SDK's synthetic ordering and rumble rules already keep it off the physical ordinals | `input_gates` `HostDeviceConnected` cases; [mouse_ui.cpp](../../../src/input/mouse_ui.cpp) |
| Cursor rule | `CursorVisible` extracted from `MouseCursor::OnDraw` into the SDK-free header and unit-tested | `input_gates` cursor case |
| Boundaries | `InvalidateGameplayInput()` from [native_menu.cpp](../../../src/input/native_menu.cpp)'s context change and focus loss; the poll also resets on context/gate/routing/pad-connect changes; `ActionHold` drops without an edge and requires a release before re-arming | `input_gates` edge/boundary cases |
| Diagnostics and harness | `input_source_trace` cvar (heartbeat + per-action edges naming the binding), `mouse_native_trace` button lines, `probe_gameplay.ps1 -SourceTrace/-MouseSource/-NoKeyboard`, `drive_ui.ps1` spare bound letters | live arms below |

### 12.2 The keyboard source is measured, not assumed (O5)

The first live arm (`out/gameplay-mapping/p0/p2-sources-e/`, control) ran the
trace with a heartbeat printing the sampler's raw key probe; over a whole song it read
`focused=on sdl_focus=off ... keys=00` while the harness held every bound key. SDL's **global
keyboard state array is blind in this process** (SDL reports no keyboard focus at all), while the
window's key *events* keep delivering — that is how the MnK emulation has always navigated the
menus. The sampler therefore reads an event latch fed by the same `WindowInputListener` calls, which
is also what plan D5 asks for (raw device events, not a polled aggregate): a press and release
between two guest polls still produces its edges. The mouse mask is latched from button events for
the same reason; `p2-mouse-b` proved a gameplay click reaches the listener
(`native_mouse: button=1 down mask=01`) after the per-frame `SDL_GetMouseState` re-read was removed —
that re-read had been erasing the press the events had recorded.

### 12.3 What this pass does not claim

- **No dispatch.** Both gameplay switches still act on nothing; the guard holds their routing off.
- **No native-category hiding (P5, cancelled 2026-10-18 — P7 replaces the category) and no table
  UI (P4).**
- **No positive controller-table arm.** This machine has no physical pad, and the SDK's MnK
  emulation is exactly what the provenance rule excludes, so the `pad:` side is pinned by the unit
  suite; P3 owes the pad arm.
- **No XInput boot.** The title factory builds the XInput driver through the same two lines as SDL,
  but no pad was available to boot it.
- **The cursor's live behavior** in gameplay was measured on 2026-10-13 ([input-flow.md](../../engine/input-flow.md));
  P2 extracted the rule and unit-tested it but did not re-shoot it.
- **Analog stick under a real thumb** remains unmeasured (P0's residual).

### 12.4 Tests

- New suite `input_gates` = **116 checks**; the full host suite in the Vulkan-off debug tree:
  **40/40 tests pass** (2026-10-18, `ctest --test-dir out/build/win-amd64-debug`).
- Existing suites re-run after the `PadSourceHeld` refactor: `gameplay_remap` 397 checks,
  `controller_settings_remap` 323 checks.

### 12.5 Live arms

| Arm | What it measured | Evidence |
| --- | --- | --- |
| `p2-sources-e` | The control: the sampler runs in gameplay with focus, and SDL's state array is blind (`sdl_focus=off keys=00`) while bound keys were held | `out/gameplay-mapping/p0/p2-sources-e/` |
| `p2-sources-f` | The latch names the binding in gameplay: `second_note ← key:J`, `move_lane_right ← key:K`, `move_lane_left ← key:D`, `powerup ← key:Space`, each with a down and an up edge; menu-context presses are sampled with `active=off` | `out/gameplay-mapping/p0/p2-sources-f/` |
| `p2-final-mouse` | Keyboard and mouse in one song: the same four keys plus `powerup ← mouse:left` (the listener logged `button=1 down mask=01` immediately before it), every line `active=off (sequencing guard)`; the right click produced no binding (unbound) and nothing native | `out/gameplay-mapping/p0/p2-final-mouse/` |
| `p2-final-keyboard-off-b` | Keyboard Support off: the boot log says the MnK emulation is not installed, the harness's keys reach nothing (the title never advances; no dispatch lines), and no source edge is produced | `out/gameplay-mapping/p0/p2-final-keyboard-off-b/` |

### 12.6 Verdicts

- **O5 (raw source provenance). CLOSED for the sampling path.** Both source kinds are measured live;
  `pad:` provenance is proven by construction (`SamplePhysicalPad` merges only the physical drivers)
  and by the unit case that a neutral physical state answers nothing. The pad half has no live arm
  on this machine (no physical pad).
- **R1's device gates**, **R4's routing rule**, **R5's preservation**, **R7/R8/R9's utility
  isolation**, **R10's vocabulary**, and **R11's per-table kinds** were not in P2's scope beyond the
  gates: dispatch and the table UI remained P3/P4, and hiding was P5 (later cancelled; P7 replaces
  the category). The gates themselves are unit-tested and the keyboard gate is measured live above.
- The remaining P2 acceptance items are covered as follows: keyboard-off live (above) plus unit
  cases; mouse-off by the `--no-mouse_ui_nav` default of every arm (a click in `p2-sources-f`
  produced no binding) and the unit gate cases; mixed device input, no-controller startup, final
  packet identity, wrong-kind exclusion and boundary resets by `input_gates` cases; the cursor rule
  by unit test and the 2026-10-13 measurement; the native-menu queue by the existing `native_mouse`
  suite (the queue is disabled in gameplay and resets on the boundary, which is what keeps a
  gameplay press out of it).

## 13. P3 evidence — direct gameplay dispatch (2026-10-18)

**P3 landed; P4 can start.** A gameplay table's held action now reaches the title's own validated
action boundary, and the Controller table's routing also suppresses every native producer into it.
`kGameplayDispatchReady` in [src/input/remap.cpp](../../../src/input/remap.cpp) is `true`, so the two
gameplay switches select the routing their names describe; the Controller switch still defaults
off, so the native preset remains the shipping behaviour for a player who never enables it.

### 13.1 What landed

| P3 item | Where it landed |
| --- | --- |
| Guest adapter | New [src/hooks/gameplay_input.h](../../../src/hooks/gameplay_input.h) / [.cpp](../../../src/hooks/gameplay_input.cpp): five hooks (controller factory `sub_82435EB0`, destructor `sub_82443C20`, per-frame `sub_82443A30`) plus the two boundary hooks (`sub_824364B0` press, `sub_824367E0` release), the `kBMAction` mapping, the dispatcher state and the trace lines |
| One hook per address | `REX_HOOK_RAW(sub_…)` defines the symbol the recompiled caller binds to, so two definitions cannot link. The P0 probe's five hooks moved out of [src/diag/gameplay_probe.cpp](../../../src/diag/gameplay_probe.cpp); the probe now exposes callbacks ([src/diag/gameplay_probe.h](../../../src/diag/gameplay_probe.h)) that the production hooks call, and keeps the hooks production does not own (the lookup, ButtonDown/Up, the message producer) |
| Native bypass | `NativeActionsSuppressed()` is true exactly while the Controller table routes gameplay input; the boundary hooks drop every native press *and* release while it holds. All four P0 producers reach those two functions, so one decision covers ButtonDown/Up, the keyboard producer, the explicit message producer and the controller's own repeat (§10.4 O1). Direct calls use `__imp__sub_824364B0`, the unhooked function, so the suppressor can never eat its own dispatch |
| Pad overlay | `GameplayPadOverlay`/`GameplayOverlay` in [src/input/source_gates.h](../../../src/input/source_gates.h): while the Controller table routes, every pad control its sources name (`ControllerOwnedButtons`, `0x531F` for the shipped defaults) and Start are removed from the state the guest reads; Start is raised exactly while an active table's Pause action is held. That is how the direct Pause reaches the game's own pause path - Start is not a `kBMAction` (§10.4 O10) |
| Physical pad only while routing | The filter hands `Apply` the *physical* pad (buttons, triggers and axes) instead of the merged state while either gameplay switch routes, so the legacy MnK emulation is no longer a second keyboard path into the native preset (R4). With both switches off the merged state is used exactly as before |
| Edge model | `ActionEdges` (SDK-free): one press and one release remembered per action, drained in order by the seam, reconciled against the latest published level. A tap between two guest frames arrives as press then release; a collapsed burst cannot leave an action stuck. The two tables are unioned per action from their own `ActionHold`s, so a source that must release before re-arming keeps that rule |
| Boundaries | `InvalidateGameplayInput()` also calls `gameplay_input::NoteBoundary()`: queued edges are dropped and the seam releases everything the guest believes is down on its next visit, which is what stops a held track action's repeat across a pause, a focus loss or a song end. The poll's own reset (context, gates, routing, pad connect) does the same |
| Boot evidence | `gameplay mapping: direct dispatch on (plan P3) - … owns the pad control(s) 0x531f in the delivered state`, plus the existing switch/source lines; with `input_source_trace` every direct press/release and every suppressed native producer is logged |

### 13.2 Rules the code now enforces

- The **Controller** table's press goes through `sub_824364B0(controller, kBMAction, 0)` and its
  release through `sub_824367E0(controller, kBMAction)` - the same calls the native preset makes,
  so note judgement, calibration, lane animation and the power-up rules stay the game's own.
- A held track action arms the controller's own repeat exactly as a native press does (P0's
  measured `[+68]` slot); the release is what stops it, and the release is always delivered -
  including when a boundary ends the hold.
- Pause is level-driven through the Start bit, never through the boundary: a held Pause keeps Start
  down (as a held physical Start would), and the context change to the pause panel invalidates the
  hold, so resuming cannot inherit it.
- The seam runs on the live controller's own update and flushes releases in *any* context; only new
  presses require a live song (`GameScreenActive()` and the controller's `[+52]` byte).

### 13.3 Live arms (release build, 2026-10-18)

The harness is `scripts/diagnostics/probe_gameplay.ps1`; the new `-LongTrack` switch drove the long holds
below. Every arm used `--mnk_mode=1`, `--input_source_trace=true` and the default tables (Keyboard
+ Mouse on, Controller off) unless it says otherwise. Evidence under
`out/gameplay-mapping/p0/<label>/` with shots in `<label>-shots/`.

| Arm | What it measured | Evidence |
| --- | --- | --- |
| `p3-km-song` | Keyboard play through the **shipped default table**: `powerup` (Space), `second_note` (J), `move_lane_right` (K), `move_lane_left` (D) each logged a press and a release from a 2 s hold, and the song ran (lane view in `03-gameplay.png`). It also exposed the axis leak below: the K+M-only arm produced one native `lane0` press from a held `D` at 14:43:41.326 | `p3-km-song/p3-km-song.log`, `p3-km-song-shots/` |
| `p3-km-hold` | The held-action contract through a real binding: `move_lane_right` pressed at 14:46:40.606, the controller's own repeat began 5.0 s later (14:46:45.574) at ~108 ms cadence, and the release at 14:46:53.597 was the last `action=4` line; `move_lane_left` repeated the same way and stopped at its 14:47:09.584 release. 152 native repeat dispatches in the arm, none after a release | `p3-km-hold/p3-km-hold.log`, shots 12-14 |
| `p3-km-pause` | A direct Pause: `action=pause down active=on source=key:Return` at 14:49:36.313, `screen=game_screen panel=pause_panel` 40 ms later, the second Return in the pause context (`active=off`) resumed at 14:49:40.418, and no further pause followed. `05-pause.png` is the game's own GAME PAUSED screen | `p3-km-pause/p3-km-pause.log`, `p3-km-pause-shots/05-pause.png` |
| `p3-controller-on`, `p3-controller-on-b` | The Controller table's bypass with **no physical pad** (`REX_GAMEPLAY_MAPPING_CONTROLLER=true`): the probe's message fixture and keyboard fixture reached the boundary (`from=message`, `from=keyboard_down`) and were suppressed; the K+M table still dispatched five presses beside them. The first arm also caught a native `from=button_down` lane0 and proved the suppression drops it; after the axis fix (below) only the deliberate fixtures reach the boundary | `p3-controller-on/`, `p3-controller-on-b/` logs and shots |
| `p3-km-axes` | The re-run of the keyboard arm after the fix: **0** native dispatches in the whole song while all four actions still dispatched, i.e. the MnK path no longer reaches the native preset at all | `p3-km-axes/p3-km-axes.log` |

**The axis leak (found and fixed by this pass).** The filter rewrote the delivered buttons and
triggers but left the merged stick axes in `state.gamepad`, so the legacy MnK emulation's WASD
travel still reached the guest and the title derived its own stick-direction button (`kPad` 17,
LStickRight) from it - a native `lane0` press while every button bit was already being cleared.
The filter now writes the axes back from the same `PadState` it rewrote the buttons from
(`thumb_lx/ly/rx/ry`), which is the identity when the merged state was used. `p3-km-axes` is the
measurement: zero native dispatches after the fix, against one at 14:43:41.326 before it.

### 13.4 What this pass does not claim

- **No physical-pad live arm.** This machine has no pad, and the Controller table's `pad:` sources
  deliberately read the physical drivers only, so the pad half of P3 is unit-tested and its
  suppression is measured through the probe's fixtures, not through a real controller. The
  **Controller switch ships off**, so this is not a shipping default.
- **No analog stick under a real thumb**, and no XInput boot (both P0/P2 residuals).
- **The tutorial's and calibration's interactive segments (O4)** are still unmeasured; their menus
  produced zero dispatches in P0.
- **The native category is still visible (P5 was cancelled; P7 replaces it with Controls —
  §14.2).** With the Controller switch on, the category is harmless (the preset is bypassed) but
  not hidden.
- **The table UI is P4.** The shipped defaults are the only bindings a player can use until the
  six-action tables and their capture exist.
- **A held navigation stick across the menu-to-song transition** can still deliver one native
  button message before the first direct-routing poll (measured once, `p3-km-song` at 14:43:41.326
  - the same event as the axis leak). The axis fix removes its cause for MnK input; a real pad's
  queued message at that boundary is not measured.

### 13.5 Verdicts for the P0 open items

- **O2 (action edge/hold semantics). CLOSED for the shipping consumers.** Every action's live
  behaviour is now measured through a real binding: notes and the power-up take a press and a
  release (`p3-km-song`), the two track actions arm the controller's own repeat and stop on
  release (`p3-km-hold`), and Pause is the level-driven Start bit (`p3-km-pause`). Two bindings of
  the same action overlap into one held action by construction (the union of the two tables), and
  a release of every contributor followed by a new press is a new edge - both pinned by the
  `ActionHold`/`ActionEdges` unit cases.
- **O10 (a direct pause). CLOSED.** `p3-km-pause` enters the same GAME PAUSED screen the native
  Start path reaches, and the release-before-rearming rule keeps the resume from bouncing.
- **O6 (guest keystrokes)** stays closed statically (no keystroke import), and the P2 arms above
  keep the keyboard controller's producer reachable only by a fabricated message.
- O4 (tutorial/calibration interactive segments), the pad arm and the analog stick remain open as
  §13.4 lists them.

### 13.6 Tests

`rb_blitz_input_gates_tests` (ctest `input_gates`) grew from 116 to **151 checks**: the Start bit
equals `remap::TargetBit(Target::kStart)`, the shipped controller table owns `0x531F` of pad bits
(directions and triggers contribute none), the overlay's clear/set matrix for every routing
combination, a tap between two visits arriving as press-then-release, a one-slot drain leaving the
release queued, a repeated press not queueing twice, and a boundary dropping the queue while
reading as released. The full suite is **40/40** in the Vulkan-off debug tree
(`cmake --preset win-amd64-debug -DREXGLUE_USE_VULKAN=OFF -DBUILD_TESTING=ON`,
`ctest --test-dir out/build/win-amd64-debug`, 2026-10-18).

## 14. Remaining delivery contract — in-game Controls (P7-P8)

**P7 is implemented (§16); P8 is planned, not implemented.** P5-P6 were cancelled on 2026-10-18,
so this is the whole remaining scope, not a later milestone. The requested end state is one game
with all player settings reachable in game. The external Controller Settings executable is retired. The hierarchy,
always-on controller input, preset disabling, per-binding resets, and pause-menu frame below are
the requested behavior; apply, recovery, and migration details are proposed implementation
decisions to make that behavior complete.

### 14.1 Controls hierarchy and native preset relocation

Replace the existing Control/Controller entry in Help & Options with **Controls**, opening a
multi-level menu. Keep its Help & Options position unless the owning menu specification requires
otherwise. Move the old native preset page beneath **Gameplay Mapping -> Controller -> Default
Presets**. Both the main menu and paused Help & Options expose the same hierarchy:

```text
Help & Options
  Controls
    Input Types
      Controller: On                  [disabled; explanation below]
      Keyboard: On | Off
      Mouse: On | Off

    General Mapping
      A Button                        [current bindings]
        Assign
          Listening dialog
        Reset                         [disabled if no custom row exists]
      B Button
        Assign / Reset
      X Button
        Assign / Reset
      ...all existing non-Guide controller-button targets
      Reset All                       [this table only]

    Gameplay Mapping
      Controller
        Default Presets               [disabled while Custom is On]
        Custom: On | Off
        Custom Mapping
          First Note                  [current bindings]
            Assign
              Listening dialog
            Reset                     [disabled if no custom row exists]
          Second Note
          Move Lane Right
          Move Lane Left
          Powerup
          Pause
          Reset All                   [Controller gameplay table only]

      Keyboard & Mouse
        Custom: On | Off
        Custom Mapping
          First Note                  [current bindings]
            Assign
              Listening dialog
            Reset                     [disabled if no custom row exists]
          Second Note
          Move Lane Right
          Move Lane Left
          Powerup
          Pause
          Reset All                   [Keyboard & Mouse gameplay table only]
```

Every omitted General Mapping target and every listed gameplay action gets the same Assign/Reset
child menu. Display current bindings and contextual help without requiring a capture. Long lists
scroll, and Back returns to the actual parent with a valid selection. Preserve the established
pause-panel entry mechanism and in-song child-screen lifetimes; do not assume an arbitrary jump
out of the pause panel is safe.

### 14.2 Switches, availability, and mapping parity

- **Input Types -> Controller** is fixed at **On**, with its toggle disabled and a visible
  explanation: "Controller input is always on because Rock Band Blitz was originally designed
  for a controller." This describes input support, not whether a physical pad is connected, and
  is independent of the Controller gameplay **Custom** switch.
- **Keyboard** and **Mouse** reuse `keyboard_support` and `mouse_ui_nav`, respectively, retaining
  their On defaults and saved values. They gate those sources throughout ordinary menus and
  gameplay. A disabled source's binding remains stored and visibly marked as disabled.
- The two **Custom** switches reuse `gameplay_mapping_controller` (default Off) and
  `gameplay_mapping_keyboard_mouse` (default On). The label **Keyboard & Mouse** changes display
  wording only; keep the serialized table and setting names. Preserve per-input-type routing,
  physical-source provenance, simultaneous devices, and the six-action vocabulary from P1-P4.
- **Default Presets** becomes disabled immediately when Controller Custom is On, with help
  explaining that custom mappings are active. It remains visible, cannot be activated through
  any navigation device or alternate route, and is re-enabled when Custom is Off. Never clear
  or overwrite the saved native preset. Keyboard & Mouse Custom never disables controller
  presets. Guard the preset route itself, including a stale selection after a switch change.
- **Controls** itself stays visible in both entry paths regardless of either Custom switch.
  Custom Mapping remains visible and editable while its Custom switch is Off so the player can
  prepare bindings before enabling them; Off makes that table inert during gameplay. Keep
  stable focus when any child becomes disabled.
- **Assign** preserves multiple bindings, adds to the effective list, and deduplicates. General
  Mapping accepts the existing `pad:`/`key:`/`mouse:` vocabulary; Controller gameplay accepts
  only `pad:`; Keyboard & Mouse gameplay accepts only `key:`/`mouse:`. Keep stick-direction
  capture and the existing threshold semantics. No Guide target or source is introduced.
- **Reset** removes the selected row's override and restores compiled defaults. Disable it
  when no custom row is stored, not merely when its displayed value equals the default. An
  explicit empty/unbound row is still an override and can be reset. Reset All affects only its
  own table and is disabled when that table has no overrides. Preserve unknown/malformed data
  according to the shared parser's contract, with visible diagnostics rather than silent loss.
- Retain help for General Mapping versus direct gameplay, wrong-type capture feedback,
  shared-source notices, default bindings, and individually marked disabled bindings. Audit
  the remaining external app surface: every supported player setting must be reachable in its
  appropriate Help & Options category before P8. Do not put unrelated graphics/audio/path
  settings under Controls just because the old executable exposed them.

This replaces R6/§5/P5's whole-category hiding and R8/§4's off-table hiding. The change of course
(2026-10-18) cancelled P5 and P6, so those external-utility rules are never built and no build
hides the category; the shipped rule is the one above and in §14.1. P4's external-app evidence
remains valid for the app until P8 removes it. `docs/settings/plan.md`'s Controls inventory and
row-position contract were updated when P7 landed (2026-10-18, §16.6).

### 14.3 Listening dialog in the pause-menu frame

Use the game's pause-menu frame and visual language for the listening dialog, available from
both main-menu settings and paused settings. Reuse the existing native confirmation/pause
resources where suitable; prove the main-menu and in-song variants render and return correctly.
The frame shows the target/action, allowed device types, listening/countdown state, and an
explicit Cancel control. Preserve the existing capture window and multi-source assignment
behavior; document any intentional change after inspecting the shared capture implementation.

One capture session owns raw input until completion or cancellation. Wait for the Assign
activation input to release before arming, including clicks and held pad axes. During capture,
candidate inputs cannot also navigate menus, change settings, trigger gameplay, pause again, or
activate the dialog underneath. A wrong-type source gives feedback and keeps listening. Capture
can observe a keyboard/mouse source disabled for normal play, so bindings can be prepared before
enabling that device; it must not reopen that source's gameplay or navigation path.

Define an unambiguous cancellation gesture separately from bindable Back/Escape controls so a
player can still assign those controls. Cancel, an empty timeout, focus loss, device disconnect,
or closing the owning screen leaves the row unchanged. On a successful capture, persist through
the shared settings transaction, close the dialog, and return to the same binding row. A save
failure reports the error and leaves the previous effective mapping intact. Flush consumed
events and require release before navigation/gameplay rearms; resuming a song must not inherit
the assignment press.

**What P7 built, and the one intentional change to the shared capture.** The gesture is a hold:
a candidate is bound when it is released, and cancelling is holding it past
`capture::kHoldToCancel` (700 ms), so Back and Escape stay assignable. The page carries no
pressable Cancel row, because while a capture is armed the guest receives a neutral pad and a
press could not reach one anyway. The change to the shared implementation is that a wrong-kind
press now starts the same hold timer: without it, a page whose table takes only `pad:` sources
could not be left by holding a key, which is the only exit a player without a controller has
(§16.2). A tap of a wrong kind still only reports the kind and keeps listening.

### 14.4 Persistence, application, and recovery

Reuse the P1 profile tables, parsers, defaults, merge/reset rules, path resolution, and precedence.
Move reusable logic out of the utility before deleting its target. The in-game settings service
and bridge own typed binding operations and expose requested/effective values, overridden rows,
and save failures consistently with the existing settings UI. Avoid a second writer with
different defaults or a second independent configuration file for the same input settings.
Existing `[remap]`, both gameplay tables, source switches, and native preset saves survive
upgrade; a storage migration, if needed, must preserve unknown data and be repeatable.

Proposed P7 apply policy: commit each successful edit through the existing in-game save flow,
then apply input gates, mappings, and routing together at a safe menu/paused boundary before
gameplay resumes. Replace D7's launch-only input snapshot for these settings. Publish one
effective configuration to the sampler, dispatcher, and menu availability; release held actions,
discard pending events, and require release before rearming. This includes the boot-only input
driver/gate decisions from P2: changing Keyboard support must actually change every producer,
not merely its label. Do not rebuild input drivers or mutate guest objects on an unsafe thread.

Preset availability must reflect Controller Custom immediately in the same menu session. If an
unrelated migrated setting still requires restart, retain the existing honest pending/restart
flow; do not claim it applied live. CLI/environment/developer overrides remain explicit and
read-only where the existing precedence contract requires it.

Removing the utility also removes R9's separate recovery surface. Before P8, provide and test an
in-game recovery path for disabled devices, unusable General Mapping, and previously saved
profiles with both host devices disabled and no connected pad. Reject an edit that removes the
last usable navigation/confirm/Back route unless the recovery path remains reachable with an
available device. Controller support being On is not proof that a pad exists. Recovery and
capture may use a narrowly scoped raw-input path, but ordinary menus/gameplay must still respect
the saved device gates; recovery must not silently reset the profile. Record this replacement
for R9 and any recovery-only exception to R1 when P7 lands.

**What P7 built, and what it did not.** An edit that would leave every source off is refused by
the store (`InputStore::Commit`), with a sentence naming the reason; the Input Types rows are the
in-game way back for a profile that still has one usable source. What is **not** built is the
recovery surface for a profile that arrives already unusable from the external app (both host
devices off, no pad, no reachable menu row): the game starts and the keyboard/mouse gates stay
closed, so Input Types cannot be reached to reopen them. Until that surface exists, such a
profile needs a hand edit or the external app. This is the gap **P8a** closes (§17.2); the app
still ships until P8b. **Closed by P8a (2026-10-18, §18.3):** one 2 s hold of F10 reopens the
keyboard through the same store, writes exactly one switch, and the caption says so even with
Settings Labels off.

### 14.5 Retire the executable only after parity (P8)

**P8 was split into P8a (recovery and parity) and P8b (this retirement) — §17, and both landed:
P8a built the recovery path and verified the inventory (§18), P8b removed the executable (§19).**
P8a changed no build, packaging, or installer file; P8b did all of that in one pass.

The P7 parity inventory maps each supported external setting/action to its in-game destination
and acceptance evidence. Include input toggles, all three mapping tables, capture, resets, help,
profile handling and any remaining player-facing settings on the full external surface. Existing
in-game categories can satisfy an item if verified. App-window geometry and the utility's own
navigation layout are obsolete UI state, not new game settings; preserve legacy data without
requiring new controls for it. Installer-owned installation work stays with the installer.

After that inventory and recovery pass, remove `rb_blitz_controller_settings.exe` from the build
and distribution, rather than leaving a stub or another settings window. Audit the root
`CMakeLists.txt`, `controller-settings/CMakeLists.txt`, shared-source test registrations,
`installer/build.ps1`, `installer/tools/make_payload.ps1`,
`installer/tools/payload_provenance.ps1`, `installer/setup.iss`, and installer manifest/verification
code and tests. Retain shared profile functionality and meaningful regression coverage under
their game owners; retire only app-specific tests and scripts.

Update installer-created Controller Settings shortcuts/actions to the direct-game settings
workflow. An upgrade removes only installer-owned obsolete binaries/shortcuts within the
installation; it preserves profiles, portable-path resolution, native saves, and user files.
Fresh install, upgrade, repair, launch, and uninstall must no longer require the removed binary.
No installer, restart path, help link, or supported automation should spawn it.

Update the live README/build/distribution guidance, `controller-settings/README.md` if retained,
`installer/README.md`, `docs/settings/plan.md`, `docs/settings/contracts.md`,
`docs/settings/menu.md`, `docs/settings/status.md`, `docs/engine/input-flow.md`,
`docs/engine/toggles.md`, `docs/reference/known-issues.md`, and relevant UI/acceptance scripts.
Record supersession of the earlier plan that retained a controller-only executable; preserve
finished plans and historical evidence as history. This request authorizes planning the new
end state; the present edit does not remove or change runtime/installer code.

### 14.6 Remaining-delivery acceptance

| Scenario | Required evidence |
| --- | --- |
| Complete hierarchy | Base and Ultimate, main menu and paused song reach every Controls child; long lists scroll; every Back returns to its parent; screenshots show the requested labels and pause-frame listening dialog. |
| Device and Custom states | Both host-device switches and both Custom switches cover all combinations. Controller input stays On with the explanation. Controls stays visible; Default Presets disables/re-enables immediately with Controller Custom alone. Native preset selection survives the round trip. |
| Mapping parity | All General Mapping targets and all six actions in each gameplay table support multi-source Assign, deduplication, current-binding display, per-row Reset and isolated Reset All. Reset availability distinguishes absent, explicit-default and explicit-empty overrides. Wrong-type sources never enter a gameplay table. |
| Listening lifecycle | Keyboard, mouse, pad buttons/triggers/stick directions, held activation, wrong-type input, Cancel, timeout, focus loss and disconnect behave as specified. Back/Escape are still bindable. No capture press reaches navigation or a song, and cancellation changes no file. |
| Save and safe apply | Editing from a paused song persists and takes effect on resume without a second settings process or game relaunch for input settings. A save failure keeps the old effective mapping. Concurrent file edits, unknown rows, explicit false values and config/env/CLI overrides retain their contracts. No stale holds, extra notes or second Pause occur. |
| Recovery | With no pad, disabling the last usable source or removing essential navigation remains recoverable in game. Repeat with an already unusable imported/old profile and with a pad disconnected during editing; disabled sources remain blocked outside capture/recovery. |
| Gameplay regression | Re-run P0-P4's action, timing, source-provenance, coexistence, pause/resume and boundary checks with in-game-authored profiles. Replace only the superseded utility/category/apply expectations; do not drop unresolved physical-pad or tutorial/calibration coverage. |
| Existing users | An existing external-app profile retains General Mapping, both gameplay tables, gates, native preset and supported remaining settings after upgrade, direct launch and another save/restart. No required first-run utility or destructive reset. |
| Distribution retirement | Clean build plus fresh install, upgrade and repair contain no settings executable and no obsolete launch action. The game launches directly, all player settings are reachable in game, and profile/save files remain intact. |

Keep captures, configuration before/after, input/dispatch traces, installer manifests and build
revision together under `out/gameplay-mapping/in-game/`. Run the documentation checker and
`git diff --check` as well as the relevant game/settings/input and installer tests. P8 is the
delivery boundary, and there is no separate external-utility release. P7's evidence for the rows
it covers is §16.4; the paused-song, gameplay-regression, existing-user and distribution rows
stay P8's.

## 15. P4 evidence — the settings surface (2026-10-18)

**P4 landed; it is the last external-app package — P5/P6 are cancelled by the 2026-10-18 change
of course, and P7 is next.** The Controller tab now draws all three binding tables, owns one
capture session with a per-table source-kind filter, crosses a binding whose device support is
off, opens its two help pages as modals, and reports a layout change so the shell rebuilds the
ring instead of keeping entries for a row nobody draws. No game behaviour changed: the Controller
switch still defaults off, and the stored tables are the ones P1 froze.

### 15.1 What landed

| P4 item | Where it landed | Evidence |
| --- | --- | --- |
| One visible-layout model | New [controller_block.h](../../../controller-settings/src/controller_block.h)/[.cpp](../../../controller-settings/src/controller_block.cpp): `BuildControllerBlock` (row indices and per-row option counts for any switch pair), `BlockRowAt`, `BlockRowStart`/`BlockRowForEntry` (flat ring index ↔ row), `BlockTraceName`, `BlockHelpText`, and the two help pages. The switch keys and defaults live there once, and `ReadBlockSwitches` reads them from the profile | `controller_settings_block_tests.cpp`, the layout/switches/help cases |
| Shared table renderer | New [binding_table.h](../../../controller-settings/src/binding_table.h)/[.cpp](../../../controller-settings/src/binding_table.cpp): the three-column table (control, measured value, Assign/Reset) instantiated for General Mapping and both gameplay tables; one `DrawBlockButton` for every ring-reachable button in the block | the same suite's layout checks; live shots below |
| Measured spans and the strike | New [binding_text.h](../../../controller-settings/src/binding_text.h)/[.cpp](../../../controller-settings/src/binding_text.cpp): every source is its own span, `", "` its own un-struck separator, the wrap is measured in the cell, and a source wider than a line is split. The value cell draws each span in its colour and a strike line under each disabled one, per wrapped line | `TestBindingSpans` and live arms 2/3/6 |
| Per-table capture and source kinds | The Controller table accepts `pad:` only and the Keyboard + Mouse table `key:`/`mouse:` only, at capture (`CommitCapture` → `AcceptsSource`) and at parse (`Table::FromRows` → `Rejected`). A refused capture leaves the listen armed with a visible sentence | `TestSourceKinds` (P1); live arm 7 for the parse path |
| Assign adds to the effective list | `CommitCapture` now reads `Effective()`, not `Bindings()`, for all three tables, so the first assignment adds to the compiled defaults the screen shows instead of silently replacing them (§4's explicit check) | live arm 8: the profile holds the default list plus the captured key |
| Two `?` pages | Each section's `?` is a real ring entry; hover previews a sentence and Activate/click opens a modal page. The shell treats the page as a modal owner, so Escape closes the page and a second Escape leaves, and no ring movement or bar action happens behind it | live arm 4 and `11-help-open.png` |
| Runtime ring layout | `Shell::BuildRings` replaces the one-time sizing; the shell rebuilds when `ControllerTab::TakeLayoutChange()` reports a switch, moves the ring to that switch, and also resyncs before input when the profile changed outside the tab. The focus trace now records a ring-size change even when the focused entry is unchanged | live arm 1 trace: 68/38 → 55/31 → 42/24 → 55/31 |
| Block rows in `--dump-layout` | `DescribeLayout` takes the block and prints `block  <n> rows, Controller on/off, Keyboard + Mouse on/off` plus one `block row` line per row, with `[off, table hidden]` and `[?]` annotations (main.cpp reads the profile) | `out/p4/dump-layout.txt`, `out/p4/dump-both.txt`; `TestDumpNamesTheBlock` |
| Harness checks | [capture_controller_settings.ps1](../../../scripts/capture_controller_settings.ps1) now checks both switches and the visible/hidden table in the dump, and its tab checks follow the surface the build opens with | headless leg **20/20** (`out/p4/capture-headless/`) |

The run also found and fixed two defects of the new code, both visible in the live trace:
**the dump's block was nested inside the unbuilt-group loop** (printed once per unbuilt group of
the Controller tab, three times), and **the bottom bar and the focus trace were handed a flat
ring entry where the new row-based helpers expected a row** (the trace named `block:keyboard-mouse-
switch` for the row that draws `control/dpad_down`). `BlockRowForEntry` is that conversion, and
`CheckBlockIsCoherent` now pins it for every option of every row.

### 15.2 Tests

- `controller_settings_nav` (the nav/help/keys/block binary) is **2,838 checks** in the debug tree;
  the full suite is **40/40** (`ctest --test-dir out/build/win-amd64-debug`, 2026-10-18).
- The new pure cases: the four switch combinations' row indices and options; every row's name and
  sentence; `BlockRowForEntry` for every option; the two help pages; and the span layout's
  separators, wrapping, disabled-only strikes, long-source splitting, empty list and strike
  thickness.
- The headless capture leg asserts the block rows from `--dump-layout` (both switches named, the
  shipping Keyboard + Mouse table shown, the hidden Controller table contributing no rows).

### 15.3 Live arms (release behaviour, debug build, 2026-10-18)

The driver is the scratch `out/_swap/p4/run.ps1` (the same key-injection and `capture_window.ps1`
the tracked harness uses). Every arm writes its own fixture profile, runs the *reduced* Controller
Settings surface (`--controller-only`, `--no-gamepad`), reads `--focus-log`, and keeps its
screenshots and trace under `out/_swap/p4/`.

| Arm | What it measured | Evidence |
| --- | --- | --- |
| `arm1` | All four switch combinations on one walk: both on (**68 entries / 38 rows**), Controller off (**55/31**), both off (**42/24**), Keyboard + Mouse on again (**55/31**). The ring lands on the switch that changed and the hidden tables contribute no rows; the focus trace records each rebuild | `focus-arm1.log`, `01-both-on.png`…`06-kbm-on-again.png` |
| `arm4` | The General Mapping `?` page: the ring reaches `block:general-help`, Enter opens the modal (`11-help-open.png`), a Down while it is up writes **no** focus line, Escape closes the page (the window stays), and the next Down moves to `block:control/a` | `focus-arm4.log`, `10-general-help.png`…`14-after-help.png` |
| `arm5` | The fourth combination from the profile: Controller on, Keyboard + Mouse off → **55 entries / 31 rows** at boot, the Controller table drawn and the other table absent | `15-controller-only.png`, `focus-arm5.log` |
| `arm2` | Keyboard Support off: thirty Downs still walk the block to `block:keyboard-mouse/action/first_note` (the utility's own keys are unaffected, R9), and the Keyboard + Mouse table draws its key sources crossed while `mouse:left` stays normal | `08-keyboard-off-table.png`, `focus-arm2.log` |
| `arm3` | Mouse Support off: the same walk, the same row, `mouse:left` crossed and the keys normal | `09-mouse-off-table.png`, `focus-arm3.log` |
| `arm6` | Both device supports off: the walk still reaches the table and every key and mouse source in it is crossed | `16-both-devices-off.png`, `focus-arm6.log` |
| `arm7` | A hand-written `first_note = "key:J"` in `[gameplay_remap_controller]`: the table prints *"first_note in this table is kept but not applied: key:J is a key, and gameplay_remap_controller accepts pad sources only"* and falls back to the compiled pad default | `17-wrong-kind-row.png`, `focus-arm7.log` |
| `arm8` | Capture → Save: Enter on Keyboard + Mouse **First Note** starts the listen, `a` is captured, and the row reads `key:J, key:K, mouse:left, key:A`; Ctrl+S writes the profile, whose `[gameplay_remap_keyboard_mouse] first_note` holds exactly that list | `18-assigned-a.png`, `19-saved.png`, the fixture profile |
| `pad` | The scripted virtual pad (`--test-pad`, 22 D-pad steps at 600 ms) walked the block from the schema rows through `block:control/*`: the new rows are reachable by a pad, not only by the keyboard | `focus-pad.log` |

The crossed-source evidence is also numeric: the strike line has a measured signature
(brightness 100–175, a continuous run per source) that appears only on the arm whose device is
off — `mouse:left` in arm 3, the key spans in arms 2/6 — and not on the enabled source beside it.

### 15.4 What P4 does not claim

- **P5 was cancelled (2026-10-18).** The native Controller category stays visible; P7 replaces it
  with Controls and disables Default Presets while Controller Custom is On (§14.2). P4's Gameplay
  Mapping help page deliberately omitted the category-hiding sentence.
- **No physical pad on this machine**, so a pad press *captured into* the Controller table and the
  pad's own source select are unmeasured. The parse-time wrong-kind refusal is measured (arm 7);
  the capture-time refusal is unit-tested (`AcceptsSource`) and code-inspected, not shot.
- **The tracked capture script's windowed legs still assume the four-tab full surface** (they
  start on `general` and Page-Down to `interface`); that predates P4 and follows P8's default flip.
  Its headless leg was made surface-aware here. P8 owns re-pointing the windowed legs at the
  reduced screen (P6 is cancelled).
- **No reset-all or per-row Reset was shot live.** Both are the existing `Table::Reset` plumbing
  (P1's tests) now reached from the shared renderer; arm 8 covers the save half of the loop.
- **The four-switch matrix was measured on the reduced surface only**; the full surface draws the
  same Controller tab (the block is the tab's own), but its windowed leg was not re-run (see
  above).
- **A pointer was not re-driven for the new rows.** Hover/adopt is the same `AdoptRingOnHover`
  every other button uses, and the tracked harness's mouse leg still covers it; the pad was driven
  live (the `pad` arm).
- **Small-window layout was not shot.** The value cell wraps at `GetContentRegionAvail()` rather
  than at the window edge, which is the mechanism a small window needs; the 1280-wide captures show
  wrapping (the Controller First Note default is two lines in arm 7).

## 16. P7 evidence — the in-game Controls menu (2026-10-18)

**P7 landed.** Help & Options → Controls is now our own nested menu on both entry paths — Input
Types, General Mapping, and Gameplay Mapping with Controller (Default Presets, Custom, Custom
Mapping) and Keyboard & Mouse (Custom, Custom Mapping) — every binding row has an Assign/Reset
child, the listening dialog is a real screen, and a completed capture is persisted through the
profile and applied live at the next poll. Retail's controller preset page moved beneath
Gameplay Mapping → Controller → Default Presets, where it refuses to open while Custom is On.
P8 (retire the executable, the full migration and release matrix) remains. The evidence below is
one tracked driven boot plus the host suites; §16.5 says plainly what was not measured.

### 16.1 What landed

| P7 item | Where it landed | Evidence |
| --- | --- | --- |
| Binding/source grammar in one place | New [src/profile/input_rows.h](../../../src/profile/input_rows.h)/[.cpp](../../../src/profile/input_rows.cpp): `InputRowKind`, the three table tokens (`GeneralBindingToken`, `GameplayBindingToken`, `ResetAllToken`), the row symbol/`_screen`/`_assign`/`_reset` naming, and the label text | `rb_blitz_input_bindings_tests` grammar cases; the screens the boot logs are those symbols |
| One effective snapshot per poll | New [src/input/effective_input.h](../../../src/input/effective_input.h)/[.cpp](../../../src/input/effective_input.cpp) (`EffectiveInput` = gates + both routing switches + `profile_present`), published by the store and read by the state filter | §16.2 rule 1; `RemapContext::ObserveGameplay` takes the snapshot |
| The store | New [src/input/input_store.h](../../../src/input/input_store.h)/[.cpp](../../../src/input/input_store.cpp) behind [src/settings/input_bindings.h](../../../src/settings/input_bindings.h): three tables and the three switches, rebase-merge `Commit` via `LoadProfile`/`SaveProfile`, per-row and per-table reset, a save failure named, and the last-usable-route refusal | `store:` cases in the suite; live arms 20–22 and 13/15 |
| The capture state machine | New [src/input/input_capture.h](../../../src/input/input_capture.h)/[.cpp](../../../src/input/input_capture.cpp): wait for neutral, release-to-bind, hold-to-cancel (`kHoldToCancel` = 700 ms), wrong-kind feedback that keeps listening, 20 s timeout, background window captures nothing | `capture:` cases; live arms 12–15 and 25–28 |
| The bridge operations | [src/hooks/settings_bridge.h](../../../src/hooks/settings_bridge.h)/[.cpp](../../../src/hooks/settings_bridge.cpp) ops 10–13 (`capture`, `capture-cancel`, `bind-reset`, `bind-reset-all`); [src/settings/bridge_sink.cpp](../../../src/settings/bridge_sink.cpp) stages input rows separately and refuses a binding token through `set` | `rb_blitz_settings_screen_tests`' request-grammar cases; the boot log's `settings_bridge:` lines |
| Store installation at boot | [src/hooks/settings_bridge_hooks.cpp](../../../src/hooks/settings_bridge_hooks.cpp) creates the store from `CurrentProfilePath()` + `LoadProfile`, options from the cvars with command-line/environment locks, a host-thread switch writer with read-back, and the publish hook = `InvalidateGameplayInput` | `settings_bridge: Controls store '<path>'; keyboard_support=on mouse_ui_nav=on custom_controller=off custom_keyboard_mouse=on; [remap] 0 row(s); …` in the arm's log; `--launcher_profile` in `argv.txt` |
| The menu tree | [src/ui/settings_screen.cpp](../../../src/ui/settings_screen.cpp): `Kind::{kStateSubmenu,kStateAction,kRouteGated,kCapture,kCaptureCancel}`, `Row.off_label`/`path`, the full Controls tree, per-row Assign/Reset pages, the shared `settings_listen_screen`, and the pause-context twins | `rb_blitz_settings_screen_tests` (exact contents, back targets, destinations, labels); live arms 03–09 and 17–18 |
| The in-song entry | [src/settings/menu_payload.cpp](../../../src/settings/menu_payload.cpp) re-points retail's `pause_controls` case at `settings_controls_pause_screen` (retail's own jump shape, not the `pause_options` focus switch) | unit-tested only — see §16.5 |
| Live application | [src/input/remap.cpp](../../../src/input/remap.cpp): the poll reads `CurrentInput()`, applies `config->general` from that snapshot, hands the guest a neutral pad while a capture is armed, pulses its own Back on completion/cancel (`PulseHostPad(0x2000)`), and treats Keyboard Support off as "the MnK emulation stands down in every context" | live arms 13/15/28/36 leave and return through the dialog; [input-flow.md](../../engine/input-flow.md) § P7 |
| Tests | New [tests/input_bindings_tests.cpp](../../../tests/input_bindings_tests.cpp) (`input_bindings`), additions to [tests/settings_screen_tests.cpp](../../../tests/settings_screen_tests.cpp), both registered in [CMakeLists.txt](../../../CMakeLists.txt) | 41/41 `ctest` in the debug tree, 2026-10-18 |

### 16.2 Rules the code enforces

1. **The switches are read live, not at launch.** The filter takes one `EffectiveInput` per poll
   and builds the source gates from it, so Keyboard/Mouse Support, both Custom switches and the
   tables apply to the next poll after a commit — no restart, no second writer. A cvar written
   from the menu is host-thread work and is read back before it is reported.
2. **A capture owns raw input.** While the dialog is armed the guest receives a neutral pad (all
   buttons, triggers and axes zero), the gameplay overlay is skipped, and mouse menu pulses are
   not added, so the press being bound cannot navigate, pause or strike a note. The capture reads
   the devices *ungated*, so a binding can be prepared for a device that is off for play.
3. **The cancel gesture is a hold, and it works on every kind.** A candidate binds when it is
   released; holding it past 700 ms cancels. A **wrong-kind** press starts the same timer, which
   is what makes the dialog leaveable when nothing connected can be bound there (the Controller
   table and a keyboard-only machine). This was a live defect, not a design choice: the first
   acceptance run held a key in the Controller table for 2 s and the dialog stayed (arm 28 below).
4. **Assign adds and deduplicates.** A capture appends to the effective list, so the shipped
   defaults stay in place; the profile stores the resulting list. Reset removes that row's
   override; Reset All removes the table's, and its row reads `Reset All: Nothing` when there is
   nothing to remove.
5. **The profile records differences from the compiled defaults.** A switch whose value equals its
   compiled default is erased from the profile instead of being written as a redundant line
   (D6). So Custom off after Custom on leaves no `gameplay_mapping_controller` line at all,
   which is why the harness asserts absence.
6. **The last usable route is protected.** A commit that would leave Keyboard and Mouse both off
   with no pad connected is refused with a sentence and leaves the file untouched.

### 16.3 Tests

`cmake --build out/build/win-amd64-debug` + `ctest --test-dir out/build/win-amd64-debug`,
2026-10-18: **41/41 passed** (36.40 s). The two suites P7 touches:

- `input_bindings` — **80 checks**: the token/symbol round trip for all three tables and both
  reset tokens, the capture rules (release-first, wrong kind, hold-to-cancel including a
  wrong-kind hold, cancel, focus loss), the store (staged switches, default erasure, per-row and
  per-table reset preserving unknown rows, the save path, the last-route refusal, capture
  assignment dedupe and `Describe`).
- `settings_screen` — **89,484 checks**: the tree's exact rows, the Assign/Reset destinations, the
  pause twins and back targets, the label/state text, and the request grammar including the four
  new operations.

### 16.4 Live acceptance — one driven boot

`pwsh -NoProfile -File scripts\acceptance\acceptance_controls.ps1 -Label p7-live4` (release build,
`--mnk_mode=1`, scratch profile, empty DLC library, 2026-10-18): **56 steps, 0 failures**. Evidence:
`out/gameplay-mapping/in-game/p7-live4/` (log, argv, the profile before/after each arm) and
`p7-live4-shots/` (every step has a hover shot and its result shot). The harness clicks rows by the
bounds the host logs, so it never counts taps; every assertion is on the host's
`native_mouse: screen=…` line.

| Arm (steps) | What it measured | Evidence |
| --- | --- | --- |
| `02`–`04` | HELP & OPTIONS → Controls opens `settings_controls_screen`, and Input Types opens `settings_input_types_screen`, whose first row is the fixed `Controller: Always on` | `02-help-and-options.png`…`04-input-types.png` |
| `05`–`08` | Back from each child returns to `settings_controls_screen`; General Mapping then Gameplay Mapping open their screens | `05-back-controls.png`, `06`/`07`, screen lines |
| `09`–`13` | General Mapping → A Button opens `settings_bind_general_a_screen`; Assign opens `settings_listen_screen`; a tap of `G` returns to the row page and the profile holds the default list plus the key | `profile-13-after-tap.toml`: `[remap] a = "pad:a, key:K, key:G"` |
| `14`–`15` | Assign again, then a 2 s hold: the dialog returns to the row page and the profile is **byte-identical** (SHA-256 compared) | `15-cancelled.png`, `Assert-Same` |
| `16`–`18` | Back to Controls, then Gameplay Mapping → Controller (`settings_gameplay_controller_screen`) | `16-back-controls.png`, `17`/`18` |
| `20` | Custom toggles on: the profile gains `gameplay_mapping_controller = true`; the page stays put | `profile-20-custom-on.toml` |
| `21` | Default Presets (one row up) refuses while Custom is On: the screen does not change | `21-default-presets.png` |
| `22` | Custom toggles off: the default-equal row is dropped, so the profile has no `gameplay_mapping_controller` line | `profile-22-custom-off.toml` |
| `23`–`27` | Controller → Custom Mapping → First Note → Assign: a `key:g` press is refused by kind, the dialog keeps listening, and the profile is byte-identical | `27-wrong-kind.png`, `profile-25-before-wrong-kind.toml` vs the live file |
| `28` | A 2 s hold of that wrong-kind key **leaves** the dialog to `settings_bind_controller_first_note_screen` | `28-left-by-hold.png`; this step is why rule 3 exists |
| `29`–`36` | Back chain to Gameplay Mapping, Keyboard & Mouse → Custom Mapping → First Note → Assign → tap `G`: returns to the row page, `[gameplay_remap_keyboard_mouse] first_note` gains `key:G` | `profile-36-after-km-tap.toml`: `first_note = "key:1, key:7, key:A, key:F, key:L, key:G"` |
| `37`–`41` | Four Backs are four levels (bind page → actions → K+M page → Gameplay Mapping → Controls), and Back from Controls reaches the merged root and then `splash_screen` | `37`…`41` shots and the log's screen chain |

Two harness defects and one product defect were found by the run and fixed:

- **The boot prologue was wrong** (`p7-live`): pressing A once and waiting for the settings frame
  was not enough — the main menu's list does not draw (and log row geometry) until the content
  pipeline's connect/discovery pass completes, so the first click found no rows. The harness now
  presses A in a loop and waits for `native_mouse: row=0 bounds=` (≤3 attempts, 120 s each).
- **The back chain was one level short** (`p7-live3`): two Backs from the bind page land on the
  Controller *page*, not on Gameplay Mapping, so the next click toggled Custom instead of opening
  Keyboard & Mouse. The harness now sends three.
- **The Custom-off assertion expected an explicit `false`** (`p7-live2`): the store erases a
  value equal to its compiled default (rule 5), so the profile is the right place to look for
  *absence*, not for `false`. The assertion was corrected; the code was not.
- **Hold-to-cancel did not cancel a wrong-kind press** (`p7-live2`, step 28): the state machine
  only started the hold timer for an allowed source. Fixed in `input_capture.cpp` (the wrong-kind
  branch fills the same pending candidate), the header's contract text updated, and
  `TestCaptureWrongKindHoldsToCancel` added.

### 16.5 What P7 does not claim

- **The in-song Controls entry was not driven live.** `InSongPanels()` builds the same tree with
  the pause panel set and the `_pause_screen` names, and the pause record's `pause_controls` case
  is re-pointed at it; the tree, the twins and their back targets are asserted by
  `rb_blitz_settings_screen_tests`, but no boot has opened the page from a paused song. The edit
  deliberately keeps retail's own `{ui goto_screen …}` shape (P5b measured that *taking focus
  away from `pause.lst`* — replacing the `pause_options` focus switch — faults the guest,
  `read of guest 0x00000024`); a live refused-or-not verdict is P8's. **Closed by P8a
  (2026-10-18, §18.4):** a paused song now drives pause → Help & Options → Controls → Input Types
  and a bind page → the listening dialog's hold-to-cancel → back to the pause panel → resume, on
  the base game, with no guest fault (`out/gameplay-mapping/in-game/p8a-in-song3/`).
- **No physical pad on this machine.** A pad press captured into the Controller table, a pad
  hold as the cancel gesture, and stick-direction capture are unit-tested and code-inspected, not
  shot. The same applies to Gameplay Mapping → Controller being toggled in a song.
- **An already-unusable imported profile has no in-game recovery.** The store refuses an *edit*
  that would leave no usable source (§14.4), but a profile that arrives with Keyboard and Mouse
  both off and no pad cannot reach Input Types. P8a builds and drives the recovery path (§17.2);
  until it lands, the external app or a hand edit is the way back.
- **Reset All and per-row Reset were not clicked live.** Their request paths and store behaviour
  are unit-tested; the live arms cover Assign, the hold, both switches and the gated preset.
- **The 20 s timeout, focus loss, mouse and pad captures, and an explicit-empty override were not
  shot.** All four are deterministic frames in `rb_blitz_input_bindings_tests`.
- **The parity inventory §14.5 and all installer/executable retirement work are P8's.** No
  external setting was added to the in-game menu in this pass beyond the input surface §14.2
  names; the remaining player-facing settings still live in the external app until P8 moves or
  retires them. §17.1 is the row-by-row inventory P8a verifies.

### 16.6 Documents updated with P7

`docs/settings/plan.md` §3 (root row 1 and the row-position statement) and §3.2,
`docs/settings/menu.md` Part 1 §3 (the Controls row and the pause-record reroute),
`docs/engine/input-flow.md` (rules 1–4 and the live gates), `docs/engine/toggles.md` (the three
input switches are now in-game rows and apply live), `docs/reference/known-issues.md` (the
in-song, pad and recovery limits above), and `docs/settings/status.md` (P7's section). The index
did not change: no document moved.

## 17. P8 split — recovery and parity, then retirement (2026-10-18)

**P8 is two packages, delivered in this order, and P8a has landed (§18).** It was planned as one
(§6.2): remove the external executable after P7's parity. Two facts make one step wrong. The
recovery surface the removal owes
(§14.4) is game code with its own live arm, and the executable's removal changes the build, the
installer, distribution and every app-only test at once. Neither half needs the other's code to be
correct, and each fails differently — a missing recovery path strands a player, a half-removed
installer ships a broken product — so they are accepted separately. **The executable keeps
working between them: P8a changes no build, packaging, or installer file.**

| | P8a. Recovery and parity | P8b. Retire the executable |
| --- | --- | --- |
| Adds | The recovery path (§17.2), the in-song Controls arm, the verified parity inventory (§17.1) | Removes the target, app-only UI/tests/scripts, payload entry, shortcuts, installer launch actions |
| Touches | `src/input/source_gates.{h,cpp}`, `src/input/remap.cpp`, `src/ui/help_overlay.cpp`, tests, a tracked harness, docs | Root and app CMake, `installer/**`, `scripts/*controller_settings*`, `docs/settings/*`, READMEs, the plan's move to `finished/` |
| Ships | The same files as P7, plus recovery | One executable: `rb_blitz.exe` |
| Acceptance | §17.3 | §17.4 |

### 17.1 Parity inventory — every external row and where it went

The external app's full surface is its 26 schema rows plus the Controller tab's bespoke mapping
UI and the app-window `[nav]` scheme. This table is the row-by-row answer §14.5 asks for;
**P8a verifies it against the build** (it is documentation now, a checklist then). "Host-only"
means the row never had an in-game descriptor: the profile still carries it (P11b's
`kHostOnlyCvarAllowlist`), and after P8b `rb_blitz.toml`/CLI is its documented editor.

| App row (tab) | In-game destination today | Evidence / classification |
| --- | --- | --- |
| `launch.target` (general) | General → **Target** (`settings_target_screen`) | the row shipped with P11; the Ultimate choice is measured (`docs/settings/status.md`, the Target row) |
| `user_data_root` (general) | **Installer wizard** save-folder page → `paths.toml` | installer P7 (three-question page); not an in-game row by design — installation work stays with the installer |
| `dlc_root` (general) | **Installer wizard** DLC-folder page → `paths.toml` | same |
| `enhancements_dlc_cache` (general) | General → Downloadable Content → **Cache DLC Library** (`settings_dlc_cache`) | `settings_dlc` panel; P6/P11 live arms |
| `dlc_scan_threads` (general) | General → Downloadable Content → **DLC scan threads** | `settings_dlc` panel; schema + `settings_screen` tests |
| `enhancements_hide_menu_options` (interface) | Interface → Hide Items → **Main Menu** (`interface.hide_main_menu`) | P10 hide matrix; `settings_mm_master` |
| `enhancements_hidden_menu_options` (interface) | Interface → Hide Items → **Hidden Rows** (`interface.hidden_main_menu`) | P10 (the explicit-empty selection is measured) |
| `enhancements_rename_mod_settings` (interface) | **Retired**: one fixed retail label | P10 scoped the rename to the mod key and retired the toggle (`docs/settings/plan.md` §3.6) |
| `enhancements_menu_dlc_songs` (interface) | General → Downloadable Content → **DLC Menu Songs** (`general.dlc_menu_songs`) | `settings_dlc_menu_songs`; P5/R9 |
| `enhancements_menu_dlc_song_count` (interface) | **Retired**: pool fixed at 50 | P10 reports the old value as ignored |
| `enhancements_skip_offline_dialog` (interface) | Interface → Hide Items → **Offline Mode Prompts** (`interface.hide_offline_prompts`) | `settings_offline`; R3 |
| `resolution_scale` (graphics) | Audio/Video → Video → **Resolution** (`graphics.resolution`) | the P4/ultrawide work; `settings_video_screen` |
| `fullscreen` (graphics) | Audio/Video → Video → **Display** (`graphics.display`) | `settings_display_screen`; the installed-game work's P3 |
| `monitor` (graphics) | **Obsolete app-window geometry**: the game sizes its one window from the system DPI and the primary display (`src/settings/window_policy.*`) | plan §14.5's app-window clause; value preserved, no row |
| `vsync` (graphics) | Audio/Video → Video → **V-Sync** (`graphics.vsync`) | the one `hot` row (`settings_vsync`) |
| `gpu_backend` (graphics) | Audio/Video → Video → **Renderer** (`graphics.renderer`) | the two-backend work; `settings_screen` tests |
| `swap_post_effect`, `native_2x_msaa` (graphics) | Audio/Video → Video → Graphics → **Anti-Aliasing** (one row over both) | `settings_aa`; `settings_screen` tests |
| `anisotropic_override` (graphics) | Audio/Video → Video → Graphics → **Anisotropic Filtering** | `settings_filtering` |
| `present_letterbox` (graphics) | **No in-game row by design**: the Interface page's *4:3 Letterboxing* row edits the payload's own `interface.letterbox`, a different variable; this host cvar stays a `rb_blitz.toml`/CLI override | `src/settings/cvars.h` says so by name; P11b cutover |
| `present_safe_area_x`, `present_safe_area_y`, `present_allow_overscan_cutoff`, `present_dither` (graphics) | **Host-only** developer presentation rows, profile-carried; the player-facing 4:3/overscan controls are the Interface row and retail's own Audio/Video row | `kHostOnlyCvarAllowlist`; preserved, not exposed |
| `audio_mute`, `audio_maxqframes` (graphics) | **Host-only** developer audio rows, profile-carried; the player's audio controls are retail's Audio page | same |
| `mouse_ui_nav` (controller) | Controls → Input Types → **Mouse** (`input.mouse_support`) | P7 live arms (§16.4) |
| `keyboard_support` (controller) | Controls → Input Types → **Keyboard** (`input.keyboard_support`) | P7 live arms (§16.4) |
| Controller tab's bespoke UI (assign/reset, three tables, capture, per-table source kinds) | Controls → General Mapping and Gameplay Mapping (both branches, per-row Assign/Reset, table resets, listening dialog) | P7 live arms 09–15 and 17–36 (§16.4) |
| `[nav]` app-window navigation scheme | **Obsolete app UI state**: the game navigates with its own menus | plan §14.5; preserved in the profile, read by nothing after P8b |

The inventory's verdict: **no player-facing row loses its editor.** The six presentation/audio
host rows (four presentation, two audio) and `present_letterbox` were never in-game preferences —
`cvars.h` documents them as host rows with no descriptor, and their player-facing equivalents are
retail's and our Video/Interface rows. P8a still verifies each destination in the build rather than
trusting this table.

### 17.2 The recovery path (P8a)

`src/input/source_gates.h` already declares the seam (owner edit, 2026-10-18) and P8a finishes it:

- `RecoveryNeeded(gates, pad_connected)` — true only when **both** host gates are off **and** no
  pad is connected. A connected pad is a route, so it always disables recovery.
- `RecoveryHold` — one fixed key, held for `kRecoveryHold` (2 s), fires exactly once; any release
  or a poll where recovery is not needed starts over, so a key already down when the profile was
  read cannot trigger it and a failed recovery needs a fresh hold.
- The key is **F10** (`kRecoveryKey = "f10"`): not a default binding, not used by any retail page,
  and readable through the window's key-event latch even while the keyboard gate is off — which is
  the whole point.
- The action changes **one stored switch**: `input.keyboard_support = true`, through the same
  `settings::InputBindings()` (`StageBool` + `Commit`) the Controls rows use. It does not reset the
  profile, does not touch `mouse_ui_nav`, and refuses (with a log line) when a command line or the
  environment has locked the switch.
- `src/ui/help_overlay.cpp` draws the notice **even when Settings Labels is off** (a navigation
  problem is not optional help): the "hold F10" sentence while recovery is needed, and a short
  confirmation after it acted.
- Tests in `input_gates`: the needed matrix (each gate on, pad connected), the hold duration and
  release-restart, exactly-once behaviour, the pad case, and the refused/locked case. The live arm
  boots a scratch profile with `keyboard_support = false`, `mouse_ui_nav = false`, no pad, holds
  F10, and asserts the log, the notice, the profile, and that a menu key works afterwards.

This is the only exception to R1: ordinary menus and gameplay still follow the saved gates
everywhere else.

### 17.3 Prompt P8a — recovery and parity

```text
P8a — recovery and parity. Read docs/plans/finished/2026-10-17-gameplay-input-mapping-plan.md
§14.4, §16.5 and §17 first. Do NOT remove the external executable, its target, its tests, the
payload entry, or any installer file in this pass.

1. Finish the recovery seam. Implement RecoveryNeeded and RecoveryHold in
   src/input/source_gates.cpp to the contract in §17.2 (the declarations and comments are already
   in src/input/source_gates.h). Add the status sentence(s) the caption needs. Keep it SDK-free
   and thread-safe.
2. Wire it into the filter. In src/input/remap.cpp, one per-poll observation on the raw keyboard
   state (F10) while RecoveryNeeded(gates, physical.pad_connected); on a completed hold, commit
   input.keyboard_support = true through settings::InputBindings() and log one `input recovery:`
   line with the outcome. A refused commit (locked by CLI/env) must be logged and must not claim
   success. Do not touch any other switch, and do not reset the profile.
3. Say it on screen. src/ui/help_overlay.cpp draws the "hold F10" notice while recovery is needed
   and a short confirmation after it acted, both even when Settings Labels is off. Reuse the
   caption's existing drawing; do not add a second overlay.
4. Tests. Extend tests/input_gates_tests.cpp with the needed matrix, the timing/release rule,
   exactly-once, the pad case, and the locked/refused case. Run the full suite.
5. Drive it live. Add the recovery arm to a tracked harness (extend
   scripts/acceptance/acceptance_controls.ps1 with -Recovery, or a sibling script): a scratch profile with
   both gates off and no pad, F10 held, then a menu key; keep the log, the profile before/after
   and a shot under out/gameplay-mapping/in-game/<label>/.
6. Close P7's in-song arm. Drive a song, pause, Help & Options -> Controls -> Input Types and one
   Assign page, Back to pause, resume. If the pause-record reroute faults, stop: report the fault,
   do not paper over it, and leave the app-removal work to P8b.
7. Verify §17.1 against the build. For every row, confirm the named screen/row exists (a
   settings_screen test or a boot); fix the table where the build disagrees. Do not add in-game
   rows for the host-only rows.
8. Document. Add the P8a evidence section to this plan (§18, measurements with dates and evidence
   paths), update docs/engine/input-flow.md (the recovery exception to R1),
   docs/reference/known-issues.md (the recovery limit becomes resolved or narrower), and
   docs/settings/status.md. Run python
   .github/skills/documentation/scripts/check_docs.py and git diff --check.

Acceptance: the recovery arm shows the notice, reopens the keyboard with one key, persists
keyboard_support (or its default-erased absence) and leaves every other value alone; the in-song
arm reaches Input Types and a bind page and returns to the song; every suite is green; §17.1 has
no unverified row; the external executable is untouched.
```

### 17.4 Prompt P8b — retire the executable

```text
P8b — retire Controller Settings. Read the plan's §14.5, §14.6, §17 (including §17.1 and the P8a
evidence in §18) first. P8b starts only when P8a's arms pass.

1. Re-home what is shared, then delete the app. Keep tests/controller_settings_profile_tests.cpp
   and tests/controller_settings_remap_tests.cpp (they test src/profile/, not the app): rename
   them to game-owned names (profile_tests, profile_remap_tests), keep their checks, and register
   them in the root CMakeLists.txt. Delete controller-settings/ in full (target, main.cpp, the
   .rc, config/settings.toml, src/, tools/, README) and the app-only tests (block, general, help,
   keys, launch, pad_nav, session), the app-only scripts (capture_controller_settings.ps1,
   acceptance_controller_settings.ps1), and the root add_subdirectory(controller-settings).
2. Installer and distribution. Remove the executable from the payload list and provenance
   (installer/tools/make_payload.ps1, payload_provenance.ps1), the build/-ControllerSettings*
   arguments (build.ps1), the kControllerSettingsExeName install entry, every Controller Settings
   shortcut/task/launch option and its text (setup.iss), and the installer tests that assert them.
   An upgrade must DELETE the installer-owned obsolete binary and shortcut ([InstallDelete],
   narrow paths under the install folder only) while preserving profiles, paths.toml, saves and
   the DLC library.
3. Keep profiles working. launcher.toml remains the game's input profile (P1/P7 tables); the seven
   host-only rows stay profile-carried and rb_blitz.toml/CLI remains their documented editor. No
   migration, no second settings file, no rewrite of a user's file.
4. Tests and build. Update the installer tests' expected executable/report text; run the release
   build, the full debug suite, the installer preset build and its tests, and the ISCC compile.
   Run every install leg the machine can run; say plainly which legs were not run.
5. Document and close. Update README.md, installer/README.md, docs/settings/plan.md (Controller
   Settings section becomes history; the live inventory is the in-game tree),
   docs/settings/contracts.md (§8's allowlist wording), docs/settings/menu.md (Parts 1/3
   supersession), docs/settings/status.md, docs/engine/toggles.md,
   docs/reference/known-issues.md, docs/settings/README.md, and the skills/agent files that point
   at controller-settings/. Then move this plan to the finished/ folder (same date-name) with the
   documentation skill's move script, update docs/README.md, and run check_docs.py + git diff
   --check.

Acceptance: a clean build and a fresh install/upgrade/repair contain rb_blitz.exe and no settings
executable or settings launch action; the game launches directly and every row in §17.1 is still
reachable; an existing profile made by the app still loads with its General and gameplay tables,
gates and native preset; no supported workflow starts a second process; the plan is in finished/
with its evidence and the index points at it.
```

### 17.5 What the split deliberately leaves where it is

- **No in-game rows for the host-only presentation/audio rows.** They never had a descriptor; the
  player-facing equivalents are retail's Audio/Video rows and our Video/Interface rows (§17.1).
  P8b keeps the profile carrying them and documents `rb_blitz.toml` as their editor.
- **No installer change in P8a.** The executable keeps shipping until P8b, so a P8a build is not a
  release candidate and makes no distribution claim.
- **No new settings surface in P8b.** Retirement is a removal pass; a row that turns out to be
  missing goes back to P8a's parity step rather than being added during the removal.

## 18. P8a evidence — recovery and parity (2026-10-18)

**P8a landed, and P8b followed on 2026-10-19 (§19).** The in-game recovery path
works live, the in-song Controls route is driven for the first time (P7's largest residual), and
every §17.1 row has a destination the build generates. No build, packaging or installer file
changed in this pass: the external executable still shipped until P8b did the removal.

### 18.1 What landed

| P8a item | Where it landed | Evidence |
| --- | --- | --- |
| The recovery rules | [src/input/source_gates.h](../../../src/input/source_gates.h)/[.cpp](../../../src/input/source_gates.cpp): `RecoveryNeeded` (both host gates closed **and** no pad - a pad is a route even though it is not a gate), `RecoveryHold` (rising-edge start, `kRecoveryHold` = 2000 ms, exactly one fire per complete hold, any release or un-needed poll restarts, a key already down when the watch starts cannot fire), and `RecoverKeyboard` (one `StageBool("input.keyboard_support", true)` + one `Commit`, returning `kRearmed`/`kNoStore`/`kRefused`/`kSaveFailed`) | `input_gates` suite, six new cases: the needed matrix, the hold's timing and once-only rule, release/un-needed restart, already-held keys (both the boot case and the gate-reopened-while-held case), the store outcomes, and that `f10` is readable and no shipped table binds it |
| The observation and its notice | [src/input/remap.cpp](../../../src/input/remap.cpp), `TickInputRecovery`/`RecoveryNotice`, one mutex-guarded watch; called from the state filter **and** from the settings overlay's per-frame `OnDraw` ([src/ui/help_overlay.cpp](../../../src/ui/help_overlay.cpp)), which draws the sentence even with Settings Labels off | §18.2 (why the filter alone cannot work), §18.3 (the live arm) |
| Harnesses | New [scripts/acceptance/acceptance_recovery.ps1](../../../scripts/acceptance/acceptance_recovery.ps1) and [scripts/acceptance/acceptance_controls_in_song.ps1](../../../scripts/acceptance/acceptance_controls_in_song.ps1); [scripts/diagnostics/drive_ui.ps1](../../../scripts/diagnostics/drive_ui.ps1) gained `key_f10` | §18.3 and §18.4 (both PASS with their step counts) |
| Parity verification | Every §17.1 destination checked against the build's own generated definitions with `rb_blitz_settings_screen_tests.exe dump-def <name>` (23 screens and 21 named rows, 0 missing) | §18.5 |

### 18.2 The filter alone cannot observe recovery, and the code says why

`InputSystem::GetState` returns `X_ERROR_DEVICE_NOT_CONNECTED` **before** the state filter runs
when no device contributes ([rexglue-sdk/src/input/input_system.cpp](https://github.com/rexglue/rexglue-sdk/blob/c94f5ebdcb3c9d1a460ca48e04f9758448f8d518/src/input/input_system.cpp),
`GetState`, the `if (!any) return …` ahead of `state_filter_`). The title's synthetic host device
enumerates only while a host gate is open (`HostDeviceConnected`), and a recovery state is exactly
"both gates closed and no pad". So an observation placed only in the filter would never run in the
one state it exists for. `TickInputRecovery` therefore runs from both places: the filter (the
normal per-poll path) and the overlay's per-frame draw (which always runs). Both call the same
watch, whose edge rule makes the second caller a no-op rather than a double fire; the notice is
read from the overlay, so the sentence and the observation cannot disagree.

### 18.3 The recovery arm, driven live (2026-10-18)

`pwsh -NoProfile -File scripts\acceptance\acceptance_recovery.ps1 -Label p8a-recovery2` — **11 steps, 0
failures** on the release build, base game, `--input_backend=none` (no pad driver at all) and
`--no-settings_help_overlay` (Settings Labels off, which is the rule being proved). Evidence:
`out/gameplay-mapping/in-game/p8a-recovery2/` (log, argv, profile before/after, OCR text,
`recovery-lines.txt`, `screens.txt`) and `p8a-recovery2-shots/`. The same arm re-ran on the final
binary as `p8a-recovery3` (11 steps, 0 failures) after the notice text was derived from
`kRecoveryHold` instead of a literal.

| Step | Measurement |
| --- | --- |
| Boot | `gameplay mapping: keyboard_support=off (config) mouse_ui_nav=off (config) …`; the profile on disk is `[settings] keyboard_support = false, mouse_ui_nav = false`; nothing enumerates |
| Notice | The OCR of `02-notice.png` reads *"No input is available: Keyboard and MouSe support are 'bot / Holé 10 for 2 sec nds to turn Keyboard Support back on."* — the caption is drawn although the ordinary row captions are off. (OCR substitutes "F" as "Holé" and "Support" as "MouSe"; the assertions match the sentence's own words, not the glyphs.) |
| The hold | `21:19:54.110 [warning] input recovery: no usable input - …; hold F10 for 2000 ms to reopen the keyboard`, then `21:20:23.142 [info] input recovery: F10 held for 2000 ms with no usable input; keyboard_support is on again (one switch saved through the Controls store; nothing else was changed)` |
| The profile | `profile-03-after-recovery.toml` no longer carries `keyboard_support = false` (the value equals the compiled default, so the store erases the row) and still carries `mouse_ui_nav = false` |
| The confirmation | The OCR of `03-recovered.png` reads *"Keyboard $upport is bafkl.on. / Typos as the othe switches."* — the same caption slot, with the key already released |
| The keyboard works | `key_k` (General Mapping's K → A) reaches the guest: `content_pipeline: usable menu` appears, i.e. the title left "PRESS (A) TO START". This is **not** the legacy MnK emulation — that driver is not installed on a boot whose keyboard gate was closed — so it proves the reopened gate's own path: the synthetic host device enumerates again, the filter runs, and General Mapping's key defaults do the rest |
| Alive | the process is still running at the end |

One observed save behaviour, **pre-existing from P7 and not introduced here**: a save through
`SaveProfile` re-renders the file's base keys, so the minimal scratch profile gains
`[launcher]`/`[window]`/`[launch]` at their model defaults (the same bytes appear in P7's
`out/gameplay-mapping/in-game/p7-live4/profile-13-after-tap.toml`). Every value the user had
(`mouse_ui_nav = false`) survived; the added sections are defaults of the same model the external
app wrote. P8b is where that renderer is either kept or narrowed, because it is the executable's
file format.

### 18.4 The in-song Controls arm, driven live (2026-10-18)

`pwsh -NoProfile -File scripts\acceptance\acceptance_controls_in_song.ps1 -Label p8a-in-song3` — **23 steps, 0
failures**, base game, `--mnk_mode=1`, an empty DLC library, release build. Evidence:
`out/gameplay-mapping/in-game/p8a-in-song3/` (log, argv, `screens.txt`, `capture-lines.txt`) and
`p8a-in-song3-shots/`; the same arm re-ran on the final binary as `p8a-in-song4` (23 steps, 0
failures).

| Step | Measurement |
| --- | --- |
| Into a song | the P3/P7 route (title → song list → loading → `game_screen`); the pause shot OCRs as `GAME PAUSED` with rows Resume Game, Help & Options, Achievements, Restart, Quit Song, Main Menu, Exit Game |
| Pause → Help & Options | row 1 (clicked by the host's own logged bounds) opens **our** `settings_pause_screen` - retail's `pause_options` case now jumps to the merged root's pause twin |
| Root → Controls | row 1 (`pause_controls`) opens `settings_controls_pause_screen`; no focus-switch fault, which is the P5b failure mode the reroute had to avoid |
| Input Types | opens `settings_input_types_pause_screen`; Back returns to the Controls page |
| A bind page | Controls → General Mapping → A Button → Assign opens `settings_bind_general_a_pause_screen` and then `settings_listen_pause_screen` |
| Cancel in-song | a 2 s hold of B leaves the dialog for the bind page (the row is not written) |
| Back to the song | three Backs reach the in-song root, one more reaches `game_screen` with the pause panel still up, and B on `pause.lst` is retail's own resume: `screen=game_screen panel=game_panel` |
| Faults | none - the log carries no `access violation`/`Unhandled guest`, and the process is alive afterwards |

Two harness iterations preceded the pass and are kept as the measurement rather than deleted:
`p8a-in-song` (one `lstick_down` tap can travel several rows, so it landed on Exit Game; and
`key_b` is not a `drive_ui` name - B is `b`) and `p8a-in-song2` (the General Mapping branch needs
**three** Backs from the bind page: it has no Controller page in between). Both left their own
evidence directories.

### 18.5 Parity verification (§17.1 against the build)

Every destination the inventory names is a screen this build generates, and every row it names is
declared on the page it says. The check dumps the product's own definitions with
`rb_blitz_settings_screen_tests.exe dump-def <screen|panel>` (the panel body is where rows live)
and asserts the name is present: **23 screens and 21 named rows, 0 missing** on the 2026-10-18
build. The `settings_screen` suite independently pins that every panel and destination an authored
tree names is one the payload provides and that every page has an in-song twin.

| Inventory row | Destination confirmed |
| --- | --- |
| `launch.target` | `settings_general_screen` → row `settings_target` → `settings_target_screen` |
| `user_data_root`, `dlc_root` | installer wizard only (no in-game row by design) |
| `enhancements_dlc_cache` | `settings_dlc_screen` → `settings_dlc_cache` |
| `dlc_scan_threads` | `settings_dlc_screen` → `settings_dlc_threads` |
| `enhancements_menu_dlc_songs` | `settings_dlc_screen` → `settings_dlc_menu_songs` |
| `enhancements_menu_dlc_song_count` | retired (P10); reported as ignored |
| `enhancements_hide_menu_options` / `enhancements_hidden_menu_options` | `settings_interface_screen` → `settings_hide_items_screen` → `settings_main_menu_screen` (`settings_mm_master`, `settings_mm_dlc`, …) |
| `enhancements_rename_mod_settings` | retired (P10, one fixed retail label) |
| `enhancements_skip_offline_dialog` | `settings_hide_items_screen` → `settings_offline` |
| `resolution_scale` | `settings_display_screen` → `settings_resolution` |
| `fullscreen` | `settings_display_screen` → `settings_display` |
| `vsync` | `settings_display_screen` → `settings_vsync` |
| `gpu_backend` | `settings_video_screen` → `settings_renderer` |
| `swap_post_effect`, `native_2x_msaa` | `settings_graphics_screen` → `settings_aa` → `settings_aa_screen` |
| `anisotropic_override` | `settings_graphics_screen` → `settings_filtering` |
| `present_letterbox` | no in-game row by design (the Interface row edits the payload's own `interface.letterbox`; the host cvar stays `rb_blitz.toml`/CLI) |
| `present_safe_area_x/y`, `present_allow_overscan_cutoff`, `present_dither`, `audio_mute`, `audio_maxqframes` | host-only developer rows, profile-carried (`kHostOnlyCvarAllowlist`); the player-facing equivalents are the Interface/Video rows and retail's Audio page |
| `monitor` | obsolete app-window geometry; the game fits its one window (`src/settings/window_policy.*`) |
| `mouse_ui_nav`, `keyboard_support` | `settings_input_types_screen` → `input.mouse_support` / `input.keyboard_support` |
| Controller tab's bespoke UI (three tables, capture, reset) | `settings_controls_screen` → `settings_general_mapping_screen` / `settings_gameplay_mapping_screen` (per-row Assign/Reset, table resets, listening dialog) |
| `[nav]` app-window scheme | obsolete app UI state; preserved in the profile, read by nothing after P8b |

### 18.6 Tests

- `ctest --test-dir out/build/win-amd64-debug` (the Vulkan-off tree): **41/41 pass**, 2026-10-18.
- `input_gates` grew from 151 to **276 checks** (the six recovery cases above).
- The release build (`cmake --preset win-amd64-release` + `--build`) is green; it is the binary
  both live arms ran.

### 18.7 What P8a does not claim

- **No physical pad.** The recovery's pad case ("a connected pad means no recovery") is a unit
  case; no pad exists on this machine, so the live arm had to run with `--input_backend=none`.
- **A locked switch refused live** is unit-tested and code-inspected (`kRefused` logs the reason
  and claims nothing), not driven: it needs a `--no-keyboard_support` command line, which is
  itself the lock.
- **The in-song arm ran on the base game**, not the Ultimate payload; the screens and the pause
  reroute are payload-independent, but an Ultimate in-song boot is not measured.
- **A pad capture, a pad hold as the cancel gesture and stick-direction capture in-song** stay
  unit-tested (no pad).
- **P8b's packaging, installer and profile-format work is untouched** by this pass, as §17.5
  requires.

## 19. P8b evidence — retiring the executable (2026-10-19)

**P8b landed. The plan is finished.** The external Controller Settings executable, its target,
its schema, its tests and its two harnesses are gone; the build and the installer produce, verify
and launch `rb_blitz.exe` alone, and every player setting is an in-game Help & Options row. This
section records what changed, the measurements taken on this machine, and — plainly — the legs
that were not run.

### 19.1 What landed

| P8b item | Where it landed | Evidence |
| --- | --- | --- |
| The two shared suites keep their checks under game-owned names | `git mv tests/controller_settings_profile_tests.cpp tests/profile_tests.cpp`; `git mv tests/controller_settings_remap_tests.cpp tests/profile_remap_tests.cpp`. Registered in the root `CMakeLists.txt` as `profile` (`rb_blitz_profile_tests`) and `profile_remap` (`rb_blitz_profile_remap_tests`); the checks are unchanged | `ctest -N` lists both; both pass in 37/37 (§19.2) |
| The application deleted | `controller-settings/` in full (target, `main.cpp`, the `.rc`, `config/settings.toml`, `src/`, `tools/`, `README.md`), the app-only tests (`controller_settings_block`, `_general`, `_help`, `_keys`, `_launch`, `_pad_nav`, `_session`), the app-only scripts (`capture_controller_settings.ps1`, `acceptance_controller_settings.ps1`), and `add_subdirectory(controller-settings)` | `git status` shows 57 tracked files deleted from `controller-settings/`; the release tree no longer has the target (§19.2) |
| The payload is one executable | `installer/tools/make_payload.ps1`'s `$wanted` lost its entry and `-ControllerSettingsDir`; `payload_provenance.ps1`'s `Get-PayloadTreeFiles` lost it too and `Test-PayloadSnapshotCurrent` lost the directory parameter; `installer/src/install.h`'s `kPayloadExecutables` is `{kRuntimeExeName}` | a fresh snapshot is 8 files / 59.0 MiB (§19.3) and the install manifest says `executables = ["rb_blitz.exe"]` (§19.4) |
| The installer stops offering/launching it | `setup.iss` lost `ControllerSettingsExeName`, the *Open Controller Settings* finish radio and its handler, and the `RUNATEND=controller`/`launcher` values; the finish page is `Launch Rock Band Blitz` / `Do nothing`; `build.ps1` lost `-SkipControllerSettings`/`-ControllerSettingsTarget` and the app build step (the steps renumbered 1-4) | `installer/build.ps1` ran end to end: updater and setup compiled, `RockBandBlitzSetup-0.1.0.exe` = 24,134,728 bytes, sha256 `139eb6977ea7ec74ccc7ed40a1a8a2fdccce43a269549f21a589645dadefcbad` (§19.3) |
| An upgrade removes the obsolete binary and shortcuts | a narrow `[InstallDelete]` (exact paths only): `{app}\rb_blitz_controller_settings.exe` and the `Rock Band Blitz Controller Settings` Start-menu/desktop `.lnk`s; `[UninstallDelete]` names the same binary for an install that is uninstalled without upgrading | driven live: a stale copy in the install folder is gone after a reinstall (§19.4); `installer_tests` asserts the section and the exact paths |
| Profiles keep working | `launcher.toml` remains the game's input profile (P1/P7 tables); `RBBLITZ_CONTROLLER_SETTINGS_PROFILE`, `settings_dir.txt` and the `rb_blitz_controller_settings.portable` marker stay honoured in `src/profile/profile_path.{h,cpp}`; the host-only rows stay in `kHostOnlyCvarAllowlist` | `profile`/`profile_remap`/`settings_migration` tests pass; the installer's legacy-profile prefill test is unchanged and passes |
| Documentation | `README.md`, `installer/README.md` and `installer/README.md`'s options, `docs/settings/{plan,contracts,menu,README}.md`, `docs/settings/status.md`, `docs/engine/{toggles,input-flow,main-menu}.md`, `docs/reference/known-issues.md`, `docs/guides/{build-and-run,distributable,dlc}.md`, `.github/copilot-instructions.md`, the in-game-settings skill, the CI step name and the distribution audit | `check_docs.py` 0 errors (§19.6) |

### 19.2 Build and test

| Command | Result |
| --- | --- |
| `cmake --build out/build/win-amd64-debug` (the Vulkan-off, `BUILD_TESTING=ON` tree) | green |
| `ctest --test-dir out/build/win-amd64-debug` | **37/37 pass** in 21.92 s, 2026-10-19 (41/41 before P8b: four app-only tests removed, two renamed) |
| `cmake --preset win-amd64-release` + `cmake --build --preset win-amd64-release` | green; `rb_blitz.exe` linked; no settings target remains in the tree's build files |
| `cmake --build --preset installer-release` + `ctest --preset installer-release` | **419 checks, 0 failed** (the new upgrade-cleanup case included) |

### 19.3 The payload and the product

`installer/tools/make_payload.ps1 -Clean` wrote **8 files, 59.0 MiB**: `rb_blitz.exe`,
`rexruntime.dll`, `rexgpu-xenos.dll`, the four Visual C++ runtime DLLs and `vulkan-1.dll`, plus
`payload-manifest.toml`. There is no `rb_blitz_controller_settings.exe` in the list and none in
the snapshot.

`installer/build.ps1` then built the updater (6,096,182 bytes) and the setup executable:
`installer/out/dist/RockBandBlitzSetup-0.1.0.exe`, **24,134,728 bytes** (23.0 MiB), sha256
`139eb6977ea7ec74ccc7ed40a1a8a2fdccce43a269549f21a589645dadefcbad`, commit
`d120dbfd00b06500ee08239b9afef7c149b1e5bc` — rebuilt once more after the last `setup.iss`
edit, so the published artifact matches the sources in the tree. `scripts/setup/audit_distributable.ps1` is **7/7 pass**:
inventory "9 files, allow-list exactly, manifest agrees", no retail or mod data, no credential,
no symbol table, no build-machine path in 17 shipped files, 356 tracked files checked. Its
allow-list parser now admits `vulkan-1.dll` exactly when the snapshot's manifest records a
Vulkan build — the loader is added to `$wanted` dynamically, so the literal list never named it
and the audit previously failed on every Vulkan payload.

### 19.4 Install, upgrade and launch, driven live

All under `out/p8b-install/` (gitignored), 2026-10-19:

| Arm | Measurement |
| --- | --- |
| **Fresh install** | `RockBandBlitzSetup-0.1.0.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CURRENTUSER /DIR=<app> /GAMEMETHOD=folder /GAMEFOLDER=<checkout>\game /ULTIMATESOURCE=none /RUNATEND=none` exited **0**. The installed folder holds `rb_blitz.exe`, the DLLs, the helper, `payload-manifest.toml`, `paths.toml`, the manifests and the uninstaller — **no `rb_blitz_controller_settings.exe`**. `install-manifest.toml` line 19: `executables = ["rb_blitz.exe"]` |
| **Upgrade over a pre-P8b folder** | a dummy `rb_blitz_controller_settings.exe` was placed in the installed folder and the same setup was run again; it exited **0**, the stale binary was **gone** (the `[InstallDelete]` entry), and the manifest again listed one executable. The user's `paths.toml`/`launcher.toml` were not touched |
| **The installed game launches directly** | the installed `rb_blitz.exe` booted with `--game_data_root=<app>\game`, a scratch `--launcher_profile` and `--input_backend=none`: the log carries `gameplay mapping: keyboard_support=on (default) mouse_ui_nav=on (default) gameplay_mapping_controller=off (default) gameplay_mapping_keyboard_mouse=on (default)` and `gameplay mapping: direct dispatch on (plan P3)`, and ends with `settings_boot: presented menu frame; graphics marked last-known-good` at 10:39:26 — the game and its input store run from the install folder with no second process |
| **The retired value is refused** | the same silent install with `/RUNATEND=controller` exited **7** and created no install folder: `RunAtEndProblem` refuses the value in `PrepareToInstall`, and the wizard's own parameter list says `game`/`none` |

### 19.5 What P8b does not claim

- **The wizard's finish page was not photographed.** The silent leg above proves the parameter
  path (`/RUNATEND` validates `game`/`none`, refuses `controller`) and the script compiles with
  two radios; no interactive install was driven to look at them. `installer_tests` pins the
  script's shape, not a window.
- **The obsolete shortcut deletion was not driven live.** The dummy-binary arm proves the
  `[InstallDelete]` mechanism in the install folder; the two `.lnk` entries point at the exact
  pre-2026-10-14 names and were not re-created by hand in this pass. A machine that installed
  before 2026-10-14 and never since is the only one that can carry them.
- **No full song was played from the installed copy.** The boot reached the menu frame and the
  input store's log lines; the gameplay arms remain P0/P3/P7/P8a's, whose binary is the same
  game build.
- **A physical pad still has no live arm on this machine** (P0/P2/P3/P8a's residual).
- **The audit's `vulkan-1.dll` rule is new here.** It is the fix for a pre-existing audit
  failure on every Vulkan payload, not a P8b regression; the 7/7 run is the measurement.
- **The plan's §1-§18 links to `controller-settings/` files.** Those files are gone, so the
  historical links are listed in
  [`.github/skills/documentation/references/known-broken-links.txt`](../../../.github/skills/documentation/references/known-broken-links.txt)
  rather than rewritten: the tables are the 2026-10-17/18 source review, and deleting a path
  from a measurement would lose what the review was of.

### 19.6 Documentation

`python .github/skills/documentation/scripts/check_docs.py` → **0 errors**, 2026-10-19 (the
known-broken allowlist carries the retired paths). The plan moved from `plans/in-progress/` to
`plans/finished/` with `git mv` and `move_docs.py` re-pointed every reference (the docs skill's
procedure), and `docs/README.md`'s Plans table names it as finished.
