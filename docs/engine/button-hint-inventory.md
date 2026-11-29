# Guest action-hint routes (Controller Layout P10)

Status: known guest-owned actionable hint routes have code and generated-record
coverage as of 2026-11-05. Main-menu footer, loading Confirm, and prior image
checks have owner acceptance. Authorized autonomous D3D12 runs captured default
and rebound splash, menu, Help, Song Select, loading, tutorial, audio calibration,
pause, results and store hints. The 2026-11-05 local screenshot index (`out/button-schemes/p10-live-20261105/README.md`)
names each observed result and each route the offline run could not prove.

This inventory distinguishes the *action* a hint promises from the button character
currently drawn. The effective Interface Mapping owns menu, pause and dialog
actions; Gameplay Mapping owns song actions. `input::icons::First` selects the
first usable source by the active device's fallback order. The shared `InlineHelp`
footer now consumes it. The mapping rows use `input_icon_rows::Build` and are P9, not
evidence that ordinary hints are correct.

| Surface and action | Guest route measured in the installed Xbox content | Current P10 state |
| --- | --- | --- |
| Menu and Help & Options footer actions | The authored settings panels in `src/ui/settings_screen.cpp` use the native guest list and `kAction_*` handlers. The owner trace measured visible Confirm/Cancel `InlineHelp` labels and action IDs. | The owner confirmed default main-menu footer icons and Y after rebinding Confirm, then reported the remaining main-menu live checks working as well. The shared footer route uses a private early-glyph font scene and numbered alternate style. Other panels still need explicit checks. |
| Song Select footer | `song_select_panel` calls `InlineHelp.ihp set_action_token` for at least `kAction_ShellOption`; its other cases and visibility vary with state. | The autonomous capture shows Enter Select, Esc Back, Space Help & Options and Y Shortcuts. Replacing Confirm with H refreshed Select on Song Select and its song detail without a restart. Other action rebinds are not captured. |
| Inbox footer | `ui/inbox/gen/inbox.dtb` has an `update_inline_help` method that clears Confirm, Cancel, Start, Option and ShellOption, then conditionally sets them. | Shared remap-aware renderer is implemented; Inbox-specific image and refresh behavior remain unverified. |
| Recommendations and Challenge footers | Their installed DTBs assign Confirm to `inline_help_continue`, `store_offer` or `challenge_play_song`, and Option to `rec_option_prev_audio`; the Challenge panel uses `challenge_help.ihp`. | Same action-token seam, with distinct `InlineHelp` object names and state-dependent captions. |
| Leaderboards, store and upsell footers | Installed DTBs assign actions to `InlineHelp_leaderboards.ihp`, `cancel.ihp`, `store.ihp` and `InlineHelp.ihp`. The leaderboard ShellOption caption can be a variable token. | RhythmVerse, Recently Added and a store detail displayed H Select after Confirm rebound. The actual leaderboard and upsell content were unavailable; the offline leaderboard gate was captured. |
| Pause and results footers | The pause DTB handles `kAction_Cancel`, `kAction_ViewModify` and `kAction_Start`. Results DTBs include `set_action_token` calls through an expression that finds `InlineHelp.ihp` in `results_shared_panel`; a simple named-object search misses these. | A full One Week run showed H Select on Pause, H Continue on the score page, and H Continue / Esc Back on the offline Rock Central notice. The native Quit Song confirmation and return to Song Select also rendered. Other results states remain unverified. |
| Loading screen, begin song (Confirm or Start) | `loading.lbl` uses locale key `loading_press_button`, whose English text is `PRESS <alt1>A</alt1>TO BEGIN`. The loading screen accepts Confirm or Start after load completion; the label is filled on enter. | Advertises Interface Confirm, the action represented by the retail A; Start remains an accepted alternative. The prompt's alternate font and six locale strings now use Confirm's private glyph tile. The loading UI handler publishes binding and family changes. Generated-record checks pass; the owner reported the visual result good on 2026-11-02. |
| Splash start screen | `splash_panel.BUTTON_DOWN_MSG` in installed `ui/splash/gen/splash.dtb` accepts `kAction_Start` in its `start` state. The native mouse route also starts this screen with a left-click Accept pulse. The scene's start label uses `splash_press_start` (`PRESS <alt1>A</alt1> TO START`) and has its own `buttons.milo` font reference. | The generated label scene uses `inline_help_icons.milo`, and all six locales use a splash-specific glyph 0x80. Its atlas tile shows the effective Interface Start binding for keyboard and controller, and left click for mouse. Other Start hints keep their existing tile. The native menu poll publishes this tile while the splash panel is active, before any button press. Host checks cover the generated record and source selection; the mouse appearance awaits a live check. |
| Loading tip 03, deploy power-up | `loading.dtb` sends a chosen `loading_tip_*` token to `tip.lbl` through `set_dynamic_controller_token`. The installed `tip.lbl` scene record starts with `loading_tip_01` and references `buttons.milo`; locale key `loading_tip_03` spells `<alt>X</alt>`. | The generated tip font now references `inline_help_icons.milo`; the six locale records replace only this tip's X with private glyph 0x86. The loading UI hook publishes `First(view, Gameplay::Powerup)` into its own atlas tile. Host record checks cover the route; on-screen appearance and refresh still need owner acceptance. |
| Tutorial note/track/power-up instructions | The tutorial locale uses `{string:lane0_swing_token}`, `{string:track_up_token}` and `{string:powerup_token}` in its goal text. `config/gen/beatmatch_controller.dtb` maps five action tokens to `controls_*` keys in each of four presets. `track/gen/hud.milo_xbox` owns `tutorial_instructions.lbl` and `remedial_help.lbl`. | Replacing Gameplay First Note with J changed the note row, tutorial entry and in-song goal to J while Interface Confirm stayed Enter. Power-up and remedial help still lack live images. |
| Calibration instructions and button art | `cal_audio_desc_pad` and `cal_video_desc_pad` say to press `<alt1>A</alt1>`. Installed `calibration.dtb` routes `cal_auto_panel.BUTTON_DOWN_MSG` in its init state through `kAction_Confirm`; calibration then owns its own processing state. `cal_auto.milo` has separate released/pressed Xbox A and PS3 Cross 256×256 textures. The two small side buttons are separate `green02.lbl` and `green1.lbl` labels under `cal_metronome.grp`; both still referenced the retail button font. | The instruction glyph and side labels now use Interface Confirm's live icon tile. On touch, the localized audio/video instruction replaces the button phrase with a screen tap, preserving the timing cue; physical input restores the original wording (2026-11-19). The four guest textures take the active Confirm source's calibration image pair and refresh when the binding, input family, or layout changes. PlayStation 3 with `pad:a` reuses the game's original PS3 pair. The release build and host tests pass; the owner will check live appearance. Manual video calibration is reachable but has no button instruction. The automatic video stage follows a successful audio timing measurement, which the unattended run did not achieve. |
| In-song Continue prompt | `press_start_to_continue` is the default token for a tutorial label in `track/gen/hud.milo_xbox`, absent from direct UI DTB calls. The gameplay input path sends Gameplay Pause as the native Start bit in a song. | The original locale used glyph 0x8C while the font assigns Gameplay Pause 0x8D. After correction, the in-song tutorial showed Esc and pressing Esc advanced it. Rebound refresh remains open. |
| Other inline glyph strings | The English locale has action text in `active_description`, `autoplay_desc`, `grenade_desc`, `jackpot_desc`, `overdrive_desc`, `plasma_desc`, `ripple_desc`, `error_return_button`, and account-link keys. `loading_tip_58` mentions old Typewriter controls as historical advice. | Power-up descriptions in Loading and Power-up Select now use Gameplay Power-up's glyph and patched label fonts. `error_return_button` and all three account-link email-entry variants use Interface Confirm's glyph and the corresponding scene font. Six-locale record checks pass; live appearance needs owner acceptance. `loading_tip_58` remains historical advice. |

## Clickable footer legends (2026-11-16)

Mouse left-clicks and menu touch presses on a drawn `InlineHelp` legend send
that legend's native action (Confirm, Cancel, Option, Start, ViewModify,
PageDown or ShellOption). Both the icon and caption use the guest label's
projected text rectangle. The action bypasses source rebinding and uses the
existing pad pulse/release queue; it acts on the current selection without
requiring the pointer to be over a list row. This is always enabled, including
with retail controller artwork, and adds no interface setting or drawing.

Only labels drawn in the preceding UI frame in the same screen/focus context
are targets. Transparent, cleared and retired legends cannot retain a target.
Clicks outside these rectangles, right-click Back, wheel scrolling and gameplay
touch gestures retain their existing paths. `native_mouse` host tests cover
block boundaries, gaps, stale geometry and delivery of every supported action.
The owner's iOS check found the first implementation did not respond to footer
taps. Capture now runs directly from `InlineHelp::DrawShowing` using its own
full label pointers and action records after it assigns the final transforms;
it no longer relies on matching nested UILabel draw receivers. The host suite
also checks the guest's parallel action/label arrays. Bounded target and miss
records in the normal log expose the geometry on device.

The wired-device log from the owner's 16:18 session identified the remaining
fault: Back taps arrived around `(0.30, 0.90)`, while all four footer targets
were incorrectly centered at `(0.50, 0.50)`. `ProjectLabel` called `WorldXfm`
unconditionally. That function rebuilds from the local transform even when
the dirty byte is clear, replacing the temporary world matrix that InlineHelp
assigned for drawing. Capture now follows the guest's draw rule: use the cached
world matrix at transformable +72 when +189 is clear, and evaluate only when
dirty. The regression test asserts that clean footer placement never calls the
evaluator. Device evidence is retained locally in
`out/ios/footer-touch-20261116/game-before-fix.log`. Live mouse and on-device
touch acceptance of the transform correction are still pending.

Dialog controls use the same pointer path. The song library's Shortcuts focus
owns `shortcuts.lst` and `pop_up_help.ihp`, so its rows and Select/Close legends
are targets while the background footer and header are excluded. The error,
search, download and library-management popup panels own their own input scope.
Their drawn `continue.lbl` prompts supply action spans from the normal native
UTF-16 layout's cumulative advances (`8229FD60`, scoped by `UILabel::SetText`
at `824BC7D0`). A single Cancel/Close prompt uses its entire text rectangle;
multiple actions such as Refresh/Close or Delete/Cancel keep separate measured
regions and an inert gap. No additional layout calls, widgets or overlays are
introduced. Panel changes clear queued presses even when both panels have no
focused list. Host tests cover action spans, modal ownership and panel boundaries;
live dialog mouse/touch acceptance is pending.

## iOS touch HUD (2026-11-16)

The animated in-song X reminder belongs to `track/gen/hud.milo_xbox`:
`remedial_help.grp` owns `help_bg.mesh` and the two lane-switch arrows;
`remedial_help.lbl` is drawn separately and inherits that group's transform.
`help_bg_change.anim` selects `help_bg_powerup.tex` for the circular background,
and `help_powerup.anim` pulses the label's scale. The native remedial Flow owns
when the reminder appears and disappears.

`input_font::PrepareTouchHud` derives a pause group from these installed records
on iOS. It copies the circular background material, adds two pale guest mesh
bars, and copies the power-up pulse into a PropAnim targeting their group.
The generated `game_screen.enter` starts that animation with the guest's own
`animate (loop 0 480)` route. `hud.grp` draws it; ImGui no longer draws pause.
No retail art is checked into the project.

The pause circle is dark translucent gray, with a pale blue-white symbol.
Pause starts immediately inside the safe left margin; no authored blank slot
precedes it. The generated HUD adds only Pause; power-up deployment uses the
title's existing ready icon on the lane. The native remedial reminder retains
its original flow, placement, glyph, and animation.

The shiny power-up icon below the lane accepts a left mouse click or a direct
touch on every platform, including desktop touchscreens. Its native
`powerup.grp` draw supplies the visibility signal. When the scene mesh projects
outside the frame, the hit area uses the icon's position under the active lane
and scales with the presented viewport height. Targets expire after 100 ms.
Letterboxing, overscan, and safe-area presentation use the native menu
conversion. The mouse cursor is shown while a ready lane target is available.

Press and release inside the original icon bounds dispatch the same native
Power-up action pair as motion and controller deployment. The pointer is
consumed before mouse gameplay bindings or touch note gestures see it. Dragging
off, losing readiness/focus, pausing, or cancelling prevents deployment. Hiding
the optional pause button or choosing Motion Deploy: None keeps the lane target
available; no extra power-up button is generated beside Pause.

Help & Options → Controls now contains Calibration, Controller & Keyboard,
and Touch. Controller & Keyboard contains Layout, Controller Presets, Menu
Bindings, and Gameplay Bindings. On mobile, Touch contains `Pause Button: On/Off`,
`Lane Swipe: Inverted/Normal`, and `Motion Deploy: Tilt/Shake/None`;
`controller.touch_buttons` defaults to On, persists in the settings file, and
applies immediately. Off hides Pause during touch play while
preserving touch input. Desktop releases omit the empty Touch branch. Both
settings contexts carry the hierarchy and their corresponding Back routes.
`controller.touch_lane_swipe` defaults to `inverted` and applies immediately;
`normal` moves lanes in the swipe direction. Mobile releases also default
`interface.hide_exit_game` to true. Main Menu → Other Shortcuts can restore Exit
Game after a restart; desktop defaults keep it visible.

`controller.touch_motion_deploy` defaults to `tilt`, persists, and applies immediately.
Tilt uses SDL's iOS CoreMotion accelerometer to recognize a quick forward wrist
rotation: tip the top edge away so the screen moves toward face-up. After a
150 ms stable baseline, the filtered pitch must advance up to 22 degrees,
completing within 450 ms of a 6-degree onset and lasting at least 80 ms.
The threshold is reduced when the screen is already tilted toward face-up.
Samples outside 0.8–1.2 g are skipped. Sideways roll, backward tilts, and
gradual grip changes do not deploy. Return within 8 degrees of the playing angle
for 150 ms and wait one second before another deployment. Pitch is independent
of the portrait or landscape sensor axes.

`shake` accepts a light flick in any direction above 8 m/s² after gravity
filtering (previously 12 m/s²), with a one-second cooldown and a quiet sample
below 4 m/s² to rearm. `none` disables motion deployment; touch targets remain
available. The retired `controller.touch_shake_deploy = false` inherits `none`
until a new mode is saved; true inherits `tilt`. Explicit new modes take priority.
Restoring the default removes the retired switch too.

Samples are gated by foreground, focus, active gameplay, touch as the active
device, modal/capture state, and the setting. The detector tracks the playing
angle before the meter is ready. Deployment still requires a ready power-up.
Pause, cancellation, and mode changes reset the detector. SDK patch 0081 enables the iOS sensor
subsystem. Host tests cover both motion recognizers, mode switching, mouse/touch lane targets,
generated settings requests, persistence, and legacy opt-outs. Physical gesture
feel, iOS builds, and Apple font caption measurements require device/macOS validation;
they have not been validated by the Windows host checks.

Generated-record checks, touch gesture checks, input-source checks, and settings
tests cover these routes. The owner verified the first pause render and then
requested the revised placement, color, and immediate ready state. Acceptance
of these revisions and resume stability is pending. The supplied stall log
ended after two same-size swapchain reconnections following an iOS resume,
without a fatal exception. SDK patch 0080 retains that swapchain; this addresses
the observed resume path, while the stall's precise cause remains unconfirmed.

## Evidence and next measurements

The static scan parsed all 65 installed `assets/game/360/ui/**/*.dtb` records
with the production `rb_blitz_loading_record_inspect` decoder. Direct
`set_action_token` calls occurred in Challenge, Inbox, Recommendations,
Song Leaderboards, Song Select, Store and Upsell. Results Hub also calls
`set_action_token` through a `results_shared_panel` object lookup. This scan
does not cover native C++ calls or scene object properties, so absence of a
call in a DTB is not evidence that its footer is absent.

On 2026-11-04, a read-only scan of all 671 installed Milo scenes found the
remaining locale-key callers in the track HUD, calibration, error, loading,
power-up selection and account-link scenes. The generated record check now
passes 558 assertions across six locales, four native tutorial preset tables
and the measured scene font references. `UIManager::Poll` checks one effective
input snapshot each UI frame and publishes the hint tiles when its signature
changes; the signature includes binding, device and layout revisions.
The shared `InlineHelp` hook applies to every guest footer instance that uses
one of the nonempty action characters in `ui_objects.dtb`; panel-specific
visibility and captions still require owner-run observation.

- `out/_swap/inbox_retail.tree.txt`: `update_inline_help` and its
  `InlineHelp.ihp` action-token calls. The decoded tree is local, ignored
  evidence from the installed record; the tracked explanation is also in
  [messages.md](messages.md) §4.
- `out/_swap/song_select.tree.txt`: action-token calls in the song-select panel.
- `out/_swap/ui_objects.tree.txt`: the fixed `InlineHelp` joypad
  `action_chars` table. This is the likely shared footer character seam, not
  yet a demonstrated safe live-write target.
- `ui/resource/inline_help/gen/default.milo_xbox`: its installed scene's
  string table references `text.lbl`, Pentatonic and `buttons.milo`. The
  footer therefore has a distinct scene/font route from P9's mapping-list
  `input_icons.milo`; sharing P9 image tiles would require an explicit font
  and publication design, not just a change to `action_chars`.
- `out/_swap/locale.tree.txt`: `inline_help_fmt`, `inline_help_*`,
  `loading_press_button`, calibration descriptions and gameplay tips.
  [loading-cancel.md](loading-cancel.md) §1 identifies the loading label and
  its Confirm-or-Start handler.
- `src/input/input_icons.{h,cpp}`: `CaptureActive` and `First` provide the
  effective source and art; `src/ui/input_icon_rows.cpp` demonstrates the guest
  font atlas route for mapping rows only.

The static `InlineHelp::DrawShowing` body (`0x824D85E8` in the pinned
recompiled image) walks two parallel arrays: one 28-byte entry per displayed
action and one pointer per `UILabel`. It invokes each label's draw method; it
does not itself resolve a binding or compose a character. The action entries
and label update method were pinned by the trace and the update path below.
The owner's `RB_BLITZ_P10_TRACE=1` run in
`out/build/win-amd64-release/logs/rb_blitz_470.log` recorded visible footer
entries with action IDs 1 (Confirm) and 2 (Cancel), each paired with its own
label pointer. The recompiled `InlineHelp::UpdateLabels` at `0x824D9330`
iterates the same 28-byte entries and calls the formatter at `0x824D8FF0`
with the label, the action character and the caption. The locale format is
`<alt>%s</alt> %s`; the installed inline-help scene's second font is
`buttons.milo`. This confirms the action-aware label seam.

`src/hooks/action_hint_probe.cpp` now maps the measured action IDs through
the `ui_objects.dtb` action-character table, resolves each target with
`input::icons::Hint`, and refreshes already-visible footer labels when the
effective-input or last-device/layout revision changes. The generated payload
points the inline-help scene's button style at `inline_help_icons.milo`; the
texture provider reserves 16 private image slots for those actions while P9
rows retain their accepted glyph codes. Unknown actions keep
their original guest formatting. The bounded `p10_trace` output remains
available for the owner-run visual check.

As of 2026-11-06, action hints distinguish mouse clicks from keyboard presses.
For each action they prefer controller/key/mouse, key/mouse/controller, or
mouse/key/controller art according to the last physical input, skipping sources
whose art is unsupported. Gameplay hints can fall back across both mapping
tables. Native menu left and right clicks are represented as Confirm and Back
hint choices without adding those clicks to General Mapping rows. A square
with a slash is drawn when no source can supply an image. The release build and
host input tests pass; live appearance has not been checked for this change.

The owner checked the first build in both retail and Xbox Series layouts,
including a Y rebound: captions remained but icons were blank. A second build
with high private glyph codes also remained blank. Logs `rb_blitz_475.log` and
`rb_blitz_476.log` prove that the footer formatter received F2/F3 and the GPU
composed all 180 atlas slots, so the failure lies after those steps. The
installed locale's `inline_help_fmt` uses `<alt>` whereas P9's proven private
font uses `<alt1>`. All six installed locales carry the same format. The new
generated records change that format to `<alt1>%s</alt1> %s`, point the footer
scene at a separate `inline_help_icons.milo`, and alias early private glyph
codes to the reserved footer atlas slots. This keeps P9 row glyphs stable and
avoids relying on unproven high codepoint rendering in this label style.
`rb_blitz_menu_payload_tests check-p10-records` passed 309 checks against the
installed Xbox assets, including the generated locale and scene references.
In `rb_blitz_477.log`, the latest owner run formatted Confirm/Cancel with early
glyphs 0x81/0x82 and composed 180 atlas slots, including footer tiles 102/103.
The owner confirmed that default main-menu footer icons now appear and Confirm
shows Y after rebinding. In a follow-up to the same-screen refresh and active-family
checks, the owner reported that these work as well; the trace records repeated
active-family and binding-revision changes. This is main-menu evidence only.
The later localized routes in the table have host checks, with their live
appearance still awaiting owner acceptance.

On 2026-11-02, a screenshot showed the footer keycaps still soft after changing
the resampler. The shared 1024-pixel font atlas had reduced every icon to a
32-pixel tile. The footer's 15 reserved tiles now use 48-pixel images in 50-pixel
font cells; the 165 mapping-row tiles use 32-pixel images in 34-pixel cells below
them. The footer scene has its own 50-pixel cell dimensions and UVs, while the
mapping font keeps its separate 34-pixel dimensions. The generated-record check
verifies both scenes' glyph geometry, and the atlas test checks every tile's
gutter and preserves the retail texture blocks. A release build and host tests
pass. The owner's next screenshot showed soft `Enter` and `Esc` keycaps in both
the mapping rows and footer. A later attempt to replace these with generated
keycaps changed the appearance without authorization and was reverted. The
original package images remain in use; the rendering blur still needs a fix.

The first 2048-square attempt kept the retail texture names and bitmap source
path. The owner's next screenshot showed `8` and `9` in the footer and font
fragments in mapping rows. `rb_blitz_484.log` had no private-font texture match:
the guest continued sampling the retail Pentatonic texture at the new UVs.
The copied scene now gives its Tex, Mat and bitmap source records separate
equal-length names, while retaining the font links. Its 2048 texture has
64-pixel mapping icons and 96-pixel footer icons. The coordinates are exactly
twice the proven 1024 atlas layout; if the guest still aliases the copied
texture, the runtime also composes the original 32/48-pixel icons into the
retail font's unused band at the same normalized UVs. Tests verify the new
scene's dimensions, both font geometries, and that the retail fallback keeps
the original text blocks. On 2026-11-02 the owner confirmed the latest footer
and mapping-row appearance looks good. The private-texture upload path is still
inferred from host checks; the visual result is accepted.

The next P10 route is `loading.lbl`. The installed loading scene carries five
`buttons.milo` font references: three earlier labels, the begin prompt, and
the rotating tip. Its `loading_press_button` token precedes only the prompt's
reference. The generated scene changes that one reference to
`inline_help_icons.milo`, the same private action-hint font the footer uses,
and each installed locale replaces
the retail A inside `<alt1>` with the private Confirm glyph. The guest still
owns the prompt's text, placement, visibility and Confirm-or-Start handler.
When Controller Layout is disabled, the generated records keep the retail A
and the original loading scene.
The loading-screen UI message hook publishes Confirm's first effective source
when bindings, family or layout change. The release build and generated-record
check pass across all six installed locales. On 2026-11-02 the owner reported
the loading prompt looks good, and identified a separate Space/Search conflict:
the SDK's legacy MnK default also bound Space to A. With a present profile,
the input filter now feeds General Mapping the physical pad and raw key events,
so Space follows Interface Mapping's Start/Search binding alone. The owner
confirmed the Search behavior on 2026-11-02. The same screenshot exposed a
retail-layout Search hint using the Xbox Series Start image. Retail Start/Back
now resolve to the installed Xbox 360 sheet's arrow glyphs; the owner accepted
that image on 2026-11-02. Release builds and the focused input and icon tests pass.

`rb_blitz_488.log`, `rb_blitz_490.log`, and `rb_blitz_492.log` ended at the
same guest allocator null read shortly after a song exit, with Xbox Series
active. The `492` bitmap trace places the failing 1 MiB request in the retail
`rays.tex` texture, after repeated screen loads. Both private font scenes had
loaded 2048-square guest bitmaps even though this run rendered icons through
the retail 1024-square fallback. The scenes now retain 1024-square guest
bitmaps with distinct resource names; their UVs still select the same fallback
pixels. The host's 2048-square composition is downsampled to 1024 for both
private textures and the retail font. This removes 8.4 MiB of resident guest
bitmap payload from the two scenes. The bitmap trace also records guest buffer
addresses and free-list totals on `rays.tex` loads to distinguish cumulative
leaks from fragmentation in the next live run. The loading scene uses the
footer's font directly instead of mounting a third scene.

**2026-11-02 pixel-scope revert.** `rb_blitz_494.log` ended in a guest access
violation (`read of guest 0x00000004`, `fault stage=outside ShellMusic`) after a
song exit on a build whose guest bitmap was already 1024. The crash cause is not
proven. The owner assessed that the larger atlas values were not the cause of
the soft keycaps and asked to return to the original pixel scope, deferring the
image-quality work to a later session. The 2048-square host composition and the
64-pixel mapping / 96-pixel footer tiles, as well as the earlier 48/50-pixel
footer tiles, are superseded by the original
1024-square geometry: 28 columns by seven rows of 36-pixel cells holding
32-pixel images from `kIconTop` 768, with the 15 reserved footer tiles in
physical slots 101..115. The host composes 1024 directly, the private guest
bitmap stays 1024, and `ComposeRetail` copies the icon band from the matching
mip level. Texture identity, separate glyph tables, the loading prompt and the
six-locale routes are unchanged. Release build and the focused `button_scheme`,
`button_scheme_fingerprints`, `menu_payload`, `input_bindings` and
`settings_screen` host suites pass; `check-p10-records` passes 397 checks. The
soft-image issue and live crash verification remain open.

**2026-11-02 heap-crash root cause.** `rb_blitz_495.log` names the failing step
rather than the atlas layout: the loading screen's 1,048,580-byte `rays.tex`
request finds 11,688,352 bytes free across 1,540 blocks but a largest block of
only 678,076, and the allocator's failure path then reads guest address 0x4.
Resolving the fault RIP against `rb_blitz.map` puts it at `sub_8246FA20 + 0x5FC`
(the guest heap allocator), called from `RndBitmap` (`sub_821FC8A8`) and
`RndTex::Load` (`sub_8220CCA8`). An earlier reading placed the fault in the
deleting-destructor adjustor `sub_824929C0`; that identification was wrong and is
superseded by the allocator frame. The same signature predates the dedicated
texture (`rb_blitz_467.log`) and occurred on 2026-10-26 (`rb_blitz_372.log`), so
the fragmentation is cumulative and not caused by the icon font. Two changes
remove the avoidable pressure and give the heap headroom:

- The mod's private texture identity is gone: the icon and hint scenes keep the
  retail Pentatonic texture bytes and names, so both share the retail upload and
  the override replaces only its unused bottom band. No extra guest bitmap
  exists for the icons (about 2.6 MiB saved).
- The generated `config/gen/mem.dtb` raises the Xbox main heap from its retail
  137,000,000 bytes to 160,000,000, the size the PS3 branch of the same file
  uses, so the title creates a larger heap at boot. `RaiseXboxMainHeap` rewrites
  only the `HX_XBOX` / `main` / `size` node; `check-p10-records` parses the
  generated record back and asserts 160,000,000.
- `input_font_alloc_trace.cpp` logs the heap's free total on the first guest
  allocation, which is the live evidence for which definition was served.

Release build and the same focused suites pass; `check-p10-records` passes 395
checks. The shared-retail visual result and the live crash behavior are the
owner's next check.

**2026-11-02 icon appearance evidence.** The soft-keycap question is tracked in
[the icon rendering quality investigation](../plans/finished/2026-11-02-icon-rendering-quality-investigation-plan.md).
Measured: the bounding-box BC3 encoder costs 1.9-3.1 dB against a least-squares
refined fit on representative keycaps; the straight-alpha mip filter darkens icon
edges by 24-33 levels of 255; and the guest renders a 540p-class frame that the
host presents at 2x, which caps the sharpness any atlas can add. The investigation
compares the encoder, mip filter, private 1024 atlas and 1080p guest options.

**2026-11-02 encoder and mip fix (appearance).** The plan's first step landed. `EncodeDxt1` and
`EncodeDxt5` now write the best of the bounding-box, principal-axis and least-squares-refined
colour fits (`FitColoursBest`, `src/assets/texture_codec.cpp`), judged by the exact integer error
of the palette they decode to, so the fit cannot be worse than the bounding box it replaced.
`ResizeRgba` filters premultiplied colour and unpremultiplies afterwards, and
`BleedTransparentColours` fills fully transparent texels with the nearest visible colour before
every level is encoded - in the icon atlas and in `BuildPlatformTexture`. Alpha is never modified,
so the atlas geometry, the transparent gutters and the guest heap are untouched: no guest bitmap
changed size or mip count. Host evidence: `store_art` carries the refined-fit, premultiplied-mip
and alpha-bleed fixtures, and `button_scheme`, `button_scheme_fingerprints`, `menu_payload`,
`settings_screen` and the rest of the suite pass on the release build. The on-screen result - the
footer Enter/Esc and one mapping row at 2560x1080 - is still the owner's capture, so the visual
gain is **unproven in the guest**.

## Manage Songs footer (2026-11-29)

The Ultimate log `out/build/win-amd64-release/logs/rb_blitz_075.log` recorded
action IDs 1, 2, 4 and 3 on the My Songs footer with a song highlighted.
The served record contained the Manage panel and handler. Its old selection
helper used the native `if` builtin as a value. The implementation at
`0x82419F28` executes its statements and returns integer zero.

The selected-song branch now sets the native ShellOption footer, action ID
14, for a manageable row. The button handler uses the native
`get_current_song` getter. The existing Interface X destination is exposed as
Manage Songs in Music Library Options. Its keyboard default is M, and its
footer icon follows the active binding. Live footer and opening checks remain
pending.
