# Default-target offline powerups — implementation plan

**Status:** Implementation delivered, 2026-11-28. The Windows release build and
18 focused CTests pass. Game/UI acceptance is unverified. An existing retail
portrait menu startup limitation is recorded in §7.

## 1. Request and scope

Restore useful offline powerup play on the full **Rock Band Blitz** target
(`common`), independently authored from retail behavior. Ultimate keeps its own
working implementation. Offline restoration includes free selection and use.

| Id | Requirement |
| --- | --- |
| R1 | A full retail installation must support offline powerup selection, equipping and actual use without installing Ultimate. |
| R2 | One native, default-**On** boolean: **Help & Options → General → Achievements & Unlocks → Unlock Powerups: On / Off**. Its help text must explain that it enables all normal powerups offline **for free**. |
| R3 | On means the complete feature: offline access, all normal selectable powerups unlocked, and no powerup cost. Zero coins/cred must never prevent selection, retainment of equipment, song launch or use. |
| R4 | Disable powerup prices, affordability checks, deductions and remote purchase transactions on the active restoration path. Show free/zero cost truthfully through the guest's widgets; do not inflate currency balances or simulate a successful server purchase. |
| R5 | Off restores the original retail offline route and restrictions after the documented application boundary. It must not leave permanent unlocks or fabricated balances behind. |
| R6 | Execute only on the full default target, while offline. The native row is absent on Ultimate and Demo; an installed but inactive Ultimate payload must not disable restoration on `common`. Demo/trial restrictions are preserved. |
| R7 | Preserve Ultimate's existing default, `Unlock All` row, persistence and behavior. No reuse of its scripts, macros, serialized records or broad unlock operation. |
| R8 | Cover normal song selection, Play Current Song, restart/change-powerup routes and returns from gameplay. Tutorials and deliberately scripted loadouts retain their authored behavior. |
| R9 | Keep the feature powerup-specific: no song/plot unlocks, achievement grants, fake online state or unrelated economy changes. Use guest screens and widgets, with no new host overlay. |

**Product decision:** one switch owns the three parts in R3. There is no second
cost or offline-access setting in this scope. The game still offers its normal
“none” selections. “All” means the retail selectable powerup inventory; debug,
unused and tutorial-only entries are not promoted into the menu. The inventory
and the role of retail solo upgrades are documented in the retail flow trace.

## 2. Initial findings

Inspected 2026-10-26. Gitignored evidence from the initial inspection is under
`out/_swap/offline-powerups-plan/`: `retail-song_select.tree.txt`,
`retail-powerup_select.tree.txt`, `retail-powerups.tree.txt`,
`ultimate-song_select.tree.txt`, `ultimate-ulti_init.tree.txt`, and the
`ultimate-records/` record tree. These are static observations, not runtime proof.

| Evidence | Finding and implication |
| --- | --- |
| Retail `ui/song_select/gen/song_select.dtb`, `song_chosen` | The existing gate is `rock_central is_login_blocked OR user_mgr is_participating_user_online`. Its other branch writes `fake_powerups` into the loading screen and goes directly to loading. Restoring only lock checks cannot expose the normal offline selection flow. |
| Installed Ultimate `ulti/gen/ulti_init.dtb` | `unlockall` is initialized to `TRUE`. |
| Installed Ultimate `ui/song_select/gen/song_select.dtb`, `song_chosen` | `unlockall` adds a route to `powerup_select_screen` ahead of the retail gate. Offline access is therefore coupled to that switch in this installed payload. |
| Installed Ultimate `ui/splash/gen/splash.dtb` | When `unlockall` and offline, the participating user receives `set_unlock_all`. This is a broad operation; it is unsuitable for our powerup-only implementation. Its complete native effects have not been traced here. |
| Installed Ultimate `ui/pause/gen/pause.dtb`, `restart_song` | The same switch changes the restart route, with a tutorial exception. Initial selection alone is insufficient coverage. |
| Retail and installed Ultimate `ui/powerup_select/gen/powerup_select.dtb` | Both still contain native calls including `remove_powerup_if_too_expensive`, `get_cost`, `update_ability_to_afford`, `purchase_powerups`, and `purchase_complete` handling. Reaching the screen or changing a displayed price does not by itself establish free functional play. How the installed mod makes these calls work is **not established** by the script inspection. |
| Retail `config/gen/powerups.dtb` | Entries carry `cred_unlock` thresholds and types such as `active`; there is a separate `upgrades` list. Build policy from the installed retail inventory rather than a copied mod list. |
| [schema.cpp](../../../src/settings/schema.cpp), [settings_screen.cpp](../../../src/ui/settings_screen.cpp) | `kUnlockAll` is an Ultimate provider row, default true. The guest Achievements & Unlocks page already has native and provider rows. Add a separate native setting there. |
| [ultimate_adapter.cpp](../../../src/settings/ultimate_adapter.cpp), [settings_payload.cpp](../../../src/hooks/settings_payload.cpp) | Existing `unlockall` has a native persistence exception under `[ultimate_overrides]` and is seeded into the provider's guest state. Do not repurpose this binding. |
| [settings_screen.cpp](../../../src/ui/settings_screen.cpp), `PlayCurrentSongBody` | Play Current Song already invokes `song_select_screen song_chosen` after resolving/mounting the audible song. Restoring the shared retail handler should cover this entry without a second direct-navigation implementation. |
| [local_save.cpp](../../../src/hooks/local_save.cpp) | Local progress is restored through the native SaveData serializer, including after guest teardown. Verify that restoration policy neither contaminates this save nor disappears after restoration. |

The inspected Ultimate `Unlock All` switch controls both offline routing and the
broad user unlock call. Retail restoration uses a powerup-specific setting and
local completion.

## 3. Decisions

| Id | Decision |
| --- | --- |
| D1 | Allocate native General id `SettingId::kUnlockPowerups = 12`. Id 10 belongs to `kLoadGuard`. Token `general.unlock_powerups`, storage `[general] unlock_powerups`, boolean default true. Keep id 5 / `general.unlock_all` and `[ultimate_overrides]` separate. |
| D2 | Carrier: `enhancements_unlock_powerups`, default true, registered with restart lifecycle and mapped through the existing native cvar bridge. Preserve config/environment/command-line precedence, effective-value reporting and command-line locks. No migration from Ultimate's `unlockall`: the two settings remain independent. |
| D3 | Initially use `ApplicationStrategy::kRestart`. The save/restart UI must accurately report pending changes; no claim of hot application without measured support for refreshing loaded records, lock state and equipment safely. |
| D4 | Compute one boot eligibility fact from the **resolved effective running target**, full-license state and mounted content mode. Native restoration requires `common` with no active Ultimate content; execution also checks the actual offline state. Neither `!provider.Active()` alone nor payload-directory presence is a valid target test. Honor explicit target/license overrides, safe-mode policy and contradictory merged-content cases by declining uncertain activation and logging why. A pending target change does not affect the running process. |
| D5 | Row visibility uses target eligibility independently of the setting's value and connectivity: the row remains available on an eligible common boot when Off or temporarily online. Hide it on Ultimate/Demo. Keep the schema, bridge descriptor and generated guest page in agreement, including pause variants. |
| D6 | Use an independently authored retail record transform for the shared song-selection and applicable restart/change-powerup routes. Preserve the original handler as the fallback, retain normal mounting/loading/back behavior, and retain tutorial/scripted exceptions. Do not set global online/login/server state to force access. |
| D7 | Implement narrow native policies for powerup unlock eligibility, effective price, affordability/equipment retention and offline selection completion. Prefer the native equipment transfer and next-screen continuation after tracing it; bypass the remote purchase operation before it queues work. Do not invent a transaction ticket or dispatch a forged server success callback. Clear transaction-dependent state according to the proven native offline lifecycle. |
| D8 | On the active path, effective prices and totals are zero, affordability succeeds for valid normal powerups, and equipment is not removed for insufficient funds. Guest cost labels show **Free** or **0** consistently; stale “not enough coins/cred” feedback must not appear. Unlock eligibility and currency are different policies: bypass powerup cred gates without granting cred. |
| D9 | Keep unlock/free-use policy ephemeral. Do not call the broad `set_unlock_all`, rewrite progress or currency, or permanently clear thresholds in the player's save. Preserve normal score/star saving and achievement evaluation; this feature itself grants no achievements. Validate any persisted loadout through retail rules after disabling the feature. |
| D10 | Ultimate boots take the original provider path for every new hook and receive none of our powerup record edits or state writes. The same applies to trial and online execution. Hash/compare served powerup-related records to establish this, rather than relying only on a hidden row. |
| D11 | Record transforms must shape-check the expected retail handlers, be idempotent and preserve neighboring definitions. Unsupported shapes or unproven native layouts decline the restoration as a whole with a specific diagnostic, avoiding a partially free or server-dependent flow. Reuse existing record/DTB infrastructure and compatibility checks. |

## 4. Implementation sequence

### P0 — Trace the complete retail flow

From the installed retail archive and recompiled functions, map the handlers for
`is_locked`, `get_unlock_cred`, `get_cost`, money/cred access, total cost,
`remove_powerup_if_too_expensive`, `purchase_powerups` and equipment transfer to
`loading_screen`. Find any later gameplay or result-submission check that still
depends on an online transaction. Map replay/restart and change-powerup routes,
including tutorials and trial restrictions. Locate the actual offline predicate.

Deliver a call/ownership table with verified guest addresses, inputs/outputs,
which calls mutate state, which enqueue Rock Central work, which data is saved,
and which seams are shared with unrelated systems. Determine the selectable
inventory and upgrade behavior from retail data. Inspect initialization and
SaveData reload ordering so the feature survives a new user/session safely.

**Exit gate:** identify a local equip-and-continue path that works with zero
coins/cred and sends no purchase request. If one does not already exist, define
the smallest independent continuation using native setters and normal screen
transitions. A UI-only unlock or a forged purchase result does not pass P0.

#### 2026-11-28 retail trace

[static] Extracted retail DTBs and decoded trees are under
`out/_swap/offline-powerups-plan/routes/`. Native function extracts and symbol
references are under `out/_swap/offline-powerups-plan/`; the address ranges
below come from the recompiled retail executable.

| Native seam | Inputs, result and ownership |
| --- | --- |
| AppUserMgr online state, dispatcher `0x821C8A80` | The `is_participating_user_online` branch at `0x821C8BD8` reads the user at manager +80 and returns the byte at user +12, or integer 0 for a missing user. Construction at `0x821C9250` publishes the manager at `0x8284987C` with vtable `0x8201409C`. The native disconnect handlers at `0x822B2D78`, `0x822B30D8` and `0x822B31A8` pass Rock Central or first-party disconnect tokens to `0x822B2C48`, which clears this byte. The signout handler at `0x822B2FA8` uses its own token. Restoration requires a valid participating user and a clear online byte. |
| Trial state, `0x821CDCF0` | Reads the trial byte at manager +68. The singleton slot is `0x82845C80`. Runtime policy reads this separately from resolved boot eligibility. |
| Panel dispatch `0x822C6FA8`, lock `0x822C4F98`, threshold `0x822C4DF8` | For a panel and native symbol, the lock predicate uses the retail powerup threshold and the participating user's cred. The panel exposes the trial predicate separately through `0x822C4D18`. `0x821D5068` reads cred and `0x821D5078` reads money from the user economy block. The lock predicate is also used when providers build choices. A narrow override of the predicate preserves threshold data, unrelated cred users and trial-specific restrictions. |
| Price `0x822C4B08`, total `0x822C5300`, cleanup `0x822C6390` | The panel price lookup takes a symbol and consults the Rock Central price table through `0x82359328` when its retail trial/None checks permit. The native total sums equipped prices and updates `purchase_total`. The cleanup reads the existing total before clearing a selection and recalculating, so restored play refreshes the native total before it can discard equipment. The guest affordability preview also needs its own branch because its None sentinel can enter the comparison as -1. |
| Equipment `0x822C6148`, `0x822C45A8` → `0x822C4028` | The selector gets the three current provider symbols. Its authored exit rebuilds the panel vector at +68/+72 via `0x822C6DD0` and its normal per-choice lock predicate, then passes the array to `loading_screen set_equipped_powerups`. The native setter clears and fills the loading screen's symbol vector at +80 through +91. `0x822C3258` packages that vector for the loading getter. These calls transfer selection without a ticket or currency check. |
| Load and gameplay `0x822C3428`, `0x822C3878` → `0x8238D280` | Setup reads the vector for the native active/passive widgets. The load job passes song metadata at +76, the vector at +80 and the participating user to native gameplay setup. `0x8238D280` passes each symbol and slot to `0x8238DB58`, which writes the three result symbols at +88, +92 and +96. Gameplay setup owns the effects and scoring. |
| Purchase `0x822C6FA8` → `0x822C5730` → `0x8235FAA8` | The panel dispatch calls the native purchase routine, which can construct a 160-byte Rock Central job from the three normalized symbols, song ID and callback, then enqueue it via the job manager vtable at +120. The routine also owns a native synthetic completion path for other modes, so the local route bypasses the entire purchase routine. The success script sets difficulty, prepares loading, sets the result ticket and transitions to loading. The independent local path runs the difficulty, sound and loading setup directly and lets the original panel exit hand off the equipment. |
| Ticket and results `0x822BD2B8`, `0x822BD6A0`, `0x82415998`, `0x822BDD98` | The results constructor initializes the string at panel +60 from the empty string at `0x8200BA88`. The named property uses the native string setter. Local launch resets it to the same empty value. The online upload function reads it; `submit_results_screen enter` branches on the participating-user online flag and runs accomplishment checking and the results transition directly when offline. |
| SaveData `0x821CA2A0`, `0x821CA740`, `0x821CA930` | Native SaveData v11 serialization and the player serializer at `0x821D6410` leave the transient panel and loading vectors out of the save. Retail naturally rechecks the native lock rules when rebuilding the selection after an Off boot. The retail results path updates song stars through `0x821CA930`, which the local-save hook checkpoints along with other native star changes. Restore runs on SaveData initialization and after teardown. The new predicates read the live participating user and bypass checks per call without writing currency, SaveData fields or unlock thresholds. |

The retail selector has 16 powerups across its three providers. Each provider
also offers its native None choice.

| Slot | Retail symbols |
| --- | --- |
| Active | `overdrive`, `autoplay`, `ripple`, `grenade`, `jackpot`, `plasma` |
| Passive A | `mine`, `firestarter`, `arkanoid`, `pursuit` |
| Passive B | `synchrony`, `bonus_drums`, `bonus_bass`, `bonus_guitar`, `bonus_vocals`, `bonus_keys` |

The retail `upgrades` list contains `drum_solo`, `bass_solo`, `guitar_solo`
and `keys_solo`. Their `upgrade` type, `solo` class, track and score thresholds
describe native solo scoring. The three selectable categories exclude them.
Tutorial quick-start authors its own equipment, including `autoplay` on
`tutorialsong3`. The ordinary `autoplay` choice is also an active-category
retail entry.

| Retail route | Behavior to preserve |
| --- | --- |
| Song list and Play Current Song | Both resolve and mount the song before calling `song_select_screen song_chosen`. Append the guarded offline branch to the existing powerup route for a real song. Preserve the ordinary no-powerup fallback. |
| Restart and change loadout | The retail confirmation calls `pause_panel restart_song`. Its tutorial branch invokes `pause_to_new_game_screen quick_start_song`; a normal restart can re-enter selection. The separate Quick Restart path already reuses the loading-screen vector. |
| Results and Back | `results_shared_panel get_return_screen` reads the selector's `prev_screen` on the selected-powerup path. Its fallback returns to tutorials or the song list. Preserve both while restoring the return link for offline selection. Retail result records contain no separate replay handler. |
| Other entry routes | Recommendations, challenge and inbox can already route to selection. Preserve these links. Tutorial and demo setup retain their authored rules. |

| Traced input | SHA-256 |
| --- | --- |
| `game/default.xex` | `e2195d6241d423197df31a84666a8d658cb7999521332f40c69f99f5d36e84bb` |
| `out/_swap/blitz_image.bin` | `bc6ebe31ee44cb6ec8b8bf6b692d0f43abc5b8d8310591fe94620e5b45bc4c5d` |
| `config/gen/powerups.dtb` | `ac1fac030499a8aa47811e61eb88e559608f3707750b68839132e45d3b39737c` |
| `ui/song_select/gen/song_select.dtb` | `bed0973749124ccb40ad931aab3263a7d22fcd70287ba1d6d46642d31473cbdb` |
| `ui/pause/gen/pause.dtb` | `8419f556bd678bcb8481526b54f9a83ba4a9fa7a2641925ea0d5d3b6094b3fb5` |
| `ui/powerup_select/gen/powerup_select.dtb` | `bfabed807069943c16d81428985506d2bb130413a99b33c7b638e8b483d4048f` |
| `ui/results_hub/gen/results_shared.dtb` | `632b16bae3548c47b5b948cdcda4cd72b6d1e0a3f176f33890602c5277f422e9` |
| `ui/results_hub/gen/submit_results.dtb` | `28fcb2d362e9cadbc498277b984f6343bb8217294b6af4b293353f76b437ab52` |

The required input set is `config/gen/powerups.dtb`, the submit-results
offline branch, and the song-choice, restart, powerup-confirmation and
results-return handlers. Validate every input before publishing the four
modified records. At runtime the manager and panel layout checks and readable
guest-memory checks gate the native overrides. The retail panel vtable is
`0x8203E7DC` and its AppUserMgr reference at +60 agrees with the active
singleton. These checks operate on the
live objects, including following user changes and SaveData reload.

The trace identifies a complete local flow independently of the purchase
callback. Gameplay effects, completed-song results and persistence after a
zero-balance launch still require runtime acceptance. This trace did not drive
the game UI.

### P1 — Native setting and shared eligibility

Add the id/token/schema/storage/cvar mapping, restart classification, native row
and caption. Suggested caption: “Unlock all powerups for free in offline play.
Requires restart.” Place it immediately after Hide Achievements and before the
provider rows, which keep their own gates.

Wire one resolved boot eligibility fact into settings capabilities and guest
menu configuration; make runtime policy consume that same fact. Use
`CapabilitySnapshot::active_target` with full-license/content facts rather than
the requested value awaiting restart. Use existing settings store behavior for
missing keys, Reset to Default, persistence, read-only failures and overrides.

**Files:** `src/settings/model.{h,cpp}`, `schema.cpp`, `cvars.cpp`, the appropriate
boot/capability wiring, `src/enhancements.cpp`, `src/hooks/settings_payload.cpp`,
and `src/ui/settings_screen.{h,cpp}`. Add only the fields the policy needs.

### P2 — Offline access, unlocks and free completion

Add a focused feature module, provisionally `src/hooks/offline_powerups.{h,cpp}`,
with an SDK-free policy helper for target/offline/setting decisions. Hook only the
native seams established by P0; every inactive path delegates unchanged to its
original. Integrate owned retail transforms with
`src/settings/menu_payload.{h,cpp}` / the existing record build path, and add the
new sources to `CMakeLists.txt`.

Restore entry through the shared `song_chosen` route and applicable pause routes.
Apply the powerup-only lock policy, zero-price/total policy and affordability
policy consistently to providers, descriptions, selection and equipment cleanup.
Finish offline selection through native equipment handoff and loading, bypassing
purchase queueing and any transaction-dependent wait. Keep the normal powerup
engine responsible for effects, scoring, cooldowns and energy consumption.

Treat these as one delivery: the feature is incomplete until a zero-balance
player can select every supported powerup, launch, use it and finish a song.
Reset per-song transaction/equipment state where P0 proves necessary; preserve
equipment across intended restarts without leaking it into tutorials or an Off
session. Log activation/inactivation reason and bounded diagnostics for declined
shapes or unexpected transaction activity.

### P3 — Focused automated verification and build

Add meaningful coverage for the policy truth table (common/Ultimate/Demo,
installed/active payload, online/offline, On/Off, full/trial license and override
conflicts); default/persistence/reset/override handling; and generated main-menu
and pause settings rows. Extend existing settings/store/service and menu-payload
tests instead of duplicating their frameworks.

Record tests must verify intended route edits, tutorial preservation, structural
round trips, idempotence, refusal on unsupported shapes, and no feature edits to
Ultimate/Demo/Off records. Policy/transaction tests must check zero balances,
all supported categories and none selections, consistent zero totals, no
deduction or purchase enqueue, one local completion, and exact equipment handoff.
Cover real native integration where available; helper tests alone do not prove
that gameplay receives the loadout. Include save/reload regression coverage
showing no fabricated currency or permanent unlocks.

Build with `cmake --build --preset win-amd64-release`. Run the new focused test
target plus affected `settings_*`, `menu_payload`, `ultimate_adapter`,
`ultimate_adapter_payload` (when installed), `menu_options` and `local_save`
checks. Use the configured release build directory for CTest. No SDK changes are
expected; justify any discovered need before expanding that scope.

### P4 — Runtime acceptance and documentation

After a successful current build, ask whether the owner wants to perform the
runtime tests themselves, and wait before navigating the game/UI. Independent
inspection, builds and non-UI tests can proceed. A later explicit autonomous
testing instruction authorizes driving the UI within its stated scope.

| Scenario | Required result |
| --- | --- |
| Common, no Ultimate installed, missing preference, offline, zero balances | Row defaults On; library song enters native powerup selection; all supported normal powerups can be selected freely; launch needs no server transaction. |
| Common, Ultimate installed but inactive | Same restoration, without loading/calling Ultimate objects. |
| Active, passive A and passive B loadouts | Selected identities reach loading and gameplay; active effects activate, passive effects apply and scoring responds normally. Finish a song and verify ordinary score/star saving. |
| Costs | Prices/totals show Free or 0; a costly combination remains equipped with zero coins/cred; no insufficient-funds error, deduction, purchase request or transaction wait. Inspect the result path too. |
| Play Current Song | The audible song reaches the same working selection flow with correct mounting, metadata and Back behavior. |
| Restart, change powerups, quit/re-enter, next song, save reload | Correct loadout, no stale transaction or duplicate launch; policy still applies after user/save initialization. |
| On → Off → On, each after required restart | Off restores retail offline behavior with no residual unlock/balance effects; On restores free selection. The preference survives relaunch. |
| Tutorial / scripted loadout | Authored behavior retained; no incorrect powerup screen or equipment injection. |
| Ultimate with its Unlock All On and Off | Existing behavior matches its baseline in both cases; native row absent; no native restoration hooks/record edits activate. Do not silently turn its switch back On. |
| Demo/trial; online common if available | Restoration inactive, original restrictions/transactions retained. If online validation is unavailable, record that limitation explicitly. |

Capture guest UI and loadout/state evidence under
`out/_swap/offline-powerups-acceptance/`, and record every untested leg. Update
the owning menu study, toggle registry, settings plan/status/contracts as needed,
known issues and backlog; move this plan to in-progress when implementation
starts, and to finished only when its required gates are satisfied.

## 5. Remaining engineering verification

- Confirm that previously selected equipment follows the retail rules after an
  Off boot.
- Confirm connected behavior and the results path if connectivity changes during
  a restored run.
- Exercise the acceptance matrix on the current Windows release executable.

## 6. Evidence reproduction and limits

List local inputs with `python scripts/assets/hmx_ark.py list --hdr
game/gen/main_xbox.hdr -v` and the corresponding
`game/ultimate/gen/patch_xbox.hdr` command. The existing
`scripts/assets/hmx_ark.py extract --hdr <header> --out <scratch-directory>` command
extracts records without modifying the installed archives. Parse the relevant
DTBs using the project's `ui::dtb` reader or the local inspection helper
`out/_swap/dtb_tree.py`; retain fresh tree dumps and input hashes with P0 evidence.
The scratch helper is not a shipped dependency. Do not commit extracted game/mod
records or copy their implementation into the new feature.

The retail addresses, inventory and transaction boundaries above come from
static inspection. Runtime effects, user flows and Ultimate comparisons
remain subject to the acceptance matrix.

## 7. Implementation record (2026-11-28)

- The native setting uses id 12, `[general] unlock_powerups`, and the restart
  cvar `enhancements_unlock_powerups`. Missing values and Reset to Default use
  On. Restore Vanilla selects Off. The resolved boot mode, license, pinned
  executable identity, merged payload check and safe-mode state determine the
  row's visibility in both settings menus. Installed inactive Ultimate content
  is allowed on `common`.
- The retail record pass stages song selection, the pause restart, confirmation,
  and results return together. It checks the mounted inventory and the results
  submission gate before publication. The runtime query checks the participating
  user, the title's offline flag and the native trial state. The augmented records
  stay loaded on eligible On boots, with their original branches selected for
  online play. Off, Ultimate and Demo skip the restoration record pass.
- Native hooks unlock and zero prices for the 16 supported choices. The existing
  total refresh sums effective prices, including the native zero-cost None slots.
  The local command bypasses purchase queueing, resets the ticket to its native
  empty string and runs the standard loading transition once per selector entry.
  The unchanged selector exit supplies the three equipped symbols. The policy
  makes no writes to currency, cred or SaveData.
- Segoe UI caption widths were measured with Pillow/FreeType using the production
  strip geometry. The 39-character caption fits Normal, Big and Biggest at
  640×360, 360×640 and 280×608. The 240×135 synthetic Normal viewport retains its
  existing caption scroll. See `out/_swap/offline-powerups-plan/caption-measurement.txt`.
- The full retail portrait menu build refuses the installed `song_select.dtb`
  before the offline routes run. Its existing `AddPortraitSongsLayout` check
  requires a `song_select_panel finish_load` handler, which the retail record
  lacks. The focused record check tests the portrait selector edit independently.
  Full retail portrait boot remains blocked by the existing menu requirement.

### Validation

- `cmake --build --preset win-amd64-release` passed with D3D12 and Vulkan enabled.
  See `out/_swap/offline-powerups-plan/windows-release-final.log`.
- All 18 focused CTests passed, including `offline_powerups`,
  `offline_powerup_records`, `settings_screen`, `settings_service`,
  `settings_store`, `settings_hot_apply`, `menu_payload`, `menu_options`,
  `local_save`, `ultimate_adapter`, and `ultimate_adapter_payload` against the
  installed Ultimate payload. See `out/_swap/offline-powerups-plan/windows-focused-final.log`.
- The native hook fixture passed 268 checks with mapped guest-layout objects.
  It exercised all 16 names, zero balance, existing None behavior, trial and
  online fallback, equipment retention, a new participating user, and original
  function delegation. The record fixture used the installed retail archive
  and verified inactive byte identity, atomic refusal, idempotence, the original
  purchase branch, and the exact selector-exit handoff.
- Gameplay effects, the zero-balance launch in-game, score and star reload,
  edition baselines and every other runtime matrix entry remain unverified.
  This delivery measured the Windows host build and tests.
