# The distributable: what ships, and what must never ship

The release-readiness item asks for a negative claim: no retail data, no symbol taken
from a proprietary database, no credential and no machine-specific path in the installer
payload or in a packaged build. A negative claim is worth exactly as much as the check
behind it, so this file describes that check - [`scripts/setup/audit_distributable.ps1`](../../scripts/setup/audit_distributable.ps1),
whose exit code is the answer - and the one thing it found.

The [Xbox Dev Mode packager](../../installer/xbox/README.md) has three modes.
The probe packages its diagnostic executable, DLL, manifest and project icons.
The private bundled mode fingerprints and stages retail and Ultimate archives
with checked runtime binaries, resources and notices. Keep this AppX local.
The public importer stages the shared runtime and project resources under its
own AppX identity. Its archive audit rejects `Game/` and `Import/` paths and
game container, executable, archive and ZIP file extensions before signing.
Users upload the retail input and optional Ultimate ZIP to the console after
installing the AppX.

This audit currently covers the Windows PE/Inno payload. The Linux ELF and macOS
Mach-O/package manifests and their negative checks are defined in the
[Linux release plan](../plans/in-progress/2026-11-09-linux-release-plan.md) and the
[macOS release plan](../plans/finished/2026-11-09-macos-release-plan.md);
the earlier Apple Silicon development app/package passed its native audit on 2026-11-16.
The migrated SDK requires macOS 13.3 and a modular runtime payload; that package
layout still needs a fresh native audit.
Linux and Intel packages and macOS installed-player release acceptance remain pending.

The experimental [iOS CLI](../../installer/ios/README.md) deliberately creates a
**private** IPA containing the owner's verified game input. It is not a public
distributable and must not be uploaded as a release artifact. Its packaging
checks cover iPhoneOS arm64 images, framework dependencies, file hashes and ZIP
integrity; they do not replace the public desktop payload's no-retail-data audit.
Signing and device gameplay acceptance remain distinct gates.
The separate `sh scripts/ios/build-importer.sh` route omits retail and Ultimate
assets. Its packager requires a linked importer identity, rejects game/mod asset
paths, and records `assetMode = importer`, `containsPrivateGameData = false` and
the file inventory in the sidecar. Users supply retail content through the device
picker; downloading Ultimate requires their explicit first-run choice. Both
routes still need device signing and hardware acceptance.

The Android candidate flow checks the final signed APK against the asset-free importer
stage. It verifies the deployment certificate, package identity and versions, ARM64
ELF dependencies and build IDs, 16 KiB alignment, and the packaged resource inventory.
Native symbol files stay in the private build stage for crash symbolication. The
development APK with bundled assets has its own package identity. [Android release plan](../plans/in-progress/2026-11-29-android-release-plan.md)

Windows payloads also carry `Collect Diagnostics.cmd` and
`collect_diagnostics.ps1`. They create a local, bounded report ZIP from the
selected diagnostics folder, with evidence digests and collection-time build
hashes. The build stages the scripts beside the executable; payload provenance
includes both so a collector-only edit invalidates an old snapshot. See
[sharing stutter diagnostics](../engine/diagnostics.md#sharing-stutter-diagnostics).
The Prompt 2 Linux stage recipe in `installer/linux/package.py` now copies only
declared files and rejects non-ELF target binaries and obvious retail/resource
signatures. It deliberately refuses `.deb`/`.rpm` generation until the native
dependency inventory and full payload audit can be completed on Linux.
The macOS source recipe in `installer/macos/package.py` similarly stages an
explicit app tree, checks Mach-O architecture and linked paths, and defines a
post-`pkgbuild` payload comparison. The earlier Apple Silicon app and expanded package
passed these checks on 2026-11-16: 1,229 files, seven arm64 Mach-O images, relative library
resolution, macOS 13.0 binary minimum, signatures, content/path scans, and matched
file hashes/modes. Resources use `Contents/Resources`, with code in
`Contents/MacOS` and the SDK-supported Vulkan resource tree. Packaging inputs are
pinned per architecture; `--development` makes a local unsigned installer while
the installed-player release gate remains closed. No retail source is staged.
The package's reviewed component script runs Xbox 360 import and then optional
Ultimate setup as the active desktop user before Installer completes. Expanded
package auditing also checks the exact script bytes and executable permissions.
`installer/config/platform-packaging.json` now records the proposed Linux and
macOS stage paths and the pinned nFPM archive; `python
installer/tools/check_platform_packaging.py` validates their metadata and
refuses a stage audit until native dependency inventories and Mac packaging
inputs are completed.
Prompt 1's portable importer is source shared with the Windows helper, not a
new packaged binary. The native store adapter now requires libcurl 7.62+ at
build time; its shipped versus system dependency choice remains a native
inventory gate on Linux. The measured Apple Silicon package uses Apple's
`/usr/lib/libcurl.4.dylib`; other native dependencies are bundled or OS frameworks.

```
.\scripts\setup\audit_distributable.ps1
```

| Check | What it looks at | What it would catch |
| --- | --- | --- |
| `inventory` | `installer\out\payload` against the allow-list in `make_payload.ps1` and against `payload-manifest.toml` | a stray `rb_blitz.toml`, a `.pdb`, a `logs\` directory, a file nobody meant to ship |
| `preparation` | locator/recipe schema, complete embedded JSON, release SHA-256 and source/per-path counts | stale executable/catalogue pair, accidental shader bytes/native fields, incomplete paths |
| `retail-data` | every payload file against `config/game_fingerprints.toml`, by size and digest, by extension, by container magic at offset 0, and by carrying the entrypoint's own first or last 4 KiB | the dump, or part of it, being copied in |
| `mod-data` | the same against `installer/config/ultimate_fingerprints.toml` | the community mod being mirrored into the payload |
| `credentials` | the payload, the helper, the setup executable and the three config files, for private keys, provider tokens, JWTs, `Authorization:` headers and word-level key names | a token or key committed into a shipped file, or a second copy of the console's XEX key |
| `symbols` | every payload PE, for a COFF symbol table and `.debug` sections, plus any guest-address label that ships as a string | a build that stops stripping, which is how a name from somebody else's symbol database would travel |
| `machine-paths` | the payload, the helper, the setup executable and the generated config, for the build machine | the path of the developer's disk shipping inside the product |
| `tracked-tree` | `git ls-files` | game data or a binary artefact being committed into a repository anybody can clone |
| `cover art` | the committed app art under `assets\icon\` — `blitz.ico` (compiled into the game and the setup by their `.rc` files), `blitz.png` (the wizard badge; `blitz-mono.png` is the alt's companion; `blitz-mono.ico` is the retired settings application's exe icon, kept) — and the wizard's large image, which `tools\make_art.ps1` *generates* on the build machine into `assets\installer\` | an unlicensed cover image entering the tree or the payload. The ladder is a build product because the artwork is not ours to license ([D11](../plans/finished/2026-09-27-launcher-plan.md)), which is also why absence is a supported configuration rather than a build failure |
| `helper reuse` | the installer's helper, which compiles `src\util\sha256.cpp` and `src\util\game_fingerprint.cpp` **from the emulator tree**, against the checks that apply to a shipped binary — `credentials` and `machine-paths` scan `installer\out\generated\*` and `installer\out\dist\*.exe`, not only the payload | a credential or a build-machine path riding along in code that is shared with the game, and the rules the installer enforces drifting from the ones the runtime enforces. Note that `symbols` looks at the payload's own PEs only: the helper's symbol story is its Release build, not a check |

Evidence lands in `out/distributable-audit/` - one text file per check with the matches
behind the verdict, plus `summary.json`. Exit codes: 0 every check passed, 1 something
failed, 2 the audit could not measure what it needs (a missing `llvm-readobj`, or a
`make_payload.ps1` whose allow-list it could not read).

## What the payload is

The executable payload includes `rb_blitz.exe`, its `rb_blitz_load_monitor.exe` companion, configured modular SDK libraries, SDL3/provider modules and backend runtime dependencies. The canonical [runtime module inventory](../../installer/config/runtime-modules.json) and [runtime license inventory](../../installer/config/runtime-licenses.json) are consumed by [runtime_inventory.py](../../installer/tools/runtime_inventory.py). Packagers and diagnostics use that contract rather than a fixed pair of SDK DLLs. Backend gates select required modules; platform import/SONAME/framework checks reject missing or undeclared dependencies. Linux includes the Vulkan loader SONAME link; iOS uses direct MoltenVK frameworks without a desktop loader/ICD.

`payload-manifest.toml` records staged file sizes and digests. It includes the diagnostics collector and validated read-only `assets/messages/feed.json`; safe local PNG/JPEG feed images remain bounded to 1 MiB each. The inbox hook currently supports built-in materials, so local-image feeds remain refused for publication; see [known-issues.md](../reference/known-issues.md). Controller resources and VC++ runtime files follow the platform packager's explicit inventory. Private retail and mod assets remain excluded from desktop distributions.

The former `rexruntime.dll` / `rexgpu-xenos.dll` payload and measured tables below describe pre-v0.11 builds. They remain baseline evidence, but cannot validate the migrated modular payload. Native Linux/macOS/iOS package and installed-player checks for the new stack remain unproven until run on those hosts.

The game data is always the user's own, supplied as an STFS package or an extracted
folder, and Rock Band Blitz Ultimate is downloaded from its own GitHub release while the
installer runs - never mirrored, re-hosted or bundled. `installer/README.md` and
[ultimate-compat.md](ultimate-compat.md) are the policy; this file is the check.

Owner-authored controller layouts are staged separately from the executable
payload. `installer/tools/stage_controller_schemes.ps1` discovers the authored
direct v2 folders under `assets/controller/`, validates them, and writes explicit
Inno `[Files]` entries for their manifests and declared PNGs. The 94 declared
keyboard/mouse PNGs are staged separately as an internal resource, outside the
selectable controller catalog. Undeclared PNGs, editable SVG masters and the
gitignored game-art references are excluded. Version 1 user packages remain
accepted at runtime. The authored PlayStation 3 layout is staged with the other layouts.
Originality and redistribution rights for new artwork still require owner review
before release.

The installer also includes the original controller authoring kit beside the
game: `assets/controller/README.md`, `Attributions.txt`, `slots.toml`, blank
templates, and the two example packages. These files are Inno-managed install
assets, separate from the executable payload manifest. Player custom packages
go under the selected `user_data_root/controller_schemes/` and are not part of a
release or update.

## The one finding: `__FILE__`

The historical 2026-09-28 run of the audit failed `machine-paths`, and the failure is the reason the check
exists. Every `REXLOG_*` and `REX_ASSERT` macro expands to a `__FILE__` literal, so each
source file that logs anything contributes its own path to the binary's string table - and
because the compiler is invoked with absolute paths, that path was the checkout's:

| File | Hits before the fix | After |
| --- | --- | --- |
| `rb_blitz.exe` | 8 | 0 |
| `rexruntime.dll` | 122 | 0 |
| `rexgpu-xenos.dll` | 18 | 0 |

The samples were unambiguous - `…/rb-blitz-xenon-recomp/src/hooks/dlc.cpp`,
`…/src/rb_blitz_app.h`, `…/generated/default/rb_blitz_pch.h` - and they named the
developer's disk (`D:/dev/…`) inside a product that is about to be handed to
somebody else. It is not a credential and not game data; it is the third of the item's four
questions, and it was a real answer: *yes, a machine-specific path reached the payload*.

The fix is the compiler's own mapping, set before the direct SDK `add_subdirectory()` call in the parent CMake file so that it inherits the directory property - the SDK's own DLLs had the most
hits, and a fix that only covered our sources would have left them:

```cmake
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
    add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}=.")
endif()
```

A log line that used to say `<checkout>/src/hooks/dlc.cpp`
now says `./src/hooks/dlc.cpp`: still useful, no machine in it. The same flag makes the
generated code and every object file independent of the tree's location, which is what a
reproducible build needs anyway. MSVC is not covered by it - it needs `/pathmap` for debug
info and `/d1trimfile` for the `__FILE__` literal, and nothing here builds the game with
it - so the audit is what refuses a payload that leaks, whichever compiler produced it.

## The audit can fail

A check that has never gone red is a hope, so the two failures worth being able to
reproduce are reproduced. Copy the payload, append a checkout path to one of its binaries
and the recorded dump's first 4 KiB to another, correct the two sizes and digests in
`payload-manifest.toml` so the inventory check still passes, and point the audit at the
copy:

```powershell
# a copy of the payload, then: append "D:\\dev\\rb-blitz-xenon-recomp\\src\\leaked.cpp"
# to rexgpu-xenos.dll and the first 4096 bytes of game\default.xex to rexruntime.dll, and
# update their size/sha256 in payload-manifest.toml.
.\scripts\setup\audit_distributable.ps1 -PayloadDir out\distributable-audit\negative-control\payload -SkipSetup
```

Measured 2026-09-28: `retail-data` fails on the dump's bytes and `machine-paths` fails on
the injected path (twice - the literal and the repository-name needle both match it), the
other five checks pass, and the process exits 1.

## What is *not* a finding

Things the audit sees and deliberately does not treat as defects, recorded here so a future
reader does not have to re-derive the reasoning:

- **The build stamp carries a timestamp.** `rexglue-v0.10.0.0-dev.unknown-win-amd64-Release@20260928_1827`
  is in the executable, and the docs treat it as the point: a log says which build it is
  ([toolchain.md](toolchain.md), [build-and-run.md](build-and-run.md) §4). It names no
  machine and no person.
- **The SDK contains the console's XEX key.** The runtime reads the user's own dump using the SDK initializer in `rexglue-sdk/src/filesystem/xex.cpp` (`kMasterKeys`). The prior runtime used `src/system/xex_module.cpp` and `xe_xex2_retail_key`. It is a public constant of every Xenia-derived runtime, it is not this
  project's secret, and there is exactly one copy: `scripts/xex/decrypt_xex.py` reads it from
  the SDK rather than carrying a second one ([rb3-references.md](../reference/rb3-references.md) §9).
  The bounded source parser supports the exact v0.11 initializer and legacy baseline without duplicating key material. It prints no keys or session values; the audit reports source/declaration metadata only. What the audit checks is that **we** add no literal of our own.
- **The project's own names.** `sub_821D0A18`-style labels, hook names and guest addresses
  appear throughout the repository's docs and source, which are public under GPL-2.0. What
  must not travel is a name from *somebody else's* dump of symbols, and the way to be sure
  of that is that no symbol table travels at all - measured, not assumed: all seven payload
  PEs report `PointerToSymbolTable: 0x0` and no `.debug` section.
- **Fifteen paths that are nobody's secret**, listed in full in
  `out/distributable-audit/machine-paths.txt` so that the next reader does not have to
  re-derive them: `D:\a\_work\1\s\binaries\…` in the four Microsoft CRT DLLs (Microsoft's
  own CI path, baked into their binaries), `C:\Windows\Fonts\msgothic.ttc` and
  `C:/Windows/USB_Vibration` in `rexruntime.dll` (the font and XInput device paths the SDK
  looks for), and `C:\Coding\Is\issrc-build\Components\ChaCha20.pas` in each setup
  executable (Inno Setup's own build path, inside ISCC's compiled script). None of them
  names this machine or this checkout, and none of them is ours to remove - which is why the
  check fails on *this* checkout's path and reports the rest.

## What this does not cover

- **The setup executable's interior.** Inno Setup compresses what it embeds, so the setup
  exe is scanned as a file (its own strings, its version info, its `[Files]` list) but the
  payload inside it is not re-extracted: what lands on a user's disk is the payload the
  audit already read, and the setup exe is a function of it. `installer/build.ps1` prints
  the exe's size and SHA-256 for a release to publish.
- **The install-time downloads.** The audit does not fetch the Ultimate release; the pinned
  URL and its SHA-256 are checked in `installer/config/pins.toml`, and the upstream artefact
  is somebody else's to vouch for.
- **A first-party installer build is not byte-reproducible.** ISCC embeds the payload it
  finds, so the published checksum has to be the one measured on the release run. The audit
  makes no claim about that beyond the payload's own digests.
- **Legal questions the tooling cannot answer.** "May this be redistributed" is decided by
  the licence rules in [rb3-references.md](../reference/rb3-references.md) §9 and the provenance table
  there, not by a string scan. The audit's job is narrower: nothing *unintended* is in the
  payload.
- **The uninstaller and the install manifest.** They write on the user's machine, not into
  the payload, and they record the user's own paths - which is what a report the user
  attaches to a bug is for.

## Shader preparation payload (P9, 2026-10-25)

Build the release before taking a snapshot. CMake stages
`graphics-preparation.json` alongside the executable; `make_payload.ps1` ships
it only if its full normalized text is embedded in that executable. The native
extractor is compiled in; Python and retail shader records are not shipped.
The payload manifest fingerprints the JSON and records `[graphics_preparation]`
identity/counts. The runtime reads its embedded copy. Updates retain compatible
local discoveries and saves; corrupt stores repair at next preparation.
The audit rejects shader/native store extensions and magic even if renamed.
See [shader-cache.md](../engine/shader-cache.md) part 9 for the release evidence,
troubleshooting, cold/warm timings and the unproven installed/UI gates.


### Current iOS package replacement (2026-11-26)

Reuse the existing iOS build directories and `out/ios/packages/`. Each mode keeps
one current filename: `RockBandBlitz-0.1.0-arm64-ios.ipa` or
`RockBandBlitz-0.1.0-arm64-ios-importer.ipa`. The packager stages, audits and checks
the ZIP before atomically replacing that mode's IPA. Failed staging or archive
validation preserves the previous artifact and audit; the other mode is unchanged.
The audit sidecar records signing state and the resulting SHA-256. See the
[iOS builder](../../installer/ios/README.md) for signing and installation.
