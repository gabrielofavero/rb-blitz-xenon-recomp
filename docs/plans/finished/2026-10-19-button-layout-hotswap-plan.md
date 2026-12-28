# Button layout hot-swapping — button glyphs and controller art

**Current implementation:** The optional installer PS3 import described below was retired
after the authored `assets/controller/playstation-3/` layout was added. The
installer now stages that layout with the other authored controller schemes.

**Status: closed 2026-11-06 at the owner's direction, created 2026-10-19; scope revised 2026-10-29. P0 delivered
2026-10-26; P1, P2 and P3 delivered 2026-10-27; P6a and P8 delivered 2026-10-28.
P4's tracker, D3D12 family switching and selected-pad-art stability were
accepted 2026-10-28; visible binding-aware hints remain P10 work.
P9 is accepted after the owner's 2026-11-02 visual checks of long-row fit and paging.
P6b and P10 retain the independent test limits listed below; P7 documentation is complete. P5's extracted-folder import is implemented; the
owner's finalized retail `.pkg` needs a separate package decryption key and is
refused with a specific explanation. P11's v2 loader, staging, internal keyboard
art and distinct SDL source path landed 2026-10-30; physical extra-button acceptance
is not testable with the owner's available controller. P9's ordinary Interface and Gameplay Mapping
images and binding refresh have owner visual acceptance. The icon font supports
180 distinct images and reuses tiles for repeated sources. An eight-input Confirm row has owner
visual acceptance; the latest font-atlas repair has owner visual acceptance.
The owner has also accepted Interface Mapping and Gameplay Notes images in a paused song.
Long rows page through six images at a time with Left/Right, including rows above 180 sources.
The P10 guest-hint route inventory has begun in
[`docs/engine/button-hint-inventory.md`](../../engine/button-hint-inventory.md).**

**Closure decision (2026-11-06).** The owner will perform any further UI tests independently
and asked to close this plan now. Closing records the delivered implementation and P7 audit;
it does not turn unobserved behavior into accepted behavior. The remaining evidence gaps are
listed in [button-hint-inventory.md](../../engine/button-hint-inventory.md) and
[known-issues.md](../../reference/known-issues.md): randomized, service-dependent and later
calibration hints; remaining binding/profile transitions; real controller-source in-song art;
and distinct extra-button capture/images, which cannot be tested with the available Xbox
controller. The optional retail PS3 `.pkg` still requires a decryption key; extracted-folder
import works. A full installer audit still needs a built setup executable.
The format measurement in §2.3 was made on 2026-10-19 and its decoded evidence is in
`out/button-schemes/format-2026-10-19/`; everything else marked `[tree]` is read from the current
tree, and everything marked **unproven** is not yet measured in a boot.

This plan makes the button glyphs and the controller-layout art **replaceable per scheme**, lets the
player choose a controller scheme in Help & Options, hot-swaps it without a restart, and switches
automatically between controller and keyboard/mouse art based on the last real input. It also adds
an **optional installer flow** that extracts the one platform-specific asset from the user's own
Rock Band Blitz PS3 package, and a **tracked authoring structure** under `assets/controller/`.
Both mapping screens display bound inputs as images, and the game's action hints follow the
effective bindings. Keyboard/mouse icons are built in and always available; only controller art
is selectable.

The 2026-10-26 revision supersedes the static-keyboard limitation formerly in D12, renames the
setting to **Controller Layout**, expands the controller catalog to seven families, and adds
**P8–P10** for input-icon resolution, mapping-row images, and remap-aware guest hints. Existing
prompt ids are retained; the dependency graph defines execution order. Live behavior remains
**unproven** until the corresponding implementation and acceptance prompts pass.

The owner's 2026-11-02 UI correction supersedes the direct selector delivered on 2026-10-27:
Controls → Layout opens Xbox, PlayStation, Nintendo Switch and Others pages. Each page lists
the valid boot-discovered layouts in that group; an unknown user package goes under Others.
Browsing the pages does not load a layout. Confirming a named layout saves and applies it
immediately, while `*` marks the current choice. The 2026-10-27 direct-selector measurements
below remain historical evidence for hot swapping, not the current menu shape.

The 2026-10-27 asset revision changes P2 onward: custom schemes provide individually named glyph
and pad PNGs, while omitted slots keep the corresponding art from the user's base game. Source
images are resized proportionally into measured destinations. P6a must deliver a standalone
custom-package guide in `assets/controller/README.md`. P0's local sheet exports and P1's
whole-texture override remain valid evidence and infrastructure.

**2026-10-29 authored-art revision.** Eight controller art folders and one
`keyboard-mouse/` folder now sit directly under `assets/controller/`, each with a proposed
`schema_version = 2` manifest. Their PNGs are present; their editable pad SVGs live in
`assets/controller/masters/` as authoring sources, not package inputs. P11 now makes the
loader, validator, packer, source parser, input sampler and icon resolver consume these
manifests while keeping
v1 user packages and the P5 PS3 import working. The keyboard folder supplies *internal* custom
key/mouse art, never a selectable or user-installed controller scheme. P6b no longer waits for
five missing art folders or pad PNGs; it integrates the eight actual controller folders after
P11, then checks the final UI and art. Historical P0–P8 evidence remains evidence for v1 only.

**2026-11-02 catalog update.** `meta-quest-2` and `meta-quest-3` were added after
the eight-folder revision. The current authored catalog has ten controller
layouts; eight declare four pad PNGs. P6b's remaining acceptance covers all ten.

| Prompt | 2026-11-05 state before owner closure | Independent evidence gap or disposition |
| --- | --- | --- |
| P5 | Extracted-folder import and package probe delivered; imported PS3 appears and applies in the game UI | Retail `.pkg` support requires a separately authorized key approach; PS3-specific pad slots cannot be viewed in the Xbox preset route |
| P11 | Implemented; v1/v2 coexist, eleven manifests validate and stage, virtual SDL extras pass, and Quest 2/3 pad diagrams render | Physical extra-button capture, binding and image acceptance are **not testable** with the available Xbox controller; retain as unverified hardware coverage, not a P10 blocker |
| P9 | Owner reports the remaining long-row fit and paging visual checks look good (2026-11-02); host tests and prior mapping/in-song acceptance recorded below | Accepted; retain coverage while P10 changes the icon pipeline |
| P10 | Default/rebound menu, splash, Song Select, loading, tutorial, audio calibration, pause, results and store routes captured; add/replace/reset and first-source order demonstrated | Prove still-unseen randomized, service-dependent and account/error hints; test removal/reorder/profile changes where supported |
| P6b | All ten authored layouts selected and saved in game; all ten Controller Presets diagrams rendered; keyboard art appears in song and follows a Gameplay Mapping rebound | Check controller-source art in a song with real controller input; record physical extras as not testable |
| P7 | Documentation audit updated for current catalog and P10 evidence; docs checker, diff check and refreshed-payload distributable audit pass | Closed 2026-11-06 at the owner's direction; full setup-executable audit remains a release check |

**2026-11-04 autonomous acceptance checkpoint.** The owner authorized driving the UI for this
scope. The release build and focused host suites passed. The first live run exposed blank splash
and main-menu icons because the button BC3 sheet was only captured after a GPU upload of
`buttons.tex`; boot routes can draw the private font before that upload. The runtime now reads the
installed button scene during menu payload generation, and the rebuilt splash/menu show icons.
All ten authored controller layouts were selected through the grouped menu and persisted in an
isolated profile. The imported local PS3 scheme appeared, selected and displayed the Xbox page's
retail fallback pad art; the generated `ps_*` images cannot be assessed on that Xbox page.
All ten authored diagrams rendered on the Controller Presets page. Interface Confirm changed to H immediately after
rebinding and returned to Enter immediately after reset. Audio calibration showed Enter. The
basic tutorial exposed a blank Move Left hint: its locale pointed to glyph `0x8A` while the font
assigns `0x8B`. The HUD Pause locale had the analogous mismatch. Both were corrected; the
rebuilt tutorial shows Q, W, Left and Right, and in-song goal/Continue prompts show Q, W and Esc.
Song Select displayed Enter, Esc, Space and Y footer tiles; clicking a song in the fresh
profile entered the game's first-run tutorial, so pause/results remain unmeasured in this pass.
Captures and logs are under `out/button-schemes/autonomous-*-20261104/`. The connected-device
list includes virtual gamepad buses and a generic HID game controller, but no supported physical
extra-button device was exercised. P10, P11 and P6b therefore remain open before P7.

**2026-11-04 normal-song follow-up.** A separate disposable profile copied prior local progress
and reached a normal One Week song. Captures under
`out/button-schemes/autonomous-song-20261104/shots/` show the loading Enter prompt, the
in-song HUD, Pause with Enter Select / Esc Back, the score page with Enter Continue, and the
offline Rock Central notice with Enter Continue / Esc Back. The song completed and returned to
Song Select without a crash. The calibration wizard again showed Enter in its audio instruction;
an unattended measurement failed before its video stage. Song Select's Rhythmverse and Messages
tabs did not open by mouse or right-trigger input in this offline profile, so their footers remain
unmeasured. The connected HID game controller reports `VID_1234/PID_BEAD`, alongside vJoy and
virtual gamepad buses; this is no evidence of a physical extra-button device. P10 still needs
the other localized/panel routes and rebound checks; P11 and P6b still need physical source and
source-specific in-song acceptance. P7 is therefore not ready to close.
The same disposable run rebound Interface Confirm to H and its Help & Options footer changed
immediately to H. Subsequent UI automation could not foreground the game window, so no rebound
calibration screenshot was obtained. The game process was stopped; the isolated profile was not
used as evidence for that open route. A fresh launch of the same disposable profile also could
not bring the game window to the foreground, so live UI work stopped there.

**2026-11-05 connected Xbox checkpoint.** The owner connected the only available controller,
a USB Xbox controller (`VID_045E/PID_0B12` in Windows). A standalone SDL 3 probe of the same
connection reports one `Xbox One Controller` (`VID_045E/PID_02FF` through SDL's Windows mapping),
11 raw buttons, six axes and one hat. Its normalized mapping assigns all 11 buttons to ordinary
Xbox controls; `misc1`, `misc2`, `touchpad` and all four paddles each report unavailable.
The mapping and per-button availability are recorded in
`out/button-schemes/p11/physical-device-20261105.txt`. The release game's SDL backend detected
the controller. In an isolated profile, Xbox Series applied and persisted, and Interface
Mapping rendered its authored A/B images beside the keyboard alternatives. Gameplay Mapping's
Notes page showed the expected Q/W and mouse images. Captures and the game log are in
`out/button-schemes/physical-20261105/`. The four focused input/scheme CTest cases passed.
This verifies the XInput-projected, **no-extra-button** path. The owner confirmed no second
controller is available, so distinct physical extra-button capture, binding, and P9/P10 image
acceptance cannot be completed on this hardware. A real controller press has not yet been
observed in the live game; static art with a connected pad is not evidence of last-input-family
switching. P11 and P6b remain open for those device-dependent checks.

**2026-11-05 owner scope decision.** P11's remaining physical extra-button acceptance is
**not testable on the available hardware**: the sole Xbox controller exposes no `misc1`,
`misc2`, `touchpad` or paddle source. Keep the implemented path and virtual-device tests,
but record real extra-button capture, binding and P9/P10 image behavior as unverified.
Proceed with P10 and the available-input portions of P6b; do not require a controller
the owner does not have to close those portions. Reopen this hardware check if an
extra-button controller becomes available.

**2026-11-05 autonomous P10 continuation.** The owner authorized the agent to drive
every missing test and capture images. The release build, five focused CTest
suites, and 561 generated-record checks passed. The D3D12 run in an isolated
profile captured default and rebound main/Help, Song Select, loading, audio
calibration, pause, results and store prompts. Replacing Interface Confirm with
H refreshed the visible footer and audio calibration instruction immediately.
Adding H after Enter kept Enter as the first-source prompt and displayed both
keys on the mapping row; Reset restored Enter. Replacing Gameplay First Note
with J changed the tutorial entry and in-song goal to J while the Interface
Confirm instruction stayed Enter. One Week completed through score and offline
notice without a crash. The local screenshot index (`out/button-schemes/p10-live-20261105/README.md`)
links each positive result and each unavailable route. The offline profile
did not open Messages/Inbox or online leaderboard content; automatic video
calibration still requires a successful audio measurement. Randomized Power-up
tip, Power-up Select/remedial text, account-link/error routes, and a few
binding/profile transitions still lack live images. P10 and dependent P6b/P7
acceptance remain open; generated-record assertions are not substituted for
unseen UI images.

**2026-11-05 P7 audit checkpoint.** The P5 extracted-folder import and retail
package key limit are recorded above and in the known issues. The toggle,
settings status, distributable, route inventory, docs index and known-issues
pages now reflect the ten-layout/94-keyboard-image catalog and live evidence.
`check_docs.py` reports zero errors and 154 existing warnings; `git diff
--check` passes. A fresh payload snapshot from the release build passed all
eight `audit_distributable.ps1 -SkipSetup` checks, including no game/PS3 art
and no machine paths in shipped files. The generated Inno source list uses
absolute `Source` paths during compilation; the audit now checks the compiled
setup executable for path leaks rather than treating those build-only paths as
shipped data. No setup executable was built for this checkpoint, so a full
installer audit remains a release task. The owner closed the plan on 2026-11-06
with the outstanding P10/P6b live acceptance retained as independent checks.

## 1. Request, normalized

| Id | Requirement |
| --- | --- |
| R1 | Replace the **button glyphs** (A/B/X/Y, LB/RB, LT/RT, Start/Back, LS/RS, D-pad, and the other slots the sheet carries) and the **controller-layout art** shown on the retail Control Preset page — everywhere the title draws them, not only on that page. |
| R2 | The installer offers an **optional Rock Band Blitz PS3 `.pkg`** and extracts exactly the assets this feature needs. If the user supplies it, a **PS3 layout** appears in the in-game list. |
| R3 | A tracked structure under `assets/controller/` where the owner leaves PNGs (and a small manifest) to build a **custom scheme package**. |
| R4 | **Keyboard/mouse icons are internal, always available, and not selectable or replaceable by controller packages.** Their authored source is `assets/controller/keyboard-mouse/scheme.toml`, with no controller-to-keyboard translation. Real keyboard/mouse input switches ordinary action hints to effective key/mouse icons; real controller input switches back to the selected controller family. |
| R5 | Help & Options → Controls → Layout opens **Xbox, PlayStation, Nintendo Switch, Others**. Browsing never loads a package; confirming one named layout saves it and applies its controller art immediately, without a restart or subsequent controller input. |
| R6 | The controller choices are **Xbox 360** (default), optional imported **PlayStation 3**, and ten authored folders: **Xbox Series**, **PlayStation 4/5**, **Switch Joy-Con/Pro**, **Switch 2 Joy-Con/Pro**, **Steam Deck**, and **Meta Quest 2/3**. There is no authored Steam Controller folder. Custom controller packages remain discoverable. |
| R7 | With no custom controller scheme installed, controller art falls back to **Xbox 360** from the base game. Built-in keyboard/mouse icons and binding-aware hints remain available while the feature is enabled. |
| R8 | No game art is committed, bundled or downloaded. PS3-extracted art lives only in the user's install or user-data folder and is never redistributed. |
| R9 | R4's existing `enhancements_icon_schemes` toggle and the settings program's contracts are honoured; the feature is documented in `engine/toggles.md` and the settings documents. |
| R10 | Tests, a live acceptance harness and the documents named in §10 are part of the change. |
| R11 | **Interface Mapping and Gameplay Mapping** render bound inputs as button/key/mouse images side by side, in saved binding order, instead of textual input names. For example, `Confirm: [A icon] [Enter keycap]` contains two images; the action label remains text. Mapping rows show all bindings; overflowing rows use the guest's layout/scrolling with no silent omission. |
| R12 | The **effective Interface Mapping dictates every interface footer and action hint**: mapping physical Y to Confirm draws Y in the selected controller family wherever Confirm is offered. For multiple controller or keyboard/mouse bindings, ordinary hints show the **first mapped source in the active device family**. Rebinding, reset, and profile changes refresh visible hints live. Gameplay hints use the effective Gameplay Mapping/preset for their context. |
| R13 | A controller scheme supplies **individual images for only the glyph and pad slots it changes**. Omitted slots retain the corresponding base-game art without requiring the author to distribute it. Source PNG dimensions may differ from the destination: scale to fit without cropping or stretching, center on a transparent slot canvas, and preserve aspect ratio. `assets/controller/README.md` must explain the complete custom-package workflow. |
| R14 | Authored v2 entries associate image, physical source (`pad:`, `sdl:button:`, `key:`, `mouse:`), optional legacy atlas slot, and image variant. Gameplay Mapping may offer an extra control only when the live device exposes that distinct SDL source; Guide/Home/Steam/Power are excluded. The internal keyboard art has no Xbox equivalent. V1 user packages and the PS3 import remain valid. |

### 1.1 Scope cross-check, 2026-10-26

| Owner request | Earlier coverage | Revised delivery |
| --- | --- | --- |
| Images in both mapping screens | Missing; existing scope replaced sheets only | R11, D13, P8/P9 |
| Four-group Layout submenu (owner correction 2026-11-02) | The 2026-10-27 direct selector applied a layout on each carousel step | R5, D6, P3 |
| Keyboard/mouse always present with live switching | Switching planned, keyboard depended on an authored package | R4, D4/D8, P4/P8 |
| Bindings dictate footer and game hints; first source per family | Explicitly excluded by static D12 | R12, rewritten D12, P8/P10 |
| Immediate selection effect | Hot apply planned | R5, D14, P3/P4 |
| Seven controller families | Xbox Series, PS5, Switch and an authored Keyboard package | R6, §4.6, P2/P6a/P6b |

The last row records the 2026-10-26 request history. The 2026-10-29 catalog in §4.6 supersedes
its seven-family count and the authored Keyboard-package assumption.

## 2. What exists today

### 2.1 The R4 toggle and the art locations

R4 already exists as an enhancement toggle, off by default and explicitly **not implemented**:

- `src/enhancements.cpp:62` — `enhancements_icon_schemes`, described as "let the button glyphs and
  controller-layout art be replaced per scheme. Faithful: the art the title ships. Not implemented."
- `docs/engine/toggles.md` — the R4 row names the old A1/A2 research prompts.

The art the feature must replace is **scene-embedded**, not standalone archive entries:

| Slot | Scene | Builder-side record | Size | Role |
| --- | --- | --- | --- | --- |
| Button glyphs | `ui/resource/fonts/gen/buttons.milo_xbox` | `../image/icons_buttons_xbox_nomip.bmp` | 512×512, 8 bpp | every A/B/… prompt, drawn through a `Glyph` table |
| Extra icons | `ui/resource/fonts/gen/blitz_icons.milo_xbox` | `../image/blitz_icons_xbox_nomip.bmp` | 1024×512, 8 bpp | the additional icon sheet (optional in v1) |
| Pad art | `ui/controller_config/gen/controller_config.milo_xbox` | `img/xbox_0..3.png`, `img/ps_0..3.png` | 1024×1024, 8 bpp each | the four controller-layout images per family; both families ship in both builds |
| Calibration prompts | `ui/calibration/gen/cal_auto.milo_xbox` | `button_a_calibrate_icon0001/2.bmp`, `button_press_ps30001/2.bmp` | 256×256 | calibration-specific icons; **out of scope in v1** |

The settings screen routes **Help & Options → Controls → Gameplay Mapping → Controller → Controller
Presets** to retail's `controller_config_screen` (`src/ui/settings_screen.cpp`, the
`settings_controller_presets` RouteRow). Swapping the pad art must reach that routed screen.

### 2.2 The settings and input machinery the feature plugs into

`[tree]` The settings surface is data in `src/ui/settings_screen.cpp`:

- `Kind::kSelect` is the horizontal-select row; its choices are `Row::choices`, stable tokens plus
  labels, never indices (`docs/settings/plan.md` §3.3).
- `MenuConfiguration` (`src/ui/settings_screen.h`) already carries `choices` — a map from a setting
  symbol to `(token, label)` pairs — and `AllPanels()` reads it. The boot fills it before the menu
  is generated. A dynamic scheme list can use this existing seam instead of inventing one.
- `SettingsBoot` materializes descriptors; `Descriptor::choices_source` already models
  `"renderers"`, `"resolutions"`, `"provider"` and `"menu_rows"` (`src/settings/schema.cpp`).
- `HotApplier` (`src/settings/hot_apply.h`) is the live-apply seam; a row is `kHot` only with
  `strategy_evidence` naming a measured live effect. `interface.settings_labels` is the precedent.

The following input notes are the **2026-10-19 snapshot**; current mapping surfaces are called
Interface Mapping and Gameplay Mapping. P8 must inspect their effective binding APIs rather than
derive a new icon table from the old default-key list.

`[tree]` The input layer already exposes the physical devices without the SDK's synthetic
keyboard-to-pad emulation:

- `src/input/source_gates.h` — `PhysicalInput` (raw pad, key state, mouse buttons, focus) and
  `SourceHeld`; `src/input/title_input.h` — `SamplePhysicalPad` reads the physical drivers only.
- `src/profile/remap.h` — the 16 targets and the compiled defaults. The default keyboard mapping
  is relevant to the keyboard sheet: `Return`/`A`=A, `Escape`/`B`=B, `X`=X, `Y`=Y, `W/A/S/D` or
  the arrow keys=D-pad, `Space`=Start, `Backspace`=Back; LB/RB/LS/RS are pad-only and the triggers have
  no keyboard default. The keys are interface-oriented because Gameplay Mapping's Keyboard + Mouse
  table is on by default (2026-10-19).
- There is **no last-device tracker** yet; the source gates decide whether a device may act, not
  which device last acted.

`[tree, inspected 2026-10-26]` `src/profile/input_rows.{h,cpp}` owns `BindingRowLabel` and
`InterfaceTargetLabel`; `src/ui/settings_screen.cpp` has `LiveBindingRows` and separate Interface
Mapping / Gameplay Mapping pages. These are inspection starting points for P8/P9, not evidence
that either image rows or remap-aware guest hints already work.

`[tree]` The SDK's texture path is a common base plus two backends:

- `rexglue-sdk/include/rex/graphics/pipeline/texture/cache.h` — `TextureCache`, `TextureKey`
  (guest page, dimensions, tiled, format, endianness, mip count), `Texture::MakeUpToDateAndWatch`,
  `ClearCache`.
- `rexglue-sdk/src/graphics/{vulkan,d3d12}/texture_cache.cpp` — the per-backend
  `LoadTextureDataFromResidentMemoryImpl`.
- There is **no texture-override or replacement hook** today.

`[tree, inspected 2026-10-26]` Image conversion already works in both directions outside that
cache. `src/assets/texture_codec.{h,cpp}` parses/writes the 32-byte standalone `.png_xbox` /
`.png_ps3` envelope, swaps 16-bit DXT words, decodes/encodes DXT1 and DXT5, and resizes RGBA.
`src/store/album_art_service.cpp` uses WIC to decode a downloaded image to RGBA and
`BuildPlatformTexture` to serve a `.png_xbox` through the game's own album-art request.
`src/ui/menu_music_artwork.cpp` uses `DecodePlatformTexture` to turn an installed song cover into
RGBA; `src/ui/menu_music_player.cpp` uploads that RGBA with `ImGuiDrawer::CreateImageTexture` for
the **existing music-player overlay**. `scripts/assets/hmx_tex.py` also exports/imports standalone
textures and swaps standalone archive entries. These paths prove conversion and their respective
serving/drawing routes, not replacement of a scene-embedded button sheet or live invalidation of
the guest texture cache. The music-player upload is an overlay draw path, so it is not the guest UI
route required by D13.

`[tree]` The installer is a separate, Windows-only C++ helper (`installer/src/`) driven by Inno
Setup (`installer/setup.iss`). Its commands are deliberately small (`probe-folder`, `probe-package`,
`import-game`, …); the helper already links a few SDK-free project modules from the emulator tree so
the installer and the game cannot drift. It has no PKG parser and no AES, and there is no optional
PS3 page today.

### 2.3 The scene texture format — measured 2026-10-19, offset corrected 2026-10-26

The prior record in `docs/tech-guides/assets.md` said a UI texture could not yet be swapped because the
pixel buffer's format and offset inside a `.milo` chunk were unpinned. **That is now measured** for
the two scenes this feature needs. A `.milo` chunk carries a **23-byte texture header**
followed by **eight zero bytes** before the DXT5 payload:

```
record (23 bytes):  <4-byte per-file id> 08 00 00 00 18 00 02 00 02 00 02 00 00 00 00 00 00 00 00
zero preamble:      00 00 00 00 00 00 00 00
payload:            512 × 512 × 8 bits = 262,144 bytes, DXT5; swap 16-bit words for Xbox only
```

For `buttons.milo_xbox` the header starts at **stream offset 0x5C9** and the payload at **0x5E8**;
decoding the payload after `hmx_tex.unswap()` gives a clean 6×6 glyph sheet with **30 occupied
cells**. The PS3 `buttons.milo_ps3` is the same size and header shape (only the 4-byte id differs)
and decodes at the same offset to a **different** sheet — the PlayStation symbols — on the same 6×6
scene grid **without** a word swap. Its art has more internal components, so a component count is **not** the layout check;
P0 compares the two scenes' `Glyph` tables. The controller scene's eight pad images decode the same
way at **header + 31** as 1024×1024 DXT5 in the texture chunks (chunk 6 carries two of them); the
two scroll arrows are the small chunks.

Evidence (gitignored):

- `out/button-schemes/format-2026-10-19/buttons-360.png` (superseded misaligned decode)
- `out/button-schemes/format-2026-10-19/buttons-ps3.png` (superseded misaligned decode)
- `out/button-schemes/format-2026-10-19/buttons-grid.png` (historical overlay on misaligned decode)
- `out/button-schemes/format-2026-10-19/pads-contact.png` (superseded misaligned decode)
- `out/button-schemes/format-2026-10-19/measurements.txt` (historical commands and offsets)
- `out/button-schemes/p0/` and `assets/controller/template-360/` (correctly aligned local exports)

What this settles for the plan:

1. **The PS3 import has a concrete route.** The only platform-specific art is the button sheet; the
   pad families (`ps_0..3` and `xbox_0..3`) already ship in the 360 scene, so the PS3 layout's pad
   art does not have to come out of the PS3 package at all.
2. **Authors do not encode DXT5.** P1 proved that the project can provide canonical BC3 mip data
   to both graphics backends without rewriting the guest's DXT5 payload. P2 must decode and fit
   individual PNGs, compose them with original game glyphs, and encode the replacement texture.
3. **The slot map is a real grid.** The sheet is 6×6 (about 85×84 px per cell). P0 reads
   rectangles from the scene's `Glyph` table; the trigger export rectangles extend to row 167
   because their visible Xbox 360 art continues below the table's height.

P1 measured the boot-time button and first-pad texture fingerprints. P2 must identify the
remaining pad slots before claiming independent replacement of all eight.

## 3. Decisions

| Id | Decision |
| --- | --- |
| **D1** | **Controller-art hot swap uses a host texture override.** The SDK texture cache has a generic override provider; the project supplies complete canonical BC3 mip data for a matched guest texture, keyed by a measured fingerprint (dimensions + content hash, with the scene-read order as the fallback). P9/P10 may also change authored guest UI and served labels/records to express input icons and action identity; a texture swap alone cannot describe every binding. P1 proved live replacement on D3D12 and Vulkan; the earlier scene-reload fallback is no longer needed. |
| **D2** | **A scheme is a folder with one manifest and individual PNGs.** The delivered v1 format names legacy button/pad slots and remains supported for user packages and P5. V2 `[[input]]` entries additionally name physical sources and image variants; the keyboard kind is an internal authored resource only. An omitted controller atlas slot retains the same base-game art. The v1 optional whole `icons.png` sheet remains supported. No DXT5, scene, archive surgery or copied retail pixels in tracked art. P11 implements v2; its proposed contract is [`docs/tech-guides/controller-scheme-v2-format.md`](../../tech-guides/controller-scheme-v2-format.md). |
| **D3** | **Discovery is a boot scan, not a hot-add.** The game scans `<install>/assets/controller/schemes/` and `<user_data_root>/controller_schemes/` before authoring the menu. Any valid non-system user id shadows the same id in the install root with a log line; `retail`, `keyboard`, `keyboard-mouse` (internal v2 art), and the PS3 import id are reserved. Newly dropped packages are read at the next boot. There is no Rescan row. |
| **D4** | **Only the controller layout is selectable.** The Layout submenu groups `Xbox 360` and every valid controller scheme under Xbox, PlayStation, Nintendo Switch or Others. Keyboard/mouse icons come from internal authored art with a built-in fallback and are never a discoverable user layout or a list choice. Boot starts in keyboard/mouse hint mode; the first real pad event selects controller hint mode. Device switching never changes the saved controller selection. |
| **D5** | **PS3 import extracts one asset.** From a `.pkg` (plus the matching `.rap` if needed) or an extracted PS3 game folder, the installer extracts `ui/resource/fonts/gen/buttons.milo_ps3`, decodes its DXT5 sheet, and builds the PS3 scheme. The `ps_*` pad art comes from the user's 360 `controller_config.milo_xbox` via the same decoder. Nothing from the package is copied wholesale; the full ~350 MB ARK is never laid down. |
| **D6** | **One native setting: `controller.scheme`, selected from the four-group Layout submenu.** The stable token is `retail` or the id of any valid discovered controller package, including the optional `ps3` import. It lives in `settings.toml` through the main settings service, not in the profile's binding store. `retail` is displayed as `Xbox 360`. |
| **D7** | **`enhancements_icon_schemes` becomes the master gate and defaults on**, with `Xbox 360` (`retail`) as the compiled default. With the gate off the Layout row is omitted and faithful retail art is used. This changes the off-by-default line in `src/enhancements.cpp`; the toggle table records it. R4/R11/R12 describe enabled behavior. |
| **D8** | **Fallbacks preserve the device family and each guest slot.** Missing/invalid selected controller package → Xbox 360 art, logged and reflected in the setting. Within a valid partial package, an unlisted button or pad slot keeps the corresponding original game slot/texture; an explicitly listed but invalid file rejects the package rather than silently falling back. Keyboard/mouse → internal authored images where declared, then the built-in keycap/mouse provider, with a neutral image for an unsupported source or no binding; never controller art. Invalid controller packages are skipped and never listed. |
| **D9** | **Authors provide independent, variably sized PNGs.** Button art is white/grey with straight alpha because the game's material tints glyphs (colored art is allowed but multiplied by the tint). For each supplied button or pad image, the loader scales uniformly to fit the measured destination rectangle/canvas, centers it, and leaves unused space transparent; it never stretches or crops. The runtime composes the full 512×512 button texture from the user's original game art plus supplied glyphs, then encodes all required BC3 mips for the existing guest texture override. The art author never handles DXT5 or positions. |
| **D10** | **No retail/game art in the repository or the release.** The ten authored controller layouts and internal keyboard/mouse art must be original or appropriately licensed. Xbox 360 art stays in the user's base game; the PS3 scheme is generated locally and is gitignored/audited like `game/` and `assets/game/`. |
| **D11** | **The retail pad page has eight independently replaceable textures.** A scheme may name any subset of `xbox_0..3` and `ps_0..3`; each omitted texture remains the corresponding original Xbox/PS game texture. An optional shared pad image can fill all eight, with explicit per-slot images taking precedence. Do not collapse distinct preset images or substitute one family's base-game pad for the other. |
| **D12** | **Effective bindings are the source of truth for icons.** A shared resolver maps `(action, interface/gameplay context, device family, effective profile/preset)` to ordered physical sources, then their icons. Mapping rows render every source; ordinary action hints render the first source in the active family. Controller glyphs use the selected family; keyboard/mouse glyphs use the built-in provider. No static default-key sheet after rebinding. Profile/preset changes, assigning, removing, reordering and resetting invalidate the relevant views. |
| **D13** | **Draw icons through the guest's UI.** Mapping rows keep their text action labels and render adjacent input images; guest footers, widgets, labels and served records carry the resolved hints. A shared 6×6 texture cannot express arbitrary simultaneous row contents or context-specific actions on its own. P9/P10 prove guest draw/label routes; no new host overlay is authorized by this plan. |
| **D14** | **Confirmation applies immediately.** Moving through Layout's categories and choices changes no setting; Confirm on a named choice commits `controller.scheme` and refreshes controller art on the next presented frame, including when selected with keyboard or mouse. Ordinary hints still follow real last-device activity. The selection neither fakes controller input nor changes the saved device state. |
| **D15** | **Physical-source identity is independent of atlas slot and printed label.** The v2 source names in authored manifests are expected SDL-normalized inputs. `pad:a` means the south/Xbox A position even when Nintendo art says B. An extra `sdl:button:*` is offered for capture/remapping only when the connected device reports it; the current SDK XInput projection folds or drops several extras, so P11 must sample them before that projection. P11 preserves v1 grammar, checks actual device mappings, and never invents a button for a decorative PNG. |

## 4. The asset contract — what to draw

### 4.1 Files and restrictions (delivered v1 packages)

This table describes the existing v1 runtime format and the optional P5 import.
The authored v2 folders use §4.3 and [`controller-scheme-v2-format.md`](../../tech-guides/controller-scheme-v2-format.md).

| File | Required | Destination | Source format | Rules |
| --- | --- | --- | --- | --- |
| `scheme.toml` | yes | — | TOML | v1 `schema_version = 1`; id, name, kind; file paths relative to the scheme folder |
| `buttons/<slot-id>.png` | any subset | that ID's rectangle in `slots.toml`, inside a 512×512 sheet | PNG, 8-bit RGBA, sRGB, straight alpha; variable dimensions | one image per supplied button slot; white/grey art is tinted by the game; no copied game art |
| `pads/<slot-id>.png` | any subset | 1024×1024 for each `xbox_0..3` / `ps_0..3` texture | PNG, 8-bit RGBA, sRGB, straight alpha; variable dimensions | optional image for that exact guest pad texture; other pads retain their original art |
| `pads/shared.png` | no | 1024×1024 for all eight pad textures | PNG, 8-bit RGBA, sRGB, straight alpha; variable dimensions | optional common image; explicit pad-slot images override it |
| `icons.png` | no | **1024×512** | PNG, 8-bit RGBA, sRGB, straight alpha | optional whole `blitz_icons` sheet; if absent, the retail sheet is used; this sheet has no measured per-glyph contract yet |
| anything else | no | — | — | the loader ignores it; the validator reports it |

Paths above are examples, not implicit discovery: every supplied image is named by its stable slot
ID in `scheme.toml`. An omitted manifest key means intentional base-game fallback for that slot.
At least one button or pad replacement image must be declared; `icons.png` alone is insufficient.
An absent file named in the manifest, an unknown
ID, a malformed PNG or a duplicate path rejects the package; there is no silent fallback for a
broken declaration. Packages do not include a copy of the base game's button sheet or pad art.

For a declared image of source size `W×H` and destination size `w×h`, resize uniformly by
`min(w/W, h/H)`, round the resulting dimensions to fit within the target (at least one pixel per
axis), and center it on a transparent `w×h` canvas. Preserve aspect ratio; never crop, stretch or
repeat. Thus a 128×128 image for a 32×32 target becomes 32×32, and a 64×50 image becomes 32×25
with transparent space above and below. The actual button target is the measured rectangle in
`slots.toml` (for example, A is 81×81), not a universal 32×32. The whole source canvas, including
any transparent margins, participates in scaling; authors should trim unintended margins. A
declared button image **replaces** its rectangle on a composite made from the user's own game
texture; its old pixels do not show through transparent parts of the new image. Clear that
glyph's 85-pixel atlas cell before fitting the image into its measured rectangle: the Xbox 360
A art has visible pixels at rows 81–82, just beyond its UV rectangle's last row 80. Preserve original
BC3 blocks where no cleared cell intersects them so omitted art is not degraded by an
unnecessary recompression. A declared pad image uses the same fit/center rule on a 1024×1024
transparent canvas; an omitted pad texture is not overridden at all. When buttons are supplied,
compose and encode the complete button BC3 texture/mips in memory or user-local cache only;
never ship or commit a
composite containing game pixels. Verify untouched rectangles and pad textures against the source.

The delivered v1 limits are ≤ 8 MB and ≤ 2048×2048 per source PNG,
≤ 64 files per scheme, no symlinks, id `[a-z0-9][a-z0-9-]{0,31}`, display name ≤ 20 characters.
P11 must set a separate v2 limit high enough for the keyboard folder's 94 declared PNGs, count
only declared images when packing, and enforce equivalent path/size safety. The unreferenced
temporary SVGs are never runtime pad assets.
The previous `Layout: <name>` row fit the 28-character single-line budget. The current
submenu shows one package name per row and marks the saved choice with `*`.

Reserved ids: `retail` (base-game Xbox 360; no folder), `keyboard` (legacy internal provider),
`keyboard-mouse` (internal authored v2 provider), and `ps3` (the installer's local import). Every other valid package id is
discoverable without a code list. A user package may shadow an installed authored layout of the
same id; it cannot replace the base-game choice, keyboard/mouse provider, or PS3 import.

### 4.2 The slot map

The retail sheet is a **6×6 grid**. The 360 sheet has 30 occupied cells; the PS3 sheet decodes on
the same scene grid with different art. P0 compared both font variants across the 360 and PS3
scenes; corresponding `Glyph` tables match. The measured grid is:

| Row (y) | Occupied columns (x) |
| --- | --- |
| 0 (≈0–84) | 0, 1, 2, 3 (four; columns 4–5 empty) |
| 1 (≈85–169) | 0–5 |
| 2 (≈170–254) | 0–5 |
| 3 (≈255–339) | 0–5 |
| 4 (≈340–424) | 0–5 |
| 5 (≈425–511) | 0, 1 (columns 2–5 empty) |

The retail slot IDs identify glyphs, **not the physical sources currently bound to an action**.
`assets/controller/slots.toml` records all 32 slot rectangles, including the two empty small
glyphs in row 0. The trigger rectangles use 83-pixel heights to include their full visible
Xbox 360 art; the font table reports only 63 and 64 pixels. The corrected pixels identify
A/B/X/Y, LT/LB/RT/RB, D-pad directions, five instruments, LS/RS and both sticks' directions.
The two transparent `g` and `c` cells retain character-based IDs. This sheet has no standalone
Start or Back picture; P8/P10 must resolve those actions without assuming one exists. The
blank template draws each rectangle and label as a reference; authors save independent PNGs,
not a painted copy of the template sheet.

P8 separates this **logical action-slot map** from a **physical-source icon catalog**. A selected
controller sheet supplies physical controller icons; the resolver can draw Y for logical Confirm
without changing what Confirm does. P10 may compose action-slot textures for compatible guest
paths, but per-widget/context resolution is required wherever one shared sheet is ambiguous.

Keyboard/mouse icons are an internal catalog sourced from
`assets/controller/keyboard-mouse/` with a built-in fallback, not a selectable
`schemes/keyboard/buttons.png` package. It covers every key, mouse button, wheel direction and other
source the current binding system accepts. Keycap legends such as `Enter` are inside rendered
images; plain binding-name strings are not the visual replacement. Unknown/unbound sources get
explicit neutral images and diagnostics, not misleading controller defaults.

P10 audits inline `<alt1>…</alt1>` prompts, footers, graphical hints, and locale strings that spell
an actionable button name. The earlier exclusion of textual button hints is superseded: all
actionable hints must resolve through the effective context, with any unmeasured route recorded
as open rather than declared complete. Decorative controller art is not an action hint.

### 4.3 `scheme.toml`: v1 compatibility and proposed v2

This is the delivered **v1** format for user packages and the P5 PS3 import:

```toml
schema_version = 1
id = "xbox-series"
name = "Xbox Series"      # ≤ 20 characters; this is the row's value
kind = "controller"       # the only discoverable package kind

[buttons]
a_button = "buttons/a.png"
# b_button = "buttons/b.png"
# Omit every button glyph that should retain its base-game art.

# [controller]
# file = "pads/shared.png"  # Optional: fills all eight pad textures.

# [controller.slots]
# xbox_0 = "pads/xbox_0.png"  # Optional: takes precedence over shared.
# ps_0 = "pads/ps_0.png"   # Each other pad slot is independent.

# [icons]
# file = "icons.png"       # Optional whole extra-icon sheet.
```

The sample may omit `[controller]`, `[controller.slots]` or `[icons]` entirely. A button-only or
pad-only controller package is valid. `kind = "keyboard"` is rejected for v1 packages. P2 made
this manifest form, key precedence and absent-versus-invalid behavior executable and tested.

The owner-authored folders use **v2**, whose full proposed contract and source evidence are in
[`docs/tech-guides/controller-scheme-v2-format.md`](../../tech-guides/controller-scheme-v2-format.md):

```toml
schema_version = 2
id = "xbox-series"
name = "Xbox Series"
kind = "controller"             # keyboard-mouse only for internal art

[[input]]
id = "a_button"
file = "buttons/1 - A.png"
source = "pad:a"
slot = "a_button"               # optional legacy atlas destination

[[input]]
id = "share"
file = "buttons/C1 - Share.png"
source = "sdl:button:misc1"     # requires distinct SDL capture in P11
```

Entries may use `components` for a neutral D-pad/stick image instead of a single `source`;
`variant` and `modifiers` distinguish alternate images for the same source. Every declared
image must exist; a missing or malformed image rejects that v2 layout. For keyboard/mouse,
every key/mouse entry is custom and has no controller atlas slot or controller-to-keyboard
translation. V2's `kind = "keyboard-mouse"` is accepted only from the trusted internal art
folder, never the user scheme roots or Controller Layout selector. The current v1 loader rejects
these files; P11 makes both versions executable without changing v1 semantics. V2 controller
manifests may also use v1's optional `[controller]` / `[controller.slots]` PNG pad fields and
`[icons]` whole-sheet field. Their precedence and omission rules stay unchanged; the current
authored folders simply declare none of them.

### 4.4 The authoring kit (P6a, not blocked on the owner's art)

- `assets/controller/README.md` — a user-facing, step-by-step custom-template/package guide:
  accepted PNG format and size limits; slot IDs and their measured destination sizes; proportional
  fit, centering and transparent padding with numerical examples; tint/alpha behavior; manifest
  syntax and paths; button/pad omission and original-art fallback; validation, installation and
  next-boot discovery; licensing/no-game-art rule; and a minimal working package.
- `assets/controller/template/buttons.png` — a blank 6×6 grid with the slot rectangles and labels,
  generated by the P0 tool. It is a placement reference, not a required package asset; it contains
  **no retail art** and may be committed.
- `assets/controller/template/pad.png` — a blank 1024×1024 guide with the safe area marked.
- `assets/controller/template-360/` — a gitignored local reference generated from the
  owner's Xbox 360 scenes by `python scripts/controllers/export_template_360.py`; P6a updates its
  package-shaped `scheme.toml` and individual art exports to the P2 contract. `retail`
  remains the built-in choice with no package. The reference is never installed or committed;
  the blank `template/` remains the distributable guide.
- `assets/controller/template-ps3/` — the equivalent gitignored reference generated
  from the owner's PS3 scenes by `python scripts/controllers/export_template_ps3.py`; P6a updates it to
  individual PS3 controller glyphs, optional pad images and a package-shaped manifest using
  reserved id `ps3`. Its `source-reference/buttons/` holds tight crops of all 32 slots,
  and `source-reference/cells/` holds the complete grid cells for alignment review.
  It is never installed or committed automatically.
- `assets/controller/ps3-source-bounds.toml` — reviewed visible bounds for all 32 cells in the
  locally decoded PS3 sheet. The PS3 exporter checks these source areas and writes a private
  labeled contact sheet; the runtime destinations still come from `slots.toml`.
- `assets/controller/slots.toml` — the tracked slot registry (id, rectangle, row/column, label).
- `assets/controller/<id>/` — the ten authored controller art folders and the internal
  `keyboard-mouse/` folder, each with a v2 manifest. P11 stages validated controller layouts
  into the existing install-root `schemes/<id>/` catalog without moving the owner's source art.
  The keyboard folder is packaged only as internal icon resources.
- `assets/controller/schemes/<id>/` — the existing v1 install-root staging path remains valid for
  user-compatible authored packages and the PS3 import.
- `assets/controller/examples/` — original example packages for the guide, outside the installer
  source tree.
- `scripts/controllers/controller_schemes.ps1 -Validate -Pack` — validates every scheme (format, bounded source
  dimensions, known slot IDs, declared paths, fit results, id rules, duplicate ids) and copies the
  valid ones into the install layout.
- A generated **`test-markers`** scheme (not shipped) with a unique solid color per slot, used by
  P1–P4 before real art exists.

### 4.5 Where packages live at runtime

| Root | Contents | Who writes it |
| --- | --- | --- |
| `<install>/assets/controller/schemes/<id>/` | every validated authored scheme plus locally imported PS3, when available | the installer/build |
| `<user_data_root>/controller_schemes/<id>/` | user packages, including a scheme the player drops in | the player |

`<user_data_root>` is the same root the game already uses for saves and `settings.toml`
(`src/rb_blitz_app.h`). For non-reserved custom ids, a user package shadows an install-root package and logs
`button_schemes: <id> shadowed by <path>`; a package that fails validation is skipped and logged with
the reason.

### 4.6 Controller catalog (updated 2026-11-02)

| Display name | Stable token | Source / availability |
| --- | --- | --- |
| Xbox 360 | `retail` | Always available; default, original base-game art, no copied package |
| PlayStation 3 | `ps3` | Available after local PS3 import (P5); never bundled |
| Xbox Series | `xbox-series` | Owner-authored controller package |
| PlayStation 4 | `playstation-4` | Authored v2 folder; buttons and four pad PNGs present |
| PlayStation 5 | `playstation-5` | Authored v2 folder; buttons and four pad PNGs present |
| Switch Joy-Con | `nintendo-switch-joycon` | Authored v2 folder; buttons and four pad PNGs present |
| Switch Pro | `nintendo-switch-pro-controller` | Authored v2 folder; buttons and four pad PNGs present |
| Switch 2 Joy-Con | `nintendo-switch-2-joycon` | Authored v2 folder; buttons and four pad PNGs present |
| Switch 2 Pro | `nintendo-switch-2-pro-controller` | Authored v2 folder; buttons and four pad PNGs present |
| Steam Deck | `steam-deck` | Owner-authored controller package |
| Meta Quest 2 | `meta-quest-2` | Authored v2 folder; buttons and four Xbox pad PNGs present |
| Meta Quest 3 | `meta-quest-3` | Authored v2 folder; buttons and four Xbox pad PNGs present |

The ten authored controller folders plus retail produce eleven choices, or twelve when P5 imports
PS3. P11's loader and packer now validate and stage these v2 folders; live acceptance remains open. The former
`playstation-series`, `nintendo-switch`, and `steam-controller` tokens are not aliases or target
packages; do not create empty entries for them. `keyboard-mouse` is an internal provider and never
a choice. PS3 remains conditional on import.
P8 records coverage for each physical source supported by the mapper, including Steam/Deck
controls: art availability does not imply new input-driver support. A control the input layer
cannot bind is recorded separately from a missing icon.

## 5. The flows

### 5.1 Installer — optional PS3 import

The wizard gains one optional page after the Xbox 360 game-data page, **Controller Icons (optional)**:

1. `Skip PlayStation 3 art` (default).
2. `Use a PlayStation 3 package (.pkg)` — a path box and Browse, plus an optional `.rap` box shown
   when the package needs a licence file.
3. `Use an extracted PlayStation 3 game folder` — a path box and Browse (the folder that contains
   `gen/main_ps3.hdr`).

On Next the helper runs `probe-ps3` (read-only) so a wrong source fails on the page, not halfway
through the install. During the Progress stage `install-ps3-scheme` writes
`<install>/assets/controller/schemes/ps3/` with `scheme.toml`, individual controller glyph PNGs
and the `ps_0..3` pad PNGs, and records the source in `install-manifest.toml`
(`[controller_scheme]` table: id, source,
content id, files, bytes, sha256).

The extraction, exactly:

1. **Probe** the PKG header. The file supplied on 2026-10-19 measures 364,734,448 bytes with magic
   `7F 50 4B 47` and content id `UP8802-NPUB30749_00-RBBLITZ0000TRIAL` at `0x30`. The same folder
   has `UP8802-NPUB30749_00-RBBLITZ00000FULL.rap`; the trial package and the full-licence RAP do not
   share a content id, so P5 must either pair the matching RAP or use the folder route. This is
   **unproven** until P5 runs; the page must say which of the two it is doing.
2. **Decrypt** the PKG with Windows CNG (`BCryptDecrypt`, AES-CBC) using only key material derived
   from the user's own package and licence file (the `.rap`); no key is compiled into the helper.
   The extracted-folder route bypasses this step entirely.
3. **Read the PS3 ARK index** (`gen/main_ps3.hdr`) and extract only
   `ui/resource/fonts/gen/buttons.milo_ps3` from `gen/main_ps3_0.ark` by its offset and size. The
   full 350 MB ARK is never written.
4. **Decode** the milo chunk: find the 23-byte header and eight-byte preamble, take the
   512×512 DXT5 payload at header + 31, decode PS3 blocks directly to RGBA, and crop each
   known controller glyph to its visible bounds within the corresponding `slots.toml` grid cell.
   Do not generate a
   distributable full sheet or replace instrument glyphs just because they occupy the same sheet.
5. **Extract the pad art from the 360 scene** (`ui/controller_config/gen/controller_config.milo_xbox`,
   already installed): decode the four `ps_*` 1024×1024 DXT5 images and write `pads/ps_0..3.png`. The
   `ps_*` family is already in the 360 dump, which the project already measured
   ([assets.md](../../tech-guides/assets.md)); the PS3 package is not the source of the pad art.
6. **Validate** the generated scheme with the same validator the custom-package flow uses, then
   write it.

If the package cannot be decrypted, if the content id is not Rock Band Blitz, or if the sheet does
not decode, the helper refuses with a one-line reason and the wizard tells the player to use the
extracted-folder route. The PS3 scheme is **never** written into the repository or the release.

### 5.2 Custom package flow

1. The player follows `assets/controller/README.md` and drops
   `<user_data_root>/controller_schemes/<id>/` with `scheme.toml` and at least one declared PNG.
2. The next boot scans both roots, validates each package, logs one line per accepted/rejected
   scheme, and publishes the list to the settings screen.
3. The Controls row cycles through accepted controller schemes. Selecting one writes `controller.scheme` and
   applies it live.

New packages are not discovered mid-session.
The installer's built-ins are present before the first boot.

### 5.3 In-game selection and hot swap

The Controls page gains one direct select row (`Layout: <name>`, four rows total):

```
Controls
  Input Types
  Interface Mapping
  Gameplay Mapping
  Layout: Xbox 360      <- cycles through valid schemes
```

The `Layout` choices are built from the boot's registry and inserted through
`MenuConfiguration.choices`; `Xbox 360` (`retail`) is always present and is the compiled default. A custom
scheme's `name` is the value, capped at 20 characters.

Hot apply:

- The setting is a native descriptor with `ApplicationStrategy::kHot` **only after its own live
  measurement in P3**; until then the plan does not let the row claim a live effect. The final
  acceptance requires the hot classification with evidence (`strategy_evidence` names the capture
  and log).
- `HotApplier::Apply(kButtonScheme)` publishes the new active controller scheme to the scheme
  runtime and asks the texture override provider to refresh the affected slots. The invalidation is
  queued to the GPU/UI thread, not performed on the guest thread.
- Each click or accepted selector change commits and refreshes controller art on the next
  presented frame. Rapid selections resolve to the latest committed choice.
- The row commits without a restart prompt; leaving Controls and returning shows the new selection.
- The retail **Controller Presets** page uses each supplied pad image when visible and its own
  original texture for omitted slots.
- If the selected package becomes invalid between boots, the boot falls back to `retail`, logs
  `button_schemes: saved scheme <id> is missing, using retail`, and the row shows `Xbox 360`.

### 5.4 Input-aware automatic switching

A small **last-device tracker** watches the raw input that the source gates already read:

- **Controller activity**: a button press, a trigger past its threshold, or a stick past
  `kStickThreshold`, from `SamplePhysicalPad` — never from the SDK's synthetic keyboard-to-pad bits.
- **Keyboard/mouse activity**: a real key-down event, a mouse button, or cumulative mouse motion
  past a small threshold (to ignore a bumped desk), while the window has focus. Mouse motion is
  observed on the existing window/UI event path, not inferred from a synthesized pad.
- A switch is published when the device changes; a short debounce (target 50–150 ms; measured in P4)
  absorbs pad noise. The tracker does not switch on focus loss, and a switch does not change the
  selected controller scheme.
- Ordinary action hints use the built-in keyboard/mouse provider when that is the last active
  family, otherwise the selected controller family, resolving current bindings in either case.
  They start in keyboard/mouse mode. The active **pad** art and explicit Controller Layout preview
  always show the selected controller scheme. There is no timer that forces controller hints
  over keyboard/mouse after selecting a layout.
- Every switch logs `button_schemes: active <id> (device controller|keyboard)`, which is the
  acceptance hook.

### 5.5 Mapping rows and action hints

1. On either mapping surface, retain the action label and draw **all effective bound sources** as
   adjacent images in their stored order, including mixed controller/key sources on interface
   rows. Gameplay's device-specific pages show that page's sources. The row's device scope, not
   last input, determines which bindings are listed. Bound key/mouse icons stay built in when
   the controller layout changes.
2. In ordinary interface hints, filter the effective Interface Mapping to the active family and
   draw its first bound source. Example: controller `[Y, A]`, keyboard/mouse `[Enter, Space]` for
   Confirm draws Y on controller input and Enter on keyboard/mouse input. The mapping row still
   exposes every binding. Preserve stored order; do not sort by display name or button number.
3. Treat keyboard and mouse as one hint family: their combined binding order decides which icon
   is first. If that family has no binding, use an explicit unbound image instead of advertising
   an input that will not perform the action.
4. Interface Mapping controls menus, footers and pause interface hints. Gameplay Mapping and the
   active retail preset control in-song action hints. P8/P10 inspect the existing context rules;
   a gameplay A icon and an interface Confirm icon must not accidentally share a remapped value.
5. Assign, remove, reorder, reset, or switch profile/preset → publish a new effective-binding
   snapshot → refresh visible rows and action hints on the next presented frame. Never feed
   resolved icon identities back into input dispatch.

### 5.6 Acceptance authorization

These are future implementation/acceptance steps, not authorization to drive the game now.
Before any manual or automated game/UI navigation, ask whether the owner wants to perform the
test themselves and wait for the answer, unless they already authorized autonomous UI testing
for that scope. Build with `cmake --build --preset win-amd64-release` before requesting a test
unless the current binary is known to contain the latest changes. Code inspection, host-only
tests, and builds can proceed independently. New host overlays need explicit owner approval;
guest-authored rows, preview widgets and labels follow the authorized guest route.

## 6. Architecture

### 6.1 Modules and owners

| Area | File(s) | Responsibility |
| --- | --- | --- |
| Scheme registry / manifest / images | `src/controller_schemes/{registry,manifest,image,slots}.{h,cpp}` | SDK-free parsing, validation, RGBA loading, slot table; testable without a boot. The installer compiles the same manifest/slot code where it overlaps. |
| Image conversion already available | `src/assets/texture_codec.{h,cpp}`, `scripts/assets/hmx_tex.py`; WIC use in `src/store/album_art_service.cpp` | Reuse DXT decode/word swap and RGBA conversion. The standalone texture envelope and store art serving path are not the scene-record parser or the live override. |
| Slot map / template tool | `scripts/assets/hmx_milo.py` extension + `scripts/controllers/controller_schemes.ps1` | P0/P2 tooling: locate a named scene payload and its `Glyph` table, reuse the existing DXT decoder to export it, emit rectangles, validate a package, build the template. |
| Active scheme runtime | `src/hooks/button_schemes.{h,cpp}` | Holds selected controller layout, last input family, explicit preview state and binding generation; publishes immutable snapshots; logs; owns the registry instance. |
| Input-icon resolver | proposed `src/input/input_icons.{h,cpp}` + existing `src/profile/input_rows.{h,cpp}` / effective binding APIs | P8: ordered physical-source icons for interface/gameplay contexts, first source per hint family, preset inheritance, unbound behavior; built-in keyboard/mouse provider independent of controller packages. |
| Last-device tracker | `src/input/last_device.{h,cpp}` | Raw pad/keyboard/mouse activity, debounce, atomic `LastDevice`; called from the existing poll/event seams. |
| Texture override provider | `src/assets/texture_override.{h,cpp}` + `patches/00xx-texture-override.patch` | Registers a provider with the SDK cache; maps a guest texture fingerprint to a slot; supplies RGBA; invalidates affected textures on a generation bump. The existing `ImGuiDrawer::CreateImageTexture` path only draws in the music-player overlay. |
| Settings | `src/settings/model.h`, `schema.cpp`, `boot.cpp`, `hot_apply_runtime.cpp`, `cvars.cpp` | `SettingId::kButtonScheme`, the descriptor, the boot catalog, the `kHot` applier. |
| Screen | `src/ui/settings_screen.{h,cpp}` | Controller Layout label/select, automatic keyboard/mouse info and guest controller preview; P9 image binding rows; `MenuConfiguration.choices` drives the list. |
| Guest action hints | P10-measured guest draw/label hooks and served UI records (paths to be pinned by P10) | Contextual action identity, remap-aware footers/visual hints and refresh on binding/device/layout changes; no host overlay. |
| Tests | `tests/button_scheme_tests.cpp`, `tests/settings_screen_tests.cpp`, `tests/settings_hot_apply_tests.cpp`, `tests/settings_schema_tests.cpp`, `tests/settings_service_tests.cpp`, `tests/source_gates_tests.cpp` (or a new input tracker test) | The invariants in §8. |
| Installer | `installer/src/{pkg,ark,milo_tex}.{h,cpp}`, `commands.cpp`, `setup.iss`, `install.cpp`, `config.h` | The optional page, probe/install commands, manifest table, refusal messages. |
| Assets | `assets/controller/**` | The contract, template, slot registry, owner schemes; built-ins copied by the installer. |
| Acceptance | `scripts/acceptance_button_schemes.ps1`, `scripts/acceptance_ps3_import.ps1` | §8. |

### 6.2 The SDK texture override (the one SDK patch)

The patch is deliberately **generic and upstreamable**: "a host provider may replace the data of a
guest texture at load time". It does not know about Rock Band Blitz.

P1's interface, abbreviated:

```cpp
namespace rex::graphics {

struct TextureOverrideRequest {
  // Width, height, mip count, format, guest base address/size, tiling, endianness.
};

class TextureOverrideProvider {
 public:
  // Returns a complete canonical BC3 mip chain for a matched texture.
  // The guest base bytes are for identification, not a ready RGBA canvas.
  virtual bool GetOverride(const TextureOverrideRequest& request,
                           const uint8_t* guest_data,
                           std::vector<std::vector<uint8_t>>* host_levels,
                           bool* refresh_target) = 0;
};

// The provider is process-global because the cache is created by the GPU plugin.
void SetTextureOverrideProvider(TextureOverrideProvider* provider);
// Bumps the generation; the cache drops/reloads the textures whose overrides changed.
void InvalidateTextureOverrides();

}  // namespace rex::graphics
```

Why this works for both backends: the base `TextureCache` owns identification and invalidation;
each backend uploads the returned canonical BC3 levels into its existing compressed texture.
The SDK patch remains independent of Rock Band Blitz's slot IDs and manifest format.

Identification strategy for P2 onward, in order of preference:

1. **Content fingerprint**: hash the guest base data (or a stable 4 KB sample) and match a table of
   measured fingerprints for the button sheet and the eight pad images. The table is recorded by
   the P1 trace, not embedded in source as game data; it is a fingerprint file under
   `config/` or a small generated header, like the existing game fingerprints.
2. **Scene-read order**: hook the VFS read of `buttons.milo_xbox` / `controller_config.milo_xbox`,
   set a one-shot expectation, and match the next texture load with the expected dimensions. This
   handles a future build whose pixels differ.
3. **Descriptor match**: hook the guest texture-load function where the 23-byte record and the
   source path are still in guest memory; this is the most precise but the most invasive, and is
   only chosen if 1 and 2 both fail.

Invalidation uses the provider's generation counter. P1 proved narrow candidate invalidation and
full-mip reload on D3D12 and Vulkan. P2 must mark each identified button/pad texture as a
candidate, return no replacement for omitted pads, and rebuild the composed button texture
when the selected scheme changes. Measure the cost again with real partial packages.

### 6.3 Threading

- The active scheme is an immutable snapshot published by the settings commit / input tracker and
  read by the GPU thread. No lock is held across a draw.
- Effective bindings, context and controller layout share a versioned icon snapshot. Mapping rows,
  ordinary hints and the controller preview must not combine stale bindings with a new layout.
- The registry and image decoding are host-thread work; the decoded RGBA is uploaded on the GPU
  thread through the provider.
- The settings commit follows the existing rule: a guest thread never touches the cvar registry;
  the hot applier schedules the host write.
- The override invalidation is a queued GPU/UI-thread action, not a call from the guest thread.

## 7. Packages and prompts

Dependency graph (P11 is the 2026-10-29 v2 bridge; completed prompts keep their ids):

```mermaid
graph TD
  P0[P0 format + slot map] --> P1[P1 texture override]
  P0 --> P2[P2 package + registry]
  P1 --> P3[P3 settings + hot apply]
  P2 --> P3
  P2 --> P8[P8 resolver + built-in key/mouse icons]
  P8 --> P3
  P2 --> P4[P4 input-aware switch]
  P1 --> P4
  P8 --> P4
  P3 --> P4
  P8 --> P11[P11 v2 manifests + physical sources]
  P6a --> P11
  P11 --> P9[P9 mapping-row images]
  P1 --> P9
  P3 --> P9
  P9 --> P10[P10 remap-aware guest hints]
  P4 --> P10
  P0 --> P5[P5 PS3 import]
  P2 --> P5
  P2 --> P6a[P6a authoring kit]
  P3 --> P6b[P6b owner schemes]
  P4 --> P6b
  P6a --> P6b
  P11 --> P6b
  P10 --> P6b
  P5 --> P7[P7 docs + close]
  P6b --> P7[P7 docs + close]
```

> **The authored button PNGs load through v2.** P11 consumes
> the eight controller manifests and the internal keyboard manifest, preserves v1 packages, and
> exposes only physically reported extra SDL controls. Its remaining gate is physical-device
> and on-screen acceptance. P6b starts after P11/P9/P10 and accepts
> button-only layouts with the eight original pad slots still in place. P5's locally generated
> PS3 scheme remains a parallel v1 installer task and is not a prerequisite for testing the eight
> authored layouts; its outcome must be recorded before closing P7.

The historical execution order was P10 → P6b → P7, with P5 in parallel and P11 physical
extra-button acceptance not testable on available hardware. The 2026-11-06 closure decision
above supersedes that acceptance gate; the unobserved routes remain independent checks.
A new host overlay remains outside this plan's authorization.

### P0 — Scene texture decode, slot map and template

**Delivered 2026-10-26.** `hmx_milo.py texture` exports the measured DXT5 first mip
for buttons, blitz icons and controller-config textures; `slots` compares both
34-entry font variants across the 360 and PS3 scenes and writes the 32 drawable
rectangles plus transparent guides. Both platform pairs match. The two font
variants swap the `(` and `*` character assignments between two cells, recorded
as aliases in `slots.toml`. Decodes are in the ignored `out/button-schemes/p0/`.
The 2026-10-26 visual review caught an eight-byte preamble omitted from the
2026-10-19 offset. The earlier PNGs are misaligned and superseded; clean 360
exports are also in the gitignored `assets/controller/template-360/`.

**Goal.** Turn the 2026-10-19 format measurement into a repeatable tool and the authoring contract.

**Deliverable.**
- Extend `scripts/assets/hmx_milo.py` with a `texture`/`export` command that finds a scene's 23-byte
  header and eight-byte preamble, then identifies its DXT5 payload. Reuse the existing word swap and DXT decoder in
  `scripts/assets/hmx_tex.py` (or the C++ codec) to write a PNG; the same path handles the 512×512 sheet
  and the 1024×1024 pads. Do not implement another block codec.
- Read the `Glyph` table (the object records around the texture) and emit
  `assets/controller/slots.toml` with every slot id and rectangle; generate the blank
  `assets/controller/template/buttons.png` and `pad.png` guides.
- Add the measured format record to `docs/tech-guides/assets.md` (a new section, dated 2026-10-19),
  mark the old "Can a UI texture be swapped today? **No**" claim as superseded, and name this plan
  as the successor. The former backlog's format item was resolved by P0 and retired.
- Copy the evidence into `out/button-schemes/format-2026-10-19/` (already done) and cite it.
- **Already landed, reuse it instead of starting over (2026-10-21):**
  `src/assets/texture_codec.{h,cpp}` has the standalone texture envelope, DXT1/DXT5 decode and
  encode, 16-bit word swap and RGBA resampling, pinned by `tests/store_art_tests.cpp`. The
  RhythmVerse art worker uses it for image-to-game conversion; the music player uses
  `DecodePlatformTexture` for game-cover-to-overlay conversion. For P5, use `DecodeDxt5`
  directly on the PS3 scene payload, and `SwapSixteenBitWords` plus `DecodeDxt5` on the
  Xbox pad scene payload, then write individual controller glyph and pad PNGs from RGBA for the
  revised P5 contract. `BuildPlatformTexture` writes a standalone `.png_xbox` / `.png_ps3`
  container, not a
  PNG, and does not parse the 23-byte scene record. `scripts/assets/hmx_tex.py` provides the same block
  decode and PNG output offline; P0 still has to locate the scene payload and `Glyph` table.
- **Keep the DXT5 runtime question separate (measured 2026-10-21).** The codec's DXT5 output
  decodes correctly offline, but a newly encoded DXT5 standalone cover drew with wrong colours in
  the current game path (`docs/tech-guides/assets.md`, "which formats this build actually draws"). That
  result does not prove the planned RGBA cache override works or fails. Preserve the scheme PNGs'
  straight alpha; do not force the transparent button/pad art to opaque DXT1. P1 must measure the
  actual override upload on both backends.

**Verify.** Re-running the command on the 360 and PS3 `buttons.milo_*` reproduces the two decoded
sheets at the same 6×6 grid (the 360 sheet's 30 occupied cells and the PS3 sheet's own art); the two
scenes' `Glyph` tables are compared and either match slot for slot or the mismatch is recorded as a
finding; the pad command reproduces the eight pad images; every slot rectangle lies inside 512×512
and does not overlap; the template has no retail art.

**Don't.** Do not commit the decoded retail/PS3 art. Do not generalize the 23-byte record to every
scene without testing `blitz_icons` and `controller_config`. Do not claim the DXT5 hypothesis is
proven for a scene that was not decoded.

### P1 — Texture override seam (SDK patch) and marker spike

**Status (2026-10-27): P1 complete on D3D12 and Vulkan.** Owner runs prove
visible button and pad replacement, full pad mip coverage, and live restoration
in both directions on each backend. Frame traces place both reloads before the
first post-switch `XE_SWAP` on each backend and record the observed intervals.
The noisy trace and manual flag toggle do not isolate GPU upload cost from
other frame work.

**Implementation checkpoint (2026-10-27):** `0043-texture-override.patch` and the
internal `RB_BLITZ_P1_*` probe compile with D3D12 and Vulkan. The provider returns
canonical BC3 blocks encoded from generated RGBA marker art, rather than RGBA
directly: both current backends retain a BC3 host image for these DXT5 textures,
so an RGBA upload would require changing their image/view formats. The guest
bytes and scenes remain untouched. The candidate trace below identifies likely
button and pad hashes. The marker and switch runs below supply the live
evidence that was pending at this checkpoint.

**Owner trace (2026-10-27):** `out/button-schemes/p1/d3d12-20261027-183250.log`
completed with the trace enabled and no overrides selected. Its only 512×512
BC3 candidate is `3F044908A62A89AD` (#5), the likely button sheet. At the
Controller Presets visit, 1024×1024 candidate `06FFB32889EA3A64` (#32)
appeared with two 64×128 arrow textures (#33–34), making it the likely first
pad slot; three further 1024×1024 candidates (#35–37) appeared seconds later.
Those fingerprints were hypotheses until the marker run below. The trace
has no replacement or generation timing evidence because no hashes were supplied.

**Owner marker run (2026-10-27):** `out/button-schemes/p1/d3d12-20261027-184046.log`
confirms replacements for `3F044908A62A89AD` (512×512 button sheet) and
`06FFB32889EA3A64` (1024×1024 first pad slot). Owner screenshots show the
probe's deliberate white three-stripe glyph in menu prompts and a magenta
rectangle over the controller preset art. The underlying art remains visible
in that screenshot; the reason has not been isolated. This run proves the
selected texture draws but does not yet establish a clean standalone pad image. No marker-switch
event or `Texture override generation` timing line occurred in the log, so
generation cost and retail restoration still need a live check.

**Full mip correction (2026-10-27, awaiting owner retest):** The next owner
capture (`out/button-schemes/p1/d3d12-20261027-184953.log`, recovered from the
build log) used the empty DLC roots: the scan reported zero packages. It again
showed the magenta rectangle mixed with the retail pad art. The previous P1
override uploaded BC3 level 0 while leaving guest mips in the host image, so
minification could blend both. `0043-texture-override.patch` now accepts and
uploads a complete BC3 mip chain on D3D12 and Vulkan; invalidation also reloads
both base and mip levels when retail art is restored. The release build and SDK
patch replay audit pass. A new owner screenshot and switch timing are still
needed at this checkpoint to verify the visual result and finish P1 acceptance.

**Owner retest (2026-10-27):** A screenshot from the rebuilt D3D12 probe now
shows a solid magenta 1024×1024 pad region with no retail controller art
bleeding through. `out/button-schemes/p1/d3d12-20261027-190406.log` confirms
the button sheet was replaced at one level and the pad at seven levels; the
empty DLC roots yielded a cache hit with zero packages. This confirms the
full-mip correction visually. That log had no marker-switch or generation
timing event; the later run below supplies them.

**Owner live switch (2026-10-27):** `out/button-schemes/p1/d3d12-20261027-191202.log`
records `marker switch off` at 19:12:49.592 and `marker switch on` at
19:13:10.849. Each generation invalidated the two matching texture candidates;
the texture-request CPU portion logged 6 µs and 5 µs respectively. The button
and pad replacement requests on the return to markers were logged 68 and 70 ms
after the switch event. The owner confirmed that retail art returned and that
both markers returned after removing the flag. The boot used the empty DLC roots
and loaded zero DLC packages. This establishes the live D3D12 override and
restoration without a guest scene edit. The log does not provide a rendered
frame-time sample or prove the one-frame presentation bound; Vulkan is compiled
but has no live result yet.

The acceptance script now has `-MeasureFrames`, which enables the SDK's
`[VdSwap]` and `[XE_SWAP]` interval trace for an owner-run switch. This is
diagnostic mode only; normal P1 probe runs keep the quieter log settings.

**Frame trace acceptance (2026-10-27):** The owner repeated the off/on switch
with `-MeasureFrames`; evidence is
`out/button-schemes/p1/d3d12-20261027-191829.log`. On switch-off at
19:19:28.851, the cache invalidated both candidates and loaded the retail
1024×1024/7-mip pad at 19:19:28.858 and 512×512/1-mip button sheet at
19:19:28.858, before the next `XE_SWAP` (#2746) at 19:19:28.862. On
switch-on at 19:19:34.979, both marker replacements loaded at
19:19:34.986–.989 before the next `XE_SWAP` (#2936) at 19:19:34.994.
Those two first post-switch `XE_SWAP` intervals were 13,091 µs and 15,398 µs;
the corresponding guest `VdSwap` intervals were 12,472 µs and 12,677 µs.
Candidate invalidation logged 5 µs for each change. This trace mode is noisy
and its intervals are observations, not an isolated GPU cost measurement; the
switch frames showed no spike relative to nearby frames. Only the two selected
hashes were replaced, and the owner confirmed the visible state in both
directions. The D3D12 one-frame request bound is satisfied.

**Vulkan live acceptance (2026-10-27):** The owner reported that the same
marker and retail toggle looked correct on Vulkan. Evidence is
`out/button-schemes/p1/vulkan-20261027-192321.log`: the button and pad hashes
were replaced at one and seven mip levels respectively, then both candidate
textures were invalidated on switch-off at 19:28:59.891 and switch-on at
19:29:09.428. The retail pad and button levels loaded by 19:28:59.893, before
the next `XE_SWAP` (#5502) at 19:28:59.894. Both marker levels loaded by
19:29:09.433, before the next `XE_SWAP` (#6022) at 19:29:09.448. Candidate
invalidation cost 5 and 6 µs. The first post-switch intervals were 183,012 µs
off and 21,083 µs on; nearby 60-frame pre-switch medians were 16,574 and
16,667 µs. The 183 ms interval includes about 180 ms before the off event, so
it cannot be attributed to the texture reload. This boot used empty DLC roots
with zero packages, reached normal execution completion, and logged no GPU
error. The Vulkan one-frame request bound and visible switching are accepted.

The owner-run probe is `scripts/acceptance/acceptance_button_schemes_p1.ps1`. Run it first
without hashes, visit the menu prompt band and Controller Presets through the route above, close the game,
and inspect the copied `out/button-schemes/p1/d3d12-*.log` candidate lines. Once
the two slot hashes are identified from that trace, rerun with `-ButtonHash HEX
-PadHash HEX -Switchable`; creating/removing the printed `markers-off.flag`
toggles retail/marker art in the running game. Capture both states, note the
`Texture override generation` CPU timing line and frame timing, then repeat with
`-Backend vulkan` if that backend can run. The script launches the game but leaves
all navigation and screenshots to the owner. It pins `--dlc_root` and
`--dlc_library` to its empty `out/button-schemes/p1/empty-dlc` directory so
subsequent probes do not scan the owner's DLC library.

**Goal.** Prove a host texture can replace the button sheet and one pad slot in a live boot without
touching the guest scene, and measure the cost of switching it.

The store's `.png_xbox` serving path and the music player's `CreateImageTexture` upload are working
examples of conversion and rendering, but neither replaces an already loaded, scene-embedded guest
texture. P1 starts at the guest texture identity, upload and invalidation seam; it does not rebuild
the DXT codec or duplicate the overlay renderer.

**Deliverable.**
- The SDK patch under `patches/` (with `patches/README.md`), applied by
  `scripts/setup/apply_sdk_patches.ps1`; a generic `TextureOverrideProvider` as in §6.2; both D3D12 and
  Vulkan backends compile.
- `src/assets/texture_override.{h,cpp}`: the project provider, fingerprint table and generation
  invalidation.
- A spike that replaces the button sheet with the generated `test-markers` sheet and one pad image
  with a solid marker; it is enabled by an internal cvar/env (not the final settings row) so the
  spike can be run before P3.
- A trace that identifies the slot textures (dimensions + fingerprints + scene-read order) and
  records the switch cost.

**Verify.** A boot on the menu shows the marker glyphs on the prompt band and the marker pad on the
retail Controller Presets page; a second boot without the spike shows retail art. A scheme change
replaces both within one frame after the generation bump; the frame cost is measured and recorded.
The untouched textures are unchanged (hash/screens). At least one backend is measured; the other is
recorded as unproven if it cannot be run.

**Don't.** Do not read or write game pixels from the repo. Do not hardcode guest addresses. Do not
fall back to editing the guest scene and call it a hot swap.

### P2 — Scheme package, registry and validator

**Delivered and owner-accepted on D3D12 (2026-10-27).** `src/controller_schemes/` parses and validates the
individual-slot manifest, decodes straight-alpha RGBA PNGs with WIC, fits each image into its
measured rectangle, preserves untouched canonical BC3 blocks, and composes full pad mip chains.
The boot scans install and user roots, logs its catalog/rejections, and the P1 provider routes the
identified button and eight pad fingerprints to the selected package. Until P3 supplies the
setting, normal boots select `retail`; `RB_BLITZ_SCHEME` selects a package for P2 development
acceptance. `scripts/controllers/controller_schemes.ps1` validates and packs packages. The generated
`out/button-schemes/p2/fixtures/` has all-slot markers, one-glyph, one-pad and invalid packages;
it is gitignored and contains no game pixels. `ctest -R button_scheme` pins parser, fit,
original-block preservation, the tiled/endian inverse and all ten scene fingerprints. The
owner's first one-glyph screenshot exposed retail A pixels below the measured UV rectangle;
clearing the containing atlas cell fixed that artifact. The owner retest confirmed a clean magenta
A frame, an unchanged A prompt with the pad-only package, one magenta `xbox_1` controller-preset
image and original art for the other pad images. Logs
`out/button-schemes/p2/d3d12-one-glyph-20261027-202258.log` and
`out/button-schemes/p2/d3d12-one-pad-20261027-202327.log` record the button override at one mip,
the pad override at seven mips, successful catalog discovery, deliberate rejection of the invalid
fixture, 3,811 µs button composition and 111 ms boot-time pad preparation. The owner performed
the UI checks with `scripts/acceptance/acceptance_button_schemes_p2.ps1`. P2 package behavior on Vulkan
remains unmeasured; P1 already measured the underlying override seam there.

**Goal.** Make a scheme a folder the game can validate and load, before any UI exists.

**Deliverable.**
- `src/controller_schemes/`: manifest parsing, id/name validation, image loading to RGBA8, the
  slot table, discovery from the two roots, duplicate/shadow rules, fallback ordering, and a
  `Summary()` for the boot log. Parse the §4.3 individual-slot manifest. Each absent button or pad
  key intentionally keeps the corresponding original slot; an explicitly declared broken file
  rejects the entire scheme. A button-only or pad-only scheme is valid if it has replacement art.
- Implement the §4.1 fit/center transform for variable-size PNGs using the exact `slots.toml`
  rectangles. Clear a supplied button rectangle before inserting its resized image so its
  transparent pixels do not reveal the prior glyph; preserve canonical original BC3 blocks
  unaffected by any replacement rectangle instead of recompressing the entire sheet. Test that
  unlisted art still decodes like the user's original sheet. Preserve original game art only in
  memory or a user-local cache, never in a distributable package. Supply complete BC3 mip chains through
  P1's provider. For each absent pad slot, let the SDK load that original guest texture unchanged;
  for a declared pad, use the shared image or its specific image with the documented precedence.
- Pin the base-game decode/composition route in host tests: the P1 callback's `guest_data` may be
  tiled and endian-swapped, so raw bytes are not a ready RGBA canvas. Reuse the measured scene
  decoder or a proven SDK conversion route; do not assume linear BC3 input. Generate the final
  texture before GPU-thread upload where practical, then invalidate only affected textures.
- A dynamic controller catalog, with Xbox 360 always present and PS3 gated on local import.
  The originally planned seven identities were superseded by §4.6's eight authored folders;
  P11 makes them valid without adding an id allowlist. Keyboard/mouse remains a separate
  internal dependency, never a scheme choice or user-shadowable package.
- `scripts/controllers/controller_schemes.ps1 -Validate -Pack`: validates the owner tree and copies built-ins
  into the install layout; accepts a `-Scheme <dir>` for one package.
- Tests: valid/invalid manifests, reserved ids, duplicate ids, missing/extra declared files,
  unknown slots, zero/oversized dimensions, alpha/format requirement, one-slot packages,
  intentionally omitted instrument glyphs and pads, original-block/pixel preservation,
  old-art clearing
  inside a supplied transparent slot, 128×128→32×32 and 64×50→32×25 proportional fits,
  centering/transparent padding, shared-versus-specific pad precedence, fallback ordering,
  custom-id user shadowing, reserved-family protection, and rejection of `kind = "keyboard"`.
- The generated `test-markers` scheme and a deliberately invalid fixture for the tests.

**Verify.** `ctest -R button_scheme` green; the boot log lists the schemes and the rejected
packages. A valid non-native-size PNG is accepted and fitted; an oversized or corrupt PNG is
rejected with a reason. A one-glyph scheme visibly changes only that glyph while instrument
glyphs and every omitted pad remain the user's original art; supplying one pad changes only the
named texture. If a package supplies buttons, its composed button sheet has all required mip
levels and swaps live via P1; a pad-only package leaves the button texture untouched.

**Don't.** Do not let the registry depend on SDL, the GPU or the guest; it is a host-only module and
the installer compiles its pure parts.

### P3 — In-game selector, persistence and hot apply

**Delivered and owner-accepted on Vulkan, 2026-10-27.** The first live boot showed that package discovery ran
after menu authoring, freezing the selector at Xbox 360. The owner also replaced the extra layout
page with one `Layout: <name>` row directly on Controls. A second live test confirmed cycling but
showed unchanged A/B footer glyphs: while Xbox 360 was selected, the provider returned before
marking the original button sheet as a texture-cache refresh candidate. It now tracks matching
button, pad, and icon textures even on a retail boot. The rebuilt release and five focused host
tests pass. Owner screenshots show One Glyph changing A, Test Markers changing A/B, and Xbox 360
restoring retail art; `rb_blitz_397.log` records the button-sheet refresh and no pending restart.
The owner then confirmed One Pad draws the magenta `xbox_1` image on Freakish while Default keeps
original art; `rb_blitz_398.log` records the seven-mip pad override. After saving One Glyph and
relaunching, the start prompt still displayed the magenta A; `rb_blitz_399.log` records One Glyph
selected and its button sheet composed during boot. All three logs are in
`out/build/win-amd64-release/logs/`. The in-song selector has host-test coverage; no separate
in-song live capture was required for P3 acceptance.

**Goal.** The player can choose a controller layout in Help & Options and see it without a restart.

**Deliverable.**
- `SettingId::kButtonScheme` (`controller.scheme`, value kind enum/string token) with a descriptor,
  the boot's scheme catalog, and `MenuConfiguration.choices["controller.scheme"]` from the same
  catalog.
- One `Layout: <name>` selector directly on Controls (`Xbox 360` + valid controller schemes),
  with an in-song twin. There is no layout submenu or unrelated information row.
- The `kHot` applier that publishes the active controller scheme and invalidates the overrides,
  with `strategy_evidence` filled from P3's own live measurement. Until that measurement exists, the
  row is not allowed to claim `kHot`.
- Persistence through `settings.toml`; a missing/invalid saved token falls back to `retail` with a
  log line.
- Tests: generated Controls row order in both contexts, label uniqueness, help coverage, descriptor
  choices, commit and restart classification, the hot applier called once per accepted choice,
  and rapid choices applying the latest selection.

**Verify.** Controls shows `Layout: Xbox 360` and cycles through every valid package found at boot.
Each accepted selection changes the row and controller art on the next presented frame. No Apply,
page exit, or later pad input is needed. A one-glyph scheme
changes its glyph and retains its original pad; a pad-only scheme changes its pad on the retail
Controller Presets page and retains original button glyphs. Leaving shows no restart prompt; a new
boot restores the saved selection. Choosing Xbox 360 restores base-game controller art. The boot
log names the active scheme.

**Don't.** Do not add a dead row when no scheme is installed (`Xbox 360` is always valid). Do not
persist a list index or a label; the token is the wire value. Do not mark the row `kHot` before the
live effect is measured.

### P4 — Input-aware automatic switching

**Host checkpoint (2026-10-28):** `src/input/last_device.{h,cpp}` starts in
keyboard/mouse mode, tracks the selected controller scheme independently, and
publishes a versioned state. The raw window key-down, mouse button/wheel and
cumulative mouse-motion events feed it; the guest poll feeds only
`SamplePhysicalPad`, which excludes synthetic devices. Pad buttons, triggers
above 30 and stick axes beyond `kStickThreshold` count on a fresh edge. A 12 px
cumulative mouse threshold and 100 ms family-switch debounce suppress motion
noise and rapid alternating events. Focus loss clears pointer and pad-edge
state without changing the active family. `icons::CaptureActive` consumes the
same family/layout snapshot for P9/P10 guest hint rendering; changing family
does not change the texture provider's selected controller pad art. Boot,
selection and family switches emit `button_schemes: active … (device …)` lines.
The release build and `last_device`, `input_bindings`, and `button_scheme`
host tests pass. `scripts/acceptance/acceptance_button_schemes_p4.ps1` builds and
captures the owner-run UI test. P9/P10 have not connected this state to
guest hint drawing yet.

**Owner-run D3D12 evidence (2026-10-28):**
`out/button-schemes/p4/d3d12-20261028-152254.log` starts with
`active retail (device keyboard)` at 15:22:56.493, then records eight
alternating family changes from 15:24:02.927 through 15:24:23.510. The
shortest interval between changes is 1.036 s, so this run exercises both
directions but does not measure the 100 ms debounce boundary. A subsequent
host-only correction retains an opposite-family event received inside that
window and publishes it at the deadline unless new activity from the current
family cancels it. `last_device` tests cover that case; the owner log predates
this correction. The boot used
SDL's physical pad driver; `SamplePhysicalPad` excludes synthetic devices.
No non-retail layout was selected, and the log has no visual capture. Pad-art
independence and visible keyboard/controller hints remain unproven. The
underlying guest hint route is P10 work, so a family log alone cannot close
the visual part of P4.

**Owner-run non-retail acceptance (2026-10-28):**
`out/button-schemes/p4/d3d12-20261028-153751.log` records an in-game
`controller.scheme` commit to `one-pad` at 15:38:37.575, a GPU-side selection
at 15:38:37.746, and the `xbox_1` pad override at 15:38:57.087. Between
15:39:10.921 and 15:39:42.068 it records three controller-to-keyboard
round trips, all with `active one-pad`; there is no layout change in that
interval. The owner reports that One Pad stayed selected and the same magenta
pad art remained after starting with a controller and after using the keyboard.
The supplied Controller Presets screenshot shows the magenta fixture. This
accepts P4's selected-pad-art stability and device-family tracking on D3D12.
The screenshot still shows retail A/B footer glyphs: guest hint drawing has
not consumed `icons::CaptureActive` yet and remains P10, not an accepted
keyboard-hint result. The 100 ms debounce boundary is host-tested but not
timed in the live run; Vulkan has no P4-specific live run.

**Goal.** Controller movement selects the controller art; keyboard/mouse input selects the keyboard
art; the switch is immediate, stable and logged.

**Deliverable.**
- `src/input/last_device.{h,cpp}`: raw activity detection, thresholds, debounce, focus handling,
  no synthetic pad bits.
- Integration with `src/hooks/button_schemes.cpp` and P8's resolver: ordinary hints use built-in
  keyboard/mouse icons or the selected controller family with effective bindings; pad art and the
  explicit Controller Layout preview stay on the selected controller family.
- Built-in key/mouse provider available without any controller package; D8's device-safe fallback.
- Tests: the boot's initial keyboard state, key event, mouse button, mouse motion threshold, pad
  button/trigger/stick, focus loss, no switch on the SDK's synthesized pad bits, no flapping across
  alternating inputs, no missing-keyboard-package fallback to controller art, no selectable
  keyboard layout, and a switch that does not change the selected controller scheme or preview.
- Boot/acceptance log lines.

**Verify.** In a live boot, press a key or use the mouse → ordinary hints use built-in key/mouse icons; move/press
the pad → it changes back; alternating inputs does not flicker; the controller page still shows the
selected controller pad; the log names each active scheme. A physical pad arm is recorded manually
if the harness has no virtual pad.

**Don't.** Do not use the merged guest pad state or a `key_down` that includes synthesized input.
Do not switch on focus loss or on a single mouse-motion pixel. Do not call the texture cache from
the guest thread.

### P5 — Optional PS3 import in the installer

**Status (2026-11-04): extracted-folder installer import and game UI selection verified; the owner's finalized retail `.pkg` route is unavailable under the no-bundled-key constraint.**
The private PS3 contact sheet, individual source crops, complete grid cells and
`ps3-source-bounds.toml` cover all 32 slots, including the two transparent cells.
The current reference scheme declares 15
controller glyphs and four `ps_*` pad diagrams. The installer now generates a
local v1 `ps3` scheme from an extracted game folder. Its runtime menu appearance
and selection were checked in an isolated game session.
P5 may continue to emit a v1 `ps3` scheme: P11 must preserve that validated format and its
reserved trusted-install behavior. P5 does not need to fabricate v2 physical-source entries.

**Goal.** A player with extracted PS3 game files gets a PS3 layout in the list,
generated locally from only the needed art. A supported non-finalized `.pkg` may
supply the same scene directly; finalized retail `.pkg` files need an unavailable key.

**Deliverable.**
- The **Controller Icons (optional)** wizard page with Skip / `.pkg` / extracted
  PS3 folder, and a read-only probe on Next.
- Helper commands `probe-ps3` and `install-ps3-scheme`; PKG header/probe, selective
  non-finalized package reading via its QA digest stream, explicit refusal of finalized
  retail packages (whose data requires a separate AES-CTR package key),
  the PS3 ARK index reader, the single `buttons.milo_ps3` extraction, the DXT5 decoder, the 360
  `ps_*` pad extraction, and the scheme writer. The validator from P2 is reused.
- Installer manifest `[controller_scheme]` table; report lines; refusal messages for a wrong
  content id, unsupported retail encryption, package index failure and decode failure.
- Tests: PKG header/content id rejection, retail encryption diagnostic, folder probe,
  and no full-ARK output. The non-finalized package/ARK reader still lacks a real
  package acceptance fixture; an AES test vector is inapplicable without a key.
- An acceptance run against the user's package and the extracted `assets/game/ps3` reference.

**Measured outcome, 2026-11-04.** The owner's 364,734,448-byte TRIAL `.pkg` has a
`0xC0` header and finalized retail revision `0x8000`; the read-only probe reports
that a package decryption key is required. The local `rock-band-tools` script uses
the QA-digest stream for non-finalized packages and cannot decrypt this retail file.
The extracted-folder probe and sandbox import succeeded. The import wrote only a
v1 manifest, 15 button PNGs, and four PS3 pad PNGs; all 19 images matched the
private reference exports pixel for pixel. No whole ARK or Sony key was written.
The Inno setup and updater compile, and the installer tests pass. The autonomous
game run found PlayStation 3 in the PlayStation group and applied it live. The
Xbox Controller Presets page showed retail fallback for its `xbox_*` pad slots;
it does not display the imported `ps_*` slots.

**Verify.** The generated `ps3/buttons/<slot-id>.png` files match the corresponding PS3 reference
cell art for the known controller glyphs; omitted instrument glyphs remain from the user's 360
base game when the package is selected. The PS3 `Glyph` table matches the 360 sheet's slot
rectangles (a mismatch stops the package as a finding, because the host override maps by slot);
`ps3/pads/ps_0..3.png` match the 360 `ps_*` art and omitted `xbox_*` pads remain original; the
install contains no game archive and no key; the PS3 scheme appears in the page and hot-swaps like
the others. The folder route passes even when the PKG decryption route cannot be exercised.

**Don't.** Do not bundle, download or log a Sony key. Do not copy the whole PS3 ARK. Do not write
the generated scheme into the repository. Do not accept a package whose content id is not a Rock
Band Blitz PS3 id without an explicit, logged override.

### P6a — Authoring kit and built-in scheme pipeline (not blocked)

**Status (2026-10-28): delivered without owner art.** The standalone guide, blank guides,
slot registry, original one-button and one-pad examples, individual-file private exporters,
fit-reporting validator, and installer staging pipeline are in the tree. Both examples validate;
the Xbox 360 private reference exports to a valid package-shaped local folder. A two-file
synthetic authored fixture was staged and compiled by Inno Setup, while a copied retail glyph
was rejected by the stage audit. The 2026-10-28 follow-up removed the five-name packaging list:
the installer now stages every validated direct folder under `assets/controller/schemes/`, while
the examples live separately under `assets/controller/examples/`. User layouts with non-system
ids may shadow installed authored layouts. The setup and updater include the guide, blank
templates, slot map, and original examples beside the game; players copy their packages into
the selected save-data root's `controller_schemes/` folder, which the game validates at boot.
The former five-family list was superseded by the eight direct authored controller folders in
§4.6. P6b uses those folders; P11 adapts this pipeline to their v2 manifests.

**Goal.** Everything the owner needs to paint and drop a scheme, plus installer plumbing that
discovers any validated authored package. Built-in keyboard/mouse resources belong to P8 and
do not depend on the owner drawing a Keyboard scheme.

**Deliverable.**
- The final user-facing `assets/controller/README.md`, template, `slots.toml`, validator, and an
  example scheme with a simple procedurally drawn original icon (the `test-markers` scheme is a
  generated test fixture, not a shipped one). Write the README as a complete custom-template/package
  tutorial, not a link back
  to this plan. Cover every topic listed in §4.4 and show a minimal valid `scheme.toml` with one
  button image, then an optional pad-slot example. Explain where the user's files go and how to
  validate them before a boot. Keep it in sync with the implemented P2 parser and validator.
- Update the local export/template scripts to offer the new individual-file contract while keeping
  decoded game art in the gitignored local reference only. Provide blank individual glyph/pad
  guides or an extraction guide from `slots.toml`; no authored scheme requires a full sheet.
- The installer `[Files]` entry and build step that copy `assets/controller/schemes/` into
  `<install>/assets/controller/schemes/`; the audit rule that the folder contains only original art.
- A partial-scheme test: one original 128×128 glyph PNG for a measured button slot is accepted,
  resized and loaded without any pad PNG or copied retail glyphs. A second example replaces one
  pad while all seven other pad textures retain base-game art.

**Exit criteria.** `assets/controller/README.md` exists in the tracked authoring kit and a reader
can follow it alone to make and validate a one-button custom scheme: it specifies image format,
source size limits, manifest syntax, stable slot IDs, expected art/tint/alpha, proportion-preserving
resizing and transparent padding (including the 128×128→32×32 and 64×50→32×25 examples), optional
pads, per-slot base-game fallback, file placement, next-boot discovery and licensing. Run the
documented commands on that example and a non-square image; the validator accepts both and
reports the computed destination dimensions. An install copies exactly the authored scheme files;
the audit finds no game pixels under tracked `assets/controller/` or in the distributable.

**Don't.** Do not start from a decoded retail sheet as committed art. Do not ship a scheme the owner
has not authored or licensed.

### P6b — The owner's ten controller layouts and visual acceptance

**Status (2026-11-04): ten packages validate and stage; all ten select and show their Controller Presets diagrams, with in-song and physical-source checks open.**
The ten direct controller folders in §4.6 have button PNGs; eight declare four pad PNGs each. The
`keyboard-mouse/` folder has 94 declared key/mouse PNGs and is an internal resource. P11's
loader and packer validate and stage them. The editable pad SVGs are
authoring sources, not installable diagrams. P5's optional PS3 import may proceed separately.

**2026-11-04 host checkpoint.** At the owner's request, P6b host work proceeded while the
remaining P10 live checks are deferred to the owner's later test. The release build passed and
staged the exact ten authored IDs plus `keyboard-mouse/` separately. The audit in
`out/button-schemes/p6b/host-audit.txt` compared every staged file with the loader's declared
list and source hash, decoded each staged package's PNGs, and found no packed SVG or phantom
family aliases. `button_scheme` passes with all ten package input counts and pad counts checked,
including PlayStation Share/Create and touchpad separation, PS5 microphone, Nintendo positional
face slots, Deck extras, Quest grip mapping, and reserved-source rejection. Quest 2/3 declare
19 inputs each and no Back or D-pad sources; those unavailable inputs and physical-device
exposure remain for live assessment. No PS3 package is installed in this build. The owner chose
to test the UI later, so selectable-menu, hint, pad-art, and device checks remain unproven.

**Start condition.** P11's v2 loader/packer, source capture and internal keyboard provider pass;
P9's overflow and in-song checks and P10's guest hint routes pass. The owner's current ten
controller folders are the source files; do not wait for the removed `playstation-series`,
`nintendo-switch`, or `steam-controller` folders or for finished pad art.

**Goal.** Integrate and visually accept the exact ten authored controller choices, the retail
default, the conditional PS3 choice, and the always-available internal keyboard/mouse art.

**Deliverable.** Validated, declared PNGs from the ten direct source folders staged under
`<install>/assets/controller/schemes/<id>/`; the internal keyboard/mouse images staged separately
from the selectable catalog; a catalog without phantom family aliases; a final pass on menu,
Help & Options, Gameplay Mapping, Interface Mapping, gameplay HUD, pause, results and the retail
Controller Presets page. Record default/rebound hints, first-source ordering, immediate selection
effect, and any input source absent from a real device. Xbox 360 and imported PS3 art are never
copied into tracked authored folders.

**Verify.** All ten installed controller ids load and can be selected; keyboard/mouse never
appears as a controller choice. Each supplied button image resolves from its v2 `source`, and
`slot` is used only for the corresponding legacy atlas replacement. PlayStation Share/Create
resolves as `pad:back`, its touchpad click remains distinct, Nintendo face buttons resolve by
position, and Steam Deck QAM, paddles and trackpad clicks are offered only where the connected
device exposes those SDL buttons. PS5 `misc1` uses microphone art. Guide/Home/Steam/Power and
unreferenced Deck `+`/`−` images are not offered as gameplay sources. No pad SVG is packed;
omitted pad slots retain their original images. Check non-native-size PNG fit, binding
refresh, family switching and keyboard icons remaining unchanged across controller choices.
Store acceptance evidence under `out/button-schemes/p6b/`. If PS3 is unavailable, record its
acceptance as unproven rather than fabricating art. Ask whether the owner wants to perform each
live UI test before driving the game; a build must contain the latest change first.

**Don't.** Do not infer a physical input solely from a filename or screenshot, alias an
unavailable extra SDL button to an Xbox target, edit owner art to make a manifest validate,
ship temporary pad SVGs, or commit PS3-extracted art.

### P7 — Documents, audit and close

**Closed 2026-11-06.** The documentation and payload audit described above are recorded;
the owner will test the outstanding live cases independently.

**Goal.** The change is recorded where the project looks for it.

**Deliverable.**
- `docs/engine/toggles.md`: the R4 row says implemented, names the modules and the Controller Layout
  page, and states the on-by-default decision (D7).
- `docs/settings/plan.md` §3: the Controller Layout page and the `controller.scheme` row; the page's
  row count; the hot classification and its evidence.
- `docs/settings/menu.md`: the Controls page's fourth row and the retail Controller Presets route.
- `docs/settings/status.md`: the live state and any open items.
- `docs/tech-guides/assets.md`: the 2026-10-19 format section (P0) and the PS3 button-sheet route.
- `docs/tech-guides/assets.md`: the old "pin the sheet format" item is resolved by P0; any remaining
  work is named.
- `docs/reference/known-issues.md`: the PS3 trial/full RAP caveat, unsupported physical controls
  or unmeasured hint routes, connection paths that hide extra SDL buttons, and any backend left
  unproven. Static default-key icons after a
  rebind are a failed R12 acceptance item, not an accepted D12 limitation.
- `docs/tech-guides/distributable.md` and `scripts/setup/audit_distributable.ps1`: no PS3 art and no game art
  in the payload.
- `patches/README.md`: the texture override patch.
- `docs/README.md`: maintain the existing plan row; move the plan to `finished/` only when
  P9/P10, the testable portions of P6b, and P7 pass, with P11's physical extra-button
  acceptance marked not testable and P5's import outcome explicitly recorded.
- `assets/controller/README.md` and `controller-scheme-v2-format.md`: distinguish installed v1 user-package
  instructions from implemented v2 authored layouts, internal keyboard resources, live source
  availability, and the declared-image-only packer. Remove the current "proposed" warning only
  after P11 actually works.
- Run `python .github/skills/documentation/scripts/check_docs.py` and `git diff --check`.
  Resolve every new finding in files touched by this plan. Record unrelated pre-existing checker
  failures separately rather than silently treating them as this feature's acceptance result.

### P8 — Effective-binding icon resolver and built-in keyboard/mouse provider

**Status (2026-10-28): P8 host resolver delivered.** `src/input/input_icons.{h,cpp}` reads the
published effective-input snapshot, preserves binding order, selects the first source in the
active family, maps physical pad sources to controller slots or a built-in keycap, and renders
host key/mouse keycaps as original RGBA images. A selected package's declared button image is
returned when available; an omitted slot remains a retail-sheet reference. Snapshot revisions
change after input publication. Host tests cover reorder, family/layout choice, explicit empty,
reset, preset change, source catalog, and package fallback. The resolver is not yet consumed by
guest mapping rows or hints; P9/P10 own those rendering paths and their live acceptance.
This is the delivered v1/compiled-provider state. P11 extends it to v2 `[[input]]` images and
distinct SDL sources; this historical P8 status does not assert v2 support.

The input parser accepts **16 pad targets plus eight stick directions**; the icon catalog
maps 14 pad targets to the measured sheet slots and renders Start, Back, and all eight stick
directions with original built-in keycaps. It covers all seven accepted mouse sources (five
buttons and two wheel directions). Key names are accepted as SDL-style strings by the profile
parser; the renderer draws printable alphanumeric legends and marks a legend it cannot render
with a neutral `?` image and a diagnostic. Steam Controller and Steam Deck back grips, touchpads
and other device-specific controls have no bindable source in the current driver, so package art
does not imply input support for them. Every controller family uses the same physical source
vocabulary and slot IDs; only its selected artwork changes.

Read/invalidation seams: `InputStore::Publish` publishes after a durable binding commit and
`ObserveControllerPreset` republishes after the retail preset changes. `icons::Capture` holds
one `CurrentInput()` pointer and its revision. `icons::Ordered` reads `general.Effective`,
`controller.Effective`, `keyboard_mouse.Effective`, or `music.Effective` directly, so a row's
saved source order and explicit empty value survive without copied defaults. A caller captures
again after a commit, reset, preset/profile publication, layout change or last-device change;
there is no separate icon cache to invalidate. `icons::First` filters the ordered list by the
active family and returns a neutral unbound image if that family has no source. Guest display
consumption remains P9/P10's responsibility.

**Goal.** One source of truth resolves physical input images for every mapping row and game hint,
without a selectable keyboard scheme or a dependency on the owner's controller art.

**Deliverable.**

- Inspect the current Interface Mapping, Gameplay Mapping, profile, default/preset inheritance,
  source-order and source-gate APIs. Record the exact read/invalidation seams and test fixtures;
  do not copy the historical §2.2 default list into a second binding implementation.
- A shared, host-testable resolver (proposed `src/input/input_icons.{h,cpp}`) exposing ordered
  icon descriptors for all sources and the first source per active family. Inputs include action
  identity, interface/gameplay context, effective profile/preset, controller family and version.
- Built-in keycap/mouse images or rendering, covering the binding system's accepted key/mouse
  sources. Resources are original/licensed, ship with the application, cannot be replaced through
  controller packages, and have neutral unsupported/unbound images with diagnostics.
- Controller physical-source icon lookup for all §4.6 families. Synthetic markers suffice for
  unprovided art. Report unsupported Steam/Deck physical controls separately; adding input-driver
  support is not implied by adding a layout.
- Invalidation on assign/remove/reorder/reset, profile/preset change, layout change and active
  input-family change, producing coherent immutable snapshots for P3/P4/P9/P10.
- Tests with synthetic bindings: Confirm controller `[Y, A]` and key/mouse `[Enter, Space]`;
  key/mouse mixed order; no binding in one family; explicit empty versus inherited bindings;
  gameplay/interface context differences; profile/reset changes; keyboard icons invariant under
  every controller choice; missing controller packages do not remove keyboard/mouse support.

**Verify.** Host tests prove full source order for mapping rows and first-source selection for
ordinary hints. Rebinding or resetting changes the resolved images without restarting. Generated
or built-in icons suffice to complete this prompt; future guest rendering remains unproven here.

**Don't.** Do not sort bindings, silently truncate them, mutate input dispatch, invent new profile
syntax, or substitute static default icons when the effective mapping differs.

### P9 — Input images in Interface Mapping and Gameplay Mapping

**2026-10-28 host checkpoint.** The installed Pentatonic scene has four 256-entry
glyph tables and 30 unused C1 entries backed by blank atlas space. The generated
menu archive patches those entries only, and the texture override fills their
BC3 atlas cells with P8's ordered controller/key/mouse images. The mapping list
retains its native row symbols, indices and routes; `read_file` returns an action
label followed by one glyph per effective source. The chosen controller package
supplies replaced button slots, with the installed sheet supplying omitted slots.
The release build and `settings_screen`, `menu_payload`, `input_bindings` and
`button_scheme` host tests pass. The owner's in-game screenshots show inline
controller and key images on Interface Mapping, and adding a binding refreshes
the row. They also show controller circles cut at the bottom, small and offset
icons, and selected-row images collapsing into black fills. An attempted inset
and alpha adjustment made the visual result worse and was removed. A later
1.0 glyph width sampled adjacent icons; a cloned list palette also changed other
settings and was rejected. Both were removed. The current follow-up uses the
measured 84.25 by 79.5 font cell: glyph width/advance `64 / 84.25`, 128-pixel row
spacing, and an eight-pixel image inset to align with capitals. The owner
confirmed perfect size and almost correct placement, with a stray line to B's
left and black hover icons. Color markup alone cannot overcome the label's
material tint. The current follow-up uses `<alt1>` with a separate font material
and the existing white UIColor, and adds a two-pixel horizontal gutter while
retaining image size and vertical alignment. All palette bytes and the primary
label style remain retail. The first alternate-style build crashed during
startup because the two added styles lacked their post-load material-variation
strings. CDB identified `UILabel::PostLoad` reading the next object as string
data. Both missing strings are now emitted, the regression test consumes both
loading phases, and a debugger run reached the usable main menu and closed
cleanly. The full 85-pixel button source cell preserves the
lower arc. The owner has confirmed perfect size/position and correct hovered
icon colors. The hovered action text was white because an extra compatibility
style reused the primary font and overwrote its material tint. That duplicate
was removed; exactly two distinct font styles remain. On 2026-10-28 the owner
accepted the final Interface Mapping appearance ("Perfect!", screenshot of
black Confirm text beside colored controller/key icons on the retail yellow
highlight). Size, positioning and selected-row text/icon colors are accepted.
The owner then confirmed that Gameplay Mapping's Notes rows show their images
and that assigning an input refreshes the visible mapping row. A separate
**View Inputs** page was tested and rejected on 2026-10-28: for ordinary rows it
duplicated the mapping images and showed empty rows and inactive page controls.
It was removed. More than 30 images on one mapping page still restores the
complete textual list, so an in-list overflow solution remains P9 work. The
in-song panel symbol lookup is fixed but still needs a live check. Keep P9 open
until overflow and in-song checks pass. Capture owner-run evidence under
`out/button-schemes/p9/`.

**2026-10-29 remaining scope.** Preserve the visually accepted ordinary row styling and refresh.
After P11, use v2 source-keyed images (including internal keyboard/mouse art) in those rows; a
pressed extra SDL button must produce its own image only if the connected device exposes that
source. Existing v1 packages and unsupported-source neutral icons remain valid. The unresolved
long-list and in-song checks stay open; neither is satisfied by installing more art.

**2026-10-30 P9 follow-up.** The final atlas composer now uses a v2 image's own RGBA pixels even
when it has no legacy slot, covering internal keyboard art and distinct SDL source images.
The dedicated icon-font copy uses 45 verified empty glyph records in three rows of the existing
spare atlas band; icon size, tint style and the original font's BC3 blocks are unchanged. Repeated
physical sources on one page share a tile. The release build and `button_scheme`,
`input_bindings`, `menu_payload`, and `settings_screen` tests pass, including the 45-tile boundary,
source-keyed composition, and fallback to complete text at 46 distinct tiles. A D3D12 scratch
boot under `out/button-schemes/p9/scratch/` matched the Pentatonic font and reached a menu frame.
The tool session could not foreground the game window for capture or navigation. In-song images,
horizontal fit of long rows and image display above 45 distinct sources are still unproven; P9
remains open.

**2026-10-31 host follow-up.** A mixed v2 row test now resolves two distinct SDL extra buttons,
an internal keyboard key and a mouse button through the same source-keyed icon path and verifies
their saved order, separate RGBA images and guest glyph sequence. The release build and all four
focused tests pass. The guest `UILabel` exposes wrap and height properties, but this mapping
screen's `UIList` still assigns fixed row positions and dispatches actions by those positions;
changing the label's fit mode alone does not establish a readable continuation for an unbounded
binding list. Keep the accepted ordinary row styling until a guest list layout with navigable
continuations is measured. The owner cannot run the requested live check now, and this tool
session has no capturable game window, so the in-song and long-list visual acceptance is pending.

**2026-10-31 owner screenshots.** Confirm, Go Back and the Gameplay Notes rows display their
ordered images, including bound keyboard and mouse inputs. Music Library Options still showed
generic `START` and `BACK` keycaps for Search and Sort because retail's button sheet has no
cells for those sources. Its default media keys also resolve to text keycaps in the host code.
The icon resolver now takes the bundled Xbox Series v2 Start/Back images for those two missing
retail cells and draws compact, distinct next/previous/play-pause symbols on the default media
keycaps. Source-selection and image tests, the release build, and the four focused host suites
pass. After restarting the new build, the owner confirmed the replacement visuals passed on
2026-10-31. Long-list fit and explicit in-song acceptance remain open.

**2026-10-31 long-row visual check.** The owner added more bindings to Confirm and supplied a
screenshot with eight source images (A, Enter, A, X, Y, RB, RT, LT) visible in saved order, all
within the guest list row. That tested long row does not clip. The separate 46-distinct-source
atlas fallback and explicit paused-song check remain open.

**2026-10-31 overflow isolation.** If one row needs more than the 45 distinct font tiles,
only that row now retains its complete textual binding list. Other rows keep their source
images, and tiles reserved solely by the overflowing row are reused. Host coverage exercises
overflow before and after an ordinary row. A single row above capacity still lacks an all-image
guest rendering route, and the paused-song visual check remains open.

**2026-10-31 atlas expansion.** The dedicated icon font is now a private texture as well as a
private glyph table: one BC3 marker bit gives it a different fingerprint from the retail text
font before either texture reaches the override provider. Its 1024-square atlas can therefore
hold 180 images in twelve 80-pixel rows, with 64-pixel source art and the accepted glyph size.
The first 45 glyph codes stay stable; the remaining codes use printable Latin-1 and ASCII
records only in the private font. A 46-source row and the 180-source boundary now emit images
in host tests; 181 distinct sources still retain complete text for that row. The release build,
installed-scene record generation, and focused host tests pass. The generated scene's BC3 chain
differs from the installed Pentatonic source at exactly the intended marker byte. On-screen fit
and inspection of a very large row still require live evidence; the owner chose to perform the
paused-song visual check personally, so no game UI was driven in this pass.

**2026-10-31 owner startup freeze during the paused-song check.** The owner reported a stall on
"Loading Rock Band Blitz Library File...". `rb_blitz_443.log` records 141 indirect GPU packet
overflows beginning at 07:28:21, with no native graphics-loading release or icon-font match;
the font atlas had not been matched when the stall began. SDK patch 0046 now propagates an
indirect failure to the primary ring's bounded recovery, resumes at the failed packet on a
retry, and skips the complete indirect call on resynchronisation. The release build and SDK
patch replay pass; whether this recovers the owner's startup is pending their next run. The
paused-song visual check remains open.

**2026-10-31 Confirm/Go Back screenshot after recovery.** The owner reached the guest mapping
screen, so startup recovery passed this run. Confirm and Go Back showed fragments of letters
instead of their source images. `rb_blitz_444.log` contains the emitted `<alt1>` icon codes but no
private icon texture match. The guest therefore used the new glyph coordinates against the
retail atlas. The copied font scene still used the retail in-scene resource names and bitmap
source path; those now receive equal-length private names, and the texture provider logs the
first 32 distinct 1024-square candidates with their first differing byte. The release build
and focused settings/menu host suites pass. The owner's next visual check must establish
whether the private texture is now loaded; P9 remains open until the images appear correctly.

**2026-10-31 text-fallback regression follow-up.** The owner's next Confirm/Go Back screenshot
showed binding names instead of images. `rb_blitz_445.log` identifies the immediate cause:
`PrepareScene` refused the copied font because its resource-name guard expected 32 references
from the first decompressed chunk, while the installed three-chunk scene has 65. The guard now
checks all 65. The release build and `menu_payload_tests check-header-records` against the
installed assets pass; the latter produces a private icon scene with a separate bitmap source
path and texture object name, with no refused records across 16 menu configurations. The
owner's next visual check is still required to accept the image rendering and paused-song page.

**2026-10-31 private-atlas regression repair.** The next owner screenshot showed fragments of
letters in Confirm and Go Back, which means the copied font's icon UVs were sampling the retail
atlas. The source still had the retail texture bytes and resource names. The copied font now
renames all 65 `Pentatonic` and two lowercase scene references without changing serialized
lengths. One bit in the spare atlas band gives its BC3 upload a private fingerprint; the texture
override matches only that private upload and composes the icons over the original BC3 source.
An extracted retail font record passes a host check for the separate names and one-byte texture
marker. The release build and button-scheme, input-binding, settings-screen and menu-payload
host suites pass. The owner chose to perform the
mapping and paused-song visual checks personally; until those checks show source images, P9 is
still open.

**2026-10-31 startup stall after name rewrite.** The owner reported a freeze on "Loading Rock
Band Blitz audio/video settings...". `rb_blitz_447.log` shows the generated font scene was mounted,
four 1024-square texture candidates failed the private-font match, and the native graphics-loading
gate started, but the guest never reached the content-ready boundary; there was no GPU packet
overflow. The prior build without the resource-name rewrite reached the menu. The rewrite was
speculative and is removed from the current release build; the candidate diagnostics remain so
the next boot and mapping visit can identify what texture the guest actually requests. The
installed-record generation check passes with 16 menu configurations. Neither boot recovery nor
the icon images are accepted yet for this build.

**2026-10-31 private texture identity follow-up.** The owner reached Interface Mapping after
the name-rewrite rollback; Confirm and Go Back again showed fragments rather than images.
`rb_blitz_448.log` records the retail Pentatonic candidate at hash `012769001E910536`:
its first difference from the private BC3 chain is byte 786432, exactly the marker byte.
No candidate matched the private texture. The copied font had retained the retail Tex name
in its string table and four material references. `PrepareScene` now changes just those five
equal-length `.tex` references to `InputIcons_Regular_(8_89)4x.tex`; every font and material
name and the bitmap source path stay intact. Installed-record generation across 16 menu
configurations passes, and the generated scene differs from the rollback scene by precisely
the 50 name bytes. The release build passes; live boot and icon rendering are pending the
owner's next check.

**2026-10-31 material identity follow-up.** The owner's next screenshot still showed letter
fragments. `rb_blitz_449.log` repeated the exact retail-font candidate and marker-byte
mismatch, with no private texture upload. The private font's four material objects still had
retail names, so `PrepareScene` now renames those `.mat` declarations and links as well as the
five `.tex` references. It leaves every `.font` name and the bitmap source path unchanged.
The generated scene remains the same size; relative to the prior build, exactly the expected
110 material-name bytes differ. The release build and installed-record generation across 16
menu configurations pass. Live boot and image acceptance remained pending at that point.

**2026-10-31 retail-band atlas follow-up.** The next owner screenshot still showed fragments.
`rb_blitz_450.log` again records the retail Pentatonic candidate with `first_diff=786432`
against the marked private chain and no private upload. The copied font scene now retains the
retail texture bytes and resource names. The override matches that known upload and replaces
only BC3 blocks in the unused 768–1023 bottom band, preserving the original text blocks at
all seven mips. A 28-column, seven-row grid of 36-pixel font cells holds 180 distinct 32-pixel
images with transparent gutters. The copied font's cell dimensions and glyph UVs use this grid.
Host tests verify all 180 cells, the 46th source image, and byte-for-byte preservation of the
text blocks. The release build passes. Live image rendering and the paused-song mapping check
remain pending owner verification.

**2026-10-31 mapping follow-up.** Owner screenshots of Interface Mapping, Gameplay Notes and
Move Lane show the ordinary images in the guest rows. Move Lane exposed a remaining art gap:
the internal keyboard/mouse manifest has no `mouse:wheel_up` or `mouse:wheel_down` PNG, so
the resolver drew tiny text keycaps. Wheel images now reuse the authored middle-mouse silhouette
with opposite directional arrows. The owner accepted that look, so the same pixels are now
packaged as declared `mouse_wheel_up.png` and `mouse_wheel_down.png` assets; the built-in mouse
drawing remains a fallback when those images are unavailable. The owner also requested Move
Right's default wheel input to be scroll down and Move Left's to be scroll up; the compiled
defaults and host assertions now follow that order. The owner's Move Lane screenshot from the
new build shows the directional mouse art rendered cleanly beside both arrows; wheel art is
accepted.

**2026-10-31 blank-icon regression repair.** The next owner screenshot showed `Confirm:` and
`Go Back:` with no images. `rb_blitz_456.log` records the retail Pentatonic upload at hash
`012769001E910536`, differing from the private marker by one byte, and no private upload. The
guest was reusing the retail texture object, so renaming the copied scene and matching only a
private BC3 chain left the icon band empty. The copied scene again retains retail resource names
and texture bytes; the override matches the retail upload and composes the 180-image band there.
This returns to the route that matched in `rb_blitz_451.log` and `rb_blitz_452.log`, after which
owner screenshots showed ordinary mapping images. The release build, focused suites, extracted
font check and installed-record generation for 16 configurations pass. An isolated D3D12 boot
in `out/button-schemes/p9/live-2026-10-31/` reached the menu and logged the same retail font
match. The tool session had no foreground desktop (`GetForegroundWindow` returned zero), so the
game window could not be foregrounded for input or a reliable screenshot. Live verification of
this repair and the paused-song page remain open.

**2026-10-31 owner recheck.** The owner supplied a new Interface Mapping screenshot showing
`Confirm:` and `Go Back:` followed by colored controller images and keyboard keycaps. This
accepts the retail-band atlas repair. P9 remains open for the explicit in-song mapping check
and an inspectable image route beyond the accepted eight-input row. A row exceeding the
180-tile atlas still falls back to text.

**2026-10-31 paused-song owner check.** The owner supplied screenshots from a paused song:
Gameplay Mapping's Notes page shows key and mouse images for First Note and Second Note, and
Interface Mapping shows controller and keyboard images for Confirm and Go Back. This accepts
the in-song row rendering path. The only remaining P9 row-layout gap is inspectable image
overflow beyond the accepted eight-input row; a row above 180 distinct images currently uses
its complete textual fallback.

**2026-11-01 host implementation, live acceptance pending.** Rows with more than eight
bindings now show six source images at a time and a `(current/total)` page count. Guest
Left/Right actions on the selected native list row change its display window, then repopulate
the list at the same selected position. The host stores those windows as transient display
state; an input revision/layout change and a page change republish the relevant atlas tiles.
The row builder clamps stale windows after a binding list shrinks. Synthetic tests cover a
46-source row, the 181st source on page 31, row order and unchanged ordinary rows. The
generated menu's paging request paths are checked against row indices. The release build and
focused suites are the host gates; visible fit, button routing and no overlap in a live guest
row remain unproven until an authorized UI check.

**2026-11-02 owner visual acceptance.** The owner performed the pending P9 visual checks and
reported that the result looks good. This closes the long-row fit and paging acceptance gate;
the prior ordinary, eight-input, atlas and paused-song checks remain recorded above. No
new game UI test was driven for this update.

**Goal.** Both mapping surfaces show actual bound button/key/mouse images next to their action
labels, replacing textual binding lists.

**Deliverable.**

- A measured guest row/inline-glyph route using P8's ordered icon descriptors. Keep row identity,
  focus, Assign/Reset, capture and back targets stable while rendering source images side by side.
- Support mixed controller/key sources in Interface Mapping and the proper device scope on each
  Gameplay Mapping page. Show every effective binding in stored order; use measured guest
  wrapping/scrolling within the mapping list for long lists without hiding available bindings.
- Coverage for controller buttons, triggers/directions and accepted key/mouse inputs, explicit
  unbound rows, inherited presets/defaults, and refresh after binding edits or controller selection.
- V2 coverage for keyboard/mouse PNGs and independently captured `sdl:button:*` controls;
  render the bound source's image, never the art for the XInput bit to which the current SDK
  previously folded it. A device that does not expose a control must not present it as assignable.
- Tests of row data, ordering, icon selection, refresh, row identity and overflow behavior, plus
  live captures of both mapping surfaces in `out/button-schemes/p9/` after authorized UI testing.

**Verify.** `Confirm: [A button image] [Enter keycap image]` contains adjacent images with a textual
action label. Rebind it to Y and a different key and see the new images immediately. Both gameplay
device pages do the same for their effective inputs. Changing the controller layout changes only
controller images. Long binding lists remain inspectable; no image overlaps the next row.

**Don't.** Do not use parenthesized button-name strings as replacement icons, show only the first
source on mapping rows, or add a host overlay to bypass the guest's row renderer.

### P10 — Remap-aware guest footers and visual action hints

**2026-11-02 inventory checkpoint.** The first measured route table is in
[`docs/engine/button-hint-inventory.md`](../../engine/button-hint-inventory.md). It
separates `InlineHelp.ihp` action-token footers from locale-backed inline glyph
prompts and records the action identity and current evidence for each known route.
The owner's trace identified action IDs 1 and 2 on live `InlineHelp` labels.
An action-aware footer hook and private-font scene patch built and passed host
tests. After two blank-icon builds, the owner confirmed visible main-menu footer
icons and Y after rebinding interface Confirm in the repaired build;
`rb_blitz_477.log` records early Confirm/Cancel glyphs and the composed 180-slot
atlas. The owner subsequently reported that the same-screen refresh and
active-family checks work as well; the trace records both family and binding
revision changes. The owner accepted the repaired footer and mapping-row image
appearance on 2026-11-02. The loading-screen Confirm hint now has a generated
guest-font and locale route with six-locale host checks; the owner reported its
visual result good on 2026-11-02. The same check exposed a Space/Search conflict
from the SDK's legacy MnK default, now corrected when a profile is present. The
owner confirmed Space opens Search without Confirm on 2026-11-02. The owner's
Search screenshot also showed the Xbox Series Start image under the retail Xbox 360
layout. Retail Start/Back now use the installed 360 sheet's arrow glyphs instead;
source-selection tests and the release build pass; the owner accepted the 360
glyph on screen. Other text and scene routes in the inventory still need their
own action/context seams.

**2026-11-02 Layout menu correction.** The owner accepted the retail Xbox 360
Start glyph, then requested a grouped Layout submenu because the direct carousel
loaded another layout on each step. Controls now opens Xbox, PlayStation, Nintendo
Switch and Others; the boot-discovered catalog fills their pages, and a `*` marks
the saved layout. Entering a group and moving through choices only navigate the
guest list. Confirming a different named layout commits the existing
`controller.scheme` setting, applies it immediately and returns to its group.
The release build, generated-menu tests and menu-payload tests pass. A live check
of the new menu flow is pending.

**2026-11-02 heap crash follow-up.** `rb_blitz_493.log` faults in the guest heap
allocator while loading `rays.tex` after menu/song transitions: the 1,048,580-byte
request sees 11,754,848 bytes free in 1,593 blocks, but the largest block is
544,528 bytes. The new hint font had loaded its own 1024-square texture and mip
chain (`Hintatonic`) in addition to the identical icon font texture (`Iconatonic`).
The hint scene now keeps the icon scene's texture and material identities so the
guest can share those resources while its glyph table remains separate. The
release build and `settings_screen`/`menu_payload` host tests pass. The owner
chose to repeat the game transition manually; live crash and hint appearance
verification remain pending.

**2026-11-02 pixel-scope revert.** `rb_blitz_494.log` ended in a guest access
violation (`read of guest 0x00000004`, `fault stage=outside ShellMusic`) after a
song exit. The crash cause is not proven. The owner assessed that the larger
atlas values were not the cause of the soft keycaps and asked for the original
pixel scope so stability work can continue separately. The 2048-square host
composition and the 64-pixel mapping / 96-pixel footer tiles are superseded.
`Compose` now emits the original 1024-square atlas directly: a 28-column,
seven-row grid of 36-pixel cells holding 32-pixel images from `kIconTop` 768,
with the 15 hint tiles sharing physical slots 101..115. `ComposeRetail` copies
each icon band from the matching 1024 mip level. The dedicated private texture
identity, separate glyph tables, loading prompt and six-locale routes are
unchanged. The release build and `button_scheme`, `button_scheme_fingerprints`,
`menu_payload`, `input_bindings` and `settings_screen` host suites pass;
`check-p10-records` passes 397 checks. Soft-image degradation remains open for a
later session; live crash verification remains owner-run.

**2026-11-02 heap-crash root cause.** `rb_blitz_495.log` shows the loading
screen's 1,048,580-byte `rays.tex` allocation failing with 11,688,352 bytes free
in 1,540 blocks but a largest block of 678,076, and the allocator's failure path
then reads guest address 0x4. The fault RIP resolves to the guest heap allocator
`sub_8246FA20 + 0x5FC`, called from `RndBitmap` (`sub_821FC8A8`) and
`RndTex::Load` (`sub_8220CCA8`). The earlier reading that put the fault in the
deleting-destructor adjustor `sub_824929C0` was wrong and is superseded by the
allocator frame. The same signature predates the dedicated texture
(`rb_blitz_467.log`) and occurred on 2026-10-26 (`rb_blitz_372.log`), so the
fragmentation is cumulative and not caused by the icon font. Two changes follow
from it:

- The private texture identity is superseded because it added a 1024-square
  `Iconatonic` bitmap and mip chain to each of the two copied scenes (~1.3 MiB
  each) that the override never matched. Both copied scenes keep the retail
  Pentatonic texture bytes and names again, share the already loaded retail
  upload, and the override replaces only its unused bottom band; no extra guest
  bitmap exists for the icons (about 2.6 MiB saved).
- The generated `config/gen/mem.dtb` (`RaiseXboxMainHeap`) raises the Xbox main
  heap from 137,000,000 to 160,000,000 bytes, the size the file's PS3 branch
  already uses, so the title creates the larger heap at boot. The transform
  matches the record's real shape (`#ifdef HX_XBOX` followed by a `main` heap
  array), and `check-p10-records` parses the generated record back and asserts
  the value.
- The first guest allocation now logs the heap's free total, so the live run
  says whether the raised definition was served.

Release build and the focused host suites pass; `check-p10-records` passes 395
checks. The shared-retail visual result and the live crash behavior remain
owner-run.

**2026-11-04 loading-tip route.** The rotating loading tip and begin-song
prompt are separate guest labels. The installed `tip.lbl` scene record starts
with `loading_tip_01` and owns one of the five `buttons.milo` font references.
The generated scene now points that one reference at the existing private hint
font, leaving the other three retail button styles intact. All six generated
locales replace only `loading_tip_03`'s `<alt>X</alt>` with private glyph 0x86.
That tile publishes the first effective Gameplay Mapping Power-up source for
the active device family, separately from the Interface Confirm tile used by
the begin prompt. The host record check passes 410 assertions. On-screen
appearance and refresh of this rotating tip remain unproven; tutorial goals,
calibration and other localized action hints remain P10 work.

**2026-11-04 splash Start route.** The installed splash start state accepts
`kAction_Start`, although `splash_press_start` draws the retail A. The generated
splash label now uses the private hint font and all six locales replace this
label's A with the Interface Start glyph. The native menu poll publishes the
effective Start image while the splash panel is active, including before the
first button press. The release build and generated-record check pass; the
latter now covers 419 assertions. The first-screen visual result remains
owner-run, and the remaining localized hints remain open.

**2026-11-04 remaining localized routes.** A read-only scene scan found the
tutorial goal/remedial labels in `track/gen/hud.milo_xbox`, calibration labels
in `cal_auto.milo_xbox`, Power-up descriptions in Loading and Power-up Select,
error Continue in `error_general.milo_xbox`, and the account-link email entry
in `rbworld_link.milo_xbox`. Generated scene records point those measured
labels at the private hint font. The six locale records replace their literal
button markup with private action glyphs: Interface Confirm for calibration,
error and account linking; Gameplay Power-up for descriptions/remedial help.
All four native `beatmatch_controller.dtb` `button_names` tables now resolve
tutorial lane/track/power-up tokens to action-specific private glyphs, leaving
unrelated `controls_*` strings unchanged. The HUD's standalone `Press START to
continue` uses Gameplay Pause's image because the in-song input path produces
the native Start bit for that action; this action classification is inferred
from the HUD route and needs owner-run validation. `UIManager::Poll` checks the
effective input snapshot every UI frame and republishes hint art when bindings,
family or layout change. The release build, `menu_payload` test suite and the
installed-record check pass; the latter covers 558 assertions across all six
locales. The owner will test the new routes in the game later. Panel-specific
footer visibility/captions and new routes' on-screen appearance remain open
for that test; the shared InlineHelp hook covers their known action IDs.

**Goal.** Every actionable game hint depicts the input that actually performs that action in the
current interface/gameplay context.

**Deliverable.**

- An inventory of menu/Help & Options, pause, results, gameplay, and other actionable footer,
  widget, inline-glyph and localized-text routes, with action/context identity, draw/label seam,
  and a coverage/evidence entry for each. Calibration-specific scene art remains outside the
  v1 texture replacement scope in §2.1; any actionable calibration hints still need an explicit
  route/outcome in this inventory rather than an assumed exception to R12.
- Integration of P8's first-source-per-family result into the guest's own hints. Use contextual
  widget/label or served-record changes where global sheet remapping is ambiguous. A texture-only
  implementation is insufficient if two visible contexts need different icons for one slot.
- Next-frame refresh when bindings, profile/preset, active input family, or controller layout
  changes; no stale icons on already-visible footers. Preserve D14's explicit selection preview.
- Consume P11's v2 source-keyed controller/keyboard images. Verify first-source order with
  available inputs, and record physical extra-button art as not testable on the owner's
  controller. Unavailable and OS-reserved controls must not be advertised. Keep the existing
  retail and v1 package paths working.
- Host/fixture tests for context and invalidation, and authorized live captures/logs in
  `out/button-schemes/p10/` covering default, rebound, multiple-source, removed, reset and
  profile-switch cases. Record any route left unproven as outstanding work.

**Verify.** Bind controller Y to interface Confirm: all Confirm footer/visual hints draw Y in
the selected controller family and input still confirms. Bind `[Y, A]` plus `[Enter, Space]`:
ordinary hints draw Y or Enter according to real last input; mapping rows retain both alternatives
per family. Reordering changes the hint; removing/resetting/profile-switching refreshes it.
Gameplay action hints follow Gameplay Mapping/presets while pause/menu hints follow Interface
Mapping. Repeat across representative controller layouts and unchanged built-in key/mouse art.

**Don't.** Do not treat a logical guest A prompt as proof that physical A is bound. Do not apply
interface remaps to gameplay blindly, advertise unbound inputs, or mark R12 complete while a
known actionable hint still shows stale/default bindings.

### P11 — V2 authored manifests and distinct physical-source support

**Status (2026-11-05): loader, packer, source sampling and host tests landed;
physical extra-button capture, binding and on-screen image acceptance are not testable
with the owner's only controller.** The pre-implementation read was
[`docs/tech-guides/controller-scheme-v2-format.md`](../../tech-guides/controller-scheme-v2-format.md)
and all nine non-template `scheme.toml` files. The prior runtime accepted v1 only,
limited packages to 64 files, drew built-in keycaps, and sampled an XInput-shaped pad state
that could not distinguish extra SDL buttons. Its implemented path supports P9/P10/P6b;
physical extra-button acceptance is deferred until suitable hardware exists.

**Implementation evidence (2026-10-30).** `rb_blitz_controller_schemes` validated all nine
authored manifests. The release build staged eight controller ids under `schemes/` and 92 declared
keyboard PNGs under `keyboard-mouse/`; the installer include generator emitted 93 keyboard
files including its manifest and 31–38 files per controller. Undeclared PNGs and pad SVG
masters were excluded. Host tests passed for v1 and v2 coexistence, source-keyed art,
multi-word SDL key names, capture/release, availability gating, and the virtual SDL
`misc1`/paddle folding boundary. The D3D12 scratch boot in
`out/button-schemes/p11/boot.log` listed all eight choices, selected `steam-deck`,
prepared its four pad textures in 499 ms, and replaced its button sheet. The scratch
boot used the retail target because the host sandbox cannot write the user's Ultimate
profile/cache. The window could not be brought to the foreground from the tool session,
so on-screen navigation and physical-device checks remain unproven.

**Goal.** Make the eight authored controller layouts selectable and the authored keyboard/mouse
images usable as an internal source-keyed icon catalog, while making extra controller buttons
independently capturable and bindable where the active device exposes them.

**Deliverable.**

- Implement schema dispatch: retain the delivered v1 parser, partial-slot fallback and P5 `ps3`
  import. Validate v2 `[[input]]` ids, declared PNG paths and RGBA bounds, source/`components`
  exclusivity, unique atlas slots, variant/modifier disambiguation, reserved ids and kind.
  Reuse v1 `[controller]`, `[controller.slots]` and `[icons]` fields for optional future v2 pad/extra
  art. Set a v2 limit of at least 128 files (the keyboard has 94 declared PNGs plus its manifest);
  pack declared files only. Accept valid user-authored v2 controller packages and shadow rules,
  while rejecting user `keyboard-mouse` packages.
- Stage all eight controller folders directly from `assets/controller/<id>/` into the existing
  install-root `schemes/<id>/` catalog. Package `keyboard-mouse/` as an internal icon resource,
  never as a selectable or user-shadowable layout. Exclude `assets/controller/masters/`
  and every undeclared PNG. No finished pad PNG is required: omitted pad textures
  retain the matching retail image.
- Resolve images by source, then optional variant/modifier, separately from the legacy atlas
  `slot`. Preserve the v1 fallback and neutral unsupported image. Keyboard/mouse art has no
  controller source or slot; the prior code-rendered keycap remains a fallback for keys/mouse
  sources without declared art, including wheel directions and unknown layouts.
- Extend parsing, persistence, capture UI, source gates, effective tables and icon rendering for
  the distinct `sdl:button:misc1`, `misc2`, `touchpad`, and four paddle names in v2. Accept SDL
  scancode names containing spaces for declared `key:` art without breaking existing saved
  bindings. Sample extra buttons before the SDK's XInput folding, tied to the correct connected
  controller; query its SDL mapping/availability. Do not surface unavailable sources as choices.
- Keep source identity and art separate: Nintendo face buttons use positions, PlayStation
  Share/Create is `pad:back`, PS5 microphone is `misc1`, and Steam Deck QAM/paddles/trackpad
  clicks use the SDL mapping recorded in `controller-scheme-v2-format.md`. Guide/Home/Steam/Power do not become
  gameplay sources. If a driver/Steam Input path exposes only an XInput projection, report the
  extra source unavailable and retain ordinary controls.
- Add host/fixture tests for v1/v2 coexistence, all nine manifest parses, source-to-art lookup,
  missing-file rejection, undeclared-file exclusion, ≥92-image keyboard packaging, omitted pads, source capture and
  release, device disconnect/reconnect, same button names on different devices, and the SDK
  folding boundary. Build before any owner UI acceptance.

**Verify.** The v1 one-button example and locally generated PS3 scheme still load. All eight v2
controller ids appear only after validation, and `keyboard-mouse` never appears in the selector.
An exposed extra SDL button can be assigned in Gameplay Mapping and remains distinct from its
old XInput alias; its own image appears in P9 rows and P10 hints. An unavailable extra button
cannot be assigned. The 94 declared keyboard PNGs can be staged and resolved, with keycap
fallbacks where no art exists. Omitted pad slots stay unchanged; SVGs and undeclared PNGs are
absent from runtime packages. Record per-device mapping and availability evidence. Ask whether
the owner wants to perform the live UI tests before driving the game, then wait for the answer.

**Don't.** Do not infer a raw joystick index from a filename, treat SDL enum presence as proof a
connected device exposes it, collapse `misc1`/paddles into ordinary guest bits, regress v1
packages, make keyboard art a controller choice, or create a host overlay to display the icons.

## 8. Validation matrix

| Check | Proves | Evidence |
| --- | --- | --- |
| `hmx_milo.py texture` on 360/PS3 `buttons` | header + 31, DXT5, Xbox word swap and grid are reproducible | decoded PNGs, 30 occupied cells |
| `controller_config` decode | the eight pad images and the per-slot mapping | `pads-contact.png` |
| Marker sheet on the menu prompt band | the host override reaches the glyph draw | capture + pixel/OCR |
| Marker pad on Controller Presets | the pad slots are overridden, not only the glyphs | capture |
| Select `test-markers` on the page | the row writes `controller.scheme` and applies live | log + capture |
| Leave the page / return | no restart prompt, selection persists | capture + `settings.toml` |
| New boot | the saved selection is the active scheme | log |
| Key/mouse event, no controller packages installed | built-in key/mouse icons are available and follow effective bindings | log + capture |
| Pad button/stick | the selected controller scheme is active | log + capture |
| Alternating inputs | no flapping beyond the debounce | log |
| `Xbox 360` selected (`retail`) | base-game controller art returns; key/mouse icons remain built in | capture |
| Missing/corrupt package | skipped with a reason; the page is not dead | boot log |
| PS3 `.pkg` | content id, decryption, one-entry extraction | helper log + `install-manifest.toml` |
| PS3 folder | the same scheme from `gen/main_ps3.hdr` | helper log |
| PS3 generated art | individual controller glyphs and `ps_*` pads match the local reference; omitted instrument/`xbox_*` slots stay original | per-slot PNG comparison + capture |
| Partial package | one changed glyph does not erase or redistribute omitted instrument glyphs; one changed pad leaves seven original pad textures | composite/texture tests + capture + distributable audit |
| Variable source dimensions | 128×128→32×32 and 64×50→32×25 fit; real slot dimensions come from `slots.toml` | transform tests + validator report + capture |
| Custom-package guide | a reader can make, validate and install a one-image scheme using `assets/controller/README.md` alone | documented example run + file audit |
| No game art in the repo/release | the audit rule | `audit_distributable.ps1` |
| Switch cost | the frame does not stutter on a scheme change | measured frame times |
| Click/select each Controller Layout choice with keyboard, mouse and controller | on-page controller icons/pad change next frame without Apply or later pad input | capture + commit/generation log |
| Confirm bound to controller `[Y, A]`, key/mouse `[Enter, Space]` | ordinary interface hints draw first source per active family; mapping row draws all sources | resolver test + footer/row captures |
| Interface Mapping image rows | action text plus ordered adjacent physical input images, including mixed device sources | guest fixture + capture |
| Both Gameplay Mapping device pages | images reflect effective gameplay bindings/preset without inheriting interface Confirm remaps | resolver/row tests + captures |
| Assign/remove/reorder/reset/profile or preset change while hints visible | next-frame rows/footers reflect the effective mapping; no stale default icons | tests + generation log/captures |
| No binding for active family | neutral unbound image; no advertised false binding | resolver test + capture |
| Long binding list | every binding is inspectable; no clipping into neighboring rows | guest row test + capture |
| V2 controller catalog / internal keyboard exclusion | eight authored controllers, retail default, conditional PS3, and no selectable keyboard layout | registry/validator tests + choice list |
| V1/v2 coexistence | existing one-button user package and locally generated PS3 import still load beside v2 authored layouts | parser/registry fixtures + install audit |
| V2 source and art identity | positional Nintendo faces, PS Share/PS5 microphone, Deck QAM/paddles/trackpad clicks resolve to their own declared images | manifest tests + connected-device capture/row/hint evidence |
| Extra input availability | no phantom Gameplay Mapping source when SDL/Steam Input does not expose that button; no alias to an ordinary Xbox bit | device mapping/availability log + capture test |
| Internal keyboard image set | 94 declared PNGs stage and resolve; undeclared images and pad SVGs do not; uncovered keys retain fallback art | packer manifest audit + resolver tests |
| P10 hint-route inventory | every known actionable footer/visual/text hint follows context and remaps | coverage table + captures; unmeasured routes remain open |

## 9. Risks and open questions

1. **The SDK patch is the highest risk.** A generic texture override touches both backends and the
   cache's invalidation rules. P1 must stop and write findings if it cannot be made safe; the plan
   does not accept a fake hot swap. The fallback is a scene reload, which is a worse experience and
   must be recorded as such.
2. **Retail PKG import is unavailable under the key constraint.** The supplied
   **TRIAL** package is finalized retail and needs a fixed package decryption key
   for its encrypted data section. Its licence is separate from this package-layer
   issue; the folder's **FULL** `.rap` does not solve it. The installer reports the
   key requirement and accepts an extracted game folder. The extracted
   `assets/game/ps3` tree was used to exercise the real installer flow.
3. **The 23-byte record and the slot rectangles may not be identical in every scene.** P0 tests
   `buttons`, `blitz_icons` and `controller_config`; it also compares the 360 and PS3 `Glyph`
   tables. A scene or table that differs is a finding, not a silent fallback.
4. **Auto-switch can feel noisy.** The thresholds and debounce are measured in P4; the plan does not
   invent a final number. A mouse bump must not switch the art.
5. **A sheet swap cannot resolve all contexts.** Mapping rows need multiple source images, and
   interface/gameplay hints may resolve the same guest slot differently. P8 separates physical
   sources from logical actions; P9/P10 prove guest row/label routes. Static default-key images
   after a rebind violate D12 and cannot be accepted as a limitation.
6. **Full Controller Layout label and row budget.** The old 28-character single-line budget is
   insufficient for the required name plus a value. P3 measures separate guest label/value
   placement or wrapping; the provisional 20-character value cap is validated there. Truncating
   or renaming the setting is not the resolution.
7. **The retail pad page's eight images.** The four Xbox and four PS textures may represent distinct
   presets. Explicit slot IDs replace them independently; the optional shared pad is a deliberate
   author choice. Missing slots retain the matching original texture, not a different preset.
8. **Memory and load time.** V1 packages can have one image or up to 32 glyph images and eight pad
   images; the v2 internal keyboard folder declares 92 PNGs. Retain the source game sheet once,
   compose only active schemes and decode lazily where possible. P11 measures boot, binding
   refresh, switch cost, source-image bounds and GPU copies with the larger art set.
9. **Security.** The validator clamps file sizes/dimensions, rejects symlinks and path traversal,
   and never trusts a manifest's file paths outside its folder. A malformed PNG is a rejection, not
   a crash.
10. **Selection versus last-device input.** A mouse click selecting a controller layout also
    counts as mouse input. D14's explicit guest controller preview makes the choice visible
    without falsifying last-device state or suppressing ordinary keyboard/mouse hints.
11. **Icon coverage versus driver support.** SDL's button names describe a normalized mapping,
    not proof that a particular connected device, Windows driver or Steam Input path exposes an
    extra control. The SDK currently folds `misc1` and paddles into XInput bits and ignores
    `misc2`. P11 explicitly implements distinct capture and availability checks; P6b records
    hardware evidence separately from art coverage. OS-reserved controls remain unassignable.

## 10. Documents this change owes

| When | Document | What changes |
| --- | --- | --- |
| Plan filed / scope revised | [`docs/README.md`](../../README.md) | maintain the existing plan row, current path and binding-aware scope |
| P0 | [`docs/tech-guides/assets.md`](../../tech-guides/assets.md) | the 23-byte record, DXT5 offset, unswap, the 6×6 grid, the pad decode; the old "No" is marked superseded |
| P0 | [`docs/tech-guides/assets.md`](../../tech-guides/assets.md) | the sheet format is measured; this plan is the live replacement successor |
| P1 | [`patches/README.md`](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md) | the texture-override patch and why it is generic |
| P6a exit criterion | `assets/controller/README.md` | a standalone custom-template/package guide, with manifest and individual-slot examples, image formats, proportional resizing, transparent padding, original-art fallback, validation and installation |
| P3 | [`docs/engine/toggles.md`](../../engine/toggles.md) | R4 is implemented; the gate's default and the page |
| P3/P9/P10 | [`docs/settings/plan.md`](../../settings/plan.md), [`menu.md`](../../settings/menu.md), [`status.md`](../../settings/status.md) | Controller Layout, full label/preview, image mapping rows, binding-aware hints, hot evidence, live state |
| P4/P5/P6b/P8/P10 | [`docs/reference/known-issues.md`](../../reference/known-issues.md) | RAP/trial caveat, unsupported inputs/hint routes, any unproven backend; no accepted static-keyboard exception |
| P5/P6a/P11 | [`docs/tech-guides/distributable.md`](../../tech-guides/distributable.md) | no PS3/game art in the payload; stage only declared v2 files and exclude temporary pad SVGs |
| P11 | [`docs/tech-guides/controller-scheme-v2-format.md`](../../tech-guides/controller-scheme-v2-format.md), [`README.md`](../../../assets/controller/README.md) | make the proposed v2 source, variant, keyboard and packaging rules executable; retain v1 user-package instructions |
| P8/P9/P10 | [`docs/engine/input-flow.md`](../../engine/input-flow.md) | resolver context, ordering and remap-aware hint seams, once measured |
| P7 | this plan | moved to `finished/` on 2026-11-06 at the owner's direction; P11's hardware limit, P5's outcome and the independent live checks remain explicit |

## 11. Reproducing the corrected measurement

```powershell
python scripts\assets\hmx_milo.py dump assets\game\360\ui\resource\fonts\gen\buttons.milo_xbox `
    --chunk 0 --out out\button-schemes\format-2026-10-19\buttons_chunk0.bin

# Header at 0x5C9 (23 bytes), eight zero bytes, DXT5 at 0x5E8, 512x512:
python scripts\assets\hmx_milo.py texture assets\game\360\ui\resource\fonts\gen\buttons.milo_xbox `
    --asset ../image/icons_buttons_xbox_nomip.bmp --out out\button-schemes\p0\buttons-360.png
```

Run `texture` with `assets\game\ps3\ui\resource\fonts\gen\buttons.milo_ps3` for the PS3
sheet (same offset, no word swap). The pad scene uses the same header + 31 payload offset
for its 1024×1024 DXT5 images.
