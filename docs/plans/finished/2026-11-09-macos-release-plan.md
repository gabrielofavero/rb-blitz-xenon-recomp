# macOS release plan

**Status: finished.** The delivered macOS work includes the native Apple Silicon build, the direct build/run route, and an audited development app and installer with game import and optional Ultimate setup. Intel, clean minimum-OS upgrades, and the complete installed-player matrix remain unverified in the recorded evidence. See the [macOS installer guide](../../../installer/macos/README.md) for current packaging behavior and release qualification, and the [Linux release plan](../in-progress/2026-11-09-linux-release-plan.md) for the active Linux work and shared Windows regression evidence.

## Package and player path

The native `.pkg` installs **Rock Band Blitz.app** at `/Applications` with the stable bundle and package ID `io.github.gabrielofavero.rbblitz`. The version comes from `installer/config/pins.toml`. Bundle relocation is disabled and upgrades replace the existing app. The package contains the authored runtime, approved dependencies, and licensed assets and notices. Players supply their own supported Xbox 360 package or extracted folder. Optional Ultimate and DLC remain separate from the distributable.

The package component starts the Cocoa importer as the logged-in desktop user. The importer validates the source and stages game data under that account. It activates verified data atomically and preserves the previous import on failure. Writable data lives in the app-specific Application Support directory, with a separate Caches directory. The app and its resources stay read-only at runtime. The original package design used an unsigned installer and an ad hoc signed app. The [installer guide](../../../installer/macos/README.md) documents setup and the per-item security override.

## Build and audit design

Build each advertised architecture on a Mac with pinned Xcode, CMake, Ninja, the ReXGlue SDK, and a private supported game input for code generation. The Mac Vulkan path uses MoltenVK. Use `lipo` and `otool` to verify slices, minimum OS and dynamic dependencies. Audit the complete app, then expand the `.pkg` and compare file hashes and modes. Exclude retail data, keys and credentials, owner-specific and build paths, and unapproved assets and dependencies.

The original package layout followed the sibling project's `pkgbuild` pattern. The app and package manifests are in `installer/config/platform-packaging.json`. See the dated inventory below for the resource layout developed during packaging, and the installer guide for the current layout and deployment requirement. The shared settings policy hides Renderer and forces Vulkan on macOS, including when a settings file contains a DirectX choice.

## Dated implementation and evidence

**Mac build structure prepared on Windows, 2026-11-10.** `installer/macos/build.sh` adapts the sibling project's native preflight/build/stage sequence to the ReXGlue CMake presets. The shared portable importer is now a macOS CMake target with a Cocoa pre-game picker, preview, progress/cancel, recover/reimport and Finder-launched handoff to `rb_blitz`. `Info.plist.in` names that launcher. `installer/macos/package.py` renders the pinned version, stages the explicit app manifest including the SDK's Vulkan/MoltenVK files, makes an `.icns`, inspects Mach-O slices and load paths, and defines `pkgbuild` plus expanded-payload comparison. The package command is gated by pending native dependency, Xcode/CLT, icon and full audit checks; controller assets, third-party notices and any additional native libraries need a reviewed final manifest. This is source structure only: no Mac compilation, `.app`, `.pkg`, Finder launch, Vulkan rendering or game UI has been observed. The target minimum OS and both architecture promises remain provisional until real Mac tests.

| Date | Machine/target | Command or evidence | Result and limit |
| --- | --- | --- | --- |
| 2026-11-10 | Windows x86-64, Mac source preparation | `python installer/tools/check_platform_packaging.py`; `python -m py_compile installer/macos/package.py`; `bash -n installer/macos/build.sh` through WSL | Metadata, Python and shell syntax passed; the macOS CMake/Objective-C++ build and stage/package commands require a Mac. |
| 2026-11-10 | Windows x86-64, shared regression | `cmake --build --preset win-amd64-release`; `ctest --test-dir out/build/portable-import -R '^portable_import$' --output-on-failure`; `ctest --test-dir out/build/win-amd64-release -R '^(settings_service\|settings_screen\|settings_migration\|game_restart\|crash_diagnostics)$' --output-on-failure` | Windows release linked; portable importer and five focused non-UI suites passed. No Mac native UI or package test was run. |

**Native Mac bring-up, 2026-11-15.** On Apple M1,
macOS 27.2.1, the internal `mac-arm64-release` game now links with Xcode 26.0.1
(17A400), AppleClang 17.0.0/SDK 26.0, CMake 3.31.6, Ninja 1.13.2, and Python
3.12.16. The owner-supplied Downloads STFS package was extracted to ignored
`game/` and all three supported fingerprints passed. The SDK was initialized
at the existing pin and the tracked patches replayed without changing its gitlink.

Native compilation exposed Windows memory APIs in graphics probes/HUD layout,
a missing platform transfer declaration, unavailable libc++ `atomic<shared_ptr>`
specializations, Windows-only guards around shared menu/music/progress logic,
and the SDK ICD staging path defect. The fixes use native memory queries/protection,
shared-pointer atomic operations and scoped platform guards; SDK patch 0064 fixes
the ICD lookup. The first boot created an M1 Vulkan device/window but crashed from
recursive `RTLD_DEFAULT` import lookup. A second reached guest graphics but exposed
crash diagnostics replacing the SDK's recoverable SIGBUS handler. Import lookup
now selects the SDK module and diagnostics preserve existing signal handlers.
The first successful relaunch reached the pre-A title phase
(`out/macos/internal-game.log`). Installer work paused during internal game testing.

**Mac texture artifacts, 2026-11-15 [measured].** Screen captures reproduced
dotted triangle diagonals, sprite bounding boxes and text outlines on M1 with
MoltenVK 1.4.1. Base-mip-only sampling removed them, identifying the derivative/LOD
path. A synthetic native Metal reproduction isolated non-inlined `optnone`
precision helpers before derivatives. SDK patch 0065 replaces affected fragment
arithmetic with NoContraction Fma equivalents on MoltenVK, retaining mipmapping
and the existing MSAA mode; shader storage version 13 invalidates old translations.
The production-builder headless Vulkan regression reports zero bad gradient
pixels at 1×, 2× and emulated-2×-via-4× sampling, including a separate-rounding
check with runtime inputs. Disabling the workaround reproduces 1,124 bad pixels
at 2× (`out/macos/gradient-baseline.log`). The rebuilt title screen and autosave
notice are visibly clean (`out/macos/texture-fma-title.png`,
`out/macos/texture-fma.png`); this is startup rendering evidence, not gameplay
acceptance. Keyboard automation is still blocked by macOS accessibility access.
Full-song graphics, audio and input acceptance remain unverified.

**Mac Auto and visibility, 2026-11-15 [measured].** The owner reported black
after switching away/back and top/bottom bars with Auto. Auto was saved, but
the Windows-only display probe returned 0×0 on Mac, selecting 1280×720. Native
SDL/Cocoa probes now measure backing pixels, usable area and frame decorations;
Retina window sizes convert to points even when no shrinking is needed. An
initial native 2880×1800 attempt exposed a 4.5 GiB scaled resolve allocation
exceeding this M1's 4 GiB Metal buffer limit. Native capabilities now exclude
unallocatable scales; Auto prefers the highest supported size with the exact
display aspect. M1 selects 1152×720 at 2×, yielding 2304×1440 on the 2880×1800
screen. `out/macos/display-final-game.log` records the plan, and
`out/macos/display-auto-title.png` shows a clean title filling the screen.
The development failure's recovery journal was backed up under `out/macos/`
and cleared; the owner's saved Auto token was retained.

The pre-fix sample (`out/macos/focus-black-sample-full.txt`) has the UI thread
in Metal drawable acquisition and the GPU thread waiting for its queue. SDK
patch 0066 skips queued/expose paints while hidden/occluded and retains the
live Metal swapchain on same-size focus gains. A blank capture during the
post-A guest transition (`out/macos/display-after-return.png`) is separate
from the owner's task-switch result. Automated external app
activation returned success without changing the foreground application, so
the owner was asked to verify an actual switch away/back after the rebuild.
The owner confirms the picture returns normally after switching away/back
on the rebuilt game (`out/macos/focus-preserve-normal-game.log`).
An optional fast-start diagnostic hit
an unrelated guest null read; it was stopped and the normal startup restored.
The `settings_graphics`, `window_policy`, `settings_screen` and
`vulkan_fragment_gradient` suites pass (`out/macos/display-final-tests.log`).

**Mac startup cache, 2026-11-15 [measured].** The native content-ready/base-panel
hooks were compiled only on Windows, leaving Mac waiting indefinitely. Enabling
the shared hooks exposes the real preparation result. SDK patch 0067 then fixes
macOS append-stream header reads and the Clang packed Vulkan recipe layout;
compile-time assertions retain the canonical Windows format. It also preserves
valid unsupported recipes instead of truncating the un-compacted stream. The
rebuilt native game imports 409 supported recipes, skips 25 unsupported geometry
recipes, and successfully prepares 409/409 with zero failures or missing entries.
The continuation releases once after 59,153 ms, and the owner confirms preparation
completes (`out/macos/cache-portability-game.log`). Preparing-state Skip now cancels
optional work without joining the extraction worker on the guest thread and uses
the saved main-menu continuation rather than native Back. The authored menu test
proves that route; live Skip navigation remains unverified. The `menu_payload`,
`preparation_assets`, and `preparation_state` suites pass
(`out/macos/cache-gate-tests.log`); all 66 SDK patches replay without drift
(`out/macos/cache-portability-patch-check.log`). Installer work was paused at this point.

| Date | Machine/target | Command or evidence | Result and limit |
| --- | --- | --- | --- |
| 2026-11-15 | Mac arm64, importer | Build `installer/portable`, then CTest `portable_import` | Shared importer and Cocoa launcher linked; synthetic importer suite passed. The real package also extracted and matched the production fingerprints without UI. |
| 2026-11-15 | Mac arm64, internal game | `cmake --build --preset mac-arm64-release --target rb_blitz`; logs under `out/macos/` | Game, native runtime, Vulkan/MoltenVK and controller validator linked. All 1,182 declared controller files validated and staged for internal play. No gameplay acceptance claimed. |
| 2026-11-15 | Mac arm64, focused regressions | CTest `guest_memory`, `runtime_symbol`, `crash_diagnostics_posix`, `settings_screen` | Four suites passed: unaligned protected writes restore permissions; SDK lookup bypasses the host override; recoverable signal handlers survive diagnostics installation; settings authoring remains valid. |
| 2026-11-15 | M1, MoltenVK fragment gradients | `vulkan_fragment_gradient`; `out/macos/gradient-test.log`; `out/macos/texture-final-build.log` | Production arithmetic passes the headless GPU regression at 1×/2×/4× with separate rounding preserved; baseline fails at 2×. Native game rebuilt; startup text and title textures observed without the reported artifacts. Gameplay acceptance is pending. |
| 2026-11-15 | Mac arm64, packaging implementation | `python3 -m unittest discover -s installer/tests -p '*packaging_tests.py' -v`; `out/macos/packaging-tests.log` | 13 non-UI checks passed using tiny non-game Mach-O fixtures and real `pkgbuild` expansion. Authored icon converted. Actual game app/package staging and final inventory remain pending; no release package has been produced. |

The package implementation now includes controller validation and dependency
notices, rewrites actual dylib IDs/rpaths, signs final bytes ad hoc, checks every
Mach-O slice/minimum OS/signature and real rpath resolution, scans large binaries,
verifies the embedded portable graphics catalogue, and compares the entire expanded
package payload and modes. A development-package route retains the release gate.
Architecture-specific native audit records are still required before it can run.
Windows regression builds are unavailable on this Mac; Intel Mac, installed Finder
launch, unsigned security flow, Ultimate picker/download, guest repair route,
update preservation, graphics and gameplay acceptance remain open.

**Apple Silicon installer and direct builder, 2026-11-16 [measured].** Packaging resumed alongside a separate direct build/run path modeled on the
sibling Zombies project. `sh scripts/macos/build.sh` now verifies private `game/` input,
builds the native Release game, and stages all 1,182 validated controller files.
`--source` accepts a supported package or extracted folder through the SDK-free
`rb_blitz_import` CLI; the atomic transaction preserves existing extra files.
`sh scripts/macos/run.sh` and `out/macos/Run Rock Band Blitz.command` launch this
local build without installing or entering the app's importer. The builder itself
does not start the game. The owner's newly downloaded 512px Blitz icon is preserved
as the Apple source; the Swift generator adds only the rounded border/padding for
macOS and makes a separate opaque, unmasked square for future iOS use.

The actual bundle audit found two gaps absent from the earlier fixtures:
`install_name_tool` rejects removing and adding the same rpath in one invocation,
and signing rejects controller PNGs in `Contents/MacOS`. The packager now retains
canonical existing rpaths. Authored resources and the SDK-supported Vulkan tree
live under `Contents/Resources`; the launcher and game resolve bundle resources
there, while direct builds retain executable-adjacent resources. The native test
fixtures include an existing `@loader_path` and the corrected resource layout.

`sh installer/macos/build.sh --development` built
`out/macos/packages/RockBandBlitz-0.1.0-mac-arm64-development.pkg` (65 MiB displayed).
The app and expanded package contain 1,229 files and seven arm64 Mach-O images.
Signature, CPU, declared macOS 13.0 minimum, actual loader resolution, content/path
scans, embedded preparation catalogue, expanded file hashes and modes all passed.
The only external dependencies are Apple system libraries/frameworks, including
`/usr/lib/libcurl.4.dylib`. Measured Apple Silicon dependency and Xcode/SDK/compiler
inputs are recorded in `platform-packaging.json`; other architectures retain
their pending gates. The package is unsigned and the app is signed ad hoc.
Release acceptance remains closed. The owner chose to perform installation and
first-launch testing themselves; no installed app/UI test was run in this pass.

| Date | Machine/target | Command or evidence | Result and limit |
| --- | --- | --- | --- |
| 2026-11-16 | M1, native Release | `sh scripts/macos/build.sh`; `out/macos/direct-build-final.log` | Game/importer/controller validator linked; 1,182 controller files staged; local Finder command created. No game launch. |
| 2026-11-16 | M1, initial base-only app/package | `sh installer/macos/build.sh --development`; `out/macos/installer-package.log`; archived artifacts under `out/macos/packages/previous-base-only/` | Real `.pkg` built and expanded payload matched all 1,229 signed-app files and modes. SHA-256 `df5b852d0942f13d53727f4d4571ef72297ba92e61e5405db630553a8116c151`. Superseded below by the Ultimate-capable build. No installation. |
| 2026-11-16 | Mac, packaging fixtures | `python3 -m unittest discover -s installer/tests -p '*packaging_tests.py' -v`; `out/macos/installer-tests.log` | 14 tests passed, including native package expansion, relative-rpath retention, and toolchain pin rejection. |
| 2026-11-16 | Mac, import core/CLI | CTest in `out/build/macos-import`; `out/macos/importer-tests.log` | `portable_import` and `import_cli` passed. CLI cases cover spaces in paths, verification, corrupt source rollback, and local DLC preservation. |

Apple's `iconutil` reported `Invalid Iconset` inside the agent sandbox for a valid
PNG set; the same conversion and full native packaging succeeded outside that
sandbox. The normal build script requires no system installation or launch to
produce its artifacts. Windows regression builds, Intel Mac, clean macOS 13,
installed Finder launch, unsigned security flow, update preservation and the
remaining installed-player flows remain unverified.

**Optional Ultimate added, 2026-11-16 [measured].** Testing the initial package exposed a missing Ultimate setup choice. The Cocoa launcher now
offers the pinned official download, a local ZIP/extracted folder, or Play without
Ultimate after base import. Skip/success is remembered outside the app; failed or
canceled first setup remains retryable, and `--ultimate` explicitly reopens the
choice. The game's Game Version setting selects the installed mod.

The native core reuses the Windows helper's config embedder/parser, release pins,
ZIP/inflate reader, path validation, SHA-256 and fingerprint code. The download
uses Apple's system libcurl with HTTPS-only redirects, cancellation and strict
size/hash checks. Local revisions retain Windows's mismatch-warning policy.
The existing portable import transaction commits the overlay and restores old
files on cancellation/failure. The mod's `default.xex` is excluded, and neither
the mod archive nor its extracted data enters the package manifest. The direct
builder accepts `--ultimate` and `--ultimate-source ZIP_OR_FOLDER` too.

The real pinned 2.11 download and install passed in
`out/macos/ultimate-download-check/` against an isolated synthetic base tree;
both installed payload fingerprints matched. No game was launched. Four native
CTest suites pass (`ultimate_cancel`, `portable_import`, `import_cli`,
`ultimate_cli`), covering ZIP/folder import, traversal rejection, corrupt archives,
base preservation, XEX exclusion, cancellation before download and rollback after
moving the previous overlay (`out/macos/ultimate-tests.log`). The new Release
build/package passed the complete app/expanded-payload audit again
(`out/macos/ultimate-game-build.log`, `out/macos/ultimate-package.log`). The latest
package SHA-256 is
`4658702aeaf32e0ce2429a210a730f036243934d9aa2442ea8c419ae3176a5d5`.
It replaces the base-only package at the usual output path; the old artifact is
archived. Manual installation, picker and Ultimate gameplay checks were pending in this record.

## Recorded release qualification

The development package audit demonstrated the Apple Silicon artifact and its expanded payload. The original release checklist also covered installed Finder/Dock launch, first-open security for both package and app, clean minimum-OS installation and update, uninstall/data retention, import and repair failure, a full song and results, Ultimate and DLC, store and Messages, settings, keyboard/mouse/controller input, audio, saves, Retina/fullscreen, sleep/resume, restart and crash recovery. Consult the [current installer guide](../../../installer/macos/README.md) and [known issues](../../reference/known-issues.md) for the limits on those routes.

Intel native qualification and a universal package required separate architecture and dependency validation. Any publication follows the shared version and per-artifact SHA-256 convention and the acceptance evidence for that artifact.
