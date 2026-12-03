# Custom loading texts — implementation plan

**Status:** Catalog overrides implemented for six song tips, 2026-12-03.
The English inventory includes the original wording and adaptations for each
mapped tip. The initial live-label checks and remaining coverage are listed
in §7.

## 1. Requirements

| Id | Requirement |
| --- | --- |
| R1 | Map exactly which messages can appear on every loading screen: screen, phase, label, token, original localized text, selection conditions and effective retail/Ultimate source. Distinguish present locale entries from reachable messages. |
| R2 | Author replacements in the six existing translation catalogs. An enabled replacement takes precedence over the official translation for its verified guest token or loading route. Unselected messages keep their effective native wording. |
| R3 | Allow inline input images in custom text. Resolve semantic actions through current bindings and controller artwork; support several prompts in one sentence. |
| R4 | Allow separate controller, keyboard, mouse and touch wording for the same message, with a shared default and documented fallback. |
| R5 | Change wording and input images live when the active input changes, including while the loading screen remains visible. No re-entry, restart or new random tip selection. |

The deliverable is a replacement system and an exact inventory. A message editor,
new settings pages, new tip pools, altered randomization and file watching are
outside the initial scope. Input switching updates the current screen. Catalog
edits take effect in the next build. Do not add a feature toggle solely for
this feature.

## 2. Evidence and current behavior

Inspected 2026-11-17. Local evidence is under
`out/observations/custom-loading-texts-2026-11-17/`: decoded records,
`manifest.json` with source hashes, and `ultimate-manifest.json`. These contain
retail data and remain gitignored. Decode with the production
[loading record inspector](../../../tools/loading_record_inspect.cpp), launched
through the Windows test runner. Existing diagnostic binaries were used only
for read-only decoding; they do not establish current-build runtime behavior.

| Source | Finding / implication |
| --- | --- |
| Decoded `ui/loading/gen/loading.dtb`, retail and local Ultimate override | `loading_screen` enters `loading_panel`, calls `display_loading_tip`, and passes the chosen locale token to `tip.lbl set_dynamic_controller_token`. Ultimate adds `load_gems` on entry and the offline Unlock All chooser. |
| Decoded English `ui/locale/eng/gen/locale_keep.dtb` | Contains `loading_tip_00` through `loading_tip_70`, `loading_wait` and `loading_press_button`. Tip 15 is absent from the selectable array. |
| [Translation catalogs](../../../assets/translations/README.md), [catalog validator](../../../scripts/assets/translation_catalog.py) and [locale payload provider](../../../src/hooks/settings_payload.cpp) | Six UTF-8 TOML catalogs compile into the binaries with matching keys and format signatures. The payload generates localized guest records from the installed retail and Ultimate sources. |
| [menu_payload.cpp](../../../src/settings/menu_payload.cpp), locale transforms and `AddGraphicsLoadingGate` | Already rewrites tip 03's Power-up glyph, supplies preparation status strings, and authors graphics status/hints on the guest connect screen. Extend the composed records rather than replacing the whole payload. |
| [input_font_scene.cpp](../../../src/ui/input_font_scene.cpp), `PrepareLoading` | Loading tip and begin prompt already receive the private inline-help image font. Other loading labels need an explicit font inventory. |
| [action_hint_probe.cpp](../../../src/hooks/action_hint_probe.cpp), `sub_822C45A8` | Loading message-handler hook publishes binding/family/layout-dependent hint images. It currently refreshes images, not arbitrary device-specific tip wording. |
| [last_device.h](../../../src/input/last_device.h), [last_device.cpp](../../../src/input/last_device.cpp) | Tracks controller/keyboard/mouse plus `using_touch`; has 100 ms family debounce and physical activity filtering. Touch currently shares controller artwork. |
| [input_icons.cpp](../../../src/input/input_icons.cpp), `CaptureActive`, `Ordered`, `First`, `Hint` | Resolves effective interface/gameplay actions and physical source images. Reuse its binding and layout semantics. |
| [native_menu.cpp](../../../src/input/native_menu.cpp), [start_prompt.h](../../../src/input/start_prompt.h) | Existing draw-time touch wording handles `loading_press_button` and restores the original when physical input resumes. Compose with this owner rather than letting two writers alternate on one label. |
| [loading-cancel.md](../../engine/loading-cancel.md) §5 | Earlier live locale-memory overwrites did not refresh an entered tip; duplicate objects named `tip.lbl` include a non-label. An address found by name alone is insufficient. |

### 2.1 Screen and phase map established so far

| Context | Text source / known messages | Coverage still required in P0 |
| --- | --- | --- |
| Song load: `loading_screen` / `loading_panel` | `tip.lbl` receives the selected token on entry. During the load, `load_vert.grp` shows `wait.lbl` with `loading_wait`. If `wait_for_button_press` is set, completion switches `loading_state.ep` to `waiting_for_button` and the scene presents `loading.lbl` with `loading_press_button`. Otherwise completion transitions directly to gameplay. | `loading.flow` and the serialized UILabels establish the phase routes. Current-build presentation, timing and wrapping remain unobserved. |
| Equipped Power-ups, same song load | `name_active_powerup.lbl`, `name_passive_powerup_a.lbl` and `name_passive_powerup_b.lbl` take the three equipped Power-up tokens from `loading_state.ep`. The three corresponding `desc_*.lbl` receive the same token plus `_desc`. `powerups.flow` hides `Powerups.grp` for tutorials or tip 00 and shows it for other tips on regular songs. | Verify which description labels render, including empty slots and trial selections. |
| Tutorial song load, same screen | The weighted chooser replaces its draw with `tutorial_tip` when song metadata reports `is_fake_song`. The property is `loading_tip_00` and the retail and Ultimate DTB scans found no other references to it. The Unlock All offline branch takes precedence and can draw any pool entry on a tutorial. | Confirm the installed Ultimate setting and tutorial transitions in game. |
| Post-start content/save loading: `server_connect_screen` / `server_connect_panel` | `status.lbl` receives state-dependent tokens listed in §2.3; footer hints are separate widgets. | Identify states actually reachable after current offline, discovery, recovery and Ultimate transforms. |
| Graphics preparation, same connect screen | `rbbz_graphics_checking`, `rbbz_graphics_preparing`, `rbbz_graphics_failed`, `rbbz_graphics_failed_data`, `rbbz_graphics_failed_cache`; guest hints include retry/ignore/skip. | Map phase predicates, formatted progress arguments and portrait variant labels. |
| Content refresh: `content_refresh_panel` | `content_refresh.milo` supplies `wait.lbl` with `loading_wait`. The shared `refresh_content` handler shows the panel if the content manager is dirty before starting refresh. | Confirm when native code hides or shows the preloaded panel and which callers are reachable in the port. |
| Autosave warning and spinner | The startup warning uses `autosave.lbl` → `autosave_copy` and advances to the splash. The retail archive starts at the warning and the Ultimate archive starts at the splash. The generated UI payload uses the splash for Fast startup and the warning for normal startup in both variants. `spinner_autosave.milo` has an icon and animation and declares zero text objects. | Check the effective startup sequence on trial and full licenses. |
| Horizontal and vertical spinner templates | Each declares `wait.lbl` with `loading_wait`. | Confirm the scenes that show the label or hide it. |
| Host boot icon and native content art | The early host boot icon draws an icon. The `content_art.milo` object table has meshes, material and animation and declares zero text objects. | Separate startup diagnostics and dialogs retain their own content. |
| Library/store transitions | Refresh Music Library uses the native discovery screen. RhythmVerse catalogue status, package download/install and deletion also have operation-specific messages. | Trace the catalogue and transfer callers before offering their menu and dialog text as loading replacements. |

Status messages and tips have separate roles. Replacements for progress/errors
must retain their meaning, required counters and actual available actions. Never
show a random tip in place of a load failure or promise an unavailable cancel.

The 2026-12-03 static pass found that successful store downloads can enter the
same native discovery screen as Refresh Music Library. Store search, transfer
and delete progress use their own catalog text and operation panels. Search
uses `rbbz_search_loading`. Transfers use `rbbz_download_loading`, then
`rbbz_download_progress` with the percentage once available. Deletion uses
`rbbz_store_delete_active` and `rbbz_store_delete_wait`. The catalogue's
background notice uses `recomp.store.catalogue.loading_body` when a recent
view is still fetching and has no offers. These operation-specific strings
stay with their owning catalog routes.

### 2.2 Exact authored song-tip pool

Each suffix below means `loading_tip_<suffix>`. Retail and local Ultimate use
the same 70 entries. Each row groups entries with identical authored threshold
and weight; it does not claim a measured probability distribution.

| Minimum unlocked Power-ups | Weight | Tip suffixes |
| --- | --- | --- |
| 0 | 1.0 | 00 |
| 1 | 0.3 | 16, 17, 18, 19 |
| 1 | 0.5 | 62 |
| 1 | 1.0 | 01, 02, 03, 05, 08, 09, 10, 11, 13, 21, 22, 24, 26, 27, 32, 34, 35, 37, 38, 39, 43, 44, 45, 53, 56, 57, 58, 64, 68, 69, 70 |
| 2 | 1.0 | 36 |
| 3 | 1.0 | 07, 23, 25, 29, 40, 42, 46, 50, 55, 59, 67 |
| 4 | 1.0 | 04, 06, 30, 31 |
| 5 | 1.0 | 47, 66 |
| 6 | 1.0 | 14, 28, 48 |
| 7 | 1.0 | 12 |
| 8 | 0.3 | 63 |
| 8 | 0.5 | 60, 61 |
| 8 | 1.0 | 20, 65 |
| 10 | 1.0 | 41, 54 |
| 14 | 1.0 | 49 |
| 16 | 1.0 | 33, 51, 52 |

The normal chooser draws once per screen entry from a weighted pool. It counts
non-upgrade Power-ups in `config/powerups` whose `cred_unlock` the participating
user meets. The retail thresholds in cred order are 30, 90, 150, 330, 510, 690,
870, 1050, 1230, 1410, 1650, 1890, 2210, 2530, 2850 and 3170. The chooser
reads no trial flag, equipped Power-up, song identity other than the tutorial
test, or previously displayed tip.

The code registered as `random_float` at guest `0x8241CC88` calls
`0x8231BF18` → `0x8231BDD8` → `0x82315B18`. The last routine advances
two indices in a 249-word state table, XORs the two words and writes the
result back. The ranged float takes the low 16 bits of that word and scales
them by exactly `1/65536`, then scales the result to the sum of eligible
weights. The DTA subtracts weights in array order. A negative remainder
fixes the choice. An exact zero provisionally chooses that row and continues
until the next eligible row, which takes the boundary. If the zero is on
the final eligible row, that row keeps the choice. There is no history or
shuffle bag, so consecutive loads can repeat the same tip.

The exported `weighted_draws` table counts which of the 65,536 input values
select each token. Every authored eligible row gets samples. Eligible counts
for 0–16 Power-ups are 1, 37, 38, 49, 53, 55, 58, 59, 64, 64, 66, 66, 66,
66, 67, 67 and 70. At 16, tip 00 receives 1009 samples, tip 16 receives
303 and tip 62 receives 504. These are input counts from static analysis of
the chooser, with no assumption about the distribution of seeds or observed
play sessions.

Ultimate's `$unlockall && !is_online` branch calls `random_elem` at `0x8241CD10`, which uses
`0x8231BD38` → `0x82315B80` to take a pseudorandom word modulo 70.
This bypasses the weights, cred gates and tutorial override. The guest DTA
does not rotate the tip during a load. A non-shipping Shell Option handler
provides manual cycling through `loading_tip_num`.

The [inventory exporter](../../../scripts/diagnostics/loading_text_inventory.py)
reads the local archives with the same patch-before-main record precedence as
[settings_payload.cpp](../../../src/hooks/settings_payload.cpp). It saves hashes,
scene object tables, authored locale strings, preprocessor predicates and
weighted draw sample counts under
`out/observations/loading-text-inventory/`. Run it from the checkout root after
building the Windows release preset.

```powershell
python scripts/diagnostics/loading_text_inventory.py
```

Pass `--references` to scan the effective DTBs and loaded scene records for
token references. The 2026-12-03 scan found `loading_tip_03` in the loading
script only and no decoded script reference to `loading_tip_15`.
`loading_wait` is present in the song loading and refresh scenes and both
spinner layouts. `config/gen/spew.dtb` did not decode and is listed in the
reference report.

All six Xbox 360 locales define 71 unique tip tokens each. The 2026-12-03
export confirms that Ultimate overrides `loading.dtb` and uses the retail
`loading.milo_xbox` and `locale_keep.dtb` records. The scene's authored `tip.lbl`
initial token is `loading_tip_01`. The screen enter handler assigns the
selected token. Visibility before that assignment remains unobserved.

The inventory retains the full original text locally alongside each token,
including multiline strings and platform preprocessor branches. For example,
tip 03 describes deploying an Overdrive Power-up and contains an inline button;
tip 58 describes the historical Typewriter preset and contains two buttons.
Replacing a locale-only tip such as 15 must warn that it has no proven reachable
route, rather than silently adding it to the pool.

The exporter also writes a local two-column English ID and text table to
`out/observations/loading-text-inventory/loading-text-en.md`.

### 2.3 Authored connect-screen status map

These mappings are from the untransformed retail `update_state` method. They
are candidate routes, not claims that online/login states run in this port.

| State name suffix (`kServerConnectPanel_...`) | Token |
| --- | --- |
| Inactive | Empty token |
| LoadingSongCache / CreateSongCache / MissingSongCache / CorruptSongCache | `song_info_cache_loading` / `song_info_cache_create` / `song_info_cache_missing` / `song_info_cache_corrupt` |
| LoadingGlobalOptions / CreateGlobalOptions / MissingGlobalOptions / CorruptGlobalOptions | `global_options_loading` / `global_options_create` / `global_options_missing` / `global_options_corrupt` |
| EnterName / EnterPassword | `server_connect_enter_name` / `server_connect_enter_password` |
| NoValidLoginCandidate / IncorrectPassword | `server_connect_no_valid_login_candidate` / `server_connect_incorrect_password` |
| FailedNoAccount / CreatingAccount / Failed | `server_connect_create_account` / `server_connect_creating_account` / `server_connect_failed` |
| EnumeratingContent / Connected / OfflineMode | `server_connect_enumerating_content` / `server_connect_connected` / `server_connect_offline_mode` |
| RegisterTrophies / NoSpaceGlobalOptions | `server_connect_registering_trophies` / `global_options_no_space` |
| Other switch cases/default | `server_connect_connecting`. The composed payload gives state 28 the same discovery label as state 29. |

The PS3-only trophy-error branch has a separate formatted token; record it as
excluded platform content for this Xbox 360 guest. Save/cache warnings and
errors require their own state rows even when their screen looks like ordinary
loading. No online service restoration is part of this feature.

The composed offline route advances Failed and NoValidLoginCandidate to
OfflineMode, which then enters the graphics gate or continues. Static token
assignments alone cannot establish a visible frame for those intermediate
states. The native deferred discovery state 28 uses the state 29 wording.

The content-discovery screen can also display the percentage in
`content_percent.lbl` and state-dependent Continue, Back and Skip
`InlineHelp` captions. The graphics gate keeps the same native screen.
It selects Checking while inspecting the cache, Preparing with current and
total numeric arguments while processing, and one of the three failure
messages for a missing data record, unwritable cache, or other failure. Ready
continues to the menu. During preparation, Skip uses Cancel in landscape and
Confirm in portrait. On failure, Confirm displays Try Again in landscape
or Retry in portrait and Cancel displays Ignore. The assignments and gates
live in [menu_payload.cpp](../../../src/settings/menu_payload.cpp).

The ordinary song-selection path switches to `loading_screen` directly when
the native selection gate is unavailable. With power-up selection active,
its successful purchase completion supplies the ready prompt and enters the
same loading screen. The tutorial and restart quick-start route sets
`wait_for_button_press` too, and the difficulty selector can set it through
its own entry. The current offline Power-up transform extends the native
gate for regular songs and excludes tutorials from that extension. With
Ultimate's Unlock All active, its song choice visits the Power-up selector
before entry. Its restart branch keeps the tutorial quick-start path.

The retail start prompt uses `<alt1>A</alt1>` in English. The controller
layout payload uses the live Confirm glyph there and the live Power-up glyph
in tip 03 and the equipped Bandmate description (`autoplay_desc`). The
draw-time touch handler rewrites the localized prompt, for example “TOUCH TO
BEGIN” in English. It keeps the same ready phase. See
[start_prompt.h](../../../src/input/start_prompt.h) and
[menu_payload.cpp](../../../src/settings/menu_payload.cpp).

## 3. Product and integration decisions

| Id | Decision |
| --- | --- |
| D1 | Render through the guest's existing UILabels, authored DTA and served scene records. No new host overlay is proposed. Spinner-only screens do not acquire a text panel as an incidental implementation choice. |
| D2 | Identify replacements by the original guest token. Use verified context, slot and phase/state restrictions when a token has consumers that should keep the official wording. Validate the effective locale node shape and resolve the label through its owning guest panel. |
| D3 | Keep guest tip selection, weights, tutorial choice and transition state machines intact. Resolve replacement content after the guest selects its token. Retain that source identity while switching device variants. |
| D4 | Store authored wording in `assets/translations/{eng,fre,deu,ita,esl,ptb}.toml`. The [token-to-catalog mapping](../../../src/loading/loading_text_overrides.inc) selects overrides and gives the validator, payload and live resolver the same source. Installed game archives supply native wording for unmapped tokens. |
| D5 | Give each mapped replacement a `default` and optional `controller`, `keyboard`, `mouse` and `touch` variants. Ship every authored key in all six catalogs. Apply the fallback in §4. |
| D6 | Input images reference semantic interface or gameplay actions, not literal A/X/Enter. Resolve against the effective input snapshot, current guest preset and selected controller scheme. Literal historical controls require an explicit physical-source form, separate from semantic action prompts. |
| D7 | Detect text input mode separately from the artwork family. Touch has precedence over controller when `using_touch` is true. Keyboard and mouse remain distinct even where their icon fallback uses the same binding table. |
| D8 | Update the visible message and image publication coherently on the guest thread at a safe poll/draw boundary. No file I/O, full parsing or repeated guest symbol allocation in the frame path. |
| D9 | Reuse catalog build validation and generate replacements before the affected guest records load. Input changes apply during the current screen. If a native token or route fails its shape check, keep the effective native message and diagnose the target. |
| D10 | Preserve localized begin/touch behavior and original text restoration. One composed resolver owns each affected label; coordinate with `TouchStartPrompt`, dynamic-controller tokens and graphics progress updates. |

## 4. Translation catalog and rendering contract

The initial Overdrive adaptation uses these binding variants in
`assets/translations/eng.toml`. The other five catalogs carry the same keys
with localized wording.

```toml
"recomp.loading.tip_03.default" = "Play white notes to charge your equipped Overdrive Power-up."
"recomp.loading.tip_03.controller" = "Charge your Overdrive Power-up with white notes, then press {input_gameplay_powerup} to deploy it."
"recomp.loading.tip_03.keyboard" = "Charge your Overdrive Power-up with white notes, then use {input_gameplay_powerup} to deploy it."
"recomp.loading.tip_03.mouse" = "After white notes charge your Overdrive Power-up, deploy it with {input_gameplay_powerup}."
"recomp.loading.tip_03.touch" = "Play white notes to charge your Overdrive Power-up. Tap {touch_overdrive} to deploy it."
"recomp.loading.tip_03.touch_tilt" = "Play white notes to charge your Overdrive Power-up. Tap {touch_overdrive} or tilt your device to deploy it."
"recomp.loading.tip_03.touch_shake" = "Play white notes to charge your Overdrive Power-up. Tap {touch_overdrive} or shake your device to deploy it."
```

Mapping `loading_tip_03` to `recomp.loading.tip_03` opts that token into the
replacement. If every consumer should receive the custom wording, replace
the effective token in the generated guest locale record after existing
retail/Ultimate and payload transforms. If a token is shared with a screen
or phase that should keep its official wording, give the verified loading
label a dedicated guest token. Reject overlapping mappings for the same
route. Removing a mapping restores the effective native wording on the next
build. Catalog entries with no active mapping have no effect. Touch-only
mappings retain the native locale record, and the label restores its native
wording when the player resumes physical input. Add a dedicated guest label
route before offering an override for a shared token with other consumers.

Resolve the active locale's device variant first, then that locale's default,
then the effective native message in the active locale. Retain the native
value for fallback during live updates and use the catalog lookup that does
an exact locale match for overrides. The build requires all six translations
of every authored key. The touch variant follows the active Lane Swipe or
Motion Deploy setting where applicable, with tap-only deployment when motion
is unavailable or disabled.

| ID | Adaptation |
| --- | --- |
| `loading_tip_00` | Touch shows the left and right note tap areas and the swipe directions for Normal or Inverted. Physical input uses the native instructions. |
| `loading_tip_03` | Touch shows the native Overdrive artwork inline. The sentence includes tilt or shake when that setting is active and an accelerometer is available. |
| `loading_tip_06` | The Messages tip refers to the development team and Rock Band Blitz. |
| `loading_tip_09` | The additional-songs tip names RhythmVerse. |
| `loading_tip_23` | The Messages tip mentions updates and the original joke. |
| `loading_tip_35` | The compatibility tip now encourages downloading the songs. |

The exporter pairs each adapted sentence with its exact original English
wording under **Loading adaptations** in `loading-text-en.md`.

The [hidden-tip list](../../../src/loading/hidden_tips.inc) removes 13
entries from the authored 70-entry pool. Retail's weighted chooser,
Ultimate's offline Unlock All chooser, and the debug cycle all draw from the
57 remaining entries. The retained weights and Power-up requirements are
unchanged for this list. The forced-tip probe rejects hidden IDs.
`loading-text-en.md` lists their original wording under
**Tips hidden from selection** for future replacements.
The installed-record checks passed for both providers in portrait and
landscape. The weighted draw enumeration left only visible IDs at every
Power-up unlock level.
The lane icon's embedded mip data matches
`ui/powerup_select/img/gen/overdrive_keep.bmp_xbox` across all 87,296 bytes.
The loading tip uses that installed image in its inline font slot. When
the font or texture is unavailable, the field displays the localized name.
The Windows release build and ten focused tests passed for the adaptations.
The tests compare generated retail and Ultimate locale records, preserve the
native tutorial token, and cover both swipe modes and all three motion choices
in all six languages. Physical accelerometer behavior requires hardware testing.

Action names form a closed registry, including interface Confirm/Cancel/Start
and gameplay Power-up, lane movement and note actions. Each entry declares its
binding domain. Render the first effective binding in the active source family,
following existing hint order. When there is no binding for that family, use a
truthful cross-family fallback with its real image/legend, or an explicit
unbound variant; never draw an unrelated default controller button. Specify
and test that policy in P1. Touch controls may map to virtual guest buttons,
but touch wording must describe the actual gesture or control.

Reserve and account for glyph slots alongside existing inline-help and mapping
fonts. Repeated actions share slots; several distinct actions in one message
remain visible simultaneously. Use existing keycap/mouse/controller artwork
and readable text legends for unavailable art. An exhausted atlas must yield
readable text, never corrupt another label's tile. Do not put arbitrary strings
into a glyph API that accepts only one character.

Use typed, allowlisted input placeholders and progress arguments such as
current and total. Rendering resolves input actions to guest glyph markup and
escapes literal text. Preserve required format arguments and state semantics
for progress and error messages. Extend catalog validation to check mapped
keys, supported actions and format arguments, route uniqueness and message
length. Report the catalog key, locale and affected target for validation
errors. Reject invalid authored templates at build time and keep the native
message if the installed record does not match the verified route.

## 5. Live input switching

Reuse `last_device` observations; do not infer the input from a connected pad,
synthetic guest button, focus gain or the configured controller layout. Existing
mouse motion deliberately leaves ordinary keyboard/controller hints unchanged;
it only exits touch after deliberate movement. For this feature, record last
meaningful physical source independently if mouse movement must select mouse
copy in ordinary mode. Preserve the existing hint-family policy elsewhere.
Treat meaningful pointer motion as mouse activity for loading copy, with a
tested threshold/debounce; jitter and touch-generated mouse events cannot win.

Keep a bounded screen-lifetime state: context, slot, original selected token,
native phase/format arguments, actual label identity and rendered revision.
Capture input mode, binding revision, controller scheme/preset, locale and
content revision coherently. Re-resolve only when one changes. Switch within the
next safe guest update after the input tracker commits its debounce; no extra
delay or timer is added. Keep tip identity and load progress unchanged.

Refreshing just the atlas is insufficient when wording changes. Prototype the
actual live UILabel update using its owning panel/loaded directory and confirmed
label class. Preserve its original dynamic-token identity and status formatting,
and restore the current original content if replacement no longer applies.
Discard label references on unload, scene regeneration or recovery. Hooks call
the native body exactly once and retain loading/start/cancel behavior.

## 6. Implementation sequence

The catalog and payload work use verified song-tip targets. Route and
rendering checks that require the running game remain in §7.

| Step | Work and deliverable | Completion evidence |
| --- | --- | --- |
| P0 | Complete the exact screen/message inventory. Resolve archive/provider precedence, current payload transforms, scene state text and call sites across retail/Ultimate, full/trial, startup/discovery/refresh, tutorial, normal song and ready-to-begin. Produce a generated local JSON/CSV containing every original localized string, token, slot, predicates, threshold/weight, format args, source hash, input markup and reachability. Record screens with no text. Add a checked-in semantic/token inventory without redistributing wholesale retail locales. | Reproducible decoder/export command; no unexplained candidate loading surface, missing token, duplicate platform branch or locale-only entry; explicit static vs observed reachability. Account for all 71 tip locale tokens and all 70 pool entries. |
| P1 | Define catalog keys, token-to-key mappings, device fallback, source/activity policy, semantic action registry and message limits. Extend catalog validation and author an initial replacement in all six languages. | Headless cases for selected and unselected targets, missing or invalid keys, overlapping mappings, all four input modes, native fallback, literal escaping, unbound/mixed bindings and multiple images. |
| P2 | Apply mapped replacements through served guest records and native labels. Use token-wide overrides for verified consumers and dedicated guest tokens for route-specific wording. Preserve selection/state logic and format arguments. Extend private image-font coverage where inventory proves it is needed. | Generated retail/Ultimate record checks for all six locales, covering precedence over official wording, unchanged unmapped tokens and other consumers of shared tokens, installed-record shape mismatch, and progress/error and glyph capacity. |
| P3 | Add live refresh with one label owner and safe lifetime handling. Integrate existing loading glyph publication, touch prompt rewriting and device activity tracking. | Headless transition sequences controller → keyboard → mouse → touch → controller; same tip stays selected; binding/layout/locale revisions refresh; focus/jitter/idle pad and touch-generated mouse events do not steal mode; unload/re-entry/recovery invalidate references. |
| P4 | Build and perform behavior/visual acceptance on the actual screens. Cover short/long text, multiple icons, all supported label scales, landscape/portrait and the existing render backends. | Current build first; owner chooses manual testing or explicitly authorizes agent UI driving. Capture input changes while a load is active and while waiting to begin, without using a begin action to leave the screen prematurely. Verify real mapped actions match the displayed prompts. |
| P5 | Document catalog authoring, how to select a token or route for replacement, the inventory and diagnostics. Reconcile loading/input studies and packaging. | The catalog validator passes, the authored example is packaged through the existing catalog pipeline, no retail dumps ship, and acceptance results and remaining limits are recorded before moving to `finished/`. |

Build before requesting behavior tests:

```powershell
cmake --build --preset win-amd64-release
```

Run payload test executables through
`out/build/win-amd64-release/rb_blitz_windows_test_runner.exe`, or their existing
CTest registrations. Headless tests and builds do not navigate the game. Before
any game/UI driving, ask whether the owner wants to test themselves and wait,
unless they have authorized autonomous UI testing for the work's scope.

### Implementation evidence, 2026-12-03

- `python -B scripts/diagnostics/loading_text_inventory.py --references`
  exported 142 Xbox English archive IDs, including all 71 tip IDs, and six
  locale tables for each provider. The inventory and its English table are
  generated from the local archives.
- The catalog validator checks all six translations, the mapping, its plain
  default, and allowed semantic fields. The menu payload tests exercise both
  installed providers, compare the generated tip against its catalog value
  in all six languages, and verify that a duplicate target preserves the
  native values. The installed full locale tests also check unmapped tip
  strings, the wait and ready strings, and the graphics progress template.
- The native draw hook scopes the update to the loaded song `PanelDir` and
  its `tip.lbl`. The guest's dynamic controller setter stores the selected
  token on that UILabel. Updates use the native text setter with the token
  retained and key their cached text to the current song load, label and
  input revisions. Pointer motion has its own debounce for loading copy.
- The current native hook handles song-tip device variants. Other labels
  need a verified label owner before they can offer device variants. Shared
  tokens need a dedicated route when the replacement should apply to only
  one of their consumers. Progress messages still use their existing
  catalog text and native formatting.
- Set `RBBLITZ_PROBE_LOADING_TIP=03` for a single validation launch. The
  [diagnostic](../../engine/diagnostics.md) supplies the chosen tip to the
  normal native setter in retail and both Ultimate chooser branches.
  Retail D3D12 landscape captures under
  `out/observations/loading-text-ui/desktop-shots/` show the controller X
  glyph, keyboard Space keycap, mouse binding image, and return to keyboard
  on the same ready screen. Graphics preparation also displayed its
  current and total counters.
- Ultimate Vulkan portrait captures under
  `out/observations/loading-text-ui/ultimate-shots/` show Brazilian
  Portuguese touch-preview wording, the Space keycap after keyboard input,
  and touch wording again on the same ready screen. Begin entered gameplay.
  Quick Restart captured the Portuguese keyboard tip with its Space keycap
  while `CARREGANDO` was still visible.
- The Windows release build passed. Thirteen focused CTest registrations
  passed. `offline_powerup_records` refused the installed retail song
  selection record with `unexpected retail shape`. Rebuilding the menu
  payload from `HEAD` reproduced that refusal against the same archive.
  Changed Markdown links and catalog validation passed. The repository
  documentation checker still reports 19 existing stale or broken links
  for the translation, Android and Linux plans.

## 7. Open investigation gates

2026-11-29 validation used the release inspector, the Windows test runner and
the local retail and Ultimate archives. Both exports have the same 70 chooser
rows, 71 tip tokens per locale, and weighted sample counts. All five focused
CTest registrations passed (`dtb_author`, `menu_payload`, `payload_overlay`,
`payload_overlay_runtime` and `boot_loading_art`). The full release build
encountered Windows file locks during SDK compilation. Current-build rendering
and route timing remain unverified.

- Verify the full/trial startup and refresh routes, individual Power-up
  labels and spinner visibility, and the reachability of each save/cache/
  connection state in the effective provider. Inventory the remaining
  store and library transitions before closing P0.
- The ready-screen captures confirm the native `tip.lbl` live setter and reflow
  for controller, keyboard, mouse and desktop touch preview. Physical touch
  hardware, a live return to a physical gamepad, and the remaining locales
  and label sizes remain open.
- Mouse activity semantics require a separate loading-copy source if changing
  the shared family tracker would alter existing UI hint behavior.
- Measure font/atlas capacity, line wrapping and readable text fallback with
  actual labels. Settings caption limits are not a loading-label size budget.
- Decide P0 inclusion for unrelated store/download progress dialogs explicitly;
  none may be mislabeled as fully inventoried by this initial plan.

## 8. Done criteria

R1–R5 are complete when the inventory accounts for every agreed loading
surface, authored catalog entries override official wording for mapped tokens
or routes in all six locales, and unmapped entries keep their effective native
wording. Several semantic input images can coexist, and all four device
variants switch live on the same visible message with correct effective
bindings. Tutorial and progress/error behavior remain correct, and owner
visual acceptance and relevant headless tests are recorded.
