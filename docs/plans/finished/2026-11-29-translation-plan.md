# Ultimate and recomp translation plan

**Status** — In progress, 2026-12-03. Six catalogs, the native payload paths, runtime text and setup integration, and the Startup selector are implemented for the surfaces listed below. Full coverage and in-game acceptance remain open.

## Scope

Move all player-facing text authored by Rock Band Blitz Ultimate or this project into six source catalogs. Cover existing and future labels, captions, setting choices, prompts, messages, errors, and formatted text. Include menus, HUD, loading screens, tutorials, dialogs, song search and management, RhythmVerse, and project-authored setup and update screens. Inventory text embedded in scenes and textures as well as text in source code and data. Use the existing retail translations for unchanged retail copy. Keep player input, song and artist names, third-party descriptions, proper names, and technical diagnostic output as supplied.

Default to Auto and launch directly in the system language from the first boot. Let players choose Auto or force any of the six supported languages from Help & Options.

## Current behavior

- The retail archive contains six `ui/locale/<language>/gen/locale_keep.dtb` records. Ultimate retains the same six supported languages in `config/gen/system.dtb`. Its `config/gen/sync_keep.dtb` also loads one shared `ulti/locale/gen/locale_mod.dtb`, which contains English labels such as Precision Mode, Show Song Timer, and Show Note Streak. That record includes `locale_sources.dta` for catalog source labels. The archive listings and decoded records can be reproduced with the tools in [Verification](#verification).
- The recomp edits each installed locale while building the settings payload. Quick Restart and some input hints already have six translations in C++. Other settings, library and store labels are authored in English, and several overrides compare against English retail text. Some runtime and setup paths render text outside the guest locale system. [Payload installation](../../../src/hooks/settings_payload.cpp) · [Menu text](../../../src/settings/menu_payload.cpp) · [Settings locale overrides](../../../src/ui/settings_screen.cpp) · [Installer](../../../installer)

## Design decisions

| Decision | Behavior |
| --- | --- |
| D1. Six UTF-8 catalogs | Use proposed files `assets/translations/{eng,fre,deu,ita,esl,ptb}.toml` for English, French, German, Italian, Spanish, and Brazilian Portuguese. Use stable semantic keys with `ultimate` and `recomp` namespaces. Keep each locale's full text in its own file, including English. Reuse the existing TOML parser and keep translation notes beside the English keys where context matters. |
| D2. One key per meaning | Reference keys and pass typed values at display sites. Give translators complete sentences, format variants, and plural forms where needed. Preserve guest `%` argument types and order where the guest formatter requires it, and preserve button and font markup. Keep saved values, feature toggles, and guest symbols independent of wording. |
| D3. Follow the title language | Use the six guest locale IDs and preserve `kernel.user_language`, including system language detection at `0` and the game's `mex` → `esl` mapping. In-game host text follows the effective title language after UI attachment. The current payload builds before that attachment, so prefer generating per-locale guest records that the title selects. If Ultimate needs a single active-language record at that point, share the SDK's language resolution policy and check that the result matches the guest's final language. Normalize unsupported locales to the title's English default. Standalone setup uses the system language with English fallback until a profile choice is available. [SDK language setting](../../../rexglue-sdk/include/rex/kernel/kernel_settings.h) · [Launch order](../../../rexglue-sdk/src/app/title_app.cpp) · [Title language resolution](../../../rexglue-sdk/src/kernel/title_state.cpp) |
| D4. Reuse the native locale path | Resolve catalog keys into generated guest records through the existing payload and DTB authoring path. Use the same catalog bundle for player-facing host text that already renders outside the guest. For custom labels replacing retail wording, use dedicated guest tokens where the widget can be retargeted. For shared tokens, verify exact consumers and make replacements by token and expected node shape. [Payload generation](../../../src/settings/menu_payload.cpp) · [DTB authoring](../../../src/ui/dtb_author.cpp) |
| D5. Define fallback and release behavior | Validate all six catalogs in the build, with a complete English baseline and translation coverage for every key. A development or runtime lookup can fall back to the English catalog if a localized key is unavailable, with a diagnostic. A release fails validation for missing or invalid keys. Package the same validated translations for every supported distribution and keep an English fallback available for early startup errors. |
| D6. Default to Auto | Start directly in the supported system language on the first boot and on every launch with Auto selected. Use English when the system locale has no supported match. Apply the resolved language to first-launch setup and the first guest screen. Keep Auto as the preference so future system language changes take effect on the next launch. |
| D7. Change language in Help & Options | Add a single native Language row at **Help & Options → Game → Startup**. Offer Auto and all six languages, showing each language by its own name. Save Auto or a stable locale ID in the profile and apply it through the SDK language setting on boot. An explicit choice stays in effect when the system language changes. Use the existing saved-change restart flow so the guest and host switch together. Restart now relaunches with the saved preference. Choosing Close defers the switch until the next launch. Preserve advanced overrides with their existing precedence and show when an override controls the effective language. [Startup settings](../../../src/ui/settings_screen.cpp) · [Restart flow](../../settings/plan.md#8-restart-design) |

## Implementation

1. **Inventory the text.** Decode retail and Ultimate records, including the Ultimate source labels and credits, then trace each string to its guest symbol or display call. Search C++, authored guest data and UI assets, installer resources, bundled messages, and project-authored feed text. Record the owner, text or token, context, format and markup, available locale values, screen, runtime conditions, and migration target. Identify genuine translations that equal English, proper names, and locale-independent identifiers. Reuse the loading inventory for loading, refresh, and ready-to-begin text. [Loading text plan](../in-progress/2026-11-17-custom-loading-texts-plan.md)
2. **Build the catalog and prove the path.** Add catalog loading, locale mapping, fallback, and a build check for key parity, duplicate keys, blank values, format signatures, and guest markup. Run a small vertical slice through a retail route, an Ultimate route, and an existing host-rendered prompt. Use it to prove which guest text lookup wins for all six locales and how early host UI receives its language.
3. **Localize Ultimate.** Map existing Ultimate guest symbols to catalog keys. Verify lookup and include precedence, then route the keys through per-locale records if the guest can choose them. Otherwise, generate the active-language replacement for the shared mod record using the same effective language as the guest. Use a single effective value per key, preserve platform conditionals and the source label include, and migrate literals found elsewhere in Ultimate's scripts or assets. Audit shared keys such as `on`, `off`, and `search`, and move the current English-string match for the Ultimate settings rename to the token-based path. Scope generated Ultimate records to the Ultimate target and keep downloaded archives byte-identical. Invalidate cached records when the catalogs change, or when the effective language changes for an active-language record. [Current menu rename path](../../../src/hooks/menu_filter.cpp)
4. **Localize the recomp.** Migrate existing six-language branches and English-only additions, then remove their inline copies. Start with settings, search, library and store, then cover HUD, loading, tutorials, recovery, and setup. Use catalog text for all project-authored message content, including bundled and published messages, and carry locale or message keys through that path. Reuse retail tokens for existing terms when the wording and context match. Keep the six-row settings limit, the 28-character option-name limit including the displayed value, and the 96-ASCII-character caption limit including any apply or restart suffix. Measure wrapping with the actual font at Normal, Big, and Biggest sizes.
5. **Apply the automatic default and add the settings selector.** Set the game profile default to Auto and map it to `kernel.user_language = 0` before guest startup. Resolve that same preference for first-launch setup and direct launch with installed assets. Honor an existing explicit language configuration. Wire the in-game selector through profile storage and the restart flow, using the same locale and cache rules on every boot. Verify the selector and its captions fit the settings layout in every language. [Profile boot](../../../src/settings/boot.cpp) · [iOS first-launch setup](../../../installer/ios/README.md)
6. **Review and ship.** Review French, German, Italian, Spanish, and Brazilian Portuguese in context, using the matching retail terminology as a glossary. Check capitalization, input vocabulary, conditional labels, and long and accented text in each renderer. Include all six catalogs in packaging checks and add the locale and key requirements to contributor instructions. Require catalog keys or retail tokens at localized display entry points. Add a targeted check for new presentation literals at those call sites and run catalog validation as part of the normal build.

## Implementation evidence (2026-12-03)

| Step | Evidence and remaining work |
| --- | --- |
| 1. Inventory | Listed the retail and Ultimate archives and decoded the six retail locale records, both system and sync records, Ultimate's mod and source records, and its credits. The decoded guest inventory in `out/_swap/translation/guest-locale-inventory.json` distinguishes localized definitions from proper names and technical values. It records 66 localized Ultimate mod definition occurrences and 40 localized source labels. The 12 standalone Ultimate textures and startup scene contain wordmarks or artwork. The three modified gem scenes have no decoded label objects. The generic Milo reader could not decode the full tail of one 2012 skybox scene. The remaining settings and setup literals still need a complete inventory. |
| 2. Catalog path | [Six UTF-8 TOML files](../../../assets/translations/README.md) compile to one static table for native targets. Python's TOML parser validates the inputs at build time. Missing or extra keys, duplicate keys, blank values, incompatible guest printf or host format fields, and markup mismatches fail validation. The build also checks literal catalog references and a bounded set of previously migrated ImGui display calls. Unknown runtime keys are diagnosed and English fallback is available. |
| 3. Ultimate | The installed mod and source records retain their shared path and include relationship. Their localized definitions are served through the corresponding native locale records. The writer preserves the platform-conditional tokens and verifies the shape of retail overlaps before changing them. The shared credits record uses the effective title language. Replacements are regenerated under the process's payload directory, so a new process picks up catalog changes or a locale change without reusing a previous generated record. The original archives remain the sources for all reads. |
| 4. Recomp | Migrated native loading and recovery copy, library and RhythmVerse search and management, input and menu music, settings labels and captions, achievements, inbox messages, startup errors, and setup and update prompts. The feed carries the six locale variants with English available to existing readers. Windows Setup generates Inno messages from the same TOML inputs. The remaining copy audit includes dynamically generated settings text and helper-generated setup messages. In-context terminology review is pending. |
| 5. Startup | The profile stores Auto or a stable locale ID. `kernel.user_language` defaults to 0 for Blitz launches, and a higher-priority setting can control the effective value. Before payload generation, the host reads the SDK's title language. The guest retains its `mex` → `esl` mapping and English default for unsupported locales. The Startup selector uses the existing save and restart route. Segoe UI measurement checked the six Language captions at Normal, Big, and Biggest across 1280×720, 1920×1080, 720×1280, and 360×640. All 72 checks fit the strip with at most two lines. The measurements are in `out/_swap/translation/language-caption-font.json`. |
| 6. Review and delivery | The source validator passed negative checks for missing, duplicate, and blank entries, argument type and order, and guest markup. The feed generator and eight feed validation tests passed. Windows installer tests passed 438 checks, and Inno Setup compiled with output disabled. Android Java compiled against API 36 and `cmake --build --preset android-arm64-release --target blitz_setup` linked the setup library. Linux launcher syntax passed using a POSIX-target compiler. Native Linux and Apple builds, package installation, and game UI across targets, locales, input modes, and orientations remain unverified. |

The generated guest routine at `0x82362520` consults the language settings and
can rebuild the locale table through `0x82462CC0` and `0x82463360`. The SDK
setting is launch-scoped. Existing guest labels and literal-bearing records
such as credits have separate lifetimes. No in-place route was established
that refreshes those assets and the host together, so D7 retains restart.

Baseline SHA-256:

| Archive | Header | Data |
| --- | --- | --- |
| Retail | `a12777e8df91215d53a8e3e917693df9e153381d695491786124b98c244756ed` | `eac4d2c2bb71d0142a9a604dfe4f3773d95d4512763009b3d748b002291bc620` |
| Ultimate | `87b3042690cab7c76ab0538585d097dc0547d5a6dba6b3f85ed66f8f55d1b825` | `736f6f7ec916ed17306ee9a5bc6c01d0a5f261f9dbe5b18ea83282203fd74dd2` |

The isolated Windows build of the current menu payload passed 5,447 unit
checks and 471 installed-archive checks through the Windows test runner.
The archive checks decoded all six generated locales for both retail and
Ultimate. The four hashes matched the baseline afterward. Logs are in
`out/_swap/translation/fixture-build/{unit-final,archives-final}.log`.

The six catalogs contain 1,138 keys each. The Windows AMD64 Release preset
built successfully. The game executable contains all six Language captions
and the final updater strings. Twenty-one of 22 selected CTest cases passed,
including settings persistence, store and menu payloads, both payload overlay
cases, messages, and the retail and Ultimate archive matrix. The unchanged
`offline_powerup_records` case failed on the retail `song_select.dtb` shape
in the batch and in isolation. The same failure was recorded by the
[Android release validation](../finished/2026-11-29-android-release-plan.md)
in `out/android/windows-regression-portrait-tests.log`. The current build
and CTest logs are `out/_swap/translation/windows-build-final.log` and
`out/_swap/translation/windows-focused-ctest.log`. Xbox UWP startup and App
Mode sources passed syntax checks. A UWP package and live Xbox UI remain
unverified.

A Windows test against the SDK locale mapper resolved simulated preferences
for all six languages, including `es-MX` as Spanish and `pt-BR` as Brazilian
Portuguese, and resolved `ja-JP` and `ar-EG` to English for Blitz.
See `out/_swap/translation/system-language.log`. A first boot under an actual
non-English system preference is still a game acceptance check.

The documentation checker still reports 14 stale references to the existing
Android and Linux plan moves. No reported link errors point to the translation
plan or catalogs.

## Verification

- Reproduce the archive baseline with `python -B scripts/assets/hmx_ark.py list --hdr game/gen/main_xbox.hdr --verbose` and the same command for `game/ultimate/gen/patch_xbox.hdr`. Decode the locale and configuration records with the built `rb_blitz_loading_record_inspect.exe` through the Windows test runner. Record archive hashes and the actual lookup precedence for each target.
- Build with `cmake --build --preset win-amd64-release`. Run catalog tests and the existing `menu_payload`, `store_payload`, `payload_overlay`, `settings_screen`, and messages tests. Parse the served DTBs for each target and locale, check format arguments and glyph markup, and exercise invalid locale values, missing catalogs or keys, and a profile language change followed by a relaunch. Test auto-selection on a non-English host, including a supported language and a language outside the six. Confirm unchanged retail entries and unchanged installed archives by comparison with the input assets.
- Start with a fresh profile and confirm first-launch import and direct launch with installed assets proceed without language input. Check that setup and the first guest screens use the supported system language or the English fallback. Force a different language in Settings and verify Restart now and Close. Change the system language and confirm a forced choice persists. Return to Auto and confirm the next launch uses the current system language. Check a failed settings save, an existing profile with a language override, and the six-row settings limit.
- Verify full retail and Ultimate in all six languages, plus any affected Trial routes. Walk startup, settings, loading, search, a store or library success and error, and the in-song HUD or pause menu. Include controller, keyboard, and touch wherever the text depends on input. Check portrait and landscape, long strings, accent rendering, clip boundaries, and the settings caption strip above the footer. Verify localized installer and early startup paths on the platforms that ship them. Build before handing off UI testing and confirm who will drive the game before any UI run.
- Close the plan when each inventory item resolves to a translated catalog key, an existing retail token, or a documented data value such as a name. Require complete six-language coverage, no raw keys or unexpected English fallback in the acceptance matrix, preserved feature behavior, and evidence for supported builds and packages.
