# Rock Band Blitz bring-up log

Chronological record of the bring-up work and its blockers. Full diagnostic
captures are kept under `out/` (gitignored); commit-safe summaries live here.

## Offline player persistence (2026-10-10; implemented, then fixed and verified in-game)

The previous investigation conflated the DLC metadata cache with player progress.
Static tracing of the retail guest identifies `SaveData::Save` at `0x821CA2A0`
and its caller at `0x8235BC08`: a `savedata/set` request under
`remoteconfig/updatesavedata/`. Controller mapping, per-song scores and stars,
and star counters go into that revision-11 server payload. They have no Xbox
content write path in offline mode. The SDK's working `globaloptions` writes
therefore could not establish player persistence.

`src/hooks/local_save.cpp` now uses that native serializer and loader to checkpoint
player changes locally, with `local_save=true` by default. A versioned, hashed
envelope lives under the resolved user-data root at
`<XUID>/5841122D/local_save.bin`. Native mutators mark progress dirty; the next
guest save-manager poll writes it, skipping unchanged bytes. Startup restores
the object after initialization. Failed replacement preserves the previous save;
an invalid existing file is retained and protected from overwrite for the session.
Disabling `local_save` restores the original guest behavior.

Overscan and bass boost belong to `ConsoleSaveData`, alongside calibration:
`0x821C99F8` sets the dirty byte at `this+44`. The hook queues the title's own
autosave when its manager is idle after initial loading; `globaloptions` still
uses the native content path and format.

The Release build completed and 20 host tests passed, including the new payload
validation, checksum, and write-replacement cases. **Restoring the checkpoint only at
initialization turned out to be insufficient, and the in-game run found it.**

### What the first in-game run measured (2026-10-10)

The write side worked: `<user_data_root>/B13EBABEBABEBABE/5841122D/local_save.bin`
appeared at `12:52:29`, a 48-byte envelope around a 40-byte revision-11 payload —
score `1020013` = 211559, five stars for the same song, controller mapping 1 —
and `globaloptions` was rewritten at `12:47:45`. A full restart loaded it
(`local_save: loaded 40 bytes`, `12:56:57`) and still showed **nothing**: no stars on
the song row, controller scheme back on default.

The guest does not keep the object it was given. `sub_822CB0D0` tears the player's
`SaveData` down (`sub_821CA3D8`: release the object at `+44`, then `sub_821CA358`)
whenever it (re)loads the save from Rock Central, and offline the `save_data`
response that would refill it never arrives. With the hook logging every call the
timeline is exact: restore at `13:17:12` (`guest loader read 40 of 40`, mapping 1),
teardown at `13:17:35` (`SaveData::Reset called from lr=0x821CA41C`) — i.e. the object
was emptied the moment the title screen was confirmed. Worse, the next dirty
`SaveLoadManager::Poll` then serialized that emptied object: in the session before,
the 88-byte checkpoint holding the song's score and five stars was replaced by a
72-byte one (24-byte payload) at `13:08:43`.

### The fix, and what was *not* wrong

`src/hooks/local_save.cpp` now also overrides `sub_821CA3D8` and re-applies the
checkpoint straight after the guest's teardown, and `Checkpoint` refuses to replace a
payload that carries scores or stars with one that carries neither (the decision is
`Summarize` in `src/fs/local_save.h`, unit-tested). The stream pairing the first
implementation guessed at is correct and was confirmed from the decrypted image
rather than reasoned about: `SaveData::Load` reads big-endian values through
`0x824614F8`, which byte-swaps only when `*(stream + 4) != 0`, so a `BufStream` over
the file's own bytes (constructor flag 0) is right — the suspected stream-type or flag
mismatch was a dead end. The payload layout was confirmed the same way:
`revision | scoreCount + {songId, score}[] | lastStars | controller mapping |
starCount + {songId, stars}[] | totalStars`, the count-prefixed star table being read
by `sub_821CA588` into the container at `SaveData+60`.

### Verification after the fix

A full process restart now keeps the checkpoint: the log carries
`restored 40 bytes at initialization` and `restored 40 bytes after the guest's
SaveData teardown` (both `guest loader read 40 of 40`, mapping 1), and the five stars
for *September* are visible in **YOUR SONGS** while unplayed rows still show empty
stars. Release build and all 20 host tests pass, the new case covering the
progress-vs-empty summary. Remaining hand checks (a second song, a replay with a
lower score, the Ultimate target) and the evidence trail are in
[save-persistence-findings.md](../plans/finished/2026-10-09-save-persistence-findings.md).

## Scaffold and generate (2026-09-07 to 2026-09-09)

Status: complete (2026-09-09).

- [x] Built the pinned ReXGlue CLI (`rexglue-sdk/out/win-amd64/Release/rexglue.exe`,
      SDK commit `c94f5eb`).
- [x] Ran `rexglue init`; manifest at `rb_blitz_manifest.toml`.
- [x] Pointed project presets at the pinned source SDK via
      `REXSDK_DIR = ${sourceDir}/rexglue-sdk` in `CMakePresets.json`.
- [x] Added `-march=x86-64-v2` (`-v3` on mac) to the base presets — see B-002.
- [x] `rb_blitz_codegen` target now builds and runs clean: 0 analysis errors,
      215 files emitted into `generated/default`.
- [x] Resolved the 3 unresolved tail branches via `config/functions.toml`
      (see `docs/reference/symbols.md`).
- [x] Inventory written to `config/functions.toml` + `docs/reference/symbols.md`.
- [x] Guest DLL loading ruled out for now: `XexLoadImage` is imported/called
      but no additional modules are present in `game/`.

### Codegen run 1 (2026-09-07)

Command: `rexglue.exe codegen rb_blitz_manifest.toml`

- SDK: 0.10.0.2-dev.gc94f5eb (project last generated by 0.10.0)
- Guest: `default.xex`, Title ID `5841122D`, Media ID `78492654`,
  Version `0.0.0.2`, filetime 2012-06-19 16:38:01 UTC.
- Phases completed: Register, Scan, Discover, GapFill, Merge, Validate.
- Result: validation failed with **3 unresolved calls** (59.4s). No code emitted.

### Codegen run 2 (2026-09-09, after adding `config/functions.toml`)

Command: `rexglued.exe codegen rb_blitz_manifest.toml`

- Result: **pass** (0 errors). 38,344 functions ready; 262 imports resolved,
  31,076 PDATA functions, 132 jump tables, 0 data regions.
- 215 files written to `generated/default` (104 `rb_blitz_recomp.*.cpp`
  partitions + funcs headers, `codegen.partition.json`, `sources.cmake`,
  init/register/pch).

### Codegen run 3 (unchanged re-run)

- Result: `Codegen summary: 0 written, 215 unchanged` — byte-identical output.
- The analysis phase still re-runs instead of the intended `OutputStamp` skip;
  see B-003.

## Blockers

### B-001: SDK submodule symlinks flattened on Windows, blocking `rb_blitz_codegen`

- Status: **resolved** (2026-09-09).
- Fix: repo-local `git config core.symlinks true`; the 15 `libmspack/cabextract`
  stubs are now real symlinks (`lzxd.c` compiles). No SDK source patch needed.
- Regression check: `rb_blitz_codegen` builds; mspack target compiles clean.
- **Follow-up (2026-09-19) — the "now real symlinks" wording does not hold on this
  checkout.** Observed state: zero reparse points anywhere under `rexglue-sdk/`;
  all 16 tracked symlink entries (`thirdparty/libmspack/cabextract/mspack/*` × 15,
  `thirdparty/o1heap/CLAUDE.md` × 1) are regular files whose content happens to
  equal their link target. So `cabextract/mspack/lzxd.c` is the real 30,796-byte
  source and the build is not currently broken — but Git reports each entry as a
  type change (`120000` → `100644`), which is exactly the
  ` M thirdparty/libmspack` / ` M thirdparty/o1heap` dirt visible in `git status`.
  `core.symlinks=true` was set (by this entry) in the **root** repo only; the
  submodule repos carry no local setting and inherit `false` from the system
  gitconfig (`C:/Program Files/Git/etc/gitconfig`), so nothing re-creates links
  inside them.
- Re-promoting the submodules to `core.symlinks true` is **not** a fix here: the
  machine cannot create symlinks (shell not elevated; `AllowDevelopmentWithoutDevLicense`
  unset; `New-Item -ItemType SymbolicLink` and `cmd mklink` both fail), so Git's
  `symlink()` fails with `unable to create symlink cabextract/mspack/lzxd.c:
  Function not implemented`, the checkout exits 255, and the file is left
  **missing** — worse than a flattened stub. Verified 2026-09-19 and reverted.
- Standing fix: `scripts/setup/repair_flat_symlinks.ps1` re-expands any flattened entry
  from its link target (idempotent, SHA-256 check inside) and marks the 16 paths
  `--skip-worktree` so the unrepresentable type change stops showing up as dirt.
  Re-run after any clone, `submodule update`, or checkout that rewrites the SDK
  tree. See [known-issues.md](../reference/known-issues.md) and
  [../patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md).

### B-002: `rexcore/memory.cpp` SSSE3 intrinsic error (clang/MSVC)

- Status: **resolved** (2026-09-09).
- Symptom: `_mm_shuffle_epi8 requires target feature 'ssse3'` compiling
  `rexglue-sdk/src/core/memory.cpp` under clang targeting `x86_64-pc-windows-msvc`.
- Root cause: the SDK's own presets pass `-march=x86-64-v2`, but the project's
  presets did not; `rexcore` (built via `add_subdirectory`) got no arch flag.
- Fix (project-level): add `CMAKE_C_FLAGS`/`CMAKE_CXX_FLAGS = -march=x86-64-v2`
  to `windows-base`/`linux-base` and `-march=x86-64-v3` to `mac-base` in
  `CMakePresets.json`.

### B-003: codegen `OutputStamp` skip does not trigger on re-run (perf)

- Status: **resolved** (2026-09-20, patch 0005 — see "Codegen: the B-003/B-006
  root causes" at the end of this log).
- Symptom: an unchanged second `rb_blitz_codegen` run re-runs the full analysis
  (~390s Debug) instead of skipping via the `OutputStamp` fingerprint. Output is
  still correct and byte-identical (`0 written, 215 unchanged`).
- Evidence: input files (manifest, `config/functions.toml`, `default.xex`) are
  byte-stable across runs, yet the stamp fingerprint changes each run.
- Root cause: **two independent defects, and the hypothesis in this entry was
  wrong**. (a) `ManifestConfig::WriteSdkVersionStamp` (`src/codegen/manifest.cpp`)
  rewrote `rb_blitz_manifest.toml` unconditionally *after* `RecompileProject` had
  written the stamp; the manifest is itself a codegen input, so it was always the
  newest file and the next run always had work to do (the tool's own skip then
  hid it — the run was short but never zero, and `ninja` kept re-scheduling the
  edge). (b) `ComputeInputFingerprint` (`src/codegen/output_stamp.cpp`) hashed the
  input list in caller order and with the caller's spelling, so the same tree
  fingerprinted differently depending on whether the manifest was named relative
  or absolute. Neither is a `hash_file` fallback or a Windows access quirk.
- Impact: rebuild-time only; no correctness impact. Fixed in patch 0005.
  Measured after the fix: an unchanged run prints `0 written, 0 unchanged,
  1 module(s) up to date` in 0.4 s (0.3 s with the manifest named absolutely),
  against 160.4 s for a real Release regeneration, and `ninja` no longer
  schedules the codegen edge at all (`ninja -d explain rb_blitz_codegen` explains
  only the glob re-check and the fingerprint gate).

### B-004: host executable missing vendored `imgui.h` include path

- Status: **resolved** (2026-09-09).
- Symptom: compiling `rexglue-sdk/src/ui/rex_app.cpp` (pulled into the host
  `rb_blitz` target by `rexglue_configure_target`) fails with
  `fatal error: 'imgui.h' file not found` at
  `rexglue-sdk/include/rex/ui/style.h:18`.
- Root cause: `rexruntime` links `rexui` and `imgui` **PRIVATE**
  (`src/kernel/CMakeLists.txt` line 69), so the vendored imgui include dir is
  not propagated through `rex::runtime`. The generated `rexglue_setup_target`
  macro only links `rex::runtime`, so the host target never sees `imgui.h`.
- Fix (project-level): in `CMakeLists.txt`, add the imgui include dir to the
  `rb_blitz` target only (headers, via `$<TARGET_PROPERTY:imgui,...>` with a
  `REXSDK_DIR` fallback). imgui **objects** stay in `rexruntime.dll` where they
  already live; linking `imgui::imgui` into the host would duplicate imgui
  state and is deliberately avoided.
- Regression check: full build compiles all 104 partition TUs and links
  `rb_blitz.exe` (77.9 MB). Second build: exit 0.
- Note: this is an SDK template defect (every recomp project hits it); report
  upstream against `c94f5eb`.

## Toolchain notes (this machine)

Installed here, and recorded in the configured build tree's `CMakeCache.txt`:

- clang/clang++ 19.1.7 (`C:\Program Files\LLVM\bin`), cmake 4.4.0
  (`C:\Program Files\CMake\bin`), ninja 1.13.2
  (`<WinGet>\Packages\Ninja-build.Ninja_<hash>\ninja.exe`).
- NOTE: the original scaffold plan mentioned clang 22.1.8 / cmake 4.4.3 "not on
  PATH" — that is stale; the working toolchain is the one above.
- NOTE (2026-09-19): none of the three is on the `PATH` of a plain shell here,
  so build commands have to run from a shell where they are (or with the absolute
  paths above). `out/build/win-amd64-release` already has all three recorded, so
  it needs no re-configure.

## Close analysis and compile (2026-09-09)

Status: complete (2026-09-09).

- [x] Full `cmake --build out/build/win-amd64-debug` compiles all generated
      TUs (104 `rb_blitz_recomp.*.cpp` partitions + init/register) and links
      `rb_blitz.exe` (77.9 MB, Debug).
- [x] One blocker fixed (B-004): host target lacked the vendored `imgui.h`
      include path when compiling `rex_app.cpp`.
- [x] Codegen during the build is output-stable:
      `0 written, 0 unchanged, 0 deleted, 1 module(s) up to date`.
- [x] No hand-edited generated files; no forced validation bypass. 0 analysis
      errors; 132 auto-detected jump tables; 0 data regions; no SEH warnings.
- [ ] Descriptive names for the three thunks (`sub_82354DC0`, `sub_82379D20`,
      `sub_8243C688`) deferred to boot-phase runtime/disassembly evidence.

## Handoff to the boot phase

See the boot phase section below (entry state and knowledge folded in) and
`../symbols.md` (full inventory). Build command:
`cmake --build out/build/win-amd64-debug`; executable at
`out/build/win-amd64-debug/rb_blitz.exe`.

## Guest entry and stable offline boot (2026-09-09 to 2026-09-10)

Status: **complete** (2026-09-10).

### Result

- The guest boots to the **title screen with "PRESS A TO START"** — this
  **exceeds** the Xenia baseline (canary `80679bc`, whose own notes were
  superseded and removed with the baseline document),
  which only reached the looping animated logo.
- Acceptance (`scripts/acceptance/acceptance_launches.ps1`, Release build):
  **10 / 10** consecutive launches stayed alive at the title screen with no
  `[FATAL]`, and **10 / 10 closed cleanly** (graceful window close, no forced
  kill). All ten screenshots visually confirmed the "PRESS A TO START" title
  screen (`out/m3-acceptance/`, gitignored).
- Log for a full boot-to-title + clean shutdown is now **~2 KB** (was ~580 KB
  before B-007). Audio endpoint opens
  (`audio endpoint '…': 6 ch, 48000 Hz`), D3D12 pipelines/shaders load, and
  shutdown logs `Window closing, shutting down…` then
  `Title terminated; hard-exiting process.`

### B-007: core-count warning flooded the log (~580 KB / run)

- Status: **resolved** (SDK, one-line fix).
- Symptom: `XThread::SetActiveCpu` logged
  `Too few processor cores - scheduling will be wonky` on **every** thread CPU
  assignment (~11,000 lines, ~580 KB per boot), which made logs unreadable and
  added heavy disk I/O during startup.
- Root cause: a process-wide condition was re-logged per call
  (`rexglue-sdk/src/system/xthread.cpp`).
- Fix: log it once via a function-local `std::atomic<bool>` guard. Generically
  correct (not title-specific) → candidate upstream contribution against
  SDK `c94f5eb`. Kept as a repo patch so the submodule stays pinned at
  `c94f5eb` (a local SDK commit would break fresh-checkout reproducibility):
  `patches/rexglue-sdk/0001-xthread-log-once-core-count-warning.patch`
  (apply/verify per `patches/README.md`).
- Result: log drops to ~2 KB; the warning appears once.

### B-005: GPU emulation not loaded (gpu_plugin unset)

- Status: **resolved** (2026-09-09).
- Symptom: first launch reached guest boot but logged
  `VdInitializeRingBuffer: no GPU emulation loaded (gpu_plugin not set)` and
  stalled with only "Too few processor cores" warnings.
- Root cause: the `gpu_plugin` cvar defaults to empty, and
  `rexglue_setup_target(rb_blitz)` was called without `GPU_PLUGINS`, so the
  `rexgpu-xenosd.dll` was never staged next to the executable.
- Fix (project layer):
  - `CMakeLists.txt`: `rexglue_setup_target(rb_blitz GPU_PLUGINS xenos)`.
  - `src/rb_blitz_app.h` `OnPreSetup`: set `config.gpu_plugin = "xenos"` when
    empty (runtime/backend selection per plan).
  - `OnConfigurePaths`: defensive separation of read-only `game_data_root`
    from writable user/update/cache roots (all writable roots default outside
    `game/`; anything pointing inside the game root is dropped).
- Result: D3D12 (xenos) initializes against the GTX 970; guest boot proceeds
  past graphics init.

### B-006: unregistered functions reached via indirect call (bctr-terminated)

- Status: **resolved** (2026-09-10) — boot reaches the title screen.
- Symptom: at guest boot,
  `[FATAL] Call to invalid or unregistered function at guest address 0xXXXXXXXX`.
- Root cause (codegen `phase_gapfill.cpp`): `GapFill` splits uncovered code
  regions only on `blr` and direct `b`-to-known-callable terminators. Functions
  that end in `bctr` (indirect tail-call dispatcher) and that have no PDATA
  entry and no static `bl` caller are never split out, so their entry is never
  registered. They are real functions (verified by generated bodies, e.g.
  `sub_8279A888` = `lwz r11,72(r3); addi r3,r11,64; …; mtctr r11; bctr`).
- Fix (project layer, plan fix-order #1): register each entry in
  `config/functions.toml` (`[functions."0x…"]`, no size → natural discovery).
- Registered: `0x82789360`, `0x8278A708`, `0x8279A888`, `0x82779A70`,
  `0x82783D18`. Boot then completed with no further such faults.
- This stayed a candidate upstream SDK fix through the boot, menus and songs phases; it was
  applied on 2026-09-20 (patch 0005) along with the `bctr` terminator and the
  withdraw/refine fixpoint that were missing beside it — see "Codegen: the
  B-003/B-006 root causes" at the end of this log. The forced entries above stay
  in `config/functions.toml` as evidence, not as the fix.

### Non-blocking stubs observed at boot (match the Xenia baseline)

- `__imp__XamVoiceSetMicArrayIdleUsers` (×4), `__imp__XeKeysSetKey`,
  `__imp__XeKeysAesCbc` — all log `STUB` and are **non-blocking**: the title
  screen is reached regardless. Same three externs the Xenia baseline flagged.
  Do not fake success (plan policy) unless later work proves they gate
  progress.
- `update:\gen\patch_xbox.hdr` fails with `0xc000000f`: expected, this base dump
  has no title update.

### Tooling: Release codegen CLI

- The Debug codegen CLI re-runs full analysis (~435 s) whenever
  `config/functions.toml` changes. A Release codegen CLI was built from the
  pinned SDK (same commit) at
  `rexglue-sdk/out/win-amd64/Release/rexglue.exe` (~55 s per run).
- Fast iteration loop:
  1. `rexglue.exe codegen rb_blitz_manifest.toml` (Release, ~55 s);
  2. touch `generated/default/*` so Ninja skips the Debug codegen step
     (costs a full recompile of the 104 partitions in Debug, ~4 min), or
     build the Release configuration instead (~55 s codegen + partial compile).
- Project Release config: `cmake --preset win-amd64-release` →
  `out/build/win-amd64-release` (full first build done; exe is 37 MB Release,
  `rexruntime.dll` + `rexgpu-xenos.dll` staged next to it).

### Step-by-step status (boot phase)

Superseded by the "Result" section above (kept for history).

- `config/functions.toml` already contains `[functions."0x82783D18"]` (the
  5th boot-phase entry), but the last `cmake --build out/build/win-amd64-release`
  was **cancelled**, so the generated code on disk does **not** yet include it.
- Last confirmed runtime fact (Release exe with `0x82779A70` registered):
  `[FATAL] Call to invalid or unregistered function at guest address 0x82783D18`
  (thread t12912). Registering it is the next runtime-driven step.

**Exact next commands (tomorrow):**

```powershell
# 1. Regenerate + rebuild Release (fast path)
cmake --build out/build/win-amd64-release

# 2. Run and read the newest FATAL
Remove-Item out\build\win-amd64-release\logs\*.log
Start-Process -FilePath .\out\build\win-amd64-release\rb_blitz.exe `
  -ArgumentList "--game_data_root=$PWD\game" `
  -WorkingDirectory "$PWD\out\build\win-amd64-release"
Get-ChildItem out\build\win-amd64-release\logs\*.log |
  Sort-Object LastWriteTime -Descending | Select-Object -First 1 |
  ForEach-Object { Select-String -Path $_.FullName -Pattern "FATAL|unregistered" }

# 3. Repeat: add [functions."0x…"] to config/functions.toml, rebuild, re-run.
#    Kill the hung process each time:
Stop-Process -Name rb_blitz -Force
```

**Follow-ups (do not block the boot phase):**

- [x] Step 3 — blocking faults resolved: five `bctr`-missed functions registered
      (B-006); boot no longer faults.
- [x] Step 4 — offline services: the offline path is reached with the three
      key/voice externs left as honest `STUB`s (no faked success); nothing
      network-related blocks boot.
- [~] Step 5 — crash/hang diagnostics: `REX_FATAL` already reports the last
      guest PC. Still to add: SDK version + game fingerprint + caller (LR) in
      the log, and a hang watchdog. `InvalidFunctionTrap`
      (`rexglue-sdk/src/system/function_dispatcher.cpp`) logs only
      `ctx.last_indirect_target`; logging `ctx.lr` would reveal the caller and
      the function-pointer table (enables batch fixing).
- [x] Step 6 — 10/10 launches closed cleanly; no thread/timer/shutdown deadlock.
- [x] Step 2 (VFS) — `game:`/`d:` mount and title art loads; the expected
      `update:\gen\patch_xbox.hdr` open fails cleanly (`0xc000000f`) because
      this base dump has no title update.
- [x] Acceptance — 10/10 reach the title screen and close cleanly.

**Reproduce (Release, fast):**

```powershell
cmake --preset win-amd64-release          # once
cmake --build out/build/win-amd64-release # regenerate + build
.\scripts\acceptance\acceptance_launches.ps1 -Runs 10 -BootWaitSec 26
```

**Design decision (taken 2026-09-20):** all `bctr`-missed functions are now
eliminated at the root instead of one entry at a time, by making codegen `GapFill`
(`rexglue-sdk/src/codegen/phase_gapfill.cpp`, `splitRegionOnTerminators`) split on
`bctr` and by re-splitting a region it has already registered once a later pass
reveals a boundary inside it. Patch
[0005](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0005-codegen-skip-stamp-and-gapfill-refinement.patch)
carries it; the measurement, the two further defects it exposed and what it does
*not* cover are in "Codegen: the B-003/B-006 root causes" at the end of this log.
The `config/functions.toml` entries stay as the evidence trail for the addresses
that were found by hand, and as the only route for an address no code segment
mentions (`0x827EC038`).
> *Superseded 2026-09-29, in part.* The extended patch 0005 found the entries this
> paragraph is about - `0x827EC038` included, and the "taken in data" reading above is wrong: the
> address appears nowhere in the image - so the 21 indirect-call entries are gone
> from `config/functions.toml`. The three tail-branch entries stay. See "B-006: the
> last forced entry goes away" at the end of this log.

## Menus, content discovery, input, saves (2026-09-19 to 2026-09-20)

Status: **working, some items still open** (2026-09-19). The title reaches the
offline route, shows its menus and bundled song list, starts a song and writes its
content into the writable root:

| Plan item | State (2026-09-19) |
| --- | --- |
| ARK/HDR offsets and sizes | never audited |
| Offline menus and bundled song enumeration | working |
| XInput navigation / accept / pause / lanes | pad enumerated; every run verified so far is keyboard-injected |
| Deterministic local profile/storage | satisfied by the SDK content path, no project code |
| Save creation, restart persistence, missing/corrupt data | content written; no deliberate restart or corrupt-data run |
| Online features gracefully unavailable | working — **final** for the vanilla route; see the 2026-09-19 decision at the end of this log |

Resolved here: B-008 (pressing A), B-009 (music). Close-out detail,
including what is still open and why, is in the entry at the end of this log. The
three rows marked open above were closed on 2026-09-20 — see "Close-out: menus, content discovery, input, saves — completed (2026-09-20)".

### B-008: one more B-006-class missed function, reached by pressing A

- Status: **resolved** (2026-09-10).
- Symptom: pressing A at "PRESS A TO START" (driven with the keyboard) hit
  `[FATAL] Call to invalid or unregistered function at guest address 0x8278A6E0`
  (thread `t21068`). The boot phase only ever idled on the title, so this target
  was never reached before.
- Root cause: same discovery gap as B-006, but this entry is a **hole between
  two already-registered functions**: codegen registered 8-byte
  `addi r3,r3,-4; b <target>` adjuster thunks at `0x8278A6D8` and `0x8278A6E8`
  and skipped `0x8278A6E0` in between. `generated/default/rb_blitz_register.cpp`
  has no entry for it, so the first indirect call traps. The neighbours are
  emitted as exactly two instructions each, which proves `0x8278A6E0` is a real
  function boundary and not data.
- Fix (project layer, plan fix-order #1): `[functions."0x8278A6E0"]` with no
  size/end in `config/functions.toml`, so codegen discovers the natural
  boundary.
- Regression check: Release rebuild boots to the title and A no longer faults.
- Consequence for later work: **any UI action can expose another
  `bctr`-missed target**. Expect a new `[functions."0x…"]` entry each time a
  previously-unreached path is taken.

### B-009: music never plays — `XeKeysSetKey`/`XeKeysAesCbc` were no-op stubs

- Status: **resolved and verified** (2026-09-19). The build confirmed the fix and
  the log now shows the crypto pair being served by the hook instead of the
  `STUB` warning; music plays, in menus and in song. One correction followed — see
  "B-009 follow-up" at the end of this log. (The 2026-09-10 note that no C++
  toolchain was installed and that the checked-in build tree was stale is
  obsolete: the toolchain is installed and `out/build/win-amd64-release` is
  configured for this working copy.)
- Symptom: sound effects are audible, music never is, and nothing in the log
  looks like an error.
- Root cause: the title stores its music encrypted and asks the kernel to
  decrypt it. The guest wrappers at `0x82727218` (`XeKeysSetKey`) and
  `0x827272B0` (`XeKeysAesCbc`) call the `xboxkrnl.exe` imports at `0x827F6BA4`
  and `0x827F6BB4`, but the recompiled runtime ships both as `REX_EXPORT_STUB`
  no-ops (`rexglue-sdk/src/kernel/xboxkrnl/xboxkrnl_crypt.cpp:710,717`) while
  the AES primitives underneath (`XeCryptAesKey`, `XeCryptAesCbc`) are real. The
  log shows **exactly one pair** of stub hits, ~16 s into boot, and no crypto call
  after it:

  ```
  [krnl] __imp__XeKeysSetKey STUB
  [krnl] __imp__XeKeysAesCbc STUB
  ```

  That pair is the first MOGG stream being opened (the title music). The call site
  is `0x82768C88`, which matches RB3's `VorbisReader::CheckHmxHeader` instruction
  for instruction: the 60000-byte header buffer, the version window `0xC..0x10`, the
  16-byte nonce, the two 64-bit magics, the 16-byte key block read twice, the
  `mKeyIndex % 6 + 6` key index, and the call into `ByteGrinder::HvDecrypt`
  (`0x823DE0C0`, called on `TheSynth->mGrinder` with the version as third argument).
  `HvDecrypt` is an **AES-128-ECB decrypt of those 16 header bytes with the "green"
  keyset entry for that MOGG version** — it produces `mKeyMask`, it does not decrypt
  audio:

  ```
  XeKeysSetKey(0xE0, &table[GetEncMethod(version) * 16], 16);  // install key
  XeKeysAesCbc(0xE0, in, 16, out, NULL, decrypt);              // ECB-decrypt in -> out
  ```

  `setupCypher` (`0x82768AD0`) then builds the stream key as
  `GrindArray(keychain key, magicA, magicB) ^ mKeyMask` and starts AES-CTR with the
  header nonce. With the stubs in place `mKeyMask` is noise, so the CTR key is
  wrong, vorbis decodes garbage and the stream is dropped. Sound effects never touch
  this path, which is why only music is silent. `game/gen/main_xbox_0.ark` (361 MB)
  contains no plaintext `OggS`/`vorbis`/`MOGG`, confirming the audio is stored
  encrypted.
- Why the key cannot be read from the image: the guest hands `XeKeysSetKey` the
  64-byte table at `0x8280C568` (`.data`, one key per version) and that table is
  *obscured* key material. A retail console de-obfuscates it in hardware with the
  per-console `KEY_OBFUSCATION_KEY`, which is not present in the image — the game
  itself can never see the plaintext. The de-obfuscated material is platform key
  material, not title data.
- Fix (project layer, plan fix-order #1): `src/hooks/crypto.cpp` provides
  definitions for `__imp__XeKeysSetKey` and `__imp__XeKeysAesCbc`. The generated
  code declares both (`generated/default/rb_blitz_funcs.h:38310-38311`) but
  defines neither, and `rb_blitz_recomp.33.cpp:32377` calls `__imp__XeKeysSetKey`
  directly, so an executable-side definition satisfies the call site and both
  registry entries; no `config/` or `generated/` change is involved.

  - `XeKeysSetKey`: per-slot `XECRYPT_AES_STATE`s plus a host-side plaintext key
    table. A call whose buffer points into `0x8280C568` installs the known
    de-obfuscated key for that slot instead of the obscured bytes, then forwards
    to the real `XeCryptAesKey`.
  - `XeKeysAesCbc`: substitutes a zeroed 16-byte feed for the guest's null IV
    (the runtime's CBC dereferences the feed and writes the chaining block back
    into it), then forwards to the real `XeCryptAesCbc`.
- Evidence that the replacement bytes are right:
  - the 64 bytes at `0x8280C568` are **byte-identical** to the table retail Rock
    Band 3 keeps at `0x82C76258` (`freeqaz/rb3-xenon`
    `tools/oss-xbox-build/rb3dx_port_audit.json`, `.data` span `"clean"`), and the
    RB3DX port rewrites exactly those bytes with the plaintext keyset this fix
    installs (same audit, span `"rb3dx"`);
  - those plaintext bytes are `gHvKeyGreen` in the engine sources (`freeqaz/rb3`,
    `src/system/synth/ByteGrinder.cpp`) under the identical version→index mapping
    (`GetEncMethod`), and they are the `NewKeyset` that `band3_recomp` installs for
    the same key path (`src/Hooks/crypto.cpp`);
  - the plaintext keyset does not occur anywhere in the Blitz image in any form or
    permutation, while the 0x180-byte keychain blob at `0x82076598` is
    byte-identical to the published RB3 one, so the obscured table is the only
    piece missing;
  - RB3DX ports exactly these two imports and no other crypto stub
    (`PORT_XEKEYSSETKEY_STUB`, `PORT_XEKEYSAESCBC_STUB`), so three independent
    ports end up installing the same key material.
  Offline key scans of the ARK were inconclusive by construction (the archive
  payload is compressed at rest), so the table identity above is the evidence.
- Verification: the hook logs every key install plus the first 8 AES calls with the
  ciphertext/plaintext of the block. Success = `guest XeKeys: key 0xE0 -> slot 0
  (obscured table entry +0x…)` at boot (the offset is the MOGG version's entry:
  `+0x0` for 12/13, `+0x10` for 14, `+0x20` for 15, `+0x30` for 16 — guest
  `GetEncMethod` at `0x823DE070`), no `STUB` lines for either import, **music
  audible**, and sound effects unaffected. Build, run, log-capture and
  failure-signature detail: [docs/tech-guides/build-and-run.md](../tech-guides/build-and-run.md). The hook
  also logs a one-time
  `guest XeKeys: decrypted a … container header` line if a whole `MOGG`/`OggS`
  header ever travels through AES (a bonus, not expected: this call always carries
  16 bytes).
- Regression check: sound effects stay audible, `XeKeysSetKey`/`XeKeysAesCbc` no
  longer log `STUB`, and boot gains at most the key schedule it was always supposed
  to do.

### Input: the MnK driver needs a genuine focus transition

- Status: **working** (step 2 is verification, not bring-up).
- Symptom: injected keystrokes were ignored until the window had seen a real
  focus change; keys sent to a merely-foregrounded window never reached the
  guest.
- Fix: `scripts/diagnostics/drive_ui.ps1` gained a `refocus` action (minimize → restore →
  `SetForegroundWindow`), and every `key:`/`hold:`/`text:` action re-asserts
  foreground first. A failed focus is now a hard error instead of a silent
  no-op (the earlier version dropped keys into the terminal without saying so).
- Keybinds come from the SDK MnK controller emulation (`mnk_mode`):
  `space`/`semicolon`→A, `backspace`→B, `l`→X, `p`→Y, `enter`→Start,
  `z`/`tab`→Back, arrows (+Shift for D-pad), WASD/sticks.

### Finding: A at the title attempts an online sign-in, not the offline start

- Screenshot evidence: `out/drive-ui/m4-trace-dialog.png` shows
  *"Cannot connect to Rock Central. To connect, sign in to an Xbox LIVE-enabled
  profile, connect to Xbox LIVE, and return to the title screen."* with
  `A SELECT / B BACK`.
- **B (Back) dismisses the dialog** and returns to the title, so the title is
  not wedged — but the offline entry point is somewhere else on this screen.
- The guest image contains the string **"Proceed in Offline Mode?"** (found by
  scanning the live process with `scripts/diagnostics/scan_process_strings.ps1`). Locating
  its guest address tells us which branch reaches the menu without Xbox LIVE;
  capturing that address is the next step.

### Finding: content enumeration is already running (step 1 evidence)

- At the title the guest creates content enumerators:
  `XamContentCreateEnumerator: added 2 items to enumerator` (the
  `songcache:` / `globaloptions:` content devices) and
  `XamContentAggregateCreateEnumerator: added 0 items` after
  `game:\Content\0000000000000000` is not found.
- Reading: bundled-content enumeration works through the SDK content path;
  the aggregate (DLC) enumerator is legitimately empty for this dump. Step 1
  still needs the menu reached *and* the bundled song list enumerated offline.
- Log noise to watch: `XAudioSubmitRenderDriverFrame` logs one `[debug]` line
  per submitted frame (audio is alive — see below), and the Debug log level
  shows a startup burst of `GetProcAddressByOrdinal` lines.

### Finding: audio is already submitting frames (input to the songs phase)

- At the title the log shows `XAudioRegisterRenderDriverClient` followed by
  repeated `XAudioSubmitRenderDriverFrame: driver=41550000 samples=829D0D20`,
  i.e. the guest's audio worker thread is running and handing frames to the
  XAudio render driver. Whether those frames reach an audible endpoint is
  the songs phase's step 4 ("audio voices, sample formats, streaming, clocks") — not
  a criterion of this phase. Recorded here so the songs phase does not re-derive it.

### New tooling (both untracked helpers, now committed)

- `scripts/diagnostics/drive_ui.ps1` — action-grammar UI driver (`wait:`, `shot:`, `key:`,
  `hold:`, `text:`, `refocus`) that focus-correctly injects keys and captures
  window screenshots into `out/drive-ui/`.
- `scripts/diagnostics/scan_process_strings.ps1` — searches the **live process** for a
  string and reports the guest address, exploiting the fact that the arena is
  mapped contiguously (guest `0x82000000` → process `0x0000000182000000`). The
  XEX is encrypted/compressed on disk, so runtime scanning is the only way to
  locate UI strings and then read the loading code in `generated/`.

### SDK tree hygiene: durable patches and flattened-symlink repair (2026-09-19)

`git status` showed four dirty entries inside the `rexglue-sdk` submodule. All
four are now explained and either made durable or removed — none of them was a
game-port code change:

- `src/system/xthread.cpp` — **ours and intentional** (B-007). The one-line
  log-once fix now lives in
  `patches/rexglue-sdk/0001-xthread-log-once-core-count-warning.patch` and is
  re-applied after any checkout by `scripts/setup/apply_sdk_patches.ps1`, so wiping or
  re-cloning the SDK no longer loses it. While applied, the submodule reports
  ` M src/system/xthread.cpp`: expected, not drift.
- `thirdparty/libmspack` (15 paths) and `thirdparty/o1heap` (1 path) — flattened
  tracked symlinks, not edits. Handled by
  `scripts/setup/repair_flat_symlinks.ps1`; see the B-001 follow-up for why
  `core.symlinks true` cannot be used on this machine.
- `thirdparty/fmt/support/.gradle/` — untracked Gradle caches (15 files, 79.2 KB)
  from fmt's own tooling; deleted. `thirdparty/fmt` is clean again.

Annotating `thirdparty/libmspack/cabextract/mspack/cabd.c` in an editor was
harmless as well: the checked-in file is a symlink upstream, its expansion here is
byte-identical to `libmspack/mspack/cabd.c`, and no edit was persisted.

Newly documented alongside the scripts: [../patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)
(patch set, script usage, the symlink quirk and its build impact) and §0 of
[build-and-run.md](../tech-guides/build-and-run.md) (the one-time preparation step). One
environment note for future runs on this checkout: the PowerShell execution policy
is `Restricted`, so scripts have to be launched as
`powershell -NoProfile -ExecutionPolicy Bypass -File …`; the bare
`.\scripts\….ps1` form used in earlier entries fails with `UnauthorizedAccess`.

#### Clean parent status: `submodule.rexglue-sdk.ignore = dirty` (2026-09-19)

The applied patch left the submodule permanently dirty, so the parent repository
always showed ` M rexglue-sdk` — indistinguishable at a glance from real drift, and
it was reported as an unexplained local change. `.gitmodules` now carries

```ini
[submodule "rexglue-sdk"]
	ignore = dirty
```

which hides work-tree edits inside the submodule. Verified: `git status`,
`git status --porcelain=v2` (what editor SCM panels consume), `git diff`,
`git diff --cached`, `git ls-files -m` and a `status.submoduleSummary` run all
report the parent as clean.

What the setting must never hide is a moved pin, and it does not. Pointing the
index entry at a different commit (`git update-index --cacheinfo 160000 <sha>
rexglue-sdk`) still produced `MM rexglue-sdk`; the index was then restored to the
recorded `c94f5eb…` and the tree re-verified clean.

Because accidental work-tree edits inside the SDK are now invisible to the parent,
`scripts/setup/apply_sdk_patches.ps1` audits them on every run: a modified file counts as
accounted for only if its diff matches a patch in the set (the `index` line is
ignored, since its abbreviation length follows `core.abbrev`). Verified on this
checkout:

- hand edit appended to `src/system/xthread.cpp` →
  `UNEXPECTED : src/system/xthread.cpp (differs from the patch set)`, exit 1;
- blank line appended to the SDK's own `README.md` →
  `UNEXPECTED : README.md (not touched by any patch)`, exit 1;
- untracked `scratch_probe.txt` → listed for information only, exit 0;
- `git -C rexglue-sdk checkout -- src/system/xthread.cpp` followed by a normal run
  → `Applied now : 1`, back to exactly the patch (`+7 −1`), exit 0.

### B-010: 3D elements invisible — 32-bit fixed-point (`k_32_32_32_32`) textures had no host format (2026-09-19)

**Symptom.** Menus, song list, HUD and audio were correct, but the note highway,
the gems and the 3D background never appeared. The only GPU complaint was
`Unsupported texture formats used in the frame: * k_32_32_32_32 resource`, which
looked like a stray diagnostic rather than a cause, because the geometry across
the frame was plainly being submitted.

**Ruling out the earlier stages.** A temporary draw probe in
`command_processor.cpp` reported, per frame, ~800 draws and ~1.1 M vertices with
**zero** skip-path hits (`noVS`, `pitch0`, `noEffect`, `noHostVerts` all 0) and
18,310 frames carrying the unsupported-format line. So the failure was downstream
of draw submission, in sampling.

**Root cause.** Decoding the fetch constants for those draws gives format 35
(`k_32_32_32_32`), `1024×16`, linear, `k8in32`, `num_format = 0`. `num_format = 0`
means the words are **0.32 unsigned fixed point**, not IEEE float. Neither the
D3D12 nor the Vulkan host-format table in the pinned SDK defines the 32-bit
formats (they are `DXGI_FORMAT_UNKNOWN`), and no load shader exists for them, so
`CreateTexture` returned `nullptr`. The bound SRV therefore sampled
`(0,0,0,0)`; the highway is alpha-blended, so fully transparent geometry =
invisible geometry, while the draws still executed.

Two experiments established causality and the data layout:

- Remapping only these textures to a float host format made *broken, flickering*
  3D appear — the format is causally involved in the missing 3D;
- a live dump of the guest bytes (external `ReadProcessMemory` of the shared
  memory mirror; `scripts/diagnostics/dump_guest_memory.ps1`) shows `0x80000000` and
  `0xC0000000`, i.e. exactly `0.5` and `0.75` read as 0.32 unsigned. The data is
  normalized fixed point, and reinterpreting those bits as float is precisely why
  the first experiment flickered.

The SDK's own header says the rest of it: integer DXGI formats cannot be used
because they are not filterable, and a game using `num_format 1` for fixed-point
data has to be handled by multiplying in the shader (`d3d12/texture_cache.h`).

**Fix** — `patches/rexglue-sdk/0002-32-bit-fixed-point-texture-conversion.patch`:

- `k_32`, `k_32_32`, `k_32_32_32_32` join `host_formats_` as
  `R32_FLOAT`/`R32G32_FLOAT`/`R32G32B32A32_FLOAT`, reusing the existing
  word-mover load shaders (`kLoadShaderIndex32bpb`/`64bpb`/`128bpb`), so no new
  shader bytecode and no runtime shader compiler is needed.
- `num_format` is carried in `TextureKey` (`include/rex/graphics/pipeline/texture/cache.h`)
  and populated in `BindingInfoFromFetchConstant`.
- The guest fixed-point words are converted to IEEE float bits **on the CPU**:
  decode with `GpuSwap`, scale by `1/(2^32 − 1)` unsigned or `1/(2^31 − 1)` signed
  (the same math as the vfetch translator, `dxbc_translator_fetch.cpp`), re-encode
  with `GpuSwap` so the bytes keep guest order, and stage the result in a
  `D3D12UploadBufferPool` buffer that is bound as the load shader's source
  descriptor.
- `IsSignedVersionSeparateForFormat` is forced true for these formats (the signed
  and unsigned conversions produce different data in the same host format),
  `IsScaledResolveSupportedForFormat` returns false for them (the scaled-resolve
  path is not implemented), and `num_format = 1` (integer) still fails loudly
  instead of being silently mis-sampled.

**Verified.** With patch 0002 applied and the probes removed: 0
`Unsupported texture formats` lines (was 18,310 frames), 0 staging allocation
errors, and the conversion probe read back `0.5`/`0.75`/`0.496` from the staged
words. The user then confirmed the note highway and 3D background render
correctly.

**Accepted limitations** (also recorded in [known-issues.md](../reference/known-issues.md)):
the staged copy must fit a single 2 MiB upload page (the largest conversion seen
so far is 256 KB, so the headroom is 8×); integer `num_format = 1` textures
remain unsupported; the CPU mirror can be stale for GPU-written data, for which
`d3d12_readback_resolve = true` is the escape hatch.

### Close-out: menus, content discovery, input, saves (2026-09-19)

What the title does now, from the surviving run log and the writable root:

- **Offline route.** "A" at the title attempts a Rock Central sign-in; the dialog
  is dismissible (B) and the title offers its offline path into the menus. No
  service is faked — see "Accepted" in [known-issues.md](../reference/known-issues.md).
- **Menus and content.** Main menu, song list and HUD render, and bundled songs are
  enumerated from the game-data root with no online dependency:
  `XamContentCreateEnumerator: added 2 items` (`songcache`, `globaloptions`) and
  `XamContentAggregateCreateEnumerator: added 0 items` for
  `game:\Content\0000000000000000` — no DLC in this dump, as expected.
- **Storage.** The title creates and writes content into the writable root
  (`<home>\Documents\rb_blitz` here):
  `B13EBABEBABEBABE\5841122D\00000001\{globaloptions,songcache}` plus 328-byte
  headers under `Headers\00000001\`. All of it is the SDK content path; no project
  code is involved.
- **Input.** `XInput Controller #1` (VendorID `0x0B05`, ProductID `0x1B4C`) is
  enumerated, but every navigation verified so far was **keyboard-injected**
  through the SDK's MnK emulation and `scripts/diagnostics/drive_ui.ps1`. No pad-driven run
  exists. (Closed 2026-09-20: a hand-run pad pass covers all four control groups —
  see the close-out-completed section.)

Still open for the phase (all four were closed on 2026-09-20 — see the
close-out-completed section further down):

| Item | Why it is open |
| --- | --- |
| ARK/HDR offsets and sizes | never audited — the title reads them without complaint, which is not the same as correct offsets |
| XInput navigation / accept / pause / lanes | navigation is proven with a keyboard, not with a controller |
| Deterministic local profile/storage | satisfied by the SDK content path; the plan's wording ("provide") implies project code that does not exist |
| Save creation, restart persistence, corrupt/missing writable data | see the persistence note below |

**Persistence so far.** No restart round-trip has been run deliberately, but two
signals exist: content files written by the 17:16 run were discovered by the 22:17
run (the `added 2 items` above), and the shader cache
`cache\shaders\shareable\5841122D.rtv.d3d12.xpso` carries the *shutdown*
timestamp of the last run (22:42:52), so the title writes it at exit and re-reads
it next start. Settings-versus-save semantics, a corrupt writable root and a
missing writable root are all untested.

### Close-out: menus, content discovery, input, saves — completed (2026-09-20)

All three rows still open above are closed, and the plan's exit criterion for the
phase is met. Evidence per item, with the command that reproduces it.

**1. ARK/HDR offsets and sizes (runtime audit).** `scripts/diagnostics/audit_ark_reads.ps1`
drives a run with `--log_noisy=true --log_level=trace`, rebuilds the guest's file
handles from every `NtCreateFile`/`NtClose`, attributes each `NtReadFile` to its
file through that timeline, and asserts that the read stayed inside the file and
delivered `min(length, size - offset)` bytes:

```
reads=2420 (in-scope 2418, other-device 2) opens=11 failed-opens=0 unattributed=0 position-based=0 scatter=0 bytes=158347701 violations=0
```

The two out-of-scope reads are the content files (`globaloptions`, `songcache`) on
their own devices: listed separately, and covered by the persistence tests below.
In-scope traffic is `main_xbox.hdr` (1 read, 113 528 of 114 688 bytes requested),
`main_xbox_0.ark` (2203 reads, 144 320 729 of 144 375 808 bytes requested, offsets
0..361 758 720 of a 361 769 177-byte file), `patch_xbox.hdr` (1 read) and
`patch_xbox_0.ark` (213 reads) — all served by `\Device\BlitzOverlay`, all
65 536-byte blocks except the two headers. A boot-only run is the same picture with
fewer reads (1863, of which 1650 on the main ARK). Reports:
`out/m4-offsets/{boot,songplay}/read-audit.md`.

The audit was then checked against a deliberately broken configuration, because a
checker that always passes proves nothing: pointed at a non-existent game root
(`-GameRoot game_absent`) it reports 1865 violations and exits 1.

**2. XInput.** Hand-verified on 2026-09-20 instead of scripted: with
`XInput Controller #1` (VendorID `0x0B05`, ProductID `0x1B4C`) connected, the
author exercised all four control groups — menu navigation, accept/back, pause, and
the lane controls during a song — and every one of them worked. The pad has been
enumerated since the boot phase; what this adds is that its state reaches the title as
input. The scripted routes keep injecting keys through the SDK's MnK emulation
because they have to be repeatable headlessly, so this item stays a hand check; it
does not claim that every binding the retail game documents is mapped, only that
pad input for all four groups is live.

**3. Deterministic storage.** The layout is fixed by title id `5841122D`, content
type `00000001` and XUID `0xB13EBABEBABEBABE` (hardcoded in the SDK's local user
profile — the same value the Xenia baseline used), so the writable root is
`…\B13EBABEBABEBABE\5841122D\00000001\{globaloptions,songcache}` (1024 and 16
bytes), 328-byte aggregate headers under `…\Headers\00000001\`, and two shader
cache files under `cache\shaders\shareable\`. Six files, 6288 bytes, byte-identical
between runs. All of it is SDK content-path code, no project code — which is why
this plan item needed proof rather than implementation.

**4. Save creation, restart persistence, missing/corrupt data.**
`scripts/acceptance/acceptance_persistence.ps1` runs five cases, each a fresh process with an
isolated `--user_data_root` under `out\m4-persistence\userdata`, and asserts on
that run's own trace log plus the files it leaves behind. 5/5 pass
(`out/m4-persistence/summary.json`):

| Case | Setup | Result |
| --- | --- | --- |
| `fresh` | empty root | the title authors both files itself: `globaloptions` 1024/1024 bytes written over one open, `songcache` 16/16 over one open, 4 `NtWriteFile` calls; nothing is read back. Shader cache appears at shutdown. |
| `restart` | the root `fresh` left behind | reads both files back byte-identical (`ContentSame=True`) and writes **nothing** |
| `missing` | an existing root with the content files deleted | behaves like `fresh`: the defaults are re-authored |
| `corrupt-payload` | `globaloptions` pre-filled with `0xAB` × 1024 | the title loads the garbage as-is — no fatal, no repair, no write |
| `corrupt-header` | `globaloptions.header` pre-filled with `0xAB` × 328 | the title ignores the header and rewrites the 1024-byte default payload |

Every case reaches the offline menus with no `[FATAL]`, leaves exactly the expected
file set, and is confirmed to have used the isolated root (`User data:` in the log
matches it).

**Bugs and gaps found while closing this out.**

- `--user_data_root`, `--cache_root` and `--update_data_root` — and their `REX_*`
  variables — were silently ignored. `OnConfigurePaths` used
  `std::filesystem::relative(path, game_root, ec)` and treated an *empty* result as
  "inside the game root"; with LLVM/clang 23 + MSVC STL here, `relative()` returns
  an empty path with `ec == 0` for any path that is not a descendant of the base,
  so every override was discarded in favour of `%USERPROFILE%\Documents\rb_blitz`.
  Fixed in `src/fs/path_policy.h` (`rb_blitz::fs::IsSameOrInside`), regression guard
  `tests/path_policy_tests.cpp` (20 checks). Without the fix these five cases could
  not have isolated themselves at all.
- `drive_ui.ps1`'s `hold:<key>:<seconds>` action was broken (`Split(":", 2)` left
  the seconds in the key name), so a held key never held.
- The SDK had no `NtWriteFile` trace call, so "no writes in the log" was a tracing
  gap rather than a fact about the title — and because `NtReadFile` *was* traced,
  the asymmetry read like read-only behaviour. `patches/rexglue-sdk/0003` adds the
  missing `REXKRNL_IMPORT_TRACE`/`RESULT` calls to `NtWriteFile_entry` and
  `NtReadFileScatter_entry`; the `[NtWriteFile]` evidence above comes from it, and
  it is what makes the `fresh`/`corrupt-header` writes attributable to the title
  rather than to the host. The scatter half is inert here: `NtReadFileScatter`
  appears in none of the audited logs (counted, not assumed).
- The writable-root override fix has its own host test target now, so `ctest` runs
  four suites (crypto keytable 88, payload overlay 83, path policy 20, fingerprint
  331 = 522 checks) instead of two.

### B-009 follow-up: the key is selected by the buffer offset, not by the key id (2026-09-19)

The first version of the hook keyed off the id passed to `XeKeysSetKey`, because
the plaintext table is indexed by id. Real hardware does not work that way:

- `ByteGrinder::HvDecrypt` (`0x823DE0C0`) installs with a **constant** key id
  (`0xE0`) and carries the MOGG version in the **buffer offset**:
  `&table[GetEncMethod(version) * 16]`. The entry that has to land in the slot is
  the one selected by the *offset*, whatever the id says.
- Installing nothing — or the id-matched entry — handed the AES engine the wrong
  key material for every version except the one the slot happened to hold.

Fix in `src/hooks/crypto.cpp`: copy the plaintext entry at
`kDeobfuscatedKeyTable + table_offset` into the slot. The log line is now

```
guest XeKeys: key 0xE0 -> slot 0 (obscured table entry +0x30 -> plaintext key 3)
```

and both the title music and the in-song MOGG streams decrypt.

### B-011: picking a song trapped — 14 adjuster-thunk holes and one data-taken address (2026-09-19)

Reached across the menus/songs boundary: the first fault fires while the title
music opens, the second when a song is picked.

- Status: **resolved**, fix in `e799687`.
- Symptom 1: `[FATAL] Call to invalid or unregistered function at guest address
  0x827EC038` (thread `t23752`, `rb_blitz_008.log`), reached while the title-music
  MOGG stream was opened — i.e. only once B-009's key path worked. `0x827EC038` is
  a genuine 24-byte leaf function (`lwz r11,0(r3); lwz r10,0(r4); lwz r11,0(r11);
  lwz r10,0(r10); subf r3,r10,r11; blr`) whose address is taken in data, so
  `bl`/`ba` discovery never saw it.
- Symptom 2: `[FATAL] … at guest address 0x82783CD8` (thread `t13624`,
  `rb_blitz_018.log`), when a song is picked. `0x82783CD8` is an 8-byte adjuster
  thunk (`addi r3,r3,-4 ; b 0x82783DF8`) inside the dense table
  `0x82783CC0..0x82783D17`. Codegen registered that table's first and third slots
  and left the rest uncovered, so every hole in the table traps the first time a
  vtable/ILT slot is called.
- Fix (`config/functions.toml`, 15 new entries, project layer):
  - `0x827EC038` registered on its own;
  - rather than chase one address per run, `.text` was read from the live process
    (`0x82190000..0x827F6ED4`) and scanned for the whole class: an 8-byte
    `addi r3,r3,imm ; b <registered function>` slot that is (a) absent from
    `generated/default/rb_blitz_register.cpp`, (b) preceded by a completed 8-byte
    thunk or a clean `blr`/padding boundary, so it cannot be the tail of a longer
    function, and (c) adjacent to a slot codegen *did* register as 8-byte. 14
    slots matched; each is registered with its branch target as evidence.
- `config/functions.toml` now holds 24 forced entries: 3 tail-branch targets
  (the analysis and compile phase), 5 boot-time targets (the boot phase), `0x8278A6E0` (the menus phase),
  and the songs phase's `0x827EC038` plus 14 thunks. All are written with no
  `size`/`end`, so codegen discovers natural boundaries.
- Consequence: the class is bounded, not eliminated. Any newly reached UI or
  gameplay path can still hit an unregistered hole; the root-cause fix (the
  codegen `GapFill` change that was plan fix-order #6) was applied on 2026-09-20
  as patch 0005, which takes the 24 entries above from "the fix" to "the evidence
  trail" — see "Codegen: the B-003/B-006 root causes" at the end of this log.

## First songs played to the end (2026-09-19 to 2026-09-20)

Status: **in progress** — the first genuinely playable state. Almost none of the
phase's exit criterion is recorded yet.

- Songs load and play to the end: the note highway, gems, HUD and 3D background
  render, and the author observed full songs **3–4 times**. That is an
  observation, not a captured acceptance run.
- The surviving log `out/build/win-amd64-release/logs/rb_blitz_001.log` is a
  25-minute session (22:17:19 → 22:42:52) with **0 `[FATAL]`**, 0
  `Unsupported texture formats` lines, 4 benign `STUB` lines (all
  `XamVoiceSetMicArrayIdleUsers`) and a clean
  `Title terminated; hard-exiting process.` It also contains a complete
  song-audio envelope: `XMPSetPlaybackController(0,1)` at 22:18:35 →
  `XMPSetPlaybackController(0,0)` at 22:22:39, with the B-009 key install for that
  stream at 22:18:28. So one music stream started and stopped cleanly over
  ~4 minutes; the log alone cannot name the song or prove the results screen was
  reached.
- Log numbering restarts whenever the log directory is recreated (this one at
  2026-09-19 17:05), so `rb_blitz_008.log` and `rb_blitz_018.log`, cited in B-011
  above, are no longer on disk. Quote the decisive lines in the record rather than
  citing a log by name.

Still open, and none of it is tracked by a script:

| Exit-criterion part | State |
| --- | --- |
| Three clean-process runs in a row | no script and no captured run; the boot-phase analogue is `scripts/acceptance/acceptance_launches.ps1` |
| A named song | never recorded |
| Launch → results → song select → play again | untested; results and the return path have not been exercised deliberately |
| Audio/gameplay drift across a full song | never measured |
| Frame pacing and input polling stability | unmeasured |
| Xenia draw comparison | not started |
| Which input device the run used | keyboard injection, per the close-out above |

## Decision: online unblocking is not our job — the Ultimate mod is (2026-09-19)

The close-out above calls online features "offline-disabled by policy
until the core loop works", which reads as a promise to come back and unblock them.
We will not, and the docs now say so.

**The reasoning.** The retail title already ships an offline path — the
"Proceed in Offline Mode?" string is in the guest image, per the
menus-phase findings above — so no part of the core loop needs a service restored; the menus phase closed
its online step by refusing the Rock Central sign-in gracefully, not by bringing a
service back. Online behaviour (sign-in, leaderboards, achievements, DLC
enumeration) is meanwhile exactly what the community's **Rock Band Blitz Ultimate**
mod (`ultimate-mods-rb/blitz-ultimate`) changes. Rebuilding a dead service
would duplicate that work, badly.

**What our obligation becomes: compatibility.** The payload installs by being
dropped next to a vanilla install (the mod's own guide suggests renaming
`default.xex` to `default_vanilla.xex` first), so the supported shape is one
executable and two content variants:

- vanilla retail dump → current behaviour, online stays unavailable (final).
- payload installed next to it → works on the same build, drag-and-drop, vanilla
  untouched.

The mod's `default.xex` is **not** swappable into our pipeline: the translation is
generated from one specific retail image, and `config/functions.toml`,
byte-guarded patches, import ordinals and jump tables are all addresses in it. The
mod's three code edits are reproduced project-side instead, and that whole job
landed 2026-09-20 — **B-012** below.

This is the same relationship the RB3 recomp has with RB3DX, which is why the
patch-group catalogue in [`rb3-references.md`](../reference/rb3-references.md) §5–§6 is still
the right thing to mine. (RB3DX is a Rock Band 3 project; it is not the mod this
port supports.)

**What changed in the docs.** New policy home
[`ultimate-compat.md`](../tech-guides/ultimate-compat.md) — decision table, payload facts, why the
executable is not swappable, why the payload cannot be merged per file, the union
rules, install/uninstall, hazards and the acceptance criteria. Propagated to
[`README.md`](../../README.md) (goal, baseline, and what "working" means),
the deferred backlog (now grouped in dated plans), [`known-issues.md`](../reference/known-issues.md),
[`build-and-run.md`](../tech-guides/build-and-run.md), and [`rb3-references.md`](../reference/rb3-references.md)
§0 and §10.

**Consequences recorded now, not later.**

- The menus phase's "online features gracefully unavailable" step is final behaviour,
  not a stage; it is satisfied and closes here.
- Release readiness inherits one new rule: never ship, mirror or vendor Ultimate files.
- Ultimate compatibility is a post-bring-up backlog item with its own criteria; no
  bring-up task depends on it. The install route itself is delivered — B-012.
- The `update:\gen\patch_xbox.hdr` → `0xc000000f` snag is exactly what an installed
  payload exercises, because the mod's Xbox 360 install rolls TU5 into the base
  install instead of loading it as a title update: B-012's content-device edit
  (`UPDATE:` → `D:`) is what makes that lookup find the payload's pair.

**Name correction (2026-09-20).** Both this heading and its body originally said
"Rock Band Blitz Deluxe" and linked `solamint/rock-band-blitz-deluxe`. That was
wrong on both counts: the Blitz mod is **Rock Band Blitz Ultimate**
(`ultimate-mods-rb/blitz-ultimate`), while **Rock Band 3 Deluxe (RB3DX)** is a
different project for a different game, mined here only for technique. Every
document that repeated the old name has been corrected.

## First host unit tests: the B-009 key path (2026-09-19)

No new blocker. This is the first thing in the port that runs without booting, and
it exists because three documents independently named it as the cheapest durable
guarantee available: `known-issues.md` ("pure host code, starting with the B-009
key-table deobfuscation, can be tested without booting the game"),
`rb3-references.md` §7.3 ("our `src/hooks/crypto.cpp` deobfuscation is pure host
code and could be unit-tested against the known plaintext keyset … do that when the
toolchain lands"), and `prompts/05-complete-one-song.md` ("unit-test the
deobfuscation before booting anything"). The toolchain has been here since
the analysis and compile phase, and the B-009 correction of this morning is exactly the kind of change
that was only ever "verified once": its regression was a key *selection* rule that
nothing replays.

**The split.** The SDK-free half of the key path moved to a new header,
[`src/hooks/crypto_keytable.h`](../../src/hooks/crypto_keytable.h):
`kKeysetTableAddress`/`kKeysetTableSize`/`kKeyIdBias`/`kKeySlots`/`kKeySize`,
`kPlaintextKeyTable` (the 64 bytes that used to be `kDeobfuscatedKeyTable`), and
three `constexpr` functions — `SelectKeySlot` (the 0xE0 bias, the `>= 8` clamp and a
`clamped` flag instead of logging), `IsKeysetTableAddress` and
`PlaintextKeyAtOffset`. Everything else stayed in
[`src/hooks/crypto.cpp`](../../src/hooks/crypto.cpp): the two import hooks, the guest
buffers, the AES forwarding, the log lines. The file-local `KeySlotForId` is now a
three-line wrapper that turns the `clamped` flag into the same once-per-process
warning at the same two call sites, and the install `memcpy` reads through
`PlaintextKeyAtOffset`, so behaviour is unchanged byte for byte — the same
constants, the same permissive address test, the same warn text.

**What the tests cover** (`tests/crypto_keytable_tests.cpp`, 88 checks, 9 cases):

| Case | What it pins |
| --- | --- |
| biased ids `0xE0..0xE7` | the guest wrapper's bias maps to slots 0..7, unclamped |
| bare ids `0..7` | the same slots, so the bias is not load-bearing |
| ids with no slot (`8`, `0xE8`, `0x100`, `0xFFFF`, `0xFFFFFFFF`) | slot 0 **and** `clamped`, which is what drives the warning |
| entry addresses `+0x00`, `+0x10`, `+0x20`, `+0x30` | every entry the guest computes is recognised |
| `base-1`, `base-16`, `+0x40`, `+0x3F`, an unrelated guest buffer, 0 | nothing else is mistaken for a table entry |
| lookup by offset | `PlaintextKeyAtOffset` indexes by buffer offset, not by key id |
| table shape | four entries, pairwise distinct, none all-zero |
| versions 12..16 + 11/17/0 | `GetEncMethod`'s version → entry mapping and its fallback, checked against the disassembly's numbers rather than the header's |
| B-009 regression | for versions 14/15/16 the entry selected by the **buffer offset** differs from the entry a **key-id** lookup would pick — the exact mistake corrected this morning |

Not covered, deliberately: the plaintext bytes are not cross-checked against a
second copy. The only source for them is outside this repository, and
`rb3-references.md` §9 says not to vendor the keyset, so duplicating 64 bytes into
the test would create a second copy of external key material without adding
evidence. The tests guard the *structure* the bug depended on (distinct entries,
offset-driven selection) instead. The AES chain itself — forwarding to
`XeCryptAesKey`/`XeCryptAesCbc`, the guest buffers, the fallback slot — is runtime
behaviour and still needs a boot.

**The harness is dependency-free.** The SDK vendors `catch2` as a submodule that is
not initialised, and no test framework may be added to the build, so
[`tests/check.h`](../../tests/check.h) is ~100 lines of `CHECK_TRUE` / `CHECK_FALSE` /
`CHECK_EQ` / `CHECK_MEM_EQ` over a check counter, printing the case name and
`file:line` on failure and returning 1. `CMakeLists.txt` gained `include(CTest)`
and one `add_executable` + `add_test` pair (`rb_blitz_crypto_keytable_tests`).

**How it was verified, without a boot.**

```powershell
cmake --build --preset win-amd64-release --target rb_blitz_crypto_keytable_tests
ctest --test-dir out\build\win-amd64-release --output-on-failure
```

- `1/1 Test #1: crypto_keytable ... Passed` in 0.07 s, and the same test source
  compiles clean standalone with `clang++ -std=c++23 -Wall -Wextra -Wpedantic`
  (88 checks pass). It was the only test target at the time; the section below adds
  a second.
- **The tests bite.** Reintroducing the B-009 bug in a scratch copy of the header
  (`PlaintextKeyAtOffset` returning entry 0, i.e. resolving by key id) turns 15
  checks red and exits 1, naming `tests/crypto_keytable_tests.cpp:162` for the
  regression case. A green run therefore means something.
- **The refactor preserved the product.** After the split,
  `cmake --build --preset win-amd64-release --target rb_blitz` recompiles only
  `src/hooks/crypto.cpp`, relinks `rb_blitz.exe` and reports no new warnings, and
  codegen reports `0 written, 0 unchanged, 0 deleted, 1 module(s) up to date` —
  the guest side is untouched.

**Still open.** This is one test target over one header. The acceptance half of the
issue is unaffected: the menus and songs phases still have no scripted run, because
`scripts/acceptance/acceptance_launches.ps1` stops at boot and nothing drives menus → song →
results. The narrower wording is now in [known-issues.md](../reference/known-issues.md).
(Correction, 2026-09-20: both have one now — `scripts/acceptance/acceptance_song.ps1` drives
menus → song → results and `scripts/acceptance/acceptance_persistence.ps1` covers storage; the
host suite is four targets rather than one.)

## The fingerprint file gains consumers: gate, boot line, header, tests (2026-09-19)

No new blocker. `config/game_fingerprints.toml` was the scaffold artifact with
nothing behind it: it recorded sizes and SHA-256 digests for `default.xex`,
`gen/main_xbox.hdr` and `gen/main_xbox_0.ark`, no code read it, and no log line
reported a fingerprint — so a wrong dump failed late as a content-open error well
into boot, and definition-of-working #10 ("the SDK version, game fingerprint …")
was half unmet. It now has four consumers, all built on one parsing/comparison unit
instead of four ad-hoc readers.

**The shared half.** [`src/util/sha256.{h,cpp}`](../../src/util/sha256.h) is a
project-owned FIPS 180-4 implementation — the host side had no digest at all, and
taking a dependency for 90 lines is not a trade this project makes — streaming each
file through a 1 MiB buffer so the 361 MB ark never lands in memory.
[`src/util/game_fingerprint.{h,cpp}`](../../src/util/game_fingerprint.h) parses the
TOML subset the file actually uses (`schema_version`, `[game]`, repeated
`[[files]]`, quoted strings, integers, booleans) and answers one question per role:
*does this file have the recorded size and digest?* A malformed file is an error
rather than an empty table, because refusing is the whole job.

**1. The gate, before codegen.** `rb_blitz_fingerprint_gate` is a dependency of
`rb_blitz_codegen`, so translation cannot start against an image whose digest
differs from the file's. It checks the codegen input only — `default.xex`, 0.066 s —
while `--all` additionally hashes the `.hdr` and the 361 MB `.ark` (2.15 s here),
which is the size/digest half of the audit the menus phase was missing. The exit codes
are a contract: 0 ok, 1 mismatch or unreadable, 2 usage or malformed fingerprint
file — malformed input is not a way past the check.
`-DRBBLITZ_ALLOW_MODIFIED_GAME_DATA=ON` relaxes the mismatch to a warning, for a
checkout whose `game/` is an Ultimate-installed root.

**2. The compiled-in expectation.** The same binary's `--emit-header` writes
`generated/fingerprint_expected.h` (not committed, like all generated output), and
listing it in `target_sources` is what makes CMake regenerate it when the `.toml`
changes. The runtime therefore compares against the numbers the gate already
checked, without parsing TOML at boot.

**3. The boot line.** [`src/rb_blitz_app.h`](../../src/rb_blitz_app.h) overrides
`OnPostLoadXexImage` — the first point where `game_data_root()` is final and logging
is up — and logs both halves. Nothing there aborts, because pointing a built binary
at a different root is a supported way to run.

**4. The tests.** `tests/fingerprint_tests.cpp` covers the parser (six malformed
inputs among them), the size/digest verdicts and the generated header text: 331
checks in 9 cases. The single case that touches the real dump hashes
`game\default.xex` only, and skips visibly when the dump is absent or the opt-out is
set.

**How it was verified.**

```powershell
cmake --build --preset win-amd64-release --target rb_blitz
ctest --test-dir out\build\win-amd64-release --output-on-failure
```

- **The gate really runs before codegen.** Deleting
  `generated\default\codegen.build.stamp` and rebuilding `rb_blitz_codegen` shows
  the gate as the first ninja edge — printing
  `ok entrypoint default.xex 9023488 bytes sha256 e2195d62…84bb` — and codegen only
  after it, finishing normally and rewriting the stamp. A truncated copy of the real
  `.xex` stops the build there with the digest it found next to the expected one,
  and `--allow-mismatch` turns that same state into exit 0.
- **The tool's contract holds.** Size mismatch, missing file, missing fingerprint
  file and bad usage were each exercised; the exit codes were 1, 1, 1 and 2, as
  documented.
- **A real boot logs both lines** (25 s run, window closed cleanly, newest
  `logs\rb_blitz_001.log`):

  ```text
  [info] [core] [t20932] boot identity: build: rexglue-v0.10.0.0-dev.unknown-win-amd64-Release@20260919_2358
  [info] [core] [t20932] game data identity: Rock Band Blitz 0.0.0.2 (9023488 bytes, sha256 e2195d6241d423197df31a84666a8d658cb7999521332f40c69f99f5d36e84bb)
  ```

- **One bug came out of the boot.** `REXGLUE_BUILD_STAMP` is declared in
  `rex/version.h`, which the app header did not include, so the first link failed
  with `use of undeclared identifier 'REXGLUE_BUILD_STAMP'`; adding the include
  fixed it and nothing else about the build changed.
- **`ctest` is green on both targets:** `1/2 crypto_keytable` 0.06 s, `2/2
  fingerprint` 0.43 s, 419 checks.

**Deliberately not demonstrated.** The runtime `MODIFIED` path has no live capture.
Exercising it needs a genuinely different `default.xex`, and a modified copy does not
load, so `OnPostLoadXexImage` never runs — the comparison logic is covered by the
unit tests instead. The build-side half of the same check *is* demonstrated, and it
is the half that fails closed.
(Corrected 2026-09-28: only a *corrupt* copy fails to load. A valid image with a
different digest — the Ultimate payload's own `default.xex` is one — boots, logs the
mismatch and carries on to the title screen, and the runtime half is captured in
"The runtime half of the wrong-data check" below. B-014 is the crash the wrong half
of the assumption was hiding.)

**Still open.** The ARK/HDR *offset* audit is untouched by any of
this: the two files are now proven to be the recorded revision, not proven to be
read at the right offsets. `toolchain.md` (a release-readiness task) is still missing
too — the build works because the absolute compiler/cmake/ninja paths live in the
build tree's `CMakeCache.txt` and nowhere else.
(Closed 2026-09-20: the offset audit is `scripts/diagnostics/audit_ark_reads.ps1` — see the
close-out-completed section above.)

## B-012: Rock Band Blitz Ultimate install — a payload union device (2026-09-20)

Closes the compatibility half of the decision above, on the corrected target: the
community mod is **Rock Band Blitz Ultimate**
(`ultimate-mods-rb/blitz-ultimate`), not "Rock Band Blitz Deluxe". The extracted
payload was staged at `game/ultimate`; the requirement was that dropping it there
*is* the install and deleting it again is the uninstall, with no recomp-specific
second build and no pristine dump put at risk.

- Status: **resolved** —
  [`src/fs/payload_overlay.h`](../../src/fs/payload_overlay.h),
  [`src/fs/payload_overlay.cpp`](../../src/fs/payload_overlay.cpp),
  [`src/fs/overlay_merge.h`](../../src/fs/overlay_merge.h),
  [`src/hooks/ultimate.h`](../../src/hooks/ultimate.h),
  [`src/hooks/ultimate.cpp`](../../src/hooks/ultimate.cpp), the
  [`OnPostLoadXexImage`](../../src/rb_blitz_app.h) call site,
  [`tests/payload_overlay_tests.cpp`](../../tests/payload_overlay_tests.cpp) and
  [`scripts/xex/decrypt_xex.py`](../../scripts/xex/decrypt_xex.py).
- Policy, the full evidence tables, hazards and acceptance criteria:
  [`ultimate-compat.md`](../tech-guides/ultimate-compat.md).

**The mod is 12 bytes.** `scripts/xex/decrypt_xex.py` mirrors the SDK's
`XexModule::ReadImage` (retail key, CBC IV = 0 chained across BASIC blocks), so
`--diff` can compare the payload's executable with retail at guest addresses. Both
images decrypt to 10,747,904 bytes; the payload's is not even encrypted
(`encryption=0` vs retail's `1`):

| Guest VA | Retail | Ultimate | What the edit is |
| --- | --- | --- | --- |
| `0x8205DD74` | `"UPDATE:\0"` | `"D:\0…"` | the content-device prefix, 7 bytes |
| `0x821D0A7C` (byte `0x821D0A7F`) | `01` (`li r3,1`) | `00` (`li r3,0`) | tail of `sub_821D0A18`: its 2-entry song blacklist table (`hierkommtalex`, `rockandrollstar`) can never match |
| `0x8236C108` | `mflr r12` | `blr` | `PlatformMgr::SetDiskError` (`sub_8236C108`) returns immediately, `r3` intact |

**12 differing bytes in 3 runs, and that is the entire code delta** — everything
else the mod ships is content in `patch_xbox_0.ark`. So compatibility is a bounded
job: reproduce three edits host-side and make the payload's files visible to the
guest. The edits live in [`src/hooks/ultimate.cpp`](../../src/hooks/ultimate.cpp) as
one guarded data patch and two `REX_FUNC` overrides; the payload's own `default.xex`
is never executed.

**The executable is frozen, so that delta covers every release.** The mod's
`default.xex` has exactly one commit in its repository (`66038c9f`, 2025-02-24) and is
byte-identical in every release zip from 1.0 through 2.11, at sha256
`390e0ae089e775a899c166c6125d0daf5f6b905ab53ce54e7638d5fb5679928c` — the same value as
the payload staged here (`Get-FileHash game\ultimate\default.xex`). Everything the mod
added after 1.0 (offline score saving, input viewer, cheats, custom gems, song search)
is therefore ark/DTA content, which the overlay already carries; a release that ships a
*different* `default.xex` is the one case that would invalidate this section, and its
hash is the first thing to check. The release notes also name two of the three edits as
features — "Removed song blacklist (Rock 'n' Roll Star and Hier kommt Alex unblocked)"
and "Dirty disk error when loading custom songs removed (Xbox 360)" — which is what
makes the blacklist byte a real feature rather than an unexplained diff.

**Why the payload cannot simply be the game root.** It carries the mod's
`default.xex` (8,812 KB) and the title-update-shaped pair `gen/patch_xbox.hdr`
(4,381 B) + `gen/patch_xbox_0.ark` (14,171,207 B). It does **not** carry the game's
own data — `gen/main_xbox_0.ark` alone is 361 MB — so pointing `--game_data_root` at
it loses the game. And the mod's own install shape (copy over a vanilla folder) is
exactly what a pristine dump must not be asked to give up.

**The first failure, and why "just alias the files" was impossible.** Mounting the
payload as the `update:` device booted to a black screen ending in
`XamShowDirtyDiscErrorUI called! user_index=0`. At trace level the guest really did
find the payload — `[RtlInitAnsiString] str=update:\gen\patch_xbox.hdr`,
`[NtCreateFile] path=update:\gen\patch_xbox.hdr access=0x80100080 …`, then the same
for `patch_xbox_0.ark` — and aborted anyway, because the payload expects the *retail*
`d:\gen` to still be underneath it. The obvious repair cannot work either:
`VirtualFileSystem::OpenFile` resolves a file by resolving its **base path** first
(`d:\gen` → an entry) and then calling `parent_entry->GetChild(file_name)`. No
per-file alias, link or device is ever consulted for a single file, so the merged
view has to exist at directory level.

**The design.** A union device mounted between the guest and both directories, with
`d:` and `game:` re-pointed at it, and the merge rules kept in an SDK-free header so
they can be tested without booting anything:

- payload records are read in place; the game root remains the only writable side,
  so a payload-only file cannot be created or truncated, and a boot with no payload
  mounted is byte-for-byte the old behaviour;
- a file present in both resolves to the payload's copy (this payload has none);
- the payload's `default.xex` is **hidden**, so a stale copy can never take over the
  boot;
- re-pointing is unregister-then-register, because `RegisterSymbolicLink()` uses
  `insert` and never overwrites an existing `d:`/`game:`.

`Configure()` also recognises the merged shape: if `gen/patch_xbox.hdr` is already
in the game root, the overlay is skipped and only the three edits are applied.

**The third edit is `PlatformMgr::SetDiskError`, and it is the load-bearing one.**
The function at `0x8236C108` latches its argument at `object+0x3C`, logs once behind a
static bit at `0x8285489C`, notifies through a virtual slot and then never returns —
`li r3,1; bl Sleep; b` in a loop — and every one of its seven references is a tail
`b`, never a `bl`. The two callers that pass `r4 = 3` are the file-checksum validator,
each having just printed `"No checksum found for file %s\n"` (`0x82107EA4`) or
`"Checksum failure for file %s\n"` (`0x82107ECC`), so the error code is a checksum
failure and the class is Blitz's `PlatformMgr::SetDiskError` — the same class RB3DX
neuters at RB3's `0x82516320` with the identical `mflr r12` → `blr`. It also explains
the mod's release note "Dirty disk error when loading custom songs removed (Xbox 360)",
and why the edit cannot be dropped: a mod ark is not in the retail checksum database.
Routes were probed with the patch mask as the variable ("luma" is the mean luma of a
1280×720 capture: 1.7 MB / ~75 is a rendered frame, 7 KB / ~19 is black):

| Route | Result |
| --- | --- |
| payload present, default mask `0x7` | **pass** — overlay stats line, `d:\gen\patch_xbox.hdr` then `d:\gen\patch_xbox_0.ark`, no dirty disc, 1694 KB / 75.1 |
| payload pair copied into `game/gen/` (merged) | **pass** — `patches 0x7 (merged into the game root)`, no overlay line, 1694 KB / 75.0 |
| `--ultimate_patches=5` (song blacklist off) | pass — 1694 KB / 75.1 |
| `--ultimate_patches=6` (content device off) | boots (1725 KB / 74.3) but the payload is never opened: `update:\gen\patch_xbox.hdr -> 0xc000000f` |
| `--ultimate_patches=3` (disk error latch off) | **fail** — dirty-disc abort, 7 KB / 19.5 |
| `--ultimate_patches=1` (content device only) | **fail** — same dirty-disc abort, 7 KB / 19.5 |
| `--ultimate_mode=0`, payload on disk | vanilla — 1725 KB / 74.3 |
| payload directory renamed away | vanilla — 1726 KB / 74.3 |

Two readings worth keeping: content alone only makes the payload *reachable* — the
mod's `blr` on `PlatformMgr::SetDiskError` is what keeps the guest out of the
disc-error state machine the payload's content drives — and the payload's content is
live rather than inert, since the guest goes on to request `game:\ulti_settings.dta`,
`game:\ulti_settings.ini` and `game:\scores`, all `0xc000000f`, all tolerated.
Nothing in either decrypted image contains those names as plain bytes, so they come
from the payload's script content.

**Verified.** `ctest` is 3/3 in the configured tree, the new target being
`payload_overlay` (83 checks, 15 cases, no SDK and no game image). Live, the
`game data identity` line is unchanged on every route — an installed payload is a
separate directory, not a modified root — and a payload boot logs:

```text
ultimate: payload …\game\ultimate, patches 0x7
ultimate: content device string at 0x8205DD74 patched: UPDATE: -> D:
ultimate: overlay \Device\BlitzOverlay = …\game\ultimate + …\game - 4 payload-only record(s), 13 game-root-only, 0 payload copies preferred, 1 merged director(ies), 1 hidden
```

**Still open.** The payload boots to the menu, but no route has yet gone *past* it
with an active payload to show an Ultimate-only feature working, and the blacklist
edit is reproduced without a boot that loads one of the two songs it unblocks. The
payload's `screenshots/` placeholder
is now accounted for (the mod's `ulti_init.dta` offers its screenshot button only when
that folder exists, which is what the zip's `_keepme` file creates), so only the empty
`gen/` folder is still unexplained.

## Acceptance: one named song, three clean-process runs (2026-09-20)

The songs phase's exit criterion — one named bundled song through the full
launch-to-results path three times in a row from a clean process — is now a
scripted, repeatable result rather than an observation.
[`scripts/acceptance/acceptance_song.ps1`](../../scripts/acceptance/acceptance_song.ps1) is the boot-phase
launch-driver's counterpart one screen further in: it starts the title itself,
drives the offline route with injected keyboard input, and asserts every
transition on evidence instead of on a fixed sleep.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/acceptance/acceptance_song.ps1
# -Runs 3 -Song 3 -SongName "THESE DAYS" -UltimateMode 0 [-Replay]
# evidence lands in out/m5-acceptance/ (screenshots, per-run logs, summary.json)
```

### The route, and how each step is proved

| Step | Assertion |
| --- | --- |
| title → sign-in refusal → offline notice → main menu | OCR of the navigator screenshot until `PLAY` appears |
| song list | OCR until `YOUR SONGS`, then the footer info panel to confirm the cursor row |
| row 3 = "These Days" | 6 × `lstick_up` then 2 × `lstick_down` (see below), then OCR of the footer |
| how-to-play card → gameplay | OCR until the card's `PRESS (A) BEGIN`, then the log's playback markers |
| song | a matched `XMPSetPlaybackController` pair at least 60 s long |
| results | OCR of the results screen, which must name the song |
| replay leg (`-Replay`) | back to `YOUR SONGS`, reselect, second matched pair, second results screen |
| clean exit | no `[FATAL]` in the run's log, and a `Title terminated` close |

Screenshots come from [`scripts/diagnostics/capture_window.ps1`](../../scripts/diagnostics/capture_window.ps1)
and text from [`scripts/diagnostics/ocr_image.ps1`](../../scripts/diagnostics/ocr_image.ps1), the same
primitives [`scripts/diagnostics/drive_ui.ps1`](../../scripts/diagnostics/drive_ui.ps1) uses.

### Result (2026-09-20)

| Run | Playback envelope | Preview pair rejected | Results screen | `[FATAL]` | Exit |
| --- | --- | --- | --- | --- | --- |
| 1 | 12:44:58 → 12:50:13 (315 s) | 7 s | `THESE DAYS` + `BASE POINTS` / `BLITZ MODE` / `SOLO(S)` / `FINALE` / `CONTINUE` | none | clean |
| 2 | 12:51:26 → 12:56:43 (317 s) | 5 s | `THESE DAYS` | none | clean |
| 3 | 12:57:55 → 13:03:11 (317 s) | 6 s | `THESE DAYS` | none | clean |

`launch-to-results: 3 / 3`, exit code 0, ~20 minutes wall clock, ~53 KB of log per
run. A separate `-Runs 1 -Replay` run (`out/m5-acceptance-replay-validation/`)
passed the launch-to-results leg in 319 s and then repeated the loop inside the
same process, which is the "return to song select and play again" half of the
phase.

### Four title behaviours the script had to learn

These are the interesting findings, not the plumbing. Three of them are also
documented where a reader would look for them
([docs/tech-guides/build-and-run.md](../tech-guides/build-and-run.md) §4,
[docs/reference/known-issues.md](../reference/known-issues.md)).

1. **A background process cannot screenshot the game window reliably.** The first
   version captured whatever happened to be foreground — a VS Code screenshot in
   one case — and reported confident nonsense. `capture_window.ps1` now taps Alt
   (nothing else reliably moves focus), then loops `BringWindowToTop` /
   `SetForegroundWindow` until the window really is foreground, and *fails*
   instead of capturing the wrong window. Verified with a deliberate focus steal.
2. **The offline notice swallows the first A press.** On the results screen the
   `UNABLE TO CONNECT TO ROCK CENTRAL` notice covers the button, so the replay
   leg's first A goes to dismissing it. The script now presses A and rechecks for
   `YOUR SONGS` (up to 4 presses) instead of pressing once and giving up.
3. **The song list is driven by the left stick, not the arrows.** In
   `mnk_input_driver.cpp` VK `0x26`/`0x28` are the *right* stick and `W`/`S` are
   the left. `drive_ui.ps1`'s `dpad_up` / `dpad_down` are the arrow aliases, so
   the first "selection" attempts were really selecting row 0 (`Random Song`) and
   the song that played was luck. A live probe of the footer info panel settled
   the model: one left-stick press moves exactly one row, clamps at both ends, does
   not wrap, and a fresh boot starts on row 0. The script now does 6 × `lstick_up`
   then `Index-1` × `lstick_down` and keeps a `…-list.png` shot as evidence.
4. **The song-list previews reuse the song's playback markers.** Highlighting a
   row (or scrolling past it) emits `XMPSetPlaybackController(00000000, 00000001)`
   / `(…, 00000000)` through the *same* controller as the song itself, so a
   `Wait-ForLog` that matched the next pair happily matched a 5–8 s preview: the
   first scripted run "finished" in 9 s with a black results screenshot. The script
   now collects every marker timestamp in order, pairs them **by index**, and
   rejects pairs shorter than 60 s with a note. One replay-validation log shows the
   shape clearly — pairs of 7 s, 319 s, 5 s, 7 s, unfinished — with the 4th and 5th
   produced while navigating back for the replay.

Two PowerShell 5.1 traps cost a cycle each and are worth remembering for the next
script: **variable names are case-insensitive**, so a function-local `$song` that
received `Wait-For-SongEnvelope`'s return value silently shadowed the caller's
`-Song` parameter (the symptom was `Cannot convert the
OrdereredDictionary … to Int32` in an unrelated-looking place); and **`.Count` on a
single object is `$null`**, so a one-run pass counter read as "failed" unless the
filter is wrapped in `@(…)`.

### What this does not measure

This phase's remaining bullets are all measurement, and this run does not
close any of them:

- **Frame pacing is still unmeasured.** A vanilla log has no fps or pacing line —
  the only figure available is the payload overlay's ("1694 KB / 75.1"), which
  needs a payload boot, and `XAudioSubmitRenderDriverFrame` is logged in bursts
  (~10 lines per run) rather than per frame.
- **Audio quality is asserted only as "the song played for 315 s".** Voices,
  sample formats, clocks and pause/resume are untouched.
- **The Xenia draw comparison is not attempted**, and the ARK/HDR offset audit
  inherited from the menus phase is still open. (The audit part is closed as of
  2026-09-20 — see the close-out-completed section; the Xenia comparison is not.)
- The runs prove the *route* and the *absence of a fatal*; they are not a
  regression test for graphics or audio content.

All four of those were dealt with later the same day — two measured, two disposed
of on the author's judgement — in the close-out section below.

## Close-out: frame pacing and input polling (2026-09-20)

The acceptance runs above proved the *route* and proved nothing about *timing*.
Four bullets were still open; two of them were real measurement work and are done
and passing below, and two were disposed of rather than deferred, on the author's
call and with a date, as recorded under "The two bullets that were disposed of
instead" below.

### Patch 0004: the traces that had to exist first

There was nothing to measure. A vanilla log has **no** fps, frame-time or
poll-rate line anywhere — the only frame-ish figure in a run is the payload
overlay's textual `1694 KB / 75.1`, which needs a payload boot, and
`XAudioSubmitRenderDriverFrame` appears in bursts of about ten lines per run
instead of once per frame. So the measurement starts with patch 0004
([`patches/rexglue-sdk/0019-trace-frame-swaps-and-input-polls.patch`](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0019-trace-frame-swaps-and-input-polls.patch),
three files, +52/−1), gated by the same `--log_level=trace` switch as the other
local traces:

| Trace | Site | What it is |
| --- | --- | --- |
| `[VdSwap] n=… dt_us=… guest_tick=…` | `xboxkrnl_video.cpp` `VdSwap_entry` | the guest's own swap call — one frame **submitted** |
| `[XE_SWAP] n=… dt_us=… guest_tick=…` | `command_processor.cpp` `ExecutePacketType3_XE_SWAP` | the packet that reaches the host as a present — one frame **presented** |
| `[XamInputGetState] user=0 … buttons=… guest_tick=…` | `xam_input.cpp` `XamInputGetState_entry` | one guest poll of a pad, with the button word the guest was handed |

Two counter series instead of one is deliberate: `VdSwap` is what the title
*thinks* it did and `XE_SWAP` is what the host was *told*, so the pair catches a
frame that was submitted and never presented.

`guest_tick` is the guest's own monotonic counter, and deriving its frequency from
the frame series rather than assuming 60 Hz is what lets the report cross-check a
frame count against a song's length: **50.005 MHz** in the vsync-on run and
50.003 MHz in the vsync-off run, measured, not assumed.

### The harness

[`scripts/diagnostics/measure_pacing_input.ps1`](../../scripts/diagnostics/measure_pacing_input.ps1) reuses
`acceptance_song.ps1`'s OCR-gated route to reach gameplay, then, while the song
plays, injects pad-A presses at three hold lengths (8 / 30 / 90 ms) every 12 s and
records the wall-clock instant of every key-down and key-up. Each press samples the
foreground window **for the whole hold**, and repeats the press if the game window
lost the foreground mid-hold (the reason is "the lost press" below). At the end it
copies the run's whole rotated log set next to the injection record, so
`out/m5-pacing/<tag>/` holds `run.json`, `injections.json` and ~74 MB of
`logs/*.log` — the evidence, not a summary of it.

[`scripts/diagnostics/audit_pacing_input.ps1`](../../scripts/diagnostics/audit_pacing_input.ps1) reduces those
logs to 17 named checks. `-SelfTest` synthesizes a healthy and a deliberately
broken measurement and asserts that the verdicts differ, which is the check that
the checks bite:

| | Check | Threshold |
| --- | --- | --- |
| E1–E4 | log set present; a song envelope no preview closes; route completed; window length | ≥ 60 s of song, no `[FATAL]` |
| F1–F2 | both frame traces present; counter continuity | no missing and no duplicate frame number |
| F3 | presented frame cadence | median dt ≤ 20 ms |
| F4 | presented frame tail | p99 dt ≤ 40 ms |
| F5 | hitch budget (> 2.5 × median) | ≤ 1% of frames |
| F6 | submit and present agree | frame-count delta ≤ 2, fps delta ≤ 2 |
| F7 | vblank pacing (vsync on only) | median dt in [14, 20] ms |
| I1 | successful poll rate for user 0 | ≥ 30/s |
| I2 | worst poll gap | p99 ≤ 50 ms and max ≤ 250 ms |
| I3 | every asserted press reached the guest | all presses ≥ 25 ms observed |
| I4 | key-down to the first observing poll | ≤ 100 ms |
| I5 | no stray buttons while probing | only the probe button is ever set |
| I6 | probe coverage | ≥ 8 in-song presses |

### Result: both modes pass

| | vsync **on** | vsync **off** |
| --- | --- | --- |
| verdict | **PASS**, 17/17 | **PASS**, 16/16 (F7 does not apply) |
| song window | 317.1 s | 316.0 s |
| logs consumed | 15 files, 74.0 MB, 511 783 lines | 16 files, 75.8 MB, 532 270 lines |
| `VdSwap` | 18 736 frames, 59.1 fps, median 16.76 ms | 21 579 frames, 68.3 fps, median 14.26 ms |
| `XE_SWAP` | 18 735 frames, 59.3 fps, median 16.72 ms, p90 18.60, p99 22.62, max 263.6 ms | 21 579 frames, 68.3 fps, median 14.34 ms, p90 17.05, p99 21.46, max 245.8 ms |
| hitches | 23 of 18 734 (0.12%) | 45 of 21 578 (0.21%) |
| counter integrity | 0 missing, 0 duplicate, `dn=1` | 0 missing, 0 duplicate, `dn=0` |
| poll rate (user 0) | 402.1/s (127 498 polls) | 397.4/s (125 578 polls) |
| poll gap | median 4.10, p99 6.89, max 142.1 ms | median 4.11, p99 6.71, max 243.5 ms |
| presses | 14 asserted, 0 missed, 0 discarded of 15 | 13 asserted, 0 missed, 0 discarded of 15 |
| worst press latency | 47.0 ms | 50.0 ms |

Both reports are `out/m5-pacing/vsync-{on,off}/pacing-input.{json,md}`, and both
audits exit 0. The two runs are a single driver revision, so the numbers are
comparable; the earlier pilot and preview runs that led here are superseded and
deleted.

### What the numbers say

- **The guest is vblank-locked only when it is allowed to be.** With vsync on the
  presented cadence is 16.72 ms median — 0.05 ms above a 16.67 ms vblank — and F7
  confirms it. With vsync off the same route runs 68.3 fps (14.34 ms median). So
  the title's frame loop is *not* internally capped at 60: it runs as fast as the
  host will let it, which is worth knowing before anyone "fixes" the frame rate.
- **The frame counters are sound.** `dn=1` and `dfps=0.21` with 18 736 submits
  against 18 735 presents is one frame in flight at close, not a lost frame, and
  there is no missing or duplicate counter in either series in either mode. That
  matters because those counters are the measurement's own integrity check: a
  dropped log line would have shown up as a gap.
- **Pacing is stable at the 1% level and honest about its tail.** Hitches are
  0.12% of frames with vsync on and 0.21% with vsync off; the p99 is 22.62 ms
  against a 40 ms bound. The maximum is a different story and is reported, not
  asserted — one 1174.9 ms `VdSwap` gap with vsync on and 263.6 ms in `XE_SWAP`,
  254.3 / 245.8 ms with vsync off (see the limits below).
- **Input is polled far more often than a human can press.** 402 polls/s is a
  median gap of 4.10 ms, roughly four polls per presented frame, and the p99 of
  6.89 ms means a press is visible to the guest within about one to two frames.
  The worst realized latency is 47.0 ms (vsync on) and 50.0 ms (vsync off), both
  measured key-down to the first poll that saw the button bit.
- **The title polls pads other than the player's.** 191 247 polls in the vsync-on
  run were for a user other than 0 — 1.5× the number of successful user-0 polls,
  and none of them failed (the failed-fetch counter stayed at 0 in both runs).
  So the title is enumerating more than one pad, not "asking whether a controller
  exists" over and over.

### The lost press

The first attempt at the vsync-on run failed I3 — 14 presses asserted, 1 missed —
and finding out why is the most useful thing this measurement produced. The miss
was not a dropped input: `rexglue-sdk/src/input/mnk/mnk_input_driver.cpp` builds
the pad state from the game window's own key events (`OnKeyDown` → `SetKeyState`,
`OnKeyUp`) and **clears it on `OnLostFocus`** — it does not poll
`GetAsyncKeyState`. A press therefore reaches the guest only if the window held the
foreground while the `WM_KEYDOWN` arrived. The harness had sampled the foreground
once, before the key-down, so a press stolen mid-hold looked like a lost input.

Three changes followed, and the second and third are what make the numbers above
mean anything:

1. the driver samples the foreground across the whole hold, records how many
   samples found the wrong window, and repeats an unclean press (up to 3 attempts);
2. the analyzer counts such a press as **discarded** rather than failed, reports it
   separately in `I3`, and shows a `delivered` column so a reader can tell the two
   stories apart;
3. the analyzer asserts only presses the driver realized at **≥ 25 ms**, and
   reports shorter ones as characterization.

Neither final run needed a retry: 15 of 15 presses were delivered cleanly in both
modes, `0 discarded`. The failed run is preserved as the reason the checks exist,
not as a result.

### Honest limits of this measurement

Four of them, and the first three are now a row in
[docs/reference/known-issues.md](../reference/known-issues.md):

- **Every accepted run has one long stall** (~1174.9 ms `VdSwap` with vsync on,
  ~254 ms with vsync off) that is reported but not asserted on. An earlier
  vsync-off run of the same route, before the press-delivery change and no longer
  on disk, reported 62.9 fps and a ~582 ms gap, so both the uncapped rate and the
  length of the long tail vary with what else the machine is doing. These runs were
  taken on an otherwise idle desktop; the 250 ms poll-gap bound in I2 is the one
  the tail actually approaches.
- **Injected keys depend on the foreground**, as above. The driver works around it
  and the analyzer discounts it, but a measurement run has to be left alone.
- **A press realized below 25 ms can fall between polls.** Of the three such
  presses across the two runs, two were seen (12 and 14 ms) and one (14 ms) was
  not. That is how a polled pad behaves rather than a defect — a human press is an
  order of magnitude longer — but it is the reason the short bucket is
  characterization and not an assertion.
- **The harness cannot inject a hold of exactly 8 ms.** Requested buckets of
  8 / 30 / 90 ms are realized as 14–154 ms (vsync on) and 12–96 ms (vsync off)
  key-down to key-up: an injected key event costs ~3 ms on this machine, and short
  targets are overshot while the game is running. The analyzer therefore asserts on
  the realized key-down-to-key-up time, which is what the guest sees, and reports
  the requested bucket only as provenance.

### The two bullets that were disposed of instead

Neither is a measurement, and neither is silent: both are marked disposed with the
author's rationale, which is also why `prompts/05-complete-one-song.md` was
`status: done` with the audio section
explicitly saying it is **unmeasured on purpose**:

- **The Xenia draw comparison.** The Xenia build available here does not play
  *Blitz* at all, so it cannot be a reference for draw behaviour; nothing a full
  song needs fails to draw on the D3D12 backend. The two texture-format limits stay
  recorded as B-010.
- **The audio checklist and audio/gameplay drift.** Full songs play with music,
  note and miss feedback all correct, and the residual drift is what the title's
  own calibration screen exists to correct. Voices, sample formats, clocks and
  pause/resume are therefore **not** covered by anything in this log, and are not
  claimed to be; the key-selection rule underneath the music stays pinned by the
  host tests of B-009.

## Codegen: the B-003/B-006 root causes, fixed in the SDK (2026-09-20)

Three defects in the pinned SDK's codegen, all of them standing since the boot phase
and all of them paid for on every rebuild or every newly reached UI path. They are
captured by patch
[0005](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0005-codegen-skip-stamp-and-gapfill-refinement.patch),
which touches `src/codegen/manifest.cpp`, `src/codegen/output_stamp.cpp`,
`src/codegen/phase_gapfill.cpp`, `src/codegen/function_graph.cpp` and
`include/rex/codegen/function_node.h`. The same patch was extended on 2026-09-29 with the
unclaimed-run rule - no new file - which is the last of the class; see "B-006: the last
forced entry goes away" at the end of this log.

Reasons for doing it now rather than in fix-order: (1) is pure rebuild cost, (2) is
the difference between reaching a new path and trapping on it, and (3) is what
made (2) unshippable — it turned a silent runtime hazard into six
`undefined symbol` link errors.

### (1) The skip that never skipped (B-003)

`ManifestConfig::WriteSdkVersionStamp` rewrote `rb_blitz_manifest.toml`
unconditionally *after* `RecompileProject` had written the stamp. The manifest is
itself a codegen input, so it was the newest file on disk every time and the next
run always had something to do; the tool's own `OutputStamp` skip then hid that,
which is why the entry above could say "no output changed" while the phase timings
showed a full analysis. The second half of the defect was in the fingerprint
itself: `ComputeInputFingerprint` hashed the input list in caller order and with
the caller's spelling, so the same tree fingerprinted differently depending on
whether the manifest was named relatively or absolutely.

Both are fixed in the patch, and the fix is verified end to end:

```powershell
# unchanged re-run of the tool (this used to be a 160 s Release / ~390 s Debug analysis)
rexglue codegen rb_blitz_manifest.toml   # 0 written, 0 unchanged, 1 module(s) up to date
                                         # 0.4 s; 0.3 s with an absolute manifest path
ninja -d explain rb_blitz_codegen        # explains only the glob re-check and the
                                         # fingerprint gate: the codegen edge is not
                                         # scheduled at all any more
Get-Item rb_blitz_manifest.toml          # mtime unchanged by the run
```

**One regeneration is forced on purpose.** The fingerprint gained a
`codegen=<n>` line beside `sdk=` (`kCodegenBehaviourVersion`, `2` here and `3` since
the 2026-09-29 extension), so every existing stamp mismatches exactly once after the
patch is applied. A stale analysis
that silently survives an analyser change is the failure this line exists to
prevent; expect one full regeneration (~160 s Release) and nothing after it.

### (2) Gap fill never revisited its own segmentation (B-006, B-011)

Two independent holes in `phase_gapfill.cpp`:

- `splitRegionOnTerminators` did not treat `bctr` as a terminator, so a slot that
  is only reachable indirectly and ends in an indirect tail call was never split
  out of the run it sat in. This is the mechanism behind every `[FATAL] Call to
  invalid or unregistered function` recorded in this log.
- `gapFillCodeRegions` built `knownCallables` once, before the region loop, and
  then sealed a segmentation it could no longer reconsider — so a boundary that a
  *later* segment exposed inside an *earlier*, coarser one (the B-008 case: an
  adjuster-thunk hole between two slots codegen did register) stayed interior
  forever, no matter how many entries were forced in `config/functions.toml`.

Gap filling is now a withdraw/refine fixpoint: each pass hands back the previous
pass's own `GAP_FILL` registrations (never a real function), re-splits against the
callables they revealed, and stops when a pass reproduces the previous
segmentation. The real project converges in **3 passes**; the loop is capped at 8
and warns if it hits the cap.

Measured by trimming `config/functions.toml` to its three oldest entries (the
analysis-phase tail branches) and asking whether codegen still finds the other 21
addresses by itself:

| Codegen | Registered functions | Of the 21 addresses that used to need a forced entry | Missing |
| --- | --- | --- | --- |
| pre-fix | 38,344 | 0 | all 21 |
| `bctr` terminator only | 38,428 | 13 | 8 |
| withdraw/refine fixpoint | 38,438 | 20 | `0x827EC038` |

The one address left is the 24-byte leaf `0x827EC038` of B-011. Its address is
taken in data only: no `bl`, no PDATA, no segment start mentions it, so nothing
tells codegen a function begins there. It keeps its forced entry, and it is the
only reason the list of 24 has to stay in the tree at all.
> *Superseded 2026-09-29.* The extended patch 0005 registers the 24 bytes from the
> unclaimed run they are, so this address needs no entry and the "taken in data" reason is
> disproved (nothing in the image mentions it). With the list trimmed to the three
> tail branches the table is 38,457 entries and all 21 addresses are registered; see
> "B-006: the last forced entry goes away" at the end of this log.

With the real 24-entry list the register table grew from **38,365 to 38,439**
entries: 75 new starts, one start removed. The removed one is the interesting
half — `0x826D8638` was registered as an 8-byte function of its own, and is now
the interior label of the 0x20-byte function at `0x826D8620` that contains it
(`lwz r11,16(r3); lbz r11,1380(r11); cmplwi r11,0; beq 0x826d8638; lwz r3,4(r3);
blr` / `lwz r3,8(r3); blr`). No reference to `0x826d8638` survives anywhere in
`generated/` except the branch to `loc_826D8638` inside that function, which is
what a mis-split function boundary is supposed to collapse into.

### (3) The dangling call target the fix exposed (link-time)

The first full build after (1) and (2) failed at the link step with six undefined
symbols (`sub_824ED808`, `sub_824B51B8`, `sub_824B4F04`, `sub_821B6F68`,
`sub_821B6FC0`, `sub_827905D8`) — names that appear in no register table and in no
guest function. The cause was a **pre-existing use-after-free that the withdraw
loop was the first code to trigger**:

- `CallTarget::ToFunction` (`function_types.h`) holds a raw `FunctionNode*`, into
  `FunctionGraph::functions_` (an `unordered_map<uint32_t, unique_ptr<FunctionNode>>`).
- `FunctionGraph::removeFunction` erased the owning `unique_ptr` without touching
  the edges that pointed at it. Withdrawing a gap-fill registration therefore left
  every caller holding freed memory, and emission read `targetFn->name()` out of
  it, printing a plausible-looking `sub_XXXXXXXX` that belonged to some other
  function. Six such emissions are exactly six undefined symbols.

The fix is small and structural: `FunctionGraph::removeFunction` now calls a new
`FunctionNode::rewindEdgesTo` on every node and rewinds matching edges back into
address-keyed unresolved jumps *before* erasing (164 rewinds in the real run).
Those jumps are then re-resolved by the graph itself — to the function that ends up
owning that address, to an internal label, or, if nothing ever claims it, to the
`// FATAL: unresolved function 0x…` line that is checked into the generated source
rather than into a freed string. This could not have shipped otherwise: it is
reachable from any codegen change that withdraws a registration, which is exactly
what (2) is.

Two resolution helpers, `tryResolveAgainst` and `tryResolveAgainstImport`, were
also promoting **every** re-resolved jump to a tail call and dropping the
`isCall` flag, so a re-resolved `bl` site lost its call and became a return. They
now honour the flag. Nothing else in the merge path changed.

### Verification (all 2026-09-20)

| Check | Result |
| --- | --- |
| SDK `rexglue` rebuild (release tree) | compiles and links; `function_graph.cpp` reports the same 5 warnings it reported at HEAD (`allRecompiled` at 487, unused parameters in `addCodeBuffer` at 696) — all outside every hunk |
| Full regeneration, `--ignore-stamp` | 184 written, 31 unchanged; `registered 1672 gap functions in 3 pass(es)`; sealed 38,177/38,439 (unchanged from pre-fix); **0** `FATAL: unresolved function` emissions; all 24 forced addresses present |
| The six undefined symbols | 0 references, 0 definitions — the thunks call their defined targets (`sub_821D52D8` → `sub_821D5060`, `sub_821D54C0` → `sub_82376F70`) |
| `cmake --build out\build\win-amd64-release` | exit 0; links `rb_blitz.exe` (38,611,456 bytes) |
| `ctest` (the 4 host test targets) | 4/4 passed in 0.49 s |
| `scripts/setup/apply_sdk_patches.ps1 -Check` | 14 patched, 0 UNEXPECTED, 0 untracked, exit 0 |

### What this does not cover

- **No boot was run for this change.** It is a codegen change: the evidence is the
  regenerated table, the emitted bodies, the link, and the host tests. Whether the
  75 newly compiled functions behave is scripted-acceptance territory, and the
  acceptance run is the only thing that can say so, so it is left to a scripted
  acceptance run rather than claimed here.
- **`0x827EC038` still needs its config entry** (above), so a future address that
  is referenced only from data still needs the manual route. The class is smaller,
  not empty.
  > *Superseded 2026-09-29.* It does not need an entry any more - the extended patch
  > 0005 registers the unclaimed run it sits in - and no data references it either; see
  > "B-006: the last forced entry goes away" at the end of this log.
- **The forced regeneration is once per project, not per machine**: a checkout that
  applies the patch and then builds regenerates once and skips thereafter.
- **`UnresolvedJump::conditional`** is still recorded and still never consumed by
  the emitter; nothing here depends on it.

## Mouse navigation, and the pulse it turned out to need (2026-09-22)

> *Partly superseded later the same day.* The pulse findings below still hold. The stepper it
> describes — a pending pixel vector with caps that discarded travel — was replaced by the
> increment model, and `mouse_ui_step_pixels` (a "feel constant") by `mouse_ui_row_fraction`,
> measured against the guest's own rows: see "Mouse navigation, second pass" at the end of
> this file.

The window has always delivered mouse events — the SDK's `rex::ui::MouseEvent`
carries buttons, motion and wheel, and its ImGui layer consumes them — but
nothing turned them into pad input, because the only two drivers in
`input_factory` hand the guest keys-as-a-pad or a real pad
(`CreateDefaultInputSystem`, [rexglue-sdk/src/input/input_system.cpp](https://github.com/rexglue/rexglue-sdk/blob/c94f5ebdcb3c9d1a460ca48e04f9758448f8d518/src/input/input_system.cpp)). "The mouse should
navigate the menus" is therefore a **third device**,
[src/input/mouse_ui.cpp](../../src/input/mouse_ui.cpp), installed from
`RbBlitzApp::OnPreSetup` ([src/rb_blitz_app.h](../../src/rb_blitz_app.h:47)) — the
last moment before the runtime builds the input system out of `input_factory`.

### What it does

| Input | Pad effect |
| --- | --- |
| Pointer travel | left stick: every `mouse_ui_step_pixels` (32) px of travel queues **one** discrete press; the dominant axis wins and the other contributes at most one step |
| Wheel, one detent | one queued step, same direction convention (a detent up moves up a list) |
| LMB | A, held exactly as long as the button is down |
| RMB | B, likewise |

The press magnitude is full deflection (∓32767), the same value the keyboard
bindings use; the guest applies its own deadzone. Deliberately untouched: the
right stick, the triggers, and `XInputGetKeystroke` (the guest's text entry), so
the mouse is a *navigation* device and cannot produce text. Travel gathered while
an ImGui overlay owns the pointer, or while the window is unfocused, is
**dropped rather than replayed** — a drag under a dialog must not fire the moment
the dialog closes. One cvar gates the whole thing, `mouse_ui_nav` (default
`true`; `--no-mouse_ui_nav` on the command line), and the install is logged once
per boot, which is the line to look for first:

```text
mouse_ui: the mouse navigates the menus (32 px per row, 40 ms per step, --no-mouse_ui_nav to disable)
```

### The two clocks, and the two bugs they caused

The input-polling work above measured the rate the guest reads a pad at: ~400
successful polls/s, median gap 4.1 ms (`I1`/`I2`). The menus, meanwhile, advance
on the guest's **frame** clock. A driver that reasons in frames is therefore wrong
by a factor of four, and the first implementation was wrong in both directions:

- **Too short.** The stepper's press was a fixed **3 polls**. At the measured
  ~2.2 ms interval that is **7 ms of deflection — less than one 16.7 ms guest
  frame**, so a 128 px drag queued four steps that the menu saw as one. The
  feature looked broken precisely when the user dragged, which is exactly how it
  was reported.
- **Too long.** Re-probing with an exaggerated 600 ms press (275 polls) produced
  the opposite failure: **one** emitted press pair, 552 ms of `ly = -32767`, and
  the panel moved **two** rows. Blitz's menus **auto-repeat** under a held stick,
  so a long press is not the safe choice — it is a second bug, and the one that
  says the answer is a *conversion*, not a bigger constant.

So the pulse became time. `GetDeviceState` EWMA-tracks the interval between its
own calls (`kPollIntervalSmoothing = 0.125`) and converts the two new cvars
`mouse_ui_press_ms` / `mouse_ui_release_ms` (both 40, ranges 1–1000 and 0–1000)
into poll counts via `UiNavStepper::SetPulsePolls`
([src/input/ui_nav.h](../../src/input/ui_nav.h)), which refuses a press shorter than
one poll however fast the machine polls. The stepper itself stays SDK-free and is
pinned by [tests/ui_nav_tests.cpp](../../tests/ui_nav_tests.cpp) — 80 checks, the
`ui_nav` `ctest` target, including the clamping and the `release = 0`
back-to-back case.

### Live verification: injected messages, OCR read-back

The workstation could not be left unlocked for this session and `LockApp` owns the
desktop, so a real cursor and `SetForegroundWindow` were both unavailable.
Everything below comes from a temporary harness that `PostMessage`s mouse messages
into the game window and reads the result back with
`PrintWindow(PW_RENDERFULLCONTENT)` plus
[scripts/diagnostics/ocr_image.ps1](../../scripts/diagnostics/ocr_image.ps1). Two properties of the SDK
window fell out of it that anyone repeating this needs:

- **A posted `WM_MOUSEMOVE`'s coordinates are not the delta.** The window computes
  `dx`/`dy` as *real client cursor* minus posted position, so an injected move is
  only pure when the real cursor is known and held still (here `(984, 402)`), and
  a posted event can carry a `dx`/`dy` the poster never asked for.
- **Posted clicks carry no motion at all**, so a click-through route cannot leave
  stray stick steps queued. Every route below therefore uses clicks to change
  screen and only deliberate nudges to move inside one.
- A per-poll log line is a **log flood**: the first debug build wrote one on
  almost every poll (the computed pulse changes as the interval jitters), filled
  the ~5 MiB log in about 40 s, and then the file silently stopped growing — which
  reads exactly like a hang.

The oracle is the song list, four rows deep — 1 Random Song, 2 One Week, 3 These
Days, 4 Death on Two Legs — with a hard, non-wrapping clamp at each end, both
ends confirmed by pushing past them:

| Probe | Emitted | Panel result | Verdict |
| --- | --- | --- | --- |
| 5 × one +32 px nudge (1 step each) | 5 press/release pairs, 37–43 ms each | rows 2, 3, 4, then 4, 4 | one step per 32 px, and a nudge never overshoots |
| one −64 px nudge (2 steps) from row 4 | 2 pairs, 39 and 38 ms | row 2 **exactly** | a burst is N steps, not "at least one" |
| one −32 px from row 4, then again | 1 pair each | row 1, then row 1 | upward steps work, and the top clamp holds |
| one +128 px nudge (4 steps) from row 1 | 4 pairs, 37–41 ms, 281 ms span | row 4 | the ±128 px pending-travel cap holds |
| 2 × wheel detent | `wheel sx=0 sy=120` twice, one pair each | row 4 → row 2 | posted `WM_MOUSEWHEEL` reaches `OnMouseWheel`; one detent = one row |
| LMB | `buttons=1000` held 164 ms | main menu → song list | LMB is A |
| RMB | `buttons=2000` held 157 ms | song list → main menu | RMB is B |

At the shipped defaults the driver's own cadence report reads
`interval=2.25 ms pulse=18/18` — 40 ms of press is 18 polls — and the whole route
ran at 40/40 with no doubled and no skipped row. The four `click:l`s that reach
the song list are the same A presses the existing scripted routes inject as keys,
which is the cross-check that a click is a real A and not a coincidence.

**Auto-repeat, bounded: one extra row per ~275 ms of held deflection** (552 ms of
deflection bought exactly 2 rows). The exact repeat delay was *not* measured — the
bound is only "under 552 ms" — but the shipped 40 ms press is at most 1/7 of that
bound, which is the margin that matters. A probe at 100–200 ms would pin the delay
down and was not run.

**The off switch, checked by booting with it.** `--no-mouse_ui_nav` still prints the
install line (the installer runs either way) and produces no CLI error, and it takes the
device away completely: with it, four injected clicks left the boot sitting on
`PRESS A TO START`, where the same clicks walk the whole route when the cvar is unset.
That is also the answer to "does something else already map LMB to A?" — nothing does;
the button is this device's. `--mouse_ui_nav=false` was booted with too and behaves the
same way (same four clicks, same static title), as the code predicts: cvars that register
after `cvar::Init` are collected from the unrecognised-arguments stash, which accepts both
`--name=value` and `--no-name`. `--no-mouse_ui_nav` is still the spelling the install line
recommends.

### What this does not cover

- **No committed scripted route for the mouse.** The harness was a session
  artifact and is gone, so mouse navigation sits in the same category as pad input
  ([known-issues.md](../reference/known-issues.md)): verified, but re-verifiable only by
  standing another injection harness back up. The recipe is the section above.
- **The overlay and focus gates are reasoned, not exercised.** That travel is
  dropped while an overlay owns the pointer, and that a held button is released on
  focus loss, are code paths (`nav_.Reset()`), not driven experiments — no real
  ImGui overlay was opened during the run.
- **It is a menu device, not an analog one.** Travel quantized into 32 px steps
  gives the menus a stick, not a mouse: a 200 px drag is six discrete steps with
  nothing in between, so gameplay steering and lane control are out of scope and
  the right stick stays the SDK's `mnk_mouse` business, untouched.
- **The guest never sees a cursor.** "Hover" here means "the row highlight the pad
  would move to", so pointer-over-element UI, per-pixel hit testing and any
  3D pick-by-cursor behaviour do not exist and were not attempted.

## Mouse navigation, second pass: the travel the clamps ate, and a click that waits (2026-09-22)

The section above ends with "it is a menu device, not an analog one", and the first
report from actually using it is about the half that sentence does not cover: the
pointer should land on the option it is over instantly, and the results read as
inconsistent — sometimes an offset, sometimes nothing, as if it tried to navigate
there instead of teleporting.

Two separate things are in that report, and both were real. The **offset** was two
clamps in the stepper deleting travel, which in a relative model is exactly an offset;
the **"doesn't work"** was those same clamps plus a button delivered while the walk it
had asked for was still in flight. Neither is a setting, so both are code.

### A pointer cannot teleport, and the arithmetic says why

The request is the natural one — put the highlight on the row the cursor is over — and it
is not available: the guest exposes no list model, no hit test and no way to read a frame
back, and the runtime hands the host a composited image. Nothing observable says which
row is highlighted, so the *offset* between the pointer and the selection is not merely
unknown, it is untouchable: a bridge that can only add the pointer's own motion to it
cannot change it, and pointing at the row that is already lit moves the selection by
exactly as much as pointing anywhere else. Nor is there a name to go looking for: the
generated guest symbol table ([generated/default/rb_blitz_funcs.h](../../generated/default/rb_blitz_funcs.h))
declares 38,439 functions and every one is an auto-generated `sub_XXXXXXXX` except the
entry point `xstart` and the compiler's own `__savegprlr_*`-style register helpers, so no
menu, list or selection function is identified by anything but its address. The only
faithful quantity is **how far the pointer has moved**, so the ceiling on the feature is
"the highlight follows the pointer's travel", not "the highlight is under the pointer".

That ceiling is achievable exactly, and the demand it puts on the arithmetic is that
**travel is never deleted**. A relative bridge that drops a pixel is a bridge that is
offset by a pixel, permanently, with no way to notice — which is precisely the bug.

### What the old model was doing with the travel

The first implementation was a pending pixel vector (`pending_x_`/`pending_y_`) with two
clamps around it:

- `OnMotion` clamped each axis to `kMaxMotionSteps` (4) steps, i.e. ±128 px at the 32 px
  step of the day. Anything past that was **discarded, not banked** — a 400 px fling
  bought four rows and threw eleven away.
- `TakeStep` took a step on the dominant axis and then clamped the *other* axis into
  ±one step (`pending_x_ = std::clamp(pending_x_, -step, step)`). The secondary axis
  could therefore never hold more than a single step of travel, and every step deleted
  whatever was above it. A mostly-horizontal gesture on a vertical list — exactly what
  aiming the mouse at the next row looks like — had its vertical component clipped away
  again and again and could deliver one row, or none, for a gesture worth five.
- Steps were also thresholded rather than rounded: 0.99 of a step did nothing, and the
  0.01 was then lost to the next clamp.

So the two symptoms are one mechanism seen from two directions: travel the pointer spent
and the highlight never received. The old table above even records the behaviour as a
feature ("the ±128 px pending-travel cap holds", "the dominant axis wins and the other
contributes at most one step") — it is only when the thing is used by hand, aiming at a
row, that "a cap that holds" turns out to mean "the selection is somewhere else now".

### The replacement: residuals in rows

`UiNavStepper` now keeps an **anchor** (the last position seen) and two per-axis
**residuals**, and converts a move with

```cpp
const double rows = *residual + pixels / row_pixels_;
long long whole = std::llround(rows);
*residual = rows - static_cast<double>(whole);       // what the rounding left
*queued  += static_cast<double>(whole);
```

which is the whole fix in five lines: **round** rather than threshold, and keep the
fraction that was rounded away instead of clipping it. Properties that fall out of it,
each of them one of the old bugs:

- **Nothing is invented.** 0.4 of a row queues nothing; the highlight does not twitch.
- **Nothing is lost.** The next 0.6 of a row completes the row, whenever it arrives.
- **Neither axis is second class.** Residuals are per axis, so a diagonal drag delivers
  both its components, one row at a time, instead of one axis paying for the other.
- **The queue is in rows, not pixels** (`queued_x_`/`queued_y_`), which is why a press
  costs one row however the pointer asked for it, and why the walk order can be
  "the axis that is owed more rows first, ties to the vertical" — the axis menus are
  lists of.
- **The anchor is explicit.** `OnPointer(x, y)` moves it and queues the difference, so
  the model needs a *position*, not a per-event delta; the first call after `Reset()` or
  `ForgetPointer()` only sets the anchor, because where the pointer happens to be when
  the driver starts looking says nothing about where the selection is.
- **A gesture is still bounded, but bounded once**: ±24 rows per queueing call
  (`kMaxQueuedRows`), with the residual dropped past the cap rather than banked, since
  rows arriving after the hand has stopped are a selection running away from the user.

`UiClickPulser` is the other half, and it is what the "it tries to navigate there
instead of teleporting" complaint is really about. Travel is a **queue of presses that
takes time to drain**, and the guest only moves its highlight when one of its own frames
reads the stick, so a click reported when the button goes down activates whichever row
the walk is passing through. The pulser therefore holds a click back until
`UiNavStepper::HasPendingRows()` is false, and `OnMouseDown` calls `ForgetPointer()` so
the trailing hardware move that follows a click cannot queue travel behind it. A click is
now the last event of the gesture, not the middle of it.

### The pitch, measured per screen

The old `mouse_ui_step_pixels` was called a "feel constant" in the header, and that was
the second wrong assumption: the pitch is a fact about the guest's layout, and it is not
one fact. Measured on a 1360×768 client, by OCR of the highlight row's text box centroid
in captures taken one row apart:

| Screen | Selectable pitch | How it was measured |
| --- | --- | --- |
| Main menu | **27 px** | PLAY 529.5 → DOWNLOAD CONTENT 664.3 over 5 rows (6 rows before it scrolls) |
| MOD SETTINGS | **40 px** | Gameplay 252.3, Visual 292.3, Other 332.5 |
| Song list | **96 px** | visual rows 48 px, but every second one is an artist heading the selection skips: a band diff of two wheel captures shows the highlight bands 96 px apart |

No single constant is one row on all three (27 px → 0.035 of the height, 40 → 0.052,
96 → 0.125), which retires the idea that one exists. The cvar is a **fraction of the
window height** rather than a pixel count — `mouse_ui_row_fraction`, 0.0417, i.e. 32 px
at 768 — so the feel survives a resize, and the value left standing is the menu side of
the measured range because the menus are the screens the pointer drives. The 96 px song
list is what the wheel is for: `OnWheel` converts detents straight into rows with no
pixel arithmetic at all, so one detent is one row on *every* screen by construction, and
`--mouse_ui_row_fraction=0.125` makes the pointer exact there too.

### What the live run showed

Two temporary `REXLOG_INFO` probes (pointer motion, and every emitted pad-state change)
went in for one session and came out again; the driver now logs only two lines per boot —
the row it computed for the window, and the install line.

- **Travel, exactly.** With the then-default 48 px row, a logged move of
  `dx=-537 dy=132 row_px=48` (11.2 rows across, 2.75 down) produced 11 x presses and 2 y
  presses as it drained, and the following `dy=54` added exactly one more y row: the press
  count matched the travel rather than the event count. Horizontal presses are inert on the
  main menu, so the highlight moved only for the y presses — which is the property the old
  clamps broke.
- **The click waits, and lands where the hand stopped.** `btn=0x1000` (A) appeared in the
  log only *after* the whole queued walk had drained, and the press activated the row the
  walk ended on — **DOWNLOAD CONTENT**, five rows down the main menu — rather than the row
  the walk was passing over when the button went down. In that run A opened the Xbox LIVE
  "you must be connected" dialog, and the dialog is the proof: the button reached the guest
  with the selection already parked.
- **The window has to be the *foreground* window.** A screen that appeared to ignore both
  the mouse and the arrow keys was not broken: the runtime and the driver both gate on
  real activation, and the window was not in front. `AppActivate(<pid>)` restored input
  immediately (one injected `lstick_down` moved the highlight), and a *pseudo*-focus —
  posting `WM_ACTIVATE`/`WM_SETFOCUS` — does not satisfy it, so steering silently dies
  behind a dialog or another window and looks like a mouse fault. This is also true of the
  keyboard driver (known-issues.md already records the same limitation for injected keys).
- **The default moved from 48 px to 32 px.** With 0.0625 the menus ran 1.78 rows per row
  on the main menu; 0.0417 gives 1.19 there and 0.80 on MOD SETTINGS, which is as close to
  one number for three screens as the measured table allows. The press/release pulses are
  **24/24 ms** (from 40/40): a press is a guest *frame* long at minimum and the menus
  auto-repeat under a held stick at ~275 ms, so 24 ms keeps ~11× headroom while making a
  long walk arrive visibly faster.

The `ui_nav` unit target grew with the model (246 checks, `ctest`), and its pixel cases
are now written as **ratios of `UiNavStepper::kDefaultRowPixels`** rather than literals —
the first version of the suite hardcoded 20 px, which is under half a *48* px row and over
half a *32* px one, so changing the default silently recalibrated four cases.

### What the second pass does not cover

- **No teleport, and none is planned.** Per-pixel hit testing needs a guest-side hook or a
  frame readback; until one exists the pointer only ever adds travel, and the selection can
  lag the pointer by whole rows after a gesture the cap truncated.
- **HELP & OPTIONS was never measured**: the navigation attempt that was meant to measure
  it landed on the leaderboard screen, and the pitch is assumed to be on the menu side of
  the three that were.
- **The overlay and focus gates are still reasoned, not exercised** — no live ImGui
  overlay was driven in this pass either, and the pseudo-focus finding above is the one
  focus fact that *was* established, by the probe failing and the real foreground
  succeeding.
- **No committed scripted route.** As above: the harness was a session artifact, so the
  mouse is verified by hand and by the unit target, and re-verifying live means standing
  the injection harness back up.


## Mouse navigation, third pass: the highlight is measured onto the pointer (2026-09-22)

The first two passes left the mouse as *relative travel*: the driver counted the pointer's
movement and turned the rows it added up to into left-stick presses. It was reported as
"still way off and hacky" in three ways that are all the same complaint - the selection did
not sit under the cursor, the rows it was away by grew with distance (the pitch is `mouse_ui_row_fraction`
or it is nothing), and holding the pointer over an element made the selection *walk* to it,
which is what a controller does and not what a mouse does.

**The claim the first passes rested on was wrong.** "There is no frame readback" was
recorded as a fact, and `rex::ui::Presenter::CaptureGuestOutput(RawImage&)` is exactly
that: the last frame the guest handed to the presenter, as R8 G8 B8 X8, readable from the
driver. It is what `mouse_ui_probe` was already using to write thumbnails. A guest's menus
expose no list model and no hit test, but they do move their highlight, and that is enough:
**the difference between the frame before a press and the frame after it holds the
highlight twice**, once where it was and once where it went. Two rectangles, their centres
and the pitch between them - which is the row the highlight is on, in the guest's own
pixels, with no constant to be wrong.

That is the whole design, and every part of it was measured against the running game
rather than assumed:

| Question | Answer, as measured |
| --- | --- |
| Where is the highlight? | The two bands of the difference between the frame before a press and the frame after it, paired by height, columns and the row grid ([src/input/nav_detect.h](../../src/input/nav_detect.h)) |
| What is a row, in guest pixels? | Main menu **25.4** (27 client), HELP & OPTIONS **53**, AUDIO/VIDEO screens **56**, from the distance between the two band centres. Band *centres*, not tops: two labels of different heights put the tops half a height-difference apart, which is what read as 25 where 27 was expected |
| How does a client pixel become a guest pixel? | The presenter's own letterbox: `scale = min(cw/1280, ch/720)`, centred, `offset = floor((client - content) / 2)`; 1360x768 gives scale 1.0625 and offset 1, and client 637 maps to guest 598 (`ComputeGuestImageMapping`) |
| How long is a press? | A couple of the guest's frames, with 15 ms of slack - ~50 ms - timed from the rate the guest asks for the pad state at, floored at 60 Hz. The menus auto-repeat under a held stick (~one row per 275 ms, measured by holding the keyboard's left stick for 300 ms and watching exactly one row go by), so 50 ms carries about five times the headroom |
| How long is the gap after it? | A couple more, ~50 ms: long enough that the guest's own frames read the stick as returned, short enough that a five-row hover costs half a second |
| How does it know the pitch is a pitch? | A pair twice as far apart as the pitch already measured is two steps read as one, not a new pitch: taking it would double the tolerance the pointer's row is judged by, and the hover would stop a row short while the log said it had arrived. Measured live: one hover did exactly that, 26 px short, before the rule existed |

**What the first live run got wrong, and what each fault was.**

- **A settle phase that could not settle.** Waiting for a frame to be *drawn* before the
  first press deadlocks on a menu that is not animating; a press can be measured against any
  frame that was drawn before it, so there is nothing to wait for. Removed.
- **A phase ended by the picture changing read an older press's change as its own.** On a
  static menu, only the press's own move changes anything - but the frame that carries it
  is read back a capture later, so the *next* press's phase ended on the *previous* move and
  measured it a second time: a step measured twice followed by a press that measured
  nothing, alternating. Both phases are now a fixed number of the guest's frames, which
  cannot be confused about which press a change belongs to.
- **A frame from before the last move.** After a refocus - the window minimized and
  restored, which is what the live harness does and what a user alt-tabbing away and back
  does - the newest frame the aligner held could be from before the previous hover's move,
  and the first press's difference then spanned two moves. The pitch came out doubled and
  the hover walked four rows into the end of a list that had not asked for it. The frame
  thread now hands frames over while a hover is being decided whether or not they changed,
  and a press is only made against a frame read within the last few of the guest's frames.
- **A screen that changed under a still pointer was walked through.** Clicking a row opens
  the next menu; the pointer is still over the row it clicked, which is not a row of the new
  screen. The aligner kept its target, measured the new screen's rows, and stepped four rows
  down a menu nobody had asked about. A detected screen change now blocks the aligner until
  the pointer moves - which is also what a mouse does: the pointer asked for nothing new.

**Verified live, per row, against the picture rather than the log.** The main menu's
selection marker is its label turning blue on a yellow panel, so the row it is on can be
read out of a screenshot independently of anything the driver says: for six hovers
(PLAY, LEADERBOARDS, ACHIEVEMENTS, HELP & OPTIONS, MOD SETTINGS, EXIT GAME, approached from
different rows and in both directions) the blue-label row was the pointer's row every time,
with one press per row crossed, and `H outcome=aligned ... highlight=624 target=624` agreeing
in the log. A click on HELP & OPTIONS opened that screen, and the new screen's selection
stayed where it was until the pointer moved. A second hover 3 px from the first, inside the
same row, pressed nothing at all.

The unit target grew to **621 checks** ([tests/ui_nav_tests.cpp](../../tests/ui_nav_tests.cpp)):
the detector against synthetic bands, the letterbox mapping against the presenter's own
numbers, and the aligner driven with a fake screen that moves one row per press *edge* -
which is what the guest does, and what a 300 ms hold moving exactly one row confirmed. The
fake screen doubles a press on request, which is the case that pins the doubled-pitch rule.

### What the third pass does not cover

- **Only the main menu and HELP & OPTIONS were measured live.** Their pitches are 25.4 and
  53 guest pixels; the AUDIO/VIDEO screens' 56 comes from the corpus frame pair, not from a
  live hover, and the song list - the screen the wheel existed for - was never hovered. The
  wheel is gone with this pass: the selection follows the pointer's position now, so a wheel
  has nothing to add that being over a row does not say better, and scrolling lists would
  want a different answer (a pointer held at an edge, not a wheel).
- **A screen whose rows a difference cannot read is given up on.** If a menu's highlight
  does not move when the stick does - a screen that clamps, or one whose marker is a
  full-screen animated thing - the aligner presses once per attempt, finds nothing, and stops
  until the pointer moves somewhere else. That is the correct failure, but it is a failure.
- **The overlay and focus gates are still reasoned, not exercised**, as in the passes before
  this one; the live harness refocuses the window before every hover because a background
  window is ignored by the guest, which is what the earlier pass already recorded.


## Clean-checkout smoke test (2026-09-27 to 2026-09-28)

The release-readiness goal is another authorized developer following
[README.md](../../README.md) from a *clean checkout* to the acceptance run. Every run
in this log until now used this machine's long-lived tree - which carries a populated
`generated/`, a working `CMakeCache.txt`, and the local `rb_blitz.toml` - so the goal
had never actually been exercised. This pass did it: `git clone --recurse-submodules`
of `main` at `576b493` into `<smoke>\rb-blitz-clean`, 24
submodules initialised, the dump copied to `<clone>/game` (1.1 GB, 31 files, so the
fingerprint gate passes), and the documented route run from there.

Status: complete. The four blockers below are fixed in `b75fa73`; the Debug-only abort
is recorded as B-013 and left open.

### What a fresh checkout could not do

Each of these was invisible in the existing tree, and each stopped the documented
route (or made it misreport) on a cloned one.

- **`repair_flat_symlinks.ps1` exited 1 on the first run.** It works the 26 mode-120000
  entries a *fully initialised* `--recurse-submodules` clone has (this machine's
  long-lived tree has 16, because it has MoltenVK unchecked - which is why
  [build-and-run.md](../tech-guides/build-and-run.md) §0 quoted 16, and why that number moved with
  this pass); 18 of them are the libmspack/o1heap links the build needs and are repaired
  by copying the link target's content over the stub. The other eight are not build
  inputs: one links to a *directory* (MoltenVK's `MoltenVK/include/MoltenVK` ->
  `../MoltenVK/API`) and seven link into MoltenVK's `External/` and `Package/` trees,
  which that submodule's own scripts fetch and which no target on this host compiles. The
  script treated all eight as "link target missing" and exited 1, which is a hard stop for
  a reader following README. It now separates the three cases - repaired file, directory
  link, target the submodule does not track - and only a target the submodule *does* track
  and that is absent still fails, because that one really does mean an incomplete
  checkout. A healthy full clone prints `content already correct : 18`,
  `directory links (skip) : 1`, `external targets (skip) : 7`,
  `not repairable          : 0`, exit 0; the long-lived tree prints `16 / 0 / 0 / 0`
  and exit 0, unchanged.

- **The first build linked `rb_blitz.exe` with no recompiled code in it.** The build
  stopped at the link with `lld-link: error: undefined symbol: _sub_821D0A18`,
  `_sub_8236C108` and `PPCImageConfig`; the log of that build contains **zero**
  occurrences of `rb_blitz_recomp`, and that is the whole story. `generated/default/sources.cmake`
  is what names the 104 partitions to CMake, and codegen writes it *during* the build,
  so a configure that ran before codegen (i.e. every clean checkout) creates no recomp
  object library at all and `rexglue_setup_target()` includes no generated sources.
  `CMAKE_CONFIGURE_DEPENDS` on the generated file does not rescue this: the property is
  accepted and has no effect for a file a custom command produces - measured, the next
  build did not re-run CMake (`Re-running CMake`: 0) and failed identically. The
  configure has to run again, and `CMakeLists.txt` now says exactly that, from a check
  that runs right after codegen and only in a configuration that predates the generated
  sources (that build stops at `[10/14]`, before compiling anything, with the two
  commands to run). README and [build-and-run.md](../tech-guides/build-and-run.md) §2, under "The first build on a tree that has never run codegen", document the
  second pass. The second configure+build is incremental and produced a working
  executable; the other preset needs no second pass, because codegen has run by then.

- **The harnesses had no input path.** `acceptance_song.ps1` injects every key through
  the MnK controller emulation, which is off unless `mnk_mode` is set - and the only
  place it was set is the gitignored `out/build/<preset>/rb_blitz.toml`. On the clone,
  A at the title screen did nothing: the OCR after the press read `BLITZ PRESS A TO
  START` unchanged, while the same build with `--mnk_mode=1` on the command line opened
  the "Cannot connect to Rock Central" dialog. `acceptance_song.ps1`,
  `acceptance_persistence.ps1`, `measure_pacing_input.ps1` and `audit_ark_reads.ps1 -Actions`
  now pass the flag themselves.

- **The song envelope was read from a log level the clone did not have.** With input
  fixed, the first clean-checkout run reported `Playing: false` for a song that had
  played: the results screen named THESE DAYS and `Boot`, `SongList`, `Results`,
  `SongSeen`, `Clean` were all true, but the run waited 600 s for a playback envelope
  that was never in the log (6 KB, zero `XMPSetPlaybackController` lines). The marker is
  a `REXKRNL_DEBUG` line - `[debug] [krnl]` - and per-category levels exist only in the
  toml (`ParseCategoryLevelsFromConfig` reads `[log.levels]` from `<exe>.toml`), so a
  command line can only raise the *global* level. Measured on a probe: with
  `--log_level=debug` the marker appears, and the run's log grows at ~40 KB/s, of which
  the marker's own category contributes 30 lines against 31,937 `apu` debug lines - the
  chatter the local profile switches off with `apu = "off"`, which is the same class of
  hidden dependency. `acceptance_song.ps1` now passes `--log_level=debug`,
  `--log_flush_interval=1` (so the file trails the guest by a second rather than by the
  whole run) and `--log_max_file_size_mb=100` (the 5 MB default rotates twice inside one
  song, and the harness's pair bookkeeping reads one file).

### The smoke test itself

| Step | Result |
| --- | --- |
| Clean clone, 24 submodules, dump in place | ok, `git status` empty |
| `repair_flat_symlinks.ps1` | exit 0 after the fix; 18 already correct, 1 directory link, 7 external, 0 unrepairable |
| `apply_sdk_patches.ps1` | 6 patches, 16 files patched, 0 UNEXPECTED, 0 untracked |
| Release configure | 210.2 s (SDK from source); codegen `215 written` in 152.5 s |
| Release build | stops once at the codegen check by design; the second pass links `rb_blitz.exe` |
| Release `ctest` | 6/6, 1.47 s |
| Debug configure + build | 899 steps, exit 0, no second pass needed |
| Debug `ctest` | 6/6, 12.19 s |
| `acceptance_song.ps1 -Runs 3` (Release) | **launch-to-results 3 / 3** |
| Debug route | aborts at the SDK assert B-013, after the title screen |

The three Release runs are the shape the 2026-09-20 runs had: envelopes
`17:40:30 -> 17:45:45`, `17:46:54 -> 17:52:09` and `17:53:18 -> 17:58:33`, each
**315 s** (the earlier runs measured 315/317/317 s), each rejecting a 5 s preview pair
as the song list rather than the song, no `[FATAL]`, a clean window close and the
title's own `Title terminated` marker. Run logs are ~13.5 MB each, one file per run.

Two more runs of it: once against `3809171` (the commit that records this pass) after
re-resetting the same clone - `launch-to-results 1 / 1`, envelope
`18:10:46 -> 18:16:01`, again 315 s - and once against the long-lived tree, which the
changes here do not disturb: configure and build clean, `ctest` 6/6, and no
codegen-check step at all, because that tree has the generated sources already.

**Both presets in one tree do not collide.** The SDK writes both configurations into
`rexglue-sdk/out/win-amd64`, which looked like a hazard for the item's "one clean tree";
it is not, because Debug artifacts are `d`-suffixed (`rexruntimed.dll`, `rexglued.exe`).
Checked by hashing the Release `rb_blitz.exe` and its two DLL copies before the Debug
build and after it: unchanged.

### B-013: the Debug preset aborts the guest flow on an SDK assert

- Status: **resolved** (2026-09-29, patch 0007 - see "The Debug preset's assert policy"
  below); open when this pass recorded it. Symptom: on the first A at the title screen,
  while the guest is
  enumerating content (`XamContentAggregateCreateEnumerator` is the last line the log
  reaches), a Debug runtime dialog appears -
  `MICROSOFT VISUAL C++ RUNTIME LIBRARY ASSERTION FAILED! ... REXRUNTIMED.DLL ... File:
  .../xam_info.cpp Line: 297 Expression: unk == 0` - and the route cannot continue.
- Where: `XamAlloc_entry`'s `assert_true(unk == 0)`. The parameter is unused by the
  implementation (`SystemHeapAlloc(size)` is all that happens), so in Release - where
  the assert is compiled out - the same route completes; the assert is Debug-only
  strictness, not a behavioural difference the title depends on.
- Not fixed here, deliberately: the fix is a policy choice (relax guest-parameter
  asserts in Debug, or declare Debug a build/test-only preset and keep acceptance on
  Release), and there is no evidence yet that this is the only one. Release runs the
  route with every assert compiled out, so a Debug run stops at the *first* assert it
  meets instead of showing there are no others.

### What this pass does not cover

- **The Debug preset has not been shown to complete the route** - it aborts at B-013,
  which is why the acceptance evidence above is Release. (With patch 0007 it does; the
  entry at the end of this log is the run.)
- **RelWithDebInfo was not built.** The item names Debug and Release.
- **Ultimate is untouched** - it needs an installed payload
  ([ultimate-compat.md](../tech-guides/ultimate-compat.md) §7, §10).
- **The clone's game data is a copy of this machine's dump**, not a second dump, and
  `--game_data_root` was the copy throughout.
- **Machine-local step that the clone needed:** this scratch volume is exFAT and records
  no ownership, so `git` refuses the tree ("dubious ownership") until `safe.directory`
  covers it. That is why the four blockers above were never seen before - every earlier
  run inherited this machine's own settings.

## Freezing the toolchain (2026-09-28)

The last entry's opposite number: the game dump has been recorded and enforced since
bring-up, while "which compiler does this build work with" lived in exactly one file -
`out\build\win-amd64-release\CMakeCache.txt`, whose `CMAKE_CXX_COMPILER`,
`CMAKE_MAKE_PROGRAM` and `CMAKE_COMMAND` are absolute paths on this machine and are
re-created, differently, by every clone. The machine that follows README has none of
that knowledge, which is the same shape of problem B-001/B-010 had and the same answer:
put the record in the repository and check it.

Status: complete.

The values recorded are the ones the clean-checkout acceptance run of the previous entry
was made with (three runs, `launch-to-results 3 / 3`, a 315 s envelope each) rather than a
new claim, which is deliberate: `config/toolchain.toml` says "this is what was accepted",
and on its first day that statement is backed by a run that already exists.

### What the record is

- [config/toolchain.toml](../../config/toolchain.toml) - the frozen set, with the SDK
  commit, clang, CMake, Ninja, the MSVC toolset and the Windows SDK. Every component
  carries the version *and* the path it was measured at, because the paths are what
  `CMakeCache.txt` used to be the only record of; the check compares versions and only
  reports paths, since the same version lives somewhere else on the next machine.
- [src/util/toolchain_pin.h](../../src/util/toolchain_pin.h) /
  [.cpp](../../src/util/toolchain_pin.cpp) - the parser and the comparison, SDK-free, so
  [tests/toolchain_tests.cpp](../../tests/toolchain_tests.cpp) covers it without a
  build: **136 checks** over the parse, the version ordering, the verdicts and the
  fatal policy.
- [tools/toolchain_check.cpp](../../tools/toolchain_check.cpp) - the probe and the
  report, built as `rb_blitz_toolchain`; `--check` is the build gate, `--emit-header`
  writes the stamp a binary logs at boot.
- [docs/tech-guides/toolchain.md](../tech-guides/toolchain.md) - the prose half: what is frozen, why each
  component is in the set, what each verdict does to a build, what is deliberately not
  covered, and how to change the record.

### What it does to a build

The gate runs before codegen, next to the game-data gate, on every build:

```text
[0/3] Checking the toolchain against config/toolchain.toml
toolchain  rexglue-sdk c94f5eb, clang 23.1.1, CMake 4.4.3, Ninja 1.13.2, MSVC toolset 14.44.35207, Windows SDK 10.0.26100.0  (config/toolchain.toml)
ok        rexglue-sdk     c94f5eb           nightly-20260826-f5337cdc-2-gc94f5eb
ok        clang           23.1.1            C:\Program Files\LLVM\bin\clang++.exe
ok        CMake           4.4.3             C:\Program Files\CMake\bin\cmake.exe
ok        Ninja           1.13.2            …\WinGet\Packages\Ninja-build.Ninja_…\ninja.exe
ok        MSVC toolset    14.44.35207       from the compiler's include roots
ok        Windows SDK     10.0.26100.0      from the compiler's include roots
ok         the frozen toolchain
```

and the machine's own toolchain is in the log of every run, between the build identity
and the game data identity:

```text
boot identity: build: rexglue-v0.10.0.0-dev.unknown-win-amd64-Release@20260928_1827
toolchain: rexglue-sdk c94f5eb, clang 23.1.1, CMake 4.4.3, Ninja 1.13.2, MSVC toolset 14.44.35207, Windows SDK 10.0.26100.0 (frozen set)
game data identity: Rock Band Blitz 0.0.0.2 (9023488 bytes, sha256 e2195d62…84bb)
```

The measured behaviour of the switch, with a pin file changed under it rather than the
machine (the tool takes `--pin`, so the policies are testable without touching a real
one):

| Change | Report | Exit |
| --- | --- | --- |
| Ninja `1.13.2` -> `1.14.0`, no minimum recorded | `different  Ninja  1.13.2  frozen 1.14.0` | 0, builds |
| CMake minimum raised above the machine's `4.4.3` | `too old  CMake  4.4.3  needs 5.0 or newer` | 1, stops |
| the same, with `--allow-other-toolchain` | the same line | 0 |
| the Ninja difference, with `--strict` | the same line | 1 |
| SDK `commit` -> another revision | `different  rexglue-sdk  c94f5eb  frozen f5337cd` | 1, stops |
| no `schema_version` in the record | `no schema_version at the top of the file` | 2 |

The SDK commit and a below-minimum version are fatal by construction; everything else is
reported and builds, because the frozen set is what the last acceptance run was measured
with, not a wall in front of the next developer. `-DRBBLITZ_STRICT_TOOLCHAIN=ON` and
`-DRBBLITZ_ALLOW_OTHER_TOOLCHAIN=ON` are the two directions of that, named in the report
so a build that refuses or accepts is not a mystery.

One bug worth recording, because it is the kind that hides: the first version of the
probe ran the compiler through `popen`, which hands the command to `cmd /c`, and cmd
strips the first and last quote of a command line that begins with one - so
`"C:\Program Files\LLVM\bin\clang++.exe" -v … 2>&1` reached cmd as an unquoted path and
the probe silently returned the *preprocessed source* instead of the banner. The
compiler then reported `unknown` with a plausible-looking path next to it, and the stamp
said `(frozen set)` for a set it had not measured. Both are fixed - the command is
wrapped in a second pair of quotes, an unmeasured component is now marked `unknown` in
the stamp as well as the report - and the test suite pins the second one.

### What this does not cover

- **The installer's toolchain.** Inno Setup 6 and PowerShell 5.1 are not in the record.
  The item's scope is the build that produces the payload, not the packaging step.
- **Platforms other than `win-amd64`.** The linux and mac presets exist; the record is
  one platform's, and on another host the check can only report, not judge.
- **Reproducibility in the byte-for-byte sense.** The stamp names the toolchain; nothing
  pins build ids or timestamps.
- **A machine that cannot probe.** An `unknown` component is reported, not fatal, so a
  box with no clang on `PATH` gets its failure from the build itself - and the record
  says what was expected.

## The runtime half of the wrong-data check (2026-09-28)

The release-readiness item beside the toolchain one, and the last piece of the game-data
fingerprint feature that was argued rather than measured. The check has two halves and
they are meant to disagree:

- the **build** half fails closed: [tools/fingerprint_check.cpp](../../tools/fingerprint_check.cpp)
  runs as a gate before codegen and refuses to recompile against a dump other than the one
  [config/game_fingerprints.toml](../../config/game_fingerprints.toml) records (exit 1;
  `-DRBBLITZ_ALLOW_MODIFIED_GAME_DATA=ON` relaxes it to a warning).
- the **runtime** half warns and continues: `RbBlitzApp::LogBootIdentity()` logs which
  revision the running executable was actually booted against and returns, because
  pointing a built binary at another `game/` tree is a supported way to run.

Status: complete — [scripts/acceptance/acceptance_wrong_data.ps1](../../scripts/acceptance/acceptance_wrong_data.ps1),
three cases, **3/3** in this repository's tree and in the clean clone, exit 0 both times.

The bring-up entry for the fingerprints ended with "**Deliberately not demonstrated**", on
the reasoning that exercising the runtime path "needs a genuinely different `default.xex`,
and a modified copy does not load, so `OnPostLoadXexImage` never runs". That is true of one
kind of modified copy and false of the kind that matters: a *truncated* image is one the
loader cannot get through, while a valid image whose content differs loads exactly like the
recorded one. The payload's own `default.xex` — the same 9,023,488 bytes, sha256
`390e0ae0…`, 12 bytes of code different ([ultimate-compat.md](../tech-guides/ultimate-compat.md) §3) —
is the realistic instance of the second kind, and it is what a root holds when the mod's
files were copied *over* the dump rather than staged at `game/ultimate`, a layout the same
doc names as supported. So the MODIFIED path does have a live capture, and this is it.

### The three outcomes, captured

Each case swaps `game\default.xex` for one image, boots the built binary with
`--game_data_root` on that root — vanilla, `--ultimate_mode=0`, so the identity line is the
only variable — waits for the title screen, closes the window and reads the run's log. The
build gate's verdict on the same file is taken first, which is the contrast the table is
about:

| Case | Image | Build half (gate) | Runtime half (boot) |
| --- | --- | --- | --- |
| `retail` | the recorded image, sha256 `e2195d62…` | `ok  entrypoint  default.xex  9023488 bytes  sha256 e2195d62…` — exit 0 | `game data identity: Rock Band Blitz 0.0.0.2 (9023488 bytes, sha256 e2195d62…)`, title screen, clean close |
| `payload` | the payload's image, same size, sha256 `390e0ae0…` | `HASH MISMATCH  entrypoint  default.xex  9023488 bytes  sha256 390e0ae0… (expected e2195d62…)` — exit 1 | `MODIFIED` + `expected:`, **then the title screen and a clean close** |
| `truncated` | the first 1 MiB of the recorded image, sha256 `dbebf8bc…` | `SIZE MISMATCH  entrypoint  default.xex  size 1048576 (expected 9023488)` — exit 1 | no `game data identity` line at all; the process ends with `-1073741819` |

The whole of the warn-and-continue, verbatim (18:54:25.969–26.066; the `ultimate: off` line
between the two is the vanilla switch doing its job):

```text
[info] [core] [t20316] boot identity: build: rexglue-v0.10.0.0-dev.unknown-win-amd64-Release@20260928_1827
[info] [core] [t20316] toolchain: rexglue-sdk c94f5eb, clang 23.1.1, CMake 4.4.3, Ninja 1.13.2, MSVC toolset 14.44.35207, Windows SDK 10.0.26100.0 (frozen set)
[warning] [core] [t20316] game data identity: MODIFIED - <checkout>\game\default.xex is 9023488 bytes, sha256 390e0ae089e775a899c166c6125d0daf5f6b905ab53ce54e7638d5fb5679928c
[warning] [core] [t20316]   expected: 9023488 bytes, sha256 e2195d6241d423197df31a84666a8d658cb7999521332f40c69f99f5d36e84bb (config/game_fingerprints.toml, see docs/tech-guides/ultimate-compat.md)
[info] [core] [t20316] ultimate: off, booting the retail game data
```

and the same two lines in their recorded form (18:54:09.039, the `retail` case):

```text
[info] [core] [t21596] game data identity: Rock Band Blitz 0.0.0.2 (9023488 bytes, sha256 e2195d6241d423197df31a84666a8d658cb7999521332f40c69f99f5d36e84bb)
```

The warning is not a decision, and the payload case is where that is visible: nothing else
about the run changed. It reached `PRESS … TO START` (Windows OCR read `TO START` off the
captured frame), closed on `CloseMainWindow()` with exit 0, wrote
`Title terminated; hard-exiting process.` as its last line, and logged no `[FATAL]` in
583 KB of debug log. The recorded case is the same 585 KB and the same clean close.

### The boundary: where the check cannot look

The truncation is the interesting case, not a third behaviour. `LogBootIdentity()` is called
from `OnPostLoadXexImage()`, so by the time the check runs the image has already been loaded
and the check can only ever see a file the loader accepted. The truncated boot proves it
from the other side — the last line it writes is the loader's own, with nothing after it:

```text
[debug] [sys] [t13452] Loading XEX image: game:\default.xex
```

then exit `-1073741819` (`0xC0000005`, an access violation inside the SDK's XEX load path)
with no `[FATAL]`, no dialog, and no identity line. Two consequences worth keeping:

- the check's `cannot read` branch (warn, then return) is unreachable in a real boot: an
  image the process cannot read never gets as far as the check. It stays covered by
  `tests/fingerprint_tests.cpp`, and the acceptance script asserts the branch never fires.
- a corrupt dump is diagnosed by the build gate or not at all. That is **B-014** in
  [known-issues.md](../reference/known-issues.md), left open with its two options — pre-validate the
  XEX header in the `patches/rexglue-sdk/` lane so the failure is a sentence, or accept that
  this is the loader's failure — rather than fixed inside a capture task. *(Both options were
  weighed on 2026-09-29 and the first was taken: patch 0008, "How a corrupt `default.xex`
  fails" below, which is where the truncated case's outcome changed.)*

### How it is captured

```powershell
cd <checkout>
.\scripts\acceptance\acceptance_wrong_data.ps1
```

The script edits `<GameRoot>\default.xex` in place — that is the mechanism, since the check
reacts to the image the root actually holds — and puts it back from
`out/m5-wrong-data/default.xex.retail` in a `finally`, verifying the digest afterwards. A run
that dies hard enough to skip the restore leaves a root whose image no longer matches the
record, so the next run refuses to start and names the command (`-Restore`) that puts it
back. Per case it writes `<case>.log`, `<case>.png`, `<case>-gate.txt` and a row in
`summary.json`, prints the verdict table above, and exits non-zero unless every executed case
behaved as recorded; the `payload` case is reported as skipped where no payload is staged.

Three things the first version of the script got wrong, kept here because they are the kind
that hide: PowerShell 5.1 turns a *failing* native command's stderr into an error record,
which `$ErrorActionPreference = "Stop"` raises as a terminating error, so the gate is invoked
with the expectation relaxed; `Get-Content` returns strings wearing the provider's note
properties (`PSPath`, `ReadCount`), which is all a JSON dump of the verdict line turns into;
and the identity line's regex has to allow the recorded form's parentheses as well as the
`MODIFIED` form's "is N bytes", or the recorded case "passes" with `-` where its digest
should be.

### What this does not cover

- **Other revisions.** One different image is captured. Another dump, or a re-dump, takes the
  same branch with different numbers; nothing here claims a guest behaviour difference, only
  that the boot continues.
- **The other two roles.** `--all` (the `.hdr` and the 361 MB `.ark`) is out of scope: the
  entrypoint is what codegen and every address-based patch are guarded against.
- **A fix for the corrupt-image crash.** B-014, deliberately — taken the next day as
  [patch 0008](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0008-xex-image-bounds-checks.patch) ("How a corrupt
  `default.xex` fails" below), which is what added the `truncated`, `short` and `empty` cases
  to this script.
- **Anything past the title screen.** The payload-image boot was stopped at the title screen
  and closed. Whether the guest would go on into a song against that root is a different
  experiment, and the script asserts only what it observed.

## Auditing the distributable (2026-09-28)

The last release-readiness item, and the first one whose subject is not the game but the
thing that leaves this machine. The claim to establish is a negative: no retail data, no
symbol taken from a proprietary database, no credential and no machine-specific path
reaches the installer payload or a packaged build. A negative claim is only worth the check
behind it, so the deliverable is a check that can fail -
[scripts/setup/audit_distributable.ps1](../../scripts/setup/audit_distributable.ps1) - and it did fail,
on the third of those four questions.

Status: complete. Seven checks, 7/7 pass on the payload this tree builds, exit 0, with the
finding below fixed rather than argued away.

What the installer places is a short list and the audit reads it from the packer rather than
restating it: [`installer/tools/make_payload.ps1`](../../installer/tools/make_payload.ps1)
copies `rb_blitz.exe`, the two SDK DLLs it loads (`rexruntime.dll`, `rexgpu-xenos.dll`) and
the four Visual C++ runtime DLLs the three import, plus `payload-manifest.toml` with their
sizes and digests. 7 files, 50.2 MiB. Nothing else is quoted from the build tree, the game
data is always the user's own, and the Ultimate mod is downloaded from its own release.

### The finding: the build machine's path was in the payload

Every `REXLOG_*` and `REX_ASSERT` macro expands to a `__FILE__` literal, and the compiler was
invoked with absolute paths, so each file that logs anything wrote its own path into the
binary's string table:

```text
rb_blitz.exe      8 hits    .../rb-blitz-xenon-recomp/src/hooks/dlc.cpp, .../src/rb_blitz_app.h,
                            .../generated/default/rb_blitz_pch.h
rexruntime.dll    122 hits  the same checkout prefix, in the SDK's own strings
rexgpu-xenos.dll  18 hits   ditto
```

`<checkout>/...` is not a credential and not game data, but
it is exactly what the item asks about, and it was in the product. The fix is the compiler's
own mapping, and where it sits is the whole point of it:

```cmake
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
    add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}=.")
endif()
```

It is *before* `include(generated/rexglue.cmake)`, which `add_subdirectory()`s the SDK: a
directory property is inherited by subdirectories added after it, so the SDK's libraries get
the mapping too. A fix that only covered `src/` would have left 140 of the 148 hits. After a
full rebuild the same scan reports 0, 0 and 0, and a log line that used to name a disk now
says `./src/hooks/dlc.cpp`. MSVC is not covered by the flag (`/pathmap` covers debug info,
`/d1trimfile` the literal, and nothing here builds the game with it) - which is why the audit,
not the flag, is the guarantee.

### The check, and proof that it can fail

Seven checks, each with a file of evidence in `out/distributable-audit/`: the payload
allow-list and its manifest, the game fingerprints (`config/game_fingerprints.toml`, by size
and digest, by extension, by container magic, and by whether the recorded dump's own first or
last 4 KiB appear in a binary), the mod fingerprints, credentials, symbol tables, machine
paths, and `git ls-files`. The verdict of the run this entry records:

```text
inventory    PASS   8 files, allow-list exactly, manifest agrees
retail-data  PASS   no game data in the payload (3 fingerprints, extension and magic checked)
mod-data     PASS   no Rock Band Blitz Ultimate content in the payload (3 fingerprints, extension and magic checked)
credentials  PASS   no secret-shaped string in 15 scanned files; 3 word-level note(s)
symbols      PASS   no symbol table and no .debug section in the payload binaries
machine-paths PASS   no build-machine path in 15 shipped files; 15 note(s)
tracked-tree PASS   113 tracked files, none of them game data or a binary
```

A check that has never gone red is a hope, so the two failures that matter were reproduced
against a copy of the payload: a checkout path appended to `rexgpu-xenos.dll` and the
recorded dump's first 4 KiB appended to `rexruntime.dll`, with the manifest's size and digest
corrected for both so the inventory check still passes. `retail-data` and `machine-paths` both
fail, the other five pass, exit 1.

### What is not a finding

Fifteen paths stay in the payload and are reported as notes rather than failures, none of them
this machine's: `D:\a\_work\1\s\binaries\…` in the four Microsoft CRT DLLs (Microsoft's own
CI path), `C:\Windows\Fonts\msgothic.ttc` and `C:/Windows/USB_Vibration` in `rexruntime.dll`
(the font and XInput device paths the SDK looks for), and
`C:\Coding\Is\issrc-build\Components\ChaCha20.pas` in each setup executable (Inno Setup's own
path, inside ISCC's compiled script). The first version of the generic sweep also flagged
`https://` inside URLs and guest device paths like `e:\default.xex`; tightening it to
two-segment, character-classed paths took the note count from 88 to 15 and left the signal
visible.

Two more things are recorded as deliberate, not defects: the build stamp's timestamp
(`…@20260928_1827`, which is what a bug report needs) and the console's own XEX key inside
`rexruntime.dll` - the emulated console has to read the user's dump, the constant is public in
every Xenia-derived runtime, and the project keeps exactly one copy: `scripts/xex/decrypt_xex.py`
reads it out of the SDK source rather than carrying a second one. All seven payload PEs
report `PointerToSymbolTable: 0x0` and no `.debug` section, so no name travels as a symbol at
all.

### Verification (all 2026-09-28)

- A full Release rebuild after the flag (904 steps) and a refreshed distributable:
  `installer\out\dist\RockBandBlitzSetup-0.1.0.exe`, 15,181,458 bytes, sha256
  `248e28cf…c735`, recording commit `0324493`. The installer's own suite passes, and the helper
  and `pins.iss` were scanned too: no machine path in either.
- `ctest` 7/7 in the rebuilt tree, and one launch acceptance run
  (`acceptance_launches.ps1 -Runs 1 -BootWaitSec 40`): alive at the end, no `[FATAL]`, clean
  close. The flag changes strings, and this is what says it changed nothing else.
- The audit report itself is the evidence for the seven checks; the negative control above is
  the evidence that it is a check.

### What this does not cover

- **The setup executable's interior.** Inno Setup compresses what it embeds, so the exe is
  scanned as a file. The payload inside it is the one the audit read - the setup exe is a
  function of that directory - and neither the zip nor the exe is byte-reproducible across
  machines, so a release publishes the checksum its own build printed.
- **The install-time download.** The pinned Ultimate URL and its SHA-256 are in
  `config/pins.toml`; the upstream artefact is not ours to vouch for.
- **Any toolchain other than clang.** `-ffile-prefix-map` is clang's and GCC's; an MSVC build
  is audited, not fixed.
- **Legal questions.** Redistribution is decided by the borrowing rules in
  [rb3-references.md](../reference/rb3-references.md) §9 and its provenance table, not by a string scan.
  The audit's claim is narrower: nothing *unintended* is in the payload.

## The Debug preset's assert policy (2026-09-29)

The clean-checkout smoke test left one item open deliberately: the Debug preset builds, links
and passes its host tests, but its guest flow stops on an SDK assert at the first A on the title
screen, so every acceptance run was a Release run. It was recorded as a policy choice rather
than a bug - relax the guest-parameter asserts in Debug, or declare Debug a build/test-only
preset - and the choice was missing the one thing it needed: what the guest actually passes
there.

Status: complete. Decided for **relaxing the over-strict assert**, as
[patches/rexglue-sdk/0007](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0007-xamalloc-heap-flag-word.patch). The
Debug preset now walks the same offline route Release does.

### What the assert was actually rejecting

`XamAlloc_entry` asserts that its first parameter is zero and then never reads it -
`SystemHeapAlloc(size)` is the whole implementation - and the name it had (`unk`) is what made
that look defensible. It is not an unknown parameter; it is XAM's **heap-flag word**, and
upstream Xenia Canary has since implemented it: `XamAllocImpl(uint32_t flags, uint32_t size, …)`
names bit `0x00100000` ("HEAP_ZERO_memory used unless this flag"), reports the top four bits as
a heap selector, and then allocates from the system heap without acting on any of it. A
temporary probe in the same function - one `REXKRNL_INFO` line, removed again before the run
below - recorded the call the assert used to abort:

```text
[info] [krnl] [t26980] XamAlloc probe: flags=0x10000000 size=48 out=0x7018f240
```

three times in a row, on the content enumeration that follows the first A at the title screen
(`XamContentAggregateCreateEnumerator` is the last line the aborted log reached). The value is
the heap-selector nibble, not the zeroing bit. So the assert was refusing the title's ordinary
call, and it could only refuse it where asserts are compiled in: a Release build has never
executed that comparison, which is why the route completes there, and why nothing in the game
depends on the flag word being honoured.

### The decision

Relax, not "Debug is build/test-only". The deciding argument is the one the ground rules ask
for - the change is generically right rather than title-specific. A parameter the implementation
never reads is not something a Debug build can validate: the assert cannot catch a wrong call,
only make the caller's flags stricter than the implementation is, and Canary's `flags` spelling
is the upstream statement that this parameter is a flag word. The alternative would have left
the Debug preset unable to run the game, which is the one thing a recomp port wants Debug for.
The cost is one SDK file, in the lane the diagnostics patches already use.

### Verification (all 2026-09-29)

- **Debug builds and its tests pass.** `cmake --preset win-amd64-debug` and
  `cmake --build --preset win-amd64-debug`: 907 steps, exit 0, 18:46:16 -> 18:55:24 (the first
  Debug configure of *this* tree - the smoke test's Debug build was the clone's). `ctest` in
  `out/build/win-amd64-debug`: 7/7, 12.14 s.
- **Debug walks the route.** `acceptance_song.ps1 -Runs 1 -BuildDir out/build/win-amd64-debug
  -OutDir out/m5-acceptance-debug`: **launch-to-results 1 / 1**, playback envelope
  18:57:16 -> 19:02:46 (**330 s**), the results screen names THESE DAYS, no `[FATAL]`, clean
  window close, one 14 MB log. The run raised the budgets (`-BootTimeoutSec 300
  -SongTimeoutSec 1800`) as a precaution against Debug being slow; measured, 330 s would have
  fitted the default 600 s.
- **Release is unchanged.** Incremental rebuild after the patch (10 steps), `ctest` 7/7
  (1.87 s), and `acceptance_song.ps1 -Runs 1` on the Release tree: launch-to-results 1 / 1,
  envelope 19:09:08 -> 19:14:23, **315 s** - the exact shape the recorded runs have
  (315/317/317 s).
- **The probe is not in the patch.** It was removed and the tree rebuilt; the rebuilt Debug
  binary runs past `XamContentAggregateCreateEnumerator` - the enumerator's line is 12,909 of
  that log's 18,597 lines, where the aborted run's log *ended* on it.
- **Patch mechanics.** `git apply --check --cached` applies the patch to the pinned checkout
  (exit 0), `--reverse --check` matches this work tree (exit 0), and
  `apply_sdk_patches.ps1 -Check` reports `7 patches ... 17 patched, 0 UNEXPECTED, 0 untracked`,
  exit 0.

One reading that looks like a difference and is not: the Debug run's results screen OCR reads
`THESE DAYS 400 … Base Points O Blitz Mode O Finale 400`, where the Release run of the same hour
read `7,932 … 5,182 … 1,250 … 1,500`. Two of the three 2026-09-20 Release runs read the *same*
`400` / `Base Points O` text on that screen, so it is what the OCR makes of that screen rather
than a Debug difference.

### What this does not cover

- **Only the offline route has been walked in Debug.** The SDK's remaining asserts are
  untouched, and a guest path no script visits can still stop a Debug run the way this one did.
  Release stays the acceptance configuration - it is the configuration that ships, and every
  assert is compiled out there.
- **The flag word's semantics are still unimplemented**, here and upstream: no separate XAM
  heaps and no zeroing promise. Release has ignored both since bring-up and this title does not
  notice; a title that allocates from a named heap *and* depends on the contents being zeroed
  would want Canary's treatment, not this one.
- **RelWithDebInfo was still not built.** The smoke test's note stands.

## How a corrupt `default.xex` fails (2026-09-29)

The wrong-data capture of 2026-09-28 left one item open deliberately (B-014): the runtime
identity check runs in `OnPostLoadXexImage`, so it only ever sees an image the XEX loader
accepted, and a truncated copy - the first 1 MiB of the recorded image - ended the process with
`0xC0000005` inside the load path, the loader's own `Loading XEX image: game:\default.xex` as
the last line written. The build gate saw it (`SIZE MISMATCH`, exit 1); the boot said nothing.
The item was recorded as a choice: pre-validate the XEX header in the `patches/rexglue-sdk/`
lane so the failure is a sentence, or record that a corrupt image is the loader's business and
the gate is the half that covers it.

Status: complete. Decided for **the loader's half**, as
[patches/rexglue-sdk/0008](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0008-xex-image-bounds-checks.patch). A
corrupt image is now one line and a non-zero exit, at a different check per shape.

### Why the loader had to be the half

A header-only check cannot see the captured failure: the truncated image's *header* is intact -
all 12,288 bytes of it are inside the 1 MiB - and what is short is the image data behind it,
whose length is not in the header at all. The block table is what says how long that data is,
and only the loader parses it. So the choice was never "SDK lane or project lane": to catch
this failure the reader that owns the block table has to be the one that checks it, and a
project-side probe would have had to walk the XEX container itself - loader knowledge, not
Blitz knowledge.

Where it died, read out of the image rather than guessed (a throwaway parse of the header, no
build involved):

```text
header_size    : 0x3000    security_off : 0xA8    header_count : 18
file_format    : info_size=48 encryption=1 compression=1
  block[0] data=0x188000 (1605632) zero=0x8000 (32768)   data range 0x3000-0x18B000
  block[1] data=0x668000 (6717440) zero=0x8000 (32768)   data range 0x18B000-0x7F3000
  block[2] data=0x50000  (327680)  zero=0x190000         data range 0x7F3000-0x843000
  block[3] data=0x8000   (32768)   zero=0x8000           data range 0x843000-0x84B000
  block[4] data=0x50000  (327680)  zero=0                    data range 0x84B000-0x89B000
  data end 0x89B000 == the file's size;  sum(data+zero) = 0xA40000 == security_info.image_size
```

`compression_type = 1` is **basic**: five blocks whose `data_size`s tile the file from
`header_size` (0x3000) to its end (0x89B000). `ReadImageBasicCompressed` walks each block for
its `data_size` bytes with no bound but its own loop, so with only 1 MiB of the file present,
block 0's 1,605,632 bytes run 0x8B000 bytes past the end of the mapping, and the first AES
block read past it is the access violation. The same class of unbounded read sits behind the
header size, the optional-header table, the security info's page descriptors and the file
format info, each a number the file itself supplies.

### The decision

The loader's half, as patch 0008. `CheckXexImage()` runs in `XexModule::Load` before the header
is even copied, and checks every offset and length the header supplies against the image's own
length - the header size, the optional-header table, the security info and its page
descriptors, the file format info, and for a basic-compressed image the block table summed
against the data region - while `UserModule::LoadFromMemory` refuses a file too short to hold a
signature and `LoadFromFile` names one it cannot map. It is a check on the container's
arithmetic, not a signature check on the image: an image whose bytes are wrong while its
lengths add up still only warns and boots, which is the `payload` case this script has always
captured.

Rejected: recording the crash as the loader's business. The gate does cover the build, but the
runtime root is the one a launcher can point anywhere (`--game_data_root`), and "the process
dies silently" is not a diagnosis - it is the shape of report this project keeps turning into a
sentence. The cost is one patch, in the lane the other seven already use.

### Verification (all 2026-09-29, Release `out/build/win-amd64-release`)

- **The captured failure is now a sentence.** `acceptance_wrong_data.ps1`: 5 executed, **5
  passed, 0 failed**, every refusal asserted with the numbers this script reads out of the
  image it built (the header size comes from the file, not a constant):

```text
retail   : gate 0  identity recorded    boot title   exit 0  -> pass
            gate: ok entrypoint default.xex 9023488 bytes sha256 e2195d62…84bb
payload  : gate 1  identity MODIFIED    boot title   exit 0  -> pass
            gate: HASH MISMATCH entrypoint default.xex 9023488 bytes sha256 390e0ae0…928c (expected e2195d62…84bb)
truncated: gate 1  identity none        boot refused exit -1073740940  -> pass
            gate: SIZE MISMATCH entrypoint default.xex size 1048576 (expected 9023488)
            refusal: Refusing damaged XEX image \Device\Harddisk0\Partition1\default.xex: its block table describes 9011200 bytes of image data, the image holds 1036288 after its 12288-byte header
short    : gate 1  identity none        boot refused exit -1073740940  -> pass
            gate: SIZE MISMATCH entrypoint default.xex size 2048 (expected 9023488)
            refusal: Refusing damaged XEX image \Device\Harddisk0\Partition1\default.xex: its header claims 12288 bytes, the image holds 2048
empty    : gate 1  identity none        boot refused exit -1073740940  -> pass
            gate: SIZE MISMATCH entrypoint default.xex size 0 (expected 9023488)
            refusal: Failed to map \Device\Harddisk0\Partition1\default.xex (0 bytes) for module game:\default.xex

cases: 5 executed, 5 passed, 0 failed, 0 skipped - evidence in out/m5-wrong-data
```

  The script was extended for this: the corrupt cases wait on the refusal in the log rather
  than on a title screen they can never reach, and each one's refusal is matched against its
  own shape with the numbers checked against the image (`truncated`: the table's total exceeds
  what the file holds after its header; `short`: the header's claim exceeds the file;
  `empty`: the map failure). Two more shapes were probed by hand and are *not* cases: 3 bytes
  reads `Refusing to load \Device\…\default.xex: the image is 3 bytes, too short to hold a
  module signature` (status `C000000D`), which is the same patch's other half - the module
  loader's length guard.

- **The regression half did not move.** In the same table, `retail` reached the title screen
  with the recorded identity line and closed clean (exit 0), and `payload` - the Ultimate
  payload's own image, a valid XEX with a different digest - warned `MODIFIED`, named the
  digest it found *and* the expected one, reached the title screen and closed clean. Beyond the
  script: `acceptance_launches.ps1 -Runs 2 -BootWaitSec 40` **2 / 2**
  reached-title-and-closed-clean with no `[FATAL]`; `ctest` in the Release tree **7/7** (2.05 s);
  and `acceptance_song.ps1 -Runs 1` **launch-to-results 1 / 1**, playback envelope
  20:01:44 -> 20:06:59 (**315 s** - the shape the recorded runs have, 315/317/317 s), the
  results screen naming THESE DAYS, no `[FATAL]`, clean window close. The whole offline route
  therefore still runs on an image the new checks passed.
- **The build gate is unchanged.** All three corrupt images exit the gate 1 with
  `SIZE MISMATCH`, and the recorded image exits 0 - the half that was already doing its job.
- **Patch mechanics.** `git apply --check --cached` applies 0008 to the pinned checkout
  (exit 0), `--reverse --check` matches this work tree (exit 0), and
  `apply_sdk_patches.ps1 -Check` reports `8 patches ... 19 patched, 0 UNEXPECTED,
  0 untracked`, exit 0.

### What this does not cover

- **Normal-compressed images.** The check that catches the captured failure works on a
  *basic*-compressed image because its block table can be summed before it is read. A
  **normal**-compressed image (`compression_type = 2`) describes its data as a chain in which
  each block names the length of the next, so there is nothing to sum up front; a truncated
  one still walks the SDK's original de-block loop and could still read past the end. Neither
  this title nor the Ultimate payload's image is that layout, and changing a loop whose
  invariants are only reachable from another title's XEX was not part of this decision.
- **The exit is still not clean.** A refused boot ends with `0xC0000374` (heap corruption)
  rather than 1, because the only code path that runs the SDK's post-`Setup` teardown is the
  failure path - a normal exit hard-exits on purpose ("Title terminated; hard-exiting
  process") - and that teardown corrupts the heap. It is not this patch: the same exit comes
  from failures patch 0008 never touches, an empty game root (`Entrypoint XEX not found`,
  documented SDK behaviour) and a file whose first four bytes are not a module magic (which
  the pristine SDK already refused with `Unknown module magic: 41414141`), both reproduced on
  2026-09-29 in this same tree. The sentence is in the log before it, which is what this item
  was about; a clean exit code would be a separate item about the teardown.
- **A download that failed part-way is the only corruption shape here.** Truncation at three
  lengths, one shape each. An image edited by hand with plausible lengths - a header that is
  wrong but self-consistent - is exactly the case this check does not claim: the identity
  warning is what reports it.

## B-006: the last forced entry goes away (2026-09-29)

Status: **resolved** - the 21 indirect-call entries are out of
[config/functions.toml](../../config/functions.toml), which now holds the three
tail-branch entries and nothing else.

### What the last address was, and what the record got wrong

B-011 recorded `0x827EC038` as a leaf "whose address is taken in data". It is taken
by nothing. Measured against the decrypted image (`scripts/xex/decrypt_xex.py`, byte for
byte what the runtime maps, checked against the live bytes B-011 quoted): no 32-bit
word anywhere in the file equals `0x827EC038` in either byte order, at any offset -
a whole-image search is **0 hits** - and a linear decode of `.text` finds no direct
branch to it either. The guest builds the address in a register (or reads it out of
a structure nothing in the image attributes to code), so no scan of the image can
mention it, and "taken in data" was a plausible reading rather than a measurement.

That is enough to explain the trap, and the gap-fill trace shows the mechanism.
`sub_827EBE08` has PDATA size 560, so its extent ends exactly at `0x827EC038`; the
region `[0x827EBE08, 0x827EC254]` splits into `[0x827EBE08, 0x827EC028)` and
`[0x827EC028, 0x827EC050)`, and the second is skipped because its start is interior
to `sub_827EBE08` - the `b 0x827EC020` at `0x827EC034` is not a "tail call" the
splitter recognises, because `0x827EC020` is an epilogue block of the same function
rather than a callable. The 24 bytes from `0x827EC038` to the next entry are claimed
by nothing, and the first indirect call into them traps.

### The first cut was wrong, and the measurement said so

The obvious rule - split a region at *every* unconditional `b` whose fall-through
word is inside no function's blocks, not only at tail calls to callables - registered
`0x827EC038` on the first try (38,450 entries, the address present), and it also
produced two `[error] Unresolved conditional branch to 0x823DD73C from 0x823DD70C`
emissions the pre-fix run does not have. The cause: it registered `0x823DD6FC` and
`0x823DD738` too - dead `b` words *inside* `sub_823DD6C0`, between blocks that one
extent owns - and a registered 4-byte function with a lower base shadows the real
owner in `FunctionGraph::getFunctionContaining`'s nearest-base lookup, so branch
sites above it classified against nothing and the two conditional branches to
`0x823DD73C` (an internal label of `sub_823DD6C0`) lost their target. The table grew
and the emitted code degraded at the same time; that is the difference between "an
address is registered" and "the graph still knows who owns an address".

### The rule that shipped (patch 0005, extended)

Each pass now keeps a merged index of what the graph claims - one span per function,
over its **extent**, because the words between a function's blocks still belong to it
- and registers the runs of words inside a code region that no span covers, when the
word in front of the run leaves control: a return, an indirect branch, or an
unconditional branch without the link bit (a `bl` falls through, so the word after a
call is not an entry on account of the call). A run whose first word is not an entry
is logged and skipped, which is what keeps the rule out of a function's
continuation. The segmentation itself is untouched, so the new rule cannot change a
boundary the splitter already found.

### Verification (all 2026-09-29, Release `out/build/win-amd64-release`)

| Check | Result |
| --- | --- |
| codegen, pre-fix tool, `config/functions.toml` trimmed to its 3 tail-branch entries | **38,438** entries, and `0x827EC038` is the only one of the 21 addresses missing - the B-011 measurement, reproduced |
| codegen, extended patch 0005, same trimmed list | **38,457** entries, all 21 registered, `registered 1722 gap functions in 3 pass(es)` (1,699 before), **0** errors, **0** warnings |
| the delta | 22 new, 4 absorbed: `0x82344F4C`, `0x82357EEC`, `0x8264C304`, `0x8277C3EC`, each a mis-split `li r3,imm; blr` epilogue fragment that is now the interior label of the function owning it, and none of the four is stored as a dword anywhere in the image, so nothing could have called it through a pointer |
| the new entries that matter | 3 of the 22 *are* stored as dwords (`0x82343A80` x8, `0x827149B8` x13, `0x8277C3C0` x1): function pointers discovery had never registered, now resolvable |
| `cmake --build --preset win-amd64-release` | exit 0, the regenerated files compiled and linked into `rb_blitz.exe` (38,842,368 bytes) |
| `ctest` (7 host targets) | 7/7 passed (1.7 s) |
| `acceptance_launches.ps1 -Runs 2 -BootWaitSec 40` | **2 / 2** reached-title-and-closed-clean, no `[FATAL]` |
| the call that used to trap | a temporary `REXLOG_INFO` in the generated body of `sub_827EC038` logged **206 calls** in one 40 s boot (thread t27832), 0 `[FATAL]`; the probe was then removed and the tree rebuilt (the regenerated output was byte-identical - `0 written, 215 unchanged`) |
| `config/functions.toml` emptied to a comment | codegen registers 23 of the historical 24 addresses by itself; the Validate phase reports `UnresolvedCall (1): 0x8243C688 from 0x8242A8DC: b 0x8243C688 from 0x8242A8DC - target not in any function`, which is why that entry stays |
| `scripts/setup/apply_sdk_patches.ps1 -Check` | 9 patches, all applied; 21 patched files, 0 UNEXPECTED, 0 untracked, exit 0 |
| codegen after the change | `Codegen summary: 0 written, 0 unchanged, 0 deleted, 1 module(s) up to date` in 0.1 s - patch 0005 now bumps `kCodegenBehaviourVersion` 2 -> 3, so every existing tree regenerates exactly once, by design |

### What this does not cover

- **A branch to an address in no function is still a build failure.** `0x8243C688`
  is registered because it is forced. Validate's `UnresolvedCall` is deliberately
  loud, and turning it into "register the target and carry on" would silently
  recompile data misread as instructions. That decision is not taken here.
- **The three tail-branch entries stay.** Two of them are found by the new rule
  today; one is not, and an entry costs nothing while it protects the address from a
  future regression in the rule.
- **No new UI or gameplay path was exercised.** The evidence is the boot to the title
  screen - the path B-011 trapped on - plus the comparator's own call count. A hole
  that only a later path reaches is still possible, and the manual fix for it is
  unchanged.
- **The rule registers dead code, not only functions.** A `blr` slab after a tail
  branch with nothing around it becomes a 4-byte function (several of the 22 are
  exactly that). It is harmless - such an address resolves to a body that returns -
  but it is not a function, and the entry count is now a little further from the
  count of functions.

## B-010's two standing limits (2026-09-30)

Status: **both closed** - patch 0002 converts the `num_format = 1` (integer) number
format as well as the fraction, and the staging copy no longer has to fit one 2 MiB
upload page.

The 2026-09-19 fix (B-010, above) converted the guest's 32-bit non-floating-point
textures to IEEE float on the CPU and left two limits in
[known-issues.md](../reference/known-issues.md): an integer texture failed to create, and the
converted texture plus its mips had to fit a single
`GraphicsUploadBufferPool::kDefaultPageSize` page (2 MiB; the largest conversion was
256 KB). This section closes both and says what is still assumed rather than measured.

### What the integer number format means, and where that was established

No run of this title has ever sampled an integer texture, so the rule could not be
observed - it had to be derived, and the only authority available is the SDK's own
handling of the same bit in its other number-format consumers:

- **The vertex fetch**: `src/graphics/pipeline/shader/dxbc_translator_fetch.cpp` applies
  the fraction scaling under `if (!instr.attributes.is_integer)`. In the `is_integer`
  mode a component reaches the shader as `UToF`/`IToF` of the raw word, unscaled.
  `include/rex/graphics/format/ucode.h` names the bit the same way:
  `bool is_normalized() const { return data_.num_format_all == 0; }`.
- **The memory export**: `src/graphics/pipeline/shader/dxbc_translator_memexport.cpp`
  handles `kUnsignedInteger`/`kSignedInteger` by clamping to the integer range, while
  the fraction formats multiply by `2^n - 1` - the same asymmetry.
- **The enum the export modes come from**: `xenos::SurfaceNumberFormat` in
  `include/rex/graphics/xenos.h`, a development of AMD's `a2xx_sq_surfaceformat`
  number-format field, whose non-normalized variant is the raw integer.
- **The SDK's own comment in the host-format table** (the warning against integer DXGI
  formats) already stated what the sampled value is: for `num_format = 1` "add a
  constant buffer containing multipliers for the textures and multiplication to the
  tfetch implementation" - the shader is handed the integer, and scaling it belongs to
  the game, not to the fetch unit.

The texture fetch constant's bit is that same bit, so the conversion writes
`float(int32_t(word))` for a signed integer and `float(word)` for an unsigned one, and
the fraction rules are untouched. The sign still comes from the fetch constant's
swizzled signs (`signed_separate`), so all four combinations are covered, and
`IsSignedVersionSeparateForFormat` now returns true for both number formats rather than
for the fraction alone (the signed and the unsigned conversion of the same words are
different contents in the same host format). Because this rule is reasoned rather than
observed, the first use of each integer format is reported once per process, at
`REXGPU_WARN`: `Sampling guest texture format <name> as <signed|unsigned> integer data
(num_format 1) - the components are given to the shaders without normalization`. A
title that depends on the rule is one a run can be pointed at.

### Removing the 2 MiB ceiling

The converted data has to be contiguous - the load shaders read one typed-buffer SRV
with a byte offset into it - so the request cannot be split across pages, and until now
anything larger than a page was refused with an error and no texture. That is honest,
but it is a ceiling no guest format has: a 2048x2048 `k_32_32_32_32` texture is 16 MiB
by itself.

A larger constant would have moved the ceiling rather than removed it, so the pool
learned to serve the request:

- `GraphicsUploadBufferPool::Page` records the size its buffer was actually allocated
  with (`Page::size_`), and the fit checks in `Request` and `RequestPartial` compare
  against the page's own size rather than against `page_size_`. That is what makes an
  increase of `page_size_` safe while pages of the old size are still in flight or have
  been recycled into the writable list. For a pool that never grows, `size_` and
  `page_size_` are equal, so nothing else changes.
- `D3D12UploadBufferPool::Request` increases `page_size_` (aligned to
  `D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT`) for a request that does not fit a page.
  The base class header has always said an implementation may increase the page size;
  this is that, in the one implementation this runtime uses.
- The texture cache owns its own pool for the conversion staging
  (`D3D12TextureCache::conversion_staging_pool_`, reclaimed on
  `CompletedSubmissionUpdated` and cleared with `ClearCache`) instead of borrowing the
  constant buffer pool, so a 16 MiB conversion cannot make every later constant buffer
  page a 16 MiB allocation. The old `<= kDefaultPageSize` pre-check is gone.

### Verification (all 2026-09-30, Release `out/build/win-amd64-release`)

| Check | Result |
| --- | --- |
| `cmake --build --preset win-amd64-release` | exit 0; the SDK tree relinks `rexruntime.dll` and `rexgpu-xenos.dll`, then `rb_blitz.exe` |
| `ctest` (7 host targets) | **7/7** passed (1.9 s) |
| `scripts/acceptance/acceptance_song.ps1 -Runs 1` (final binaries, log 13,748 KB) | pass - boot -> song list -> **315 s** of playback (19:09:49 -> 19:15:04) -> results naming `THESE DAYS`, 0 `[FATAL]` |
| the B-010 symptom | **0** `Unsupported texture formats used in the frame` lines (18,310 frames carried them before the 2026-09-19 fix) and **0** `Failed to convert a guest texture` lines |
| the new integer path not taken | **0** `Sampling guest texture format` lines: every fetch constant this title samples is a fraction (`num_format = 0`, as B-010's decoded one was), so the derived rule is not exercised by any run here |
| the staging path, measured with a temporary probe (removed afterwards, tree rebuilt) | **8** requests of **524,288** bytes, packed four to a 2 MiB page - offsets 0 / 524,288 / 1,048,576 / 1,572,864 within each of the two page buffers the run used - and the pool's own allocation logged as `2097152` bytes |
| the staged data, same probe | **8** conversions of **131,072** components each; read back through the destination mapping, every component is inside the range its number format allows - min `0.10800648` / max `0.75000000` for one texture and min `0.47703350` / max `0.80284172` for the other, **0 NaN, 0 out of range** |
| the growth path, measured with a forced configuration (the staging pool constructed with a 64 KiB page and primed with a 4,096-byte request; both removed afterwards, tree rebuilt) | `upload page allocating: 65536 bytes` for the priming page, then `upload page size grown to 524288 bytes for a 524288 byte request` + `upload page allocating: 524288 bytes`; all 8 conversion requests landed at **offset 0 of a fresh buffer**, not at the priming page's offset 4,096 - which is where a fit check against the grown `page_size_` instead of the page's own size would have put a 524,288-byte write inside a 65,536-byte buffer |
| the growth run's data and route | the same read-back values line for line, and the same pass (315 s, `THESE DAYS`) |
| `scripts/setup/apply_sdk_patches.ps1 -Check` | 8 patches, all applied; **24** patched files, 0 UNEXPECTED, 0 untracked, exit 0 |
| the plugin-only build | measured: a build that only recompiles `rexgpu-xenos.dll` leaves the copy beside `rb_blitz.exe` stale, because that copy is a `POST_BUILD` of the executable's link - recorded in [build-and-run.md](../tech-guides/build-and-run.md) §3, and the forced-growth run copied the DLL by hand |

Two conditions of these measurements. The machine was **not idle**: another session on
this host launches the game for its own checks, and its 22-second boots landed inside
the acceptance run's song (its logs share the run's `logs\` directory) - the run still
delivered its keys, played the full 315 s envelope and reached the results screen. And
the probe and forced-growth configurations were **temporary edits**, reverted with the
two files restored byte for byte (`Get-FileHash` compared against copies taken before
the first probe) and the tree rebuilt, so the acceptance run above and the patch
regenerated below are of the same source; the probe lines were confirmed absent from
that log (`[probe]`: 0).

### What this does not cover

- **The integer rule is derived, not observed.** No run here has taken the
  `num_format = 1` path (the warning never fired), so the rule rests on the SDK's own
  consumers of the same bit, listed above, rather than on a title using it. The
  `REXGPU_WARN` line is the instrument that would identify such a title.
- **No texture larger than a page was measured.** The largest conversion in this
  title's content is 512 KB, and the growth was measured by forcing a 64 KiB page
  rather than by feeding the pool a >2 MiB texture. What was in question was the
  arithmetic of growing the page and of skipping one that is smaller; the request size
  is a number in that arithmetic, not a separate path.
- **Vulkan still has the old table.** `include/rex/graphics/vulkan/texture_cache.h`
  leaves the 32-bit guest formats unknown with the original comment; this runtime runs
  D3D12 (and the Vulkan texture cache would need its own staging design, since
  `VkBuffer`/`VkImageView` binding differs).
- **The CPU mirror can still be stale for GPU-written data**, which is the limit
  [known-issues.md](../reference/known-issues.md) keeps for B-010; `d3d12_readback_resolve` is
  still the escape hatch, and this work does not change what the mirror holds.
## The guest's longjmp/setjmp, and the bridge they now have (2026-09-30)

The first item of the backlog's known-issues section, since closed and removed, and the
one open row of [rb3-references.md](../reference/rb3-references.md) §8:
`longjmp_address`/`setjmp_address` were unset, so the guest's own `longjmp`/`setjmp` had
no host bridge. band3's numbers (`0x82BBB620` / `0x82BBBA50`) are another image's and do
not transfer, so the pair had to be found in Blitz's.

### How the pair was found

Cheap in hindsight, and it is one instruction that makes it cheap: **`mfcr`.** A
`setjmp` on this ABI has to save the condition register, and nothing else compiled
into this image does: the whole `.text` (0x82190000-0x827F6ED4, decrypted with
`scripts/xex/decrypt_xex.py` and disassembled with the SDK's bundled
`rexglue-sdk/tools/binutils/powerpc-none-elf-objdump`, which reads a `-b binary`
input as little-endian, so the image was word-swapped first — scratch, not kept)
holds exactly one `mfcr`, at `0x82772958` — and it sits in a function that saves
f14-f31, r13-r31, SP, CR, LR and v64-v127 (1,344 bytes) into `r3`. `longjmp` is the
twin in front of it: the CR restore `mtcrf` (printed `mtcr` by that objdump) occurs
twice in the image, once in the SEH context restore at `0x824FFF24` and once in the
function that restores exactly those offsets and returns the saved LR, at
`0x827727F0`.

The identification does not rest on that pattern alone. The two listings are each
other's inverse offset for offset; one guest function (`0x826D9868`) calls both on
the same buffer, `&r31+16`, and branches on `setjmp`'s result; neither address is
taken in data or built in a register, so all 21 calls are the direct branches in
[symbols.md](../reference/symbols.md) "Setjmp / longjmp"; and `0x82772510` is a PDATA entry
point, which is where its size comes from.

One side finding belongs to B-006's class: **`setjmp` has no PDATA entry of its
own.** The entry that covers its bytes begins at `0x82772828` and its unwind word
(`0x40004506`, low byte = a six-instruction prologue) describes the libm function
that ends at `0x82772938`, so by the table's own arithmetic the whole `setjmp`
sits inside that function's extent. Codegen still registers `0x82772940` with an
index of its own — a pass re-splits a segmentation a `bl` targets — so nothing had
to be added to `config/functions.toml` for it.

### The change

Two keys in `[entrypoint]` of [rb_blitz_manifest.toml](../../rb_blitz_manifest.toml);
nothing else. Codegen's `emit_function_call` has handled both since 0.10
(`rexglue-sdk/src/codegen/builders/context.cpp` 175-193): a call to the setjmp
address becomes `env = ctx; temp.s64 = ppc_setjmp(ctx.r3.u32); if (temp.s64 != 0)
ctx = env; ctx.r3 = temp;`, and a call to the longjmp address becomes
`ppc_longjmp(ctx.r3.u32, ctx.r4.s32)` (`[[noreturn]]`, aborting if the guest buffer
address was never registered), instead of recompiling the 1,344-byte save. Both
`bl` and the two tail `b` sites go through that path.

### Does anything actually longjmp?

No measured route does. All 21 bridge sites were instrumented with a `REXLOG_INFO`
for one build — and, to prove the channel logs at all, `sub_82768C88` (the MOGG
header parser, which runs whenever a music stream opens) got a control probe that
fired **2,164** times in a 40 s boot. With the channel proved:

- a 40 s boot to the title screen: **0** of 21 sites;
- the full offline route (boot -> menu -> song list -> a 315 s song -> the results
  screen, `scripts/acceptance/acceptance_song.ps1 -Runs 1`): **0** of 21 sites.

So the engine's `setjmp`/`longjmp` are error-path only on the routes this project
can drive, and the backlog's "it may already explain odd error-path deaths" is
answered in the negative: the missing bridge was not hiding a happy-path crash.
The bridge still matters where an error path does run — it is what makes those
paths correct rather than re-entering the guest save as ordinary code — but no
observed run has entered one.

### Verification (all 2026-09-30, Release `out/build/win-amd64-release`)

| Check | Result |
| --- | --- |
| `cmake --build --preset win-amd64-release --target rb_blitz_codegen` | exit 0, **0** analysis errors; the write pass reports 26 written / 189 unchanged |
| the generated code | **21** bridge sites emitted: 4 `temp.s64 = ppc_setjmp(ctx.r3.u32)` and 17 `ppc_longjmp(ctx.r3.u32, ctx.r4.s32)`, matching the 4 `bl` and 17 `bl`/`b` call sites the disassembly has |
| `cmake --build --preset win-amd64-release` | exit 0; 12 generated partitions recompiled, `rb_blitz.exe` linked |
| `ctest` (7 host targets) | **7/7** passed (1.9 s) |
| a 40 s boot of the instrumented build | title screen reached, `game data identity` clean, 0 `[FATAL]`, window closed cleanly ("Title terminated"); control probe 2,164 hits, the 21 bridge probes 0 |
| `scripts/acceptance/acceptance_song.ps1 -Runs 1` on the instrumented build (log 13,520 KB) | pass - boot -> song list -> **315 s** of playback (22:09:16 -> 22:14:31) -> results naming `THESE DAYS`, 0 `[FATAL]`, clean exit |
| `scripts/acceptance/acceptance_song.ps1 -Runs 1` on the final binaries (log 13,638 KB) | pass - the same route, 315 s of playback (22:21:25 -> 22:26:40), 0 `[FATAL]`, clean exit |
| the two probes (removed afterwards) | control 2,164 hits; 0 setjmp and 0 longjmp across both routes above |
| the tree after removal | `generated/default/codegen.build.stamp` and the SDK's input stamp deleted, codegen re-run: **14 written, 201 unchanged** (the 13 probed partitions + the control one), 0 probe lines left, 21 bridge sites intact - the emitted tree is codegen's own output again, not a hand-reverted copy |

### What this does not cover

- **No error path was driven.** Every measurement says the bridge is never
  reached on the routes this project can script; it says nothing about whether the
  bridge behaves correctly once one is. Driving one would need a title state this
  harness cannot produce (the retry path inside `0x826D9868`, or whatever sets the
  `setjmp` hook word at `0x829E67CC`, which is zero in the image and never set by
  any run here).
- **The host `setjmp`/`longjmp` pair is per-thread** (`get_jmp_buf_map()` is
  `thread_local`), where the guest's buffer is just memory. A guest that set a
  buffer on one thread and longjmped on another would now abort instead of
  restoring; nothing observed does that, and 0 of 21 sites running means there is
  no evidence either way.
- **`ppc_longjmp` aborts when the buffer is unknown**, which is a behaviour change
  for a guest that longjmps a buffer it never set through the bridge (the
  recompiled save would have read whatever was there). That is the SDK's design,
  not this project's, and it is the reason the two addresses had to be exact.
- The disassembly this rests on was scratch and is not kept (deleted after the tree
  was re-generated; `out/setjmp/` now holds only the two acceptance runs' screens
  and logs); how to rebuild it is two lines up, and the addresses and the reading
  are in [symbols.md](../reference/symbols.md), which is what a future session should work
  from.

## Hook hygiene: the faithful behaviour of every hook (2026-10-01)

The first item of the backlog's known-issues section, since closed and removed. Its
known-issues entry said
*"Hooks carry no 'why is this disabled' record - a hook that early-returns is a bug unless
it is documented as a deliberate deviation"*, and it came from
[rb3-references.md](../reference/rb3-references.md) §7.3, where the RB3 port's dominant bug class was
"faithful behaviour switched off" (`gDeforms = 0`). §8 had the scope in its own words:
*"each hook file gets a header comment stating the faithful behaviour and the reason for
deviating"*. Status: complete.

### The inventory

Every place this project replaces or extends emulated behaviour, and where its record now
lives. "Faithful" is what the console, the kernel import or the SDK does without us.

| File | Hook | Faithful behaviour | Deviation | Early returns |
| --- | --- | --- | --- | --- |
| [src/hooks/crypto.cpp](../../src/hooks/crypto.cpp) | `__imp__XeKeysSetKey`, `__imp__XeKeysAesCbc` | `XeKeysSetKey` de-obfuscates with `KEY_OBFUSCATION_KEY` and installs the result; `XeKeysAesCbc` runs the block cipher under that key | The hardware seal does not exist, so the known plaintext material is installed directly - the obscure-on-hardware step is substituted, not skipped | **added**: no kernel heap (successful no-op), a buffer that is neither the table nor a plausible pointer (keep the slot), a slot never keyed (reuse the last), a null CBC feed (zeroed buffer) |
| [src/hooks/ultimate.cpp](../../src/hooks/ultimate.cpp) | `sub_821D0A18`, `sub_8236C108`, the `0x8205DD74` data patch, the `d:`/`game:` overlay | Vanilla Blitz. With `--ultimate_patches=0` both overrides call their originals and the content device slot keeps its retail bytes | Reproduces the mod's three `default.xex` edits and unions the payload with the game root so the payload sits beside the retail data | **added**: patch bit clear (the faithful path), a slot that does not hold the retail string, a missing heap/VFS/directory, a device that will not register - each leaves the guest's behaviour alone and logs why |
| [src/hooks/dlc.cpp](../../src/hooks/dlc.cpp) | the extra read-only content root | The guest enumerates DLC through the emulated content APIs and the SDK serves it from the writable content root under `Documents\rb_blitz` | A second, read-only root at `<game_data_root>/dlc` is registered | **added**: missing directory, no usable package, no kernel state, no content manager - the SDK's own root stays the only source |
| [src/rb_blitz_app.h](../../src/rb_blitz_app.h) | `OnPreSetup`, `OnConfigurePaths`, `OnPostLoadXexImage`, `ApplyContentLicense`, `LogBootIdentity` | The SDK runs its configured backends and input devices, honours every path as given, starts the guest unchanged, and defaults `license_mask` to 0 (trial) | `xenos` default, the mouse device appended, writable roots kept out of the read-only game tree, `license_mask = 1`, the Ultimate + DLC layers run first | **added**: a configured plugin/factory/path/mask is honoured; without a payload or a directory the layers are no-ops |
| [src/input/mouse_ui.h](../../src/input/mouse_ui.h) + `mouse_ui.cpp` | a third input device (synthetic left stick) | The guest has no cursor; the menus are read straight off the pad | The mouse is translated into discrete left-stick presses, timed by the guest's own frames | already carried: no frames to read (travel fallback), missing window geometry, unfocused or overlay-owned pointer (dropped), a click that outwaits alignment |
| [src/fs/payload_overlay.h](../../src/fs/payload_overlay.h) + `payload_overlay.cpp` | the union device behind `d:`/`game:` | The SDK VFS resolves a file's directory first and cannot merge two directories | A read-only union device, the payload copy preferred and writes kept on the game root | already carried: a payload or base device that will not mount (init fails), a write of a merged record (base backing), hidden payload records |
| [patches/rexglue-sdk](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/tree/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk) | eight SDK patches | The pinned SDK's behaviour | Every patch's fix, each with its evidence | already carried: [patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md) has one row per patch |

Not a hook, and deliberately left alone: `config/functions.toml`'s three forced entries are
codegen discovery (a function that no `bl` reaches), not a behaviour change, and the file
already states why each stays and why the class collapsed from 24 to 3.

### What changed

Four files gained a "Hook hygiene" header block: `src/hooks/crypto.cpp` (the two import
hooks and each early return), `src/hooks/ultimate.cpp` (the three edits, the overlay, and
the distinction between a patch bit that is clear - the faithful path - and an early return
that refuses to deviate further), `src/hooks/dlc.cpp` (the faithful content root and the
added one) and `src/rb_blitz_app.h` (the `rex::ReXApp` hooks). The input device, the VFS
overlay and the SDK patches already stated the same thing and were not touched.

The entry also closes the known-issues row and the [rb3-references.md](../reference/rb3-references.md)
§8 gap. A disproof would edit this section.

### Verification (2026-10-01, Release `out/build/win-amd64-release`)

- `cmake --build --preset win-amd64-release --target rb_blitz`: `crypto.cpp`,
  `ultimate.cpp`, `dlc.cpp` and `main.cpp` recompiled, `rb_blitz.exe` linked, exit 0. The
  four edits are comments; the compile is the proof that they landed in the right files.
- `ctest --test-dir out\build\win-amd64-release --output-on-failure`: **7/7** passed
  (1.97 s). Documentation-only, so this is a regression check on the tree, not on the
  comments.

## An eighth host test target: the Ultimate layer's decidable half (2026-10-01)

The [known-issues row](../reference/known-issues.md) on host coverage names the same gap from both
sides: [tests/](../../tests) covers the pure host code, and every hook that touches the SDK
is still verified by hand. The Ultimate layer is the first of those to give up half its
body to a test. Its cvars and its guest addresses stay where they were, but what they
*decide* now lives in [src/hooks/ultimate_plan.h](../../src/hooks/ultimate_plan.h), free of
SDK headers and of runtime state: whether the layer touches the guest at all, where the
payload is looked for, which patch bits exist, and whether the content-device slot still
holds the retail spelling.

### What moved, and what stayed

Moved into the header: the `Patch` bits and their clamp, `ModeFromValue` and
`DecideOutcome` (the off/auto/force × payload-present × merged truth table),
`ShouldMountOverlay`, `ResolvePayloadRoot`, the payload's own spelling
(`gen/patch_xbox.hdr`, `gen/patch_xbox_0.ark`, `default.xex`), `HasPayload` /
`HasPayloadArchive`, and `ClassifyContentDeviceSlot` with both 8-byte spellings of the
`0x8205DD74` slot. `ultimate.h` includes the plan header, so the bits keep one definition.

Stayed in [src/hooks/ultimate.cpp](../../src/hooks/ultimate.cpp): the cvars, the guest
addresses and the evidence in the file header, `ApplyContentDevicePatch`'s page protection
and store, `MountOverlay`'s device registration and the two function overrides.

### Behaviour is unchanged

The decision functions are the arithmetic and the comparisons that were already there,
moved; the loop over `{"d:", "game:"}` and the whole-slot `memcmp` guard are the same
operations. The one shape that changed is internal: `ApplyContentDevicePatch`'s two
comparisons became a `switch` over `ClassifyContentDeviceSlot`, whose cases return in the
same order and log the same lines. "Mode off" and "auto with nothing on disk" are still two
branches with their own messages.

### Verification (2026-10-01, Release `out/build/win-amd64-release`)

- `ninja CMakeFiles/rb_blitz.dir/src/hooks/ultimate.cpp.obj` and the same for `main.cpp`,
  then the full `rb_blitz` target: both objects recompiled and `rb_blitz.exe` linked,
  exit 0. An extraction is only as good as the compile that proves the call sites still
  agree, so the production target - not just the test target - was built and linked.
- `ctest --test-dir out\build\win-amd64-release --output-on-failure`: **8/8** passed
  (1.43 s), the new `ultimate_plan` being 72 checks over nine cases. The seven older
  targets were not touched and still pass.
- Negative control, so the green above means something: with
  `ClassifyContentDeviceSlot` forced to return `kRetail` for every input, the test
  reports **4 of 72 checks failed** and exits 1, naming
  `tests/ultimate_plan_tests.cpp:151,154,157,162`. The header was reverted and the
  binary rebuilt before the 8/8 run above.

### What this does not cover

The hook bodies themselves. Protecting a read-only page, registering the overlay device
and forwarding to `__imp__XeKeys*` / `__imp__sub_*` still need a boot, as do pause/resume
and the UI paths outside the offline song loop. The section below takes the same
extraction as far as it goes in the rest of [src/hooks/](../../src/hooks).

## The last three host-decidable hook decisions (2026-10-01)

The Ultimate layer's plan header did this for one hook; this pass did it for the rest.
Every decision that was still written inside a hook body that touches the SDK moved into
the SDK-free header its test target already reaches, which leaves those hook bodies with
the SDK call and nothing else to decide.

### What moved, and where it is pinned

- `src/hooks/crypto.cpp`, `XeKeysSetKey`: which of three shapes a key buffer is - an entry
  of the obscured table, a plausible guest pointer, or neither - is now
  `crypto::SelectKeySource` in [src/hooks/crypto_keytable.h](../../src/hooks/crypto_keytable.h),
  and `IsPlausibleGuestPointer` moved there with it. Both ends of the address window are
  pinned as inclusive. The **arm order** is pinned too, and it matters: the table sits
  high in the guest address space, so its own entries are also plausible pointers, and
  swapping the two arms fails the test (see the control below).
- `src/hooks/crypto.cpp`, `XeKeysAesCbc`: which key the call runs under - the slot the key
  id names, the most recently keyed slot, or no key at all - is now `crypto::SelectCbcKey`,
  the same three outcomes the two `if`s produced. The one-shot `g_warned_*` logging is
  unchanged.
- `src/hooks/dlc.cpp`, `Configure`: the four refusals - no directory, no package, no
  content manager, or register - are now `fs::DecideDlcRegistration` in
  [src/fs/dlc_layout.h](../../src/fs/dlc_layout.h), a precondition chain written in the
  hook's own order: a directory that is not there is not scanned, and a scan that found
  nothing is not reported as unregisterable.

### Behaviour is unchanged

Each function is the branch structure that was already there, moved: the same
comparisons, the same order, the same log lines. One internal ordering changed in
`dlc.cpp` - the content-manager lookup happens before the switch rather than after the
empty-scan check - and it changes nothing observable: the lookup has no side effects, and
the decision still answers "no packages" first. The scan still runs only when the
directory exists, so an absent `dlc/` folder stays as silent as it was.

### Verification (2026-10-01, Release `out/build/win-amd64-release`)

- `cmake --build --target rb_blitz`: `crypto.cpp` and `dlc.cpp` recompiled and
  `rb_blitz.exe` linked, exit 0 - the extraction is only as good as the compile that
  proves the call sites still agree.
- `ctest --output-on-failure`: **8/8** passed (1.37 s). The two extended targets grew
  without a new target being added: `crypto_keytable` 88 checks / 9 cases → **116 / 13**,
  and `dlc_layout` → **59 checks / 8 cases** (two new cases, one of them built on a real
  scratch tree so the decision is asked with a scan's own result).
- Negative control: with the two arms of `SelectKeySource` swapped, `crypto_keytable`
  reports **4 of 116 checks failed** and exits 1. It was reverted and the binary rebuilt
  before the 8/8 run above.
- Debug, as a second compiler configuration over the same headers: the two targets build
  and pass in `out/build/win-amd64-debug` unmodified - 116 and 59 checks, exit 0.

### What this does not cover

The SDK calls these decisions feed: the heap allocation and `XeCryptAesKey` install behind
the key path, the page protection behind the Ultimate data patch, the device registration
behind the overlay, and `set_extra_content_root` here. Also not covered, and said rather
than implied: the mouse driver's path/click-wait switch in
[src/input/mouse_ui.cpp](../../src/input/mouse_ui.cpp) is stateful - it mixes the covered
steppers with live frame, focus and timing state - so it was left where it is instead of
being forced into a pure function. **pause/resume** and **the UI paths outside the offline
song loop** stay boot-only; they are guest behaviour, not host logic, so no extraction
could reach them, and the backlog now carries them as their own entry rather than as a tail
on this one.

## Scripted coverage for the routes only a boot reached (2026-10-01)

That backlog entry is closed with routes rather than with a test target, and no project
source changed: one switch on the song route, one new script.

### The pause is a screen, because the log has nothing to say

`scripts/acceptance/acceptance_song.ps1 -Pause` takes a pause 45 s into the song and releases it, Start
both ways (the pause menu opens on Resume Game). The log was measured before the run was
written: with `--log_noisy=true --log_level=trace` on, a paused run's log carries exactly
the `XMPSetPlaybackController` pair that brackets the whole song — `(0,1)` at the start,
`(0,0)` at the end, nothing at the pause — so a pause does not touch the controller the
song's envelope is read from, and the screen is the only evidence there is. What the run
requires is therefore: `GAME PAUSED` on the screen after the first Start, that text gone
after the second, and the song's own stop marker *after* the release, which is what makes
it a pause during the song rather than one that ended it. The paused span stays inside the
reported envelope, because the guest's clock stops and the wall clock does not.

### The menu tree, walked and verified

`scripts/acceptance/acceptance_screens.ps1` boots once and takes every screen the song route never
reaches, one row at a time, with the screen each row produced read back as the assertion:
the career leaderboard (which names Rock Central as the reason it is empty), the
achievements row — **inert offline**: A on it leaves the menu up, and that is the
assertion, a row that is present and does nothing — the HELP & OPTIONS submenu and its four
pages (Controls, Calibration, Audio/Video, Credits; "How to Play" is the submenu's title,
not a row), the eStore notice (left with A, which is what it asks for; B does nothing), and
the EXIT GAME dialog, cancelled with B and then asked for again and confirmed, so the
**guest** ends its own process.

### Two guest behaviours the walk had to learn, both measured

- **A list resets its selection whenever it is entered.** After B from the leaderboard
  screen, an accept with *no stick input at all* opens the song list — the highlight was
  back on PLAY. A walk that carries on from wherever the screen before left the highlight
  therefore   reads a row nobody chose: the first version counted its down-taps across screens, so its
  first row pressed none and opened the song list, three attempts running. Every row is now
  clamped to the first row of its list and counted down from there.
- **The guest's own exit is a different shutdown from a closed window.** The confirmed
  EXIT GAME logs `KernelState::TerminateTitle` and then `Execution complete`; closing the
  window from outside — the path `acceptance_launches.ps1` and `acceptance_song.ps1` use —
  logs `Title terminated; hard-exiting process.` The first passing walk failed on exactly
  that difference, and the script now requires the guest's own pair.

### Verification (2026-10-01, Release `out/build/win-amd64-release`)

- `.\scripts\acceptance\acceptance_screens.ps1`: **PASS** — all 16 checks true on one boot, 8.1 MB log,
  no `[FATAL]`, exit 0. Evidence in `out/m6-screens/`: 45 files, the screen it asserted for
  every row plus the clamped/row/back shots around each one, `run.log` and `summary.json`.
- `.\scripts\acceptance\acceptance_song.ps1 -Runs 1 -Pause`: **PASS**, `1 / 1` — *These Days*, envelope
  09:17:38 → 09:22:57 (319 s of wall clock, 7 s of it paused), results screen naming
  "THESE DAYS", clean window close, no `[FATAL]`. It also shows the preview filter earning
  its keep: pair 1 lasted 5 s and was rejected as the list's preview before the song's pair
  was measured.
- Negative control, so the green means something: run before the walk was fixed, the same
  script failed three times and exited 1, naming the screen it actually got — `route:
  leaderboards did not show what it should (screen: YOUR SONGS …)`.
  The check is not vacuous.

### What this does not cover

The input layer itself. The routes inject keys, so a real pad and the mouse stay hand
checks; injected keys also need the game window to hold the foreground, which is what the
"machine left alone" caveat on
[scripts/diagnostics/measure_pacing_input.ps1](../../scripts/diagnostics/measure_pacing_input.ps1) is about.

## Mouse navigation, fourth pass: a marker at least as tall as its row (2026-10-01)

The third pass's last limit was "**a screen whose rows a difference cannot read is given up
on**", and the screens the mouse still had to drive — the settings list, the in-song pause
menu and whatever the Ultimate payload puts in front of them — were exactly the ones nobody
had pointed at. This pass closes the part of that limit that is a *shape*, and leaves the
part that is physics where it was.

### The shapes the screens actually use, measured from captures already on disk

No boot was needed and none was run: the m6 screens acceptance walk
([scripts/acceptance/acceptance_screens.ps1](../../scripts/acceptance/acceptance_screens.ps1)) keeps a
`-clamped` (first row) and a `-row` (one tap down) shot of every screen it asserts, and the
song acceptance keeps `run01-paused.png`. Differencing those pairs — through the presenter's
own letterbox, so the numbers are guest pixels — gives the marker's shape directly:

| Screen | Marker | Row pitch |
| --- | --- | --- |
| HELP & OPTIONS pages (Controls, Calibration, Audio/Video, Credits) | one solid **455x46** bar at x=413 | **53.6** (Controls, one press) |
| Main menu, LEADERBOARDS, ACHIEVEMENTS, HELP list, DOWNLOAD CONTENT, EXIT GAME | the label recoloured, **~18 px** tall, 60-265 px wide | **25-27** (leaderboards) |
| In-song pause menu (capture `out/m5-acceptance/run01-paused.png`, pruned 2026-10-18) | the seven option rows, read from the ink profile | **37-38** |
| MOD SETTINGS | not captured by either walk | **40** (OCR centroid, second pass) |

Two facts fall out of that. The marker is sometimes a bar and sometimes a recoloured label,
and both already read; and neither walk ever reached MOD SETTINGS or an Ultimate menu, so
what those screens *draw* is not measured — only their pitches are.

### The shape that could not be read

A marker **at least as tall as its row** is the one shape the detector could not place. Its
old and new positions overlap in the frame, and if its appearance changes with position —
which any bevel, ramp or gradient does — the overlapping part changes too. So the
difference is a single band, not two: the separated path has no pair to take a pitch from,
and the merged path needs a pitch already measured to split the band, which on the first
hover there is not. Four presses that read nothing, and the burst gave up on the screen.

The measurements above make that concrete rather than hypothetical: the pause menu's rows
are ~38 px apart and the HELP pages' bar is 46 px tall, so a bar of that class on a screen
with a ~40 px pitch overlaps its own next position by construction — the shape is the normal
case for a screen whose selection bar spans most of a row, which is what a settings or
Ultimate list looks like.

### The fix: the band moves, so two presses place it

The band is rigid. Press once and it is one band at the old and new positions merged; press
again, the same way, and it has moved by exactly one row. That shift is the pitch, and the
marker is what is left of the band once one row is taken out of it: the aligner records the
band when a press measures nothing, and on the next press in the same direction
([src/input/ui_nav.h](../../src/input/ui_nav.h)) it builds the step from the shift, places
the marker at the end of the band the press moved it to, and carries on measuring the screen
as any other.

The turn of the stick that used to follow the first failed press had to move for that to be
possible: a flipped press sends the marker back where it was and the band with it, so the
pair would have measured nothing. The flip is now deferred to the third attempt
(`kFlipOnAttempt`), which costs at most one press into an end of the list that is already
there. The detector itself was not loosened — the same band, width and screen-change filters
still decide what a marker is — so nothing that read as a step before reads differently now.

### Verification, by host test rather than by boot

The `ui_nav` target ([tests/ui_nav_tests.cpp](../../tests/ui_nav_tests.cpp)) grew **638
checks** and two cases that pin the new behaviour against a fake screen whose marker is
ramped (brighter at its top) and **16 px taller than its row**, so the difference really is
one band:

- the detector case shows the single band and that `FindNavStep` cannot place it without a
  pitch — the gap being closed;
- the aligner case drives that screen and asserts the burst *measures* the pitch (40), lands
  on the pointer's row, and does it in **three presses** (one to move the band, one to learn
  the pitch, one to arrive) instead of giving up;
- a negative control drives a one-row list of the same marker and asserts the burst still
  ends without geometry, so two presses that look like one cannot invent a pitch.

`ctest` is green on all eight targets. `rb_blitz` rebuilds with the header.

### What this does not cover

- **No live run.** The marker shapes above are read from captured frames, not from a boot
  with the mouse in hand, and MOD SETTINGS and the Ultimate menus were never captured at
  all. Their pitches are known; their markers are still inferred.
- **A marker whose move is under the detector's colour threshold** (24 levels) is still
  invisible, and a screen with no moving marker at all still gives up — that is the
  remaining half of the third pass's limit.
- **The overlay and focus gates are still reasoned rather than exercised**, as in every pass
  before this one.

## Close-out: the fixes implied by the open known-issues (2026-10-01)

The backlog's known-issues section — removed from the former backlog when it
completed — is closed here; its four items are done and their chronology is above and
below in this file.

- **Hook hygiene** — every hook file states the faithful behaviour and the reason for
  deviating, including each early return. Done 2026-10-01; the per-file table is in "Hook
  hygiene: the faithful behaviour of every hook". The surfaces that already carried the
  record were left alone: the synthetic-pad input device
  ([src/input/mouse_ui.h](../../src/input/mouse_ui.h)), the VFS overlay device
  ([src/fs/payload_overlay.h](../../src/fs/payload_overlay.h)) and the SDK patches
  ([patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md), one row per patch).
- **Host test coverage: the decidable half of every hook** — the eight targets
  `crypto_keytable`, `payload_overlay`, `path_policy`, `fingerprint`, `ui_nav`,
  `dlc_layout`, `ultimate_plan` and `toolchain`, the last decisions inside SDK-touching
  hook bodies having moved into the SDK-free headers those targets reach. Done 2026-10-01;
  chronology in "An eighth host test target" and "The last three host-decidable hook
  decisions". What is left inside a hook is the SDK call itself, and one stateful
  path/click-wait switch in [src/input/mouse_ui.cpp](../../src/input/mouse_ui.cpp).
- **Scripted coverage for the routes only a boot reaches** — done 2026-10-01, and now the
  source of the captures the fourth mouse pass measured. Chronology in "Scripted coverage
  for the routes only a boot reached".
- **Mouse navigation limits** — closed 2026-10-01 as far as code can close it: the absolute
  mapping exists (`CaptureGuestOutput` and the measured highlight), and the one shape a
  single difference could not read, a marker at least as tall as its row, is now measured
  across two presses ("Mouse navigation, fourth pass", above). The limits that remain are
  recorded in [known-issues.md](../reference/known-issues.md): a screen with no moving marker at all,
  a move under the detector's colour threshold, no guest cursor, and the overlay/foreground
  gates that are reasoned rather than exercised.

## The naming campaign opens: nine symbols (2026-10-03)

S1 of [customization-plan.md](../plans/finished/2026-10-03-customization-plan.md) and backlog §1's first item.
Before this, `config/functions.toml` forced three entry points and named none, so the
generated tree was 37,851 anonymous `sub_XXXXXXXX` symbols.

- **The rule.** A name states the subsystem and the method, `Subsystem_Method`, backed by
  recorded evidence and a confidence. A function whose whole body is argument setup plus one
  unconditional branch is a tail thunk and is named `Thunk_<target>`, its target's behaviour
  being the evidence. A name is a readability lever only: it changes no boundary and no
  behaviour.
- **The nine.** The three forced tail-branch thunks (`Thunk_82354D00`, `Thunk_82380088`,
  `Thunk_8243C458`) and the six proved functions of the MOGG decryption path
  (`ByteGrinder_GetEncMethod`, `ByteGrinder_HvDecrypt`, `VorbisReader_SetupCypher`,
  `VorbisReader_CheckHmxHeader`, `XeKeys_SetKey`, `XeKeys_AesCbc`).
- **Evidence.** The MOGG names are the ones already recorded in [symbols.md](../reference/symbols.md)
  "Audio (MOGG) decryption path" and above under B-009. The thunks were classified from
  their generated bodies: a 4-byte growable-array reserve (`sub_82354D00`), an input/pad
  setter gated on `XamInputGetCapabilities` (`sub_82380088` → `sub_827266F0`), and a
  12-byte-element container insert with an assertion string at `0x82085618`
  (`sub_8243C458`). The per-address rule, evidence and confidence are the "Named symbols"
  table in [symbols.md](../reference/symbols.md).
- **Verification.** The six name-only entries carry no `size`/`end`, so codegen redisovers
  the natural boundary exactly as for a PDATA entry; every named body in `generated/default/`
  was diffed before and after and is byte-identical apart from the symbol and the renamed
  call targets inside it (`HvDecrypt` and `CheckHmxHeader` call the renamed `GetEncMethod`,
  `XeKeys_*` and `SetupCypher`). `cmake --build --preset win-amd64-release` clean (codegen
  `Validate` clean, 23 files rewritten), `ctest` 8/8.
- **What is left.** The wider anonymous set; `config/functions.toml` and
  [symbols.md](../reference/symbols.md) grow together, one proved batch at a time.

## `d3d12_readback_resolve` moves to the runtime profile (2026-10-03)

Backlog §1's second item and [rb3-references.md](../reference/rb3-references.md) §8. In this 0.10 SDK
`d3d12_readback_resolve` is a **cvar**, not a project-manifest key:
`REXCVAR_DEFINE_BOOL(d3d12_readback_resolve, false, "GPU/D3D12", …)` in
`rexglue-sdk/src/graphics/d3d12/command_processor.cpp`, and `true` selects the
readback-resolve path in `GetReadbackResolveMode` — the B-010 escape hatch for a stale CPU
mirror. band3 keeps the equivalent setting in its manifest; the correct home here is the
runtime profile the app reads, `out/build/<preset>/rb_blitz.toml`.

- **The manifest does not carry it** ([rb_blitz_manifest.toml](../../rb_blitz_manifest.toml)) and
  never did, so there was nothing to remove; the build-tree-local profile now sets
  `d3d12_readback_resolve = true` beside `mnk_mode`.
- **Why the local file, and how a fresh checkout gets it.** The runtime reads
  `<exe name>.toml` from its own directory, and `rb_blitz.toml` is gitignored
  ([build-and-run.md](../tech-guides/build-and-run.md) §2). The recreate block there now carries the key,
  so the decision survives a wiped `out\`; [rb3-references.md](../reference/rb3-references.md) §8 is
  closed.
- **Verified by source, not by a boot — and the reason matters.** A boot with the key present
  is clean (no `[FATAL]`, the crypto path runs, 21 DLC packages mount), but it cannot *prove*
  the key applies. `cvar::LoadConfig` defers a key whose cvar is not registered yet and
  `RegisterFlag` replays it when it registers, so whether this key was applied at load time
  or replayed later is not visible in a log — `ApplyTomlTable`'s own `Config: …` lines are
  emitted before `InitLogging` and are lost, and the boot does not say which it was. What
  made the edit unverifiable was the other half: a key that never matches is reported only by
  `cvar::FinalizeInit()`, and **nothing in the app called it**, so a misspelled key was
  dropped silently. That was fixed the next day — see
  "A config key that matches no cvar is reported" below.


## DLC reaches the guest, and the alpha save/DLC acceptance (2026-10-03)

### The bug: the container probe tested the directory

The DLC root was registered (`dlc: 21 package(s) for title(s) 45410914, 5841122D ... mounted
in place`) yet the guest's own song list carried no DLC song, and a boot showed the
enumerator coming back empty:

```text
XamContentAggregateCreateEnumerator: added 0 items to enumerator   (three times)
```

Temporary logging in `ContentManager::AppendContentFromDirectory` named the cause: the extra
root resolved and listed, but the one entry was rejected as "not a content package".

```text
content: extra root candidate '...\game\dlc\45410914\00000002' exists=true
content: scan '...\game\dlc\45410914\00000002' -> 1 entry(ies)
content: entry '...\game\dlc\45410914\00000002' type=0 pkg=0
```

`rex::filesystem::ListFiles` puts the entry's **parent** in `FileInfo::path` and the entry
name in `FileInfo::name` (`filesystem_win.cpp`; `GetInfo` sets them the same way), but patch
0006's new probe asked `IsContentPackageFile(file_info.path)` - the directory - so every
STFS container failed `StfsContainerDevice::ReadPackageHeader` and was skipped. The check is
now `file_info.path / file_info.name`, carried in patch 0006
([patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)).

- **Measured with the fix.** The aggregate enumerator reports `added 1 items`, and the song
  list carries the package's songs; the first artist-sorted row is All-American Rejects'
  "Kids in the Street". The `5841122D/00009000` packages are avatar items ("Rock Band Blitz
  Logo Tee", "Guitar Track Jumpsuit", "Rock Band Blitz Rocket", ...), not songs, and the
  guest never asks for that content type - correctly so.
- **Why the host tests could not catch it.** `tests/dlc_layout_tests.cpp` pins the decision
  in `src/fs/dlc_layout.h` and the layout scanner; the defect was in the SDK's `ListFiles`
  contract, which no host test target reaches. The in-game acceptance is the regression
  test.

### The alpha acceptance

`scripts/acceptance/acceptance_dlc.ps1` (a package-carrying song must be on the song list, with a
no-DLC control leg where it must be absent) and `scripts/acceptance/acceptance_save.ps1` (change the
manual-calibration offset, quit, restart, require it read back, then revert) now drive both
features, and `scripts/acceptance/acceptance_alpha.ps1` runs both against the dev tree and the installer
payload. Save/load: A on the calibration page's CONTINUE rewrites `globaloptions` (hash
changes; `[NtCreateFile] disp=0x5` + a 1024-byte `[NtWriteFile]`), the value reads back after
a restart with the file byte-identical, and the revert reads back 0. The Audio/Video toggles
and the controller scheme change on screen but never write the file - measured across left
stick, D-pad, A, START, B, X, Y, a 30 s wait and a main-menu round trip - which is recorded
in [known-issues.md](../reference/known-issues.md).

## A config key that matches no cvar is reported (2026-10-04)

The limit [known-issues.md](../reference/known-issues.md) recorded the day before, when
`d3d12_readback_resolve` moved into the gitignored profile: a key that matched no cvar was
dropped in silence, so a profile edit could not be verified by looking for a warning.

- **Why it was silent.** `cvar::LoadConfig` puts a key with no registered cvar into the
  pending-value store, and `RegisterFlag` replays it if the cvar registers later — both
  deliberate — but nothing ever reported the entries still sitting there at the end.
  `cvar::FinalizeInit()` is the SDK's report for exactly that (`Config: unknown cvar '…'`)
  and nothing in the app called it.
- **Why calling it was not enough on its own.** `ApplyTomlTable` walks every table, so the
  SDK's own `[log.levels]` convention — which `ParseCategoryLevelsFromConfig` reads straight
  out of the file — produced a pending `log_levels_<category>` for each entry. Finalizing
  would have named those alongside real typos, which is the one thing that report must not
  do. Patch 0009 leaves `[log.levels]` to the logging subsystem.
- **The change.** `rexglue-sdk/0009-log-levels-table-not-cvars.patch`
  ([patches/README.md](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md)) stops `ApplyTomlTable` descending into
  `log.levels`; `RbBlitzApp::OnPreLaunchModule` calls `rex::cvar::FinalizeInit()`. That is the
  last hook before the guest thread is created, so every cvar this build has is registered by
  then — including the GPU plugin's, which register when the plugin loads. It also locks the
  `kInitOnly` flags at the end of initialization, which is what that lifecycle means. The
  patch audit reports the work tree fully explained: 9 patches, 25 patched files, 0
  UNEXPECTED.
- **Verified with a deliberate positive control.** One release-build run whose profile
  carried **both** a misspelled key (`d3d12_readback_resolv`) and a `[log.levels]` table
  logged exactly one report, `Config: unknown cvar 'd3d12_readback_resolv'`, immediately
  followed by `cvar: initialization finalized` — and nothing for `log_levels_apu` /
  `log_levels_gpu`, and nothing for any other key in the profile. The typo is the control
  that proves finalization ran in that same process; without it the `[log.levels]` silence
  would prove nothing.


## Enhancement toggles, so a planned feature cannot look like a working one (2026-10-04)

[plans/customization-plan.md](../plans/finished/2026-10-03-customization-plan.md) is a prompt plan for nine UI /
resolution / save / DLC features, and every one of them starts off by default - so the first thing it
needs is a way to say "this toggle exists and is off", because "the toggle did nothing" and "the
toggle was never on" are otherwise the same log line.

- **The contract.** `src/enhancements.{h,cpp}` register nine cvars, and `LogToggles()` prints each
  one's value and the source that set it (`default` / `config` / `environment` / `command line` /
  `runtime`) from `OnPostLoadXexImage`. All nine default off and each description names the faithful
  (off) behaviour; [engine/toggles.md](../engine/toggles.md) is the table, with the prompt that will
  implement each one.
- **A name that had to change.** The plan proposed `enh_<feature>`. The runtime builds a cvar name by
  joining a nested TOML table's path with `_` (`ApplyTomlTable` in `rexglue-sdk/src/core/cvar.cpp`),
  so `[enhancements] dlc_cache = true` is `enhancements_dlc_cache`; an `enh_*` name would have been
  unreachable from the table it was documented under. The plan's D7 records the correction.
- **Measured.** No config: all nine read `off (default)`. `--enhancements_skip_offline_dialog=1`:
  that one `on (command line)`, the other eight unchanged. `[enhancements] dlc_cache = true` in the
  gitignored profile: `enhancements_dlc_cache = on (config)`. Release build clean, ctest 8/8.

## The probe: the guest's own trace, and what it immediately corrected (2026-10-04)

The customization plan's flow maps need to watch the guest run, and the only view until now was a
screenshot. [src/diag/probe.h](../../src/diag/probe.h) adds a bounded ring of trace events fed by
points placed inside hooks (`RBBLITZ_PROBE(address, tag)` records the address, tag, thread, guest
return address and `r3..r10`), an ImGui overlay showing the guest's requested video mode, window and
present path, and a trace file rewritten twice a second for scripted runs.
[engine/probe.md](../engine/diagnostics.md) is the operator's view.

- **One ImGui context, deliberately.** The overlay is an SDK `ImGuiDialog` added through
  `ReXApp::OnCreateDialogs` - the same mechanism as the SDK's own F3 debug overlay, console and
  settings dialogs - not a second renderer, which is what the plan's P2 forbade.
- **The pure half is host-tested.** The ring (`src/diag/probe_trace.h`, no SDK dependency) is covered
  by `tests/probe_trace_tests.cpp` under `ctest` as `probe_trace`: wrap-around, drop counting,
  snapshot order, capacity clamp and resize, tag truncation, and the one-line format.
- **First real trace, and it corrected a claim.** With the four named MOGG functions instrumented, a
  vanilla run (`--ultimate_mode=0`) records `header -> hv_decrypt -> enc_method -> setup_cypher` in
  order, with `hv_decrypt`'s `lr=0x82768E08` inside `CheckHmxHeader` and `enc_method`'s
  `lr=0x823DE0E4` inside `HvDecrypt`. The census is the finding: **1,806 `CheckHmxHeader` entries
  against 1 `HvDecrypt` and 1 `setupCypher` in the same window**, so symbols.md's "once per music
  stream" described the two callees, not the parser. An Ultimate run (patches `0x7`) gives the same
  order and census, so this is not a payload artefact; symbols.md's MOGG row carries the correction.
- **What is not wired, and why.** The menu path: a point can only be placed on a function that is
  already identified, and no menu function has a name yet - that is S2's work, and S2 depends on this
  instrument. The plan's P2 verification, which asked for a title -> main menu trace it could not
  have, was corrected rather than left standing.
- **A cosmetic bug the trace found in itself.** The first event was dated `-0.000s`, because the
  clock was read before the origin static was created; the fix reads the origin first, and a re-run
  dates it `+0.000s`.

## The observation harness, and the noise floor it walked into (2026-10-04)

`scripts/diagnostics/observe_ui.ps1` drives the game to a named screen, captures it, reads it and says what
changed - the instrument the customization plan's S2-S7 and E1 measure with. `scripts/diagnostics/ui_states.ps1`
is the one table of state names, routes and needles; `docs/engine/diagnostics.md (part 2, the observer)` is the operator's
view.

- **It joins, it does not re-implement.** `drive_ui.ps1` sends the keys, `capture_window.ps1` refuses
  to save the wrong window, `ocr_image.ps1` reads the text, `frame_diff.ps1` measures the difference,
  and the state table is transcribed from the routes `scripts/acceptance/acceptance_screens.ps1` already walks -
  a list clamps at both ends and resets to its first row on entry, both measured, which is what makes
  "clamp, tap down N, accept" a safe route.
- **A diff is only read against a same-build baseline, and never without one.** `-Compare` with no
  baseline reports `no-baseline` and does not fail the run: there is nothing to measure against, and
  saying so is the point ([diagnostics.md](../engine/diagnostics.md), "Measured noise floor").
- **The first real pair corrected the plan's own verification.** The plan asked for a diff "below the
  settled noise floor". Two same-build runs of the title screen differ by **0.046 %** in one pair and
  **1.978 %** in another: the aurora behind the title animates, so what varies is the distance between
  the two runs' phases, and no settle time removes it. The ceiling is therefore **per state** (2.5 %
  for the two screens with that background) and **OCR is the control while the diff is
  corroboration**. The plan's P3 verify was corrected rather than left standing.
- **A capture is 3840x2160**, the guest's 1280x720 upscaled to a 300 % desktop, which is already past
  the size Windows OCR will upscale: `-GrayscaleScale 3` is refused outright, and scale 2 reads the
  How to Play screen's rows but not its stylised heading. The harness therefore gives a state an
  optional OCR `Crop` - help-options uses one for its title - and reports both `capture_size` and
  `ocr.crop`, because a capture at one size cannot be diffed against another and a crop follows the
  capture size.
- **Measured cost.** A capture run 46 s; a compare run 154 s, most of it `frame_diff`'s per-pixel
  PowerShell loop over the frame. That is why the harness is a research tool and not a `ctest` target.
- **What it saw that nobody had written down.** Entering HELP & OPTIONS and accepting nothing captures
  a screen titled "How to PLAY" whose visible rows read BASIC TUTORIAL and ADVANCED TUTORIAL, while
  one row down from there is CONTROLLER. So that screen's row 0 is a tutorial entry, and
  acceptance_screens.ps1's "a submenu titled How to Play over four pages" describes rows 1-4 without
  accounting for row 0. Left for S2's flow map - the harness reports what it saw and no more.

## The observation baseline, and the floor it does not have (2026-10-04)

E1 of the customization plan is the reference set the later visual work is measured against, and
`scripts/diagnostics/observe_baseline.ps1` is the driver that produces it: two passes per state (capture, then
compare), the second pass's `diff.percent` **being** that state's same-build floor. It writes
`out/observations/baseline/<build>/` (`<build>` = the executable's SHA-256, first 12 digits) with one
PNG + JSON per state and a `summary.json`. `-Resume` reuses a capture instead of booting again,
because a run is fourteen boots and does get interrupted. `observe_ui.ps1` gained `-CompareScale N`
(both frames are downscaled before `frame_diff.ps1`'s per-pixel PowerShell loop sees them), and the
baseline metadata now records the scale, the capture size and the OCR verdict.

- **The baseline's own floors falsified the numbers P3 had recorded.** The harness's first two
  same-build pairs of the title screen differed by 0.046 % and 1.978 %, and a 2.5 % ceiling was taken
  from them. E1's run measured the same state twice more: **18.28 %** then **10.74 %**, and a third
  time at **1.894 %** - all three captures OCR'd as `TO START`, so all three are the same screen. What
  moves is the aurora behind the title: an animation whose phase two runs need not share, and no
  settle time removes a phase difference. A ceiling taken from one pair is not a floor; the 2.5 %
  values are withdrawn.
- **Only three of fourteen states came back under the 1 % default.** `help-options` and `exit-confirm`
  at 0 % and `song-list` at 0.473 %; the rest are 5-85 %, each for a different reason: an animated
  background (title, main-menu 17.71 %, download 14.62 %, leaderboards 10.535 %, controls and
  calibration 5 %), a live scene behind a menu (pause, 56.031 %), a random song (in-song, 72.777 %),
  a race with the splash (boot, 84.972 % - one capture was black, mean luminance 4.4 against 75.2),
  and three routes that captured a different screen than the state's name (main-menu the "Proceed in
  Offline Mode?" dialog, audio-video the help index, credits the Audio/Video page).
- **That last group is the finding that changed the harness.** A same-build `percent` cannot tell a
  change of screen from a change of pixels, so a run that gates on it reports a route miss as a visual
  regression and a visual regression as a route miss. `observe_ui.ps1` now gates on the diff only where
  it can be believed - a state with a settled frame (`Settled` in `ui_states.ps1`, default true)
  compared against a baseline measured at the same scale - and reports `diff.settled` and
  `diff.gates_pass`, so a reader can see which rule ran. Every state whose measured pair exceeded the
  default carries `Settled = $false`: its diff is corroboration and its OCR needle is the control.
  Verified end to end: a same-build title run now exits 0 with `settled=false`, `gates_pass=false` and
  `ocr.matched=true` where the old ceiling had failed it - and that run's `percent` is where the
  `frame_diff` bug below was found.
- **The verification found a bug in `frame_diff` itself.** The end-to-end check printed
  `percent=1.894` for a pair that genuinely differed by **17.768 %**. `frame_diff.ps1` copies each
  frame with `DrawImageUnscaled` into a 96 dpi scratch bitmap, and that method draws at the image's
  *physical* size, so a capture recorded at 288 dpi - the 3840x2160 window at the desktop's 300 %
  scale - became a third-scale copy in the top-left corner with the rest of the frame transparent.
  The give-away was the bbox: `0,0 - 1279,718` on two 3840x2160 images. Fixed by matching the scratch
  bitmap's resolution to the source, after which a direct re-run reported 17.768 %, maxDelta=255,
  meanDelta=3.7665, bbox 0,0 - 3839,2157 - digit for digit what an independent counter returned - and
  the regression checks hold (a file against itself is still 0 % / no change, and the scale-4 path
  still reproduces ~18 %). The floors above are unaffected: they were measured at `-CompareScale 4`,
  where both frames are redrawn at an explicit pixel size into 96 dpi copies. The default path was the
  one that was wrong, so any earlier `frame_diff` percentage taken from a game capture was
  under-reported by roughly the ninth the empty frame implies.
- **`-Resume` is not a same-session guarantee.** The run that produced these numbers reused a capture
  taken 11 h earlier and compared it against a fresh one. The build matched, so it is a legitimate
  same-build pair; nothing else was checked, and the cross-scale warning the driver now prints
  (`baseline captured at scale 1, compared at 4`) is the only other thing it can notice.
- **Not fixed, and left visible.** The route language has no "wait for this text" step, so a dialog
  slower than its `wait:N` leaves the next tap on the dialog; `song-list` is the case where that is
  invisible, because both of its readings were the one-time entry tutorial the save decides, so its
  needle never read and it agreed with itself about the wrong screen. `in-song` accepts *Random Song*
  and writes the save, so the next run starts from a different machine. Both are in observing.md's
  open list; naming the tutorial's owner is S2's.
### B-016: a use-after-free behind `KeSetEvent`, and the two halves of it (2026-10-07)

Found while measuring what a V-Sync-off boot buys R7 ([dlc.md](../tech-guides/dlc.md) §4.3): a boot with
`--vsync=false` was the only configuration that ever died, and it died inside the SDK.

#### The fault

- **`rex::system::XEvent::Set` faulting with `event_ = 0xFFFFFFFFFFFFFFFF`.** Two minidumps
  (`%LOCALAPPDATA%\CrashDumps`, 2026-10-06 20:42:47 and 22:15:08) carry the same
  `EXCEPTION_ACCESS_VIOLATION` at `rexruntime.dll + 0x2C49C8`, with
  `ExceptionInformation[1] = 0xFFFFFFFFFFFFFFFF` - the address the faulting read used. Parsing the
  dumps' module list and comparing the DLL's bytes at that offset against the dumped code page shows
  the same instruction in both (`mov rcx, [rcx + 0x68]` / `mov rax, [rcx]`: `event_.get()` then its
  vtable), and the return address on the stack above it (`rexruntime + 0x4972B4`) is the call site
  inside `xeKeSetEvent`. So the crashing thread was the title's own, calling `KeSetEvent`, and the
  `XEvent` it was given had `-1` where its `event_` member is.
- **`event_` cannot become `-1` on its own.** It is a `std::unique_ptr` that is either null or a live
  host event, so the object was not the `XEvent` the call site thought it had. The offsets agree with
  that reading: `XObject` ends at `0x60` (`manual_reset_`) and `event_` follows at `0x68`, so `+0x68`
  of *any* `XObject` subclass is that subclass's first member or two.

#### The mechanism, measured

Three temporary probes in the SDK (in `xobject.cpp`, `object_table.cpp` and `xboxkrnl_ob.cpp`), then
a one-boot run: `EVREF` on every reference-count transition of an event at or below two, every
`AddHandle`/`RemoveHandle`, `EVNEW`/`EVID`/`EVDEL` on event creation/initialisation/destruction, and
the dispatch header and resolved object of every native-pointer lookup that disagreed with the type
the header claimed (`NOBJBAD`). One boot reproduced the whole chain at millisecond resolution:

```text
[t29736] XamAppEnumerateContentAggregate(255, 00000000, 30097030, ...)
[t29736] EVREF retain this=0x24a52d6d700 handle=F80000FC refs=2
[t29736] EVNEW  this=0x24a52d6d700 handle=F80000FC
[t29736] EVID   this=0x24a52d6d700 handle=F80000FC native=130097018 event_=0x24a52d3f5b0 manual=true type=0
[t29736] EVREF ObDereferenceObject native_ptr=30097018 object=0x24a52d6d700 type=2 calls=85
[t29736] EVREF ReleaseHandle->RemoveHandle handle=F80000FC type=2 refs=0
[t29736] EVREF RemoveHandle handle=F80000FC object=0x24a52d6d700 remaining_handles=0
[t29736] EVREF release this=0x24a52d6d700 refs=1
[t29736] EVREF release this=0x24a52d6d700 refs=0
[t29736] EVDEL  this=0x24a52d6d700 handle=F80000FC guest=00000000
[t30600] NOBJBAD native_ptr=130097018 hdr(type=0 flink=52455800 blink=F80000FC) dispatch_type=0
         handle=F80000FC object=0x24a55d866c0 type=12
```

- **`ObDereferenceObject` was creating the object it was dereferencing, and then killing it.** The
  guest initialises this KEVENT itself - the XDK inlines `KeInitializeEvent`, which is why the SDK
  sees no call for it - so the first thing that happened to guest 0x30097018 was
  `ObDereferenceObject_entry`'s `GetNativeObject`, which *creates* an object for a structure it has
  never been told about and stashes its handle in the dispatch header. The `ReleaseHandle()` that
  follows is the inverse of a reference this SDK handed out (`ObReferenceObjectByHandle`,
  `ObOpenObjectByPointer` and `ObLookupThreadByThreadId` all `RetainHandle` and all say so), but here
  it lands on the *creation's* reference: `handle_ref_count` 1 -> 0 -> `RemoveHandle`, the object
  leaves the table, and the caller's `object_ref` takes the last pointer reference, so the object is
  **deleted** - with the signature and the handle it had just stashed still sitting in the guest's own
  KEVENT.
- **The object table reuses handle slots**, and the title's enumeration churns them: in the same
  millisecond the freed slot `F80000FC` was taken by an `XEnumerator`, and within the run by
  `XThread`s as well. Every later `KeSetEvent`/`KeWaitForSingleObject` on that structure found the
  signature, looked the handle up, and got that thread.
- **Nothing checked the type, so the lookup's answer was used as an `XEvent`.** `GetNativeObject`
  returned whatever the stashed handle named, and its callers cast the result to the type they asked
  for and call non-virtually (`ev->Set(...)` compiles to a direct call to `XEvent::Set`), so the
  aliased object's `+0x68` was read as `event_`. That is the `-1` in the dump: an `XThread` field,
  read as a pointer. Upstream left this as `TODO: assert if the type of the object != as_type`.
- **The window is the frame rate.** The hole needs the title to keep using a structure after the
  object behind it is gone, and the object table to hand the slot on before the next use. Both
  happened on **every** V-Sync-off boot measured (3 of 3, on the first iteration each), where the
  enumeration runs ~2.4x faster - and 1 of those 3 took the second half of the chain and died.
  Of the ~87 `ObDereferenceObject` calls a boot makes, exactly **3** were for events, and those 3 were
  the create-and-kill cases: every other one found an object this SDK had really handed out, and its
  release is balanced.

#### The fix

All four changes are in [patch 0012](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/rexglue-sdk/0012-stale-native-object-handles.patch):

- **`XObject::LookupNativeObject`** follows a stashed handle only while it names an object of the type
  the dispatch header claims, and never creates one. `GetNativeObject` uses it, so a structure whose
  handle cannot be followed - closed by the guest, or removed with its object - is now treated exactly
  like one that was never initialised: it is initialised again, which is what the create-on-first-use
  path was always for. Rate-limited `warn` lines in the log say when it happens and what the handle
  had become.
- **`XObject::GetNativeObject<T>`** checks the caller's expectation on top of the header's, which is
  the `TODO` above made real: an entry point that asks for an event and is handed a semaphore now gets
  nothing (and the callers already handle "no object" for every Ke* entry point) instead of reading a
  foreign object's fields through a typed pointer.
- **`ObDereferenceObject`** must find the object, not make one. It is the only call site in the SDK
  that created an object it was releasing.

#### Verified

- **Before:** 3 of 3 V-Sync-off boots opened the hole on the first iteration and one crashed with the
  dump signature above. **After:** 13 of 13 V-Sync-off boots (three loops, 4 + 6 + 3) log **zero**
  anomaly lines and zero `[FATAL]`, and reach the main menu in 49.3-76.6 s - which is also the
  confirmation that the lever is worth documenting: the same warm boot with V-Sync on measures 78.8 s.
- `scripts/acceptance/acceptance_song.ps1 -DlcLibrary "D:\Songs"` plays the same song the V-Sync-on
  baseline plays (225 s) with `Boot`/`SongList`/`Playing`/`Results`/`SongSeen` true, no `[FATAL]` and a
  clean shutdown - measured with `REX_VSYNC=false` (before and after the fix) and with V-Sync on;
  `scripts/acceptance/acceptance_save.ps1` passes its three legs (change, reload, revert), which is the path that
  tears objects down and restores them; `ctest` is 14/14.
- **One standing limit.** The lookup can still be handed an object of the *right type* that is the
  wrong object, if the slot was taken by another event between the structure's last use and the next.
  The SDK keeps no pointer-to-object link for objects the guest initialises itself
  (`InitializeNative` never records the guest pointer, so `guest_object()` is 0 for them), so identity
  beyond the type is not checkable there. That case is silent - the guest signals or waits on a
  different event of the same type - rather than fatal, and it is the reason the type check is the
  fix and not a full identity check.
