# Portable desktop packages

**Status** — Desktop development ZIPs implemented. Native release acceptance and
the full Advanced experience are pending. The development ZIP, first-launch
setup, and relocatable `Data/` layout are described in the
[development commands](../../../scripts/dev/README.md#portable-desktop-zips).
The [portable acceptance inventory](../../../scripts/acceptance/portable_coverage.json)
tracks Windows, Linux, and macOS coverage.

Windows amd64 development validation used `./dev.ps1 build-portable`. The
resulting ZIP passed the archive audit with 1,248 files. Headless importer,
filesystem, DLC, and command-routing checks passed. Native Linux, macOS, and
Windows arm64 builds and both live portable acceptance cases remain pending.

## 1. Deliverables

| Platform | Download | First launch | Default storage |
| --- | --- | --- | --- |
| Windows | `RockBandBlitz-<version>-<arch>-windows-portable.zip` | Extract to a writable folder and open `rb_blitz.exe`. | `Data/` beside the executable. |
| Linux | `RockBandBlitz-<version>-<arch>-linux-portable.zip` | Extract to a writable folder and open `rb_blitz`. | `Data/` beside the executable. |
| macOS | `RockBandBlitz-<version>-<arch>-macos-portable.zip` | Extract into a writable folder and open `Rock Band Blitz.app`. | `Data/` beside the app. |

The archives contain the recompiled runtime, its libraries, project-authored resources, and third-party notices. Players supply their Xbox 360 game data and choose whether to install Ultimate during setup. The development ZIP opens platform dialogs before starting the guest. `--portable-setup` reopens folder settings. The remaining sequence covers release qualification and the separate Advanced launchers. Keep the existing Windows installer, Linux `.deb`/`.rpm`, and macOS `.pkg` routes available. Qualify each architecture individually. Windows amd64, Linux amd64, and macOS arm64 are the initial targets. Windows/Linux arm64 and macOS amd64 need separate acceptance before publication.

## 2. Existing implementation

| Area | Starting point |
| --- | --- |
| Windows | The payload script stages the game and its runtime dependencies and can produce a ZIP. The bundled Inno Setup wizard already handles game and Ultimate import, saves, and DLC paths. A user-facing portable ZIP needs its own launch entry points and storage defaults. [Payload staging](../../../installer/tools/make_payload.ps1) · [Windows installer](../../../installer/README.md) |
| Linux | The Zenity launcher imports the base game under XDG data and supports repair. Packaging uses a common `.deb`/`.rpm` stage. The release archive needs relocatable resource and library paths, Ultimate setup, and a qualified native dependency list. [Linux launcher](../../../installer/linux/importer_main.cpp) · [Linux packaging](../../../installer/linux/README.md) |
| macOS | The Cocoa launcher already handles base import, Ultimate, and repair when its standalone app has no valid setup. The packager stages and audits an ad-hoc-signed bundle. A public DMG needs Developer ID signing, notarization, and normal Finder acceptance. [macOS setup and packaging](../../../installer/macos/README.md) |
| Xbox and shared import | Xbox startup offers optional Ultimate, progress, and recovery before booting the guest. Its dialog, source discovery, and storage access are platform-specific. Desktop can share the existing fingerprinted import and Ultimate transactions. The mobile session code also has a completed-install record and a warm-launch path worth reusing. [Xbox importer plan](../in-progress/2026-12-03-xbox-first-launch-importer-plan.md) · [Base import core](../../../installer/src/game_import_core.h) · [Ultimate import core](../../../installer/src/ultimate_import_core.h) · [Import session](../../../installer/ios/import_session.h) |
| Path resolution | `paths.toml` already handles save and DLC overrides. Existing portable markers affect where the profile and path file are resolved. Game, save, settings, cache, and DLC roots still need an explicit desktop package policy. [Path configuration](../../../src/settings/paths.h) · [Profile resolution](../../../src/profile/profile_path.cpp) · [Settings boot](../../../src/settings/boot.cpp) |

## 3. Behavior and storage decisions

| ID | Decision |
| --- | --- |
| D1 | Anchor portable defaults to the extracted package root. A package marker selects portable mode. Launching from a shortcut or another working directory resolves the same roots. Use `Data/game/` for the imported base and its Ultimate overlay, `Data/saves/` for the runtime user-data root, `Data/config/` for preferences and controller profiles, and `Data/DLCs/` for the local song library. Keep caches and updates under `Data/`. Diagnostics and download receipts follow the selected save root. |
| D2 | Store paths inside the portable data tree relative to it. Persist an external folder as an explicit override and show its resolved location in setup. Keep legacy markers and explicit developer overrides supported. On macOS keep portable data beside the app and use the per-user locations for installed builds. |
| D3 | Show the effective save and DLC locations and allow **Change folder** without requiring a picker. Existing files stay at their original location when a path changes. Show both paths before confirmation, including when the new save folder is empty. To take existing saves along, let the player select an existing compatible save folder or copy saves with the game closed. Validate writability and reject a user-data root inside the imported game tree. |
| D4 | **Use an existing DLC folder** scans that library in place as well as the local `DLCs/` folder. Use the selected library for downloads when it is writable. Otherwise, use the local DLC folder and show the effective destination. A missing external folder leaves local content available and retains the selection for reconnection. Reuse existing DLC identity, precedence, and on-disk path handling so scans, download receipts, and library operations agree. |
| D5 | A normal launch opens the standalone Blitz setup window when the selected data root has no valid install. Select an Xbox 360 STFS package or extracted folder, preview the matched game and destination, and offer **Download Ultimate**, **Choose ZIP or folder**, or **Skip Ultimate**. Show progress and cancellation, then start the game with the committed roots. A valid completed install starts directly. Use verified local content when offline. Repair and retries reuse recoverable imports, keep prior verified content, and preserve the player's Game Version unless they explicitly install and select Ultimate. |
| D6 | Advanced is a separate executable entry point with the same paths, import state, and setup code as the normal launcher. It can start before a game import and after a graphics boot failure. Provide folder selection, **Repair game files**, Ultimate setup, **Restore default settings**, and **Open data folder**. Confirm settings reset and preserve saves, DLC, and imported game files. Both entries resolve one runtime per package. |
| D7 | Share one Blitz-styled window implementation across the new Windows, Linux, and macOS launchers. The same components draw setup, import progress, errors, confirmations, and Advanced. Use the Xbox setup as the visual reference and desktop conventions for window sizing, focus, and title bars. Open the platform's file and folder pickers for browsing. Keep the existing installed setup entry points compatible. |

### Setup and Advanced visuals

Reuse the Xbox setup's panel framing, colors, and action states where they fit a desktop window. Reuse compatible styling helpers and package redistributable fonts and artwork with the launcher so the full interface is available before importing the game. Use the [Xbox panel](../../../src/ui/xbox_app_mode.cpp), [shared dialog border](../../../src/ui/dialog_border.h), and [custom dialog guidance](../../../.agents/skills/custom-dialogs/SKILL.md) as references.

Pilot the shared window with the pinned SDL3 and Dear ImGui sources and SDL's software 2D renderer. Keep the launcher process independent of guest startup and the selected gameplay graphics backend so Advanced remains available after a graphics boot failure. Verify that the packaged launcher can create and draw a window with the game runtime unavailable. [SDL software renderer](https://wiki.libsdl.org/SDL3/SDL_CreateSoftwareRenderer)

| Platform | File and folder picker |
| --- | --- |
| Windows | Windows Common Item Dialog, with file mode for packages and archives and folder mode for game and data directories. [Microsoft dialog guidance](https://learn.microsoft.com/en-us/windows/win32/shell/common-file-dialog) |
| Linux | XDG desktop portal through SDL, with Zenity as a picker fallback when available. Keep a path entry in the shared window for sessions with neither picker. [SDL dialog backends](https://wiki.libsdl.org/SDL3/SDL_HINT_FILE_DIALOG_DRIVER) |
| macOS | AppKit `NSOpenPanel`, reusing the existing Cocoa picker behavior for files and folders. [AppKit picker](https://developer.apple.com/documentation/AppKit/NSOpenPanel) |

The picker returns the selection to the same setup page for validation. Cancel restores focus to the browse action and preserves existing choices. Keep progress, import failures, and reset confirmation in the Blitz window and use a system error dialog if the launcher window itself cannot open. Verify keyboard and mouse navigation, keep controller navigation available in the shared panels, and use the system picker's own input behavior while it has focus.

## 4. Implementation sequence

### 1. Connect the desktop launchers and runtime to one storage policy

- Inventory launcher and runtime reads and writes, including configuration, profiles, save/content devices, game import, caches, logs, screenshots, and store state. Resolve a single effective path set before setup or gameplay. Reuse the path and profile APIs for overrides and pass resolved roots through existing launch interfaces where supported. Keep installed and development entry points compatible. Stage launcher-relative resources so launching from a different working directory works.
- Validate candidate locations before writing a selection. On a read-only or disconnected portable root, report the location and offer a writable choice without silently sending saves to a per-user fallback. Reuse a valid installation at a newly selected root. Make shared configuration updates atomic and coordinate game launches and Advanced mutations so a reset or import cannot race a live game using the same state.
- **Exit gate.** Both entries resolve the same paths after moving the extracted folder. Two portable copies are isolated, an existing installed copy still finds its data, and an inaccessible root leaves the previous selection and files intact.

### 2. Deliver first-launch setup and Advanced on Windows

- Pilot the normal and Advanced launchers on Windows amd64. Build the shared setup window and connect its Windows file and folder pickers. Keep setup state and import operations independent of the window. Reuse base and Ultimate verification, pins, cancellation, recovery, and preference APIs. Check the existing mobile setup session before adding a desktop variant. Keep platform-specific storage and picker code at the launch boundary.
- Recover a pending import before accepting cached state. Commit completion after the selected content and preferences are ready. If base import succeeds and Ultimate is canceled, resume at the Ultimate step. An explicit skip completes setup. Use the completed record and required file checks on warm launch, with full verification during import, repair, or recovery. Report space, integrity, and permission errors at the failing step, with a retry path. Repair keeps the prior valid import available if replacement fails.
- Open Advanced without initializing the game renderer. Use the shared path policy to edit locations, launch repair, and restore settings through the existing settings writer. Add launcher strings to the supported catalogs and verify them using the repository's localization checks.
- **Exit gate.** A clean Windows package can import and boot Retail or Ultimate from the normal launcher. Warm launch skips setup. Advanced draws the shared panels with the game executable unavailable. Canceling a native picker returns to the same focused control and a canceled repair leaves the previous game playable.

### 3. Wire DLC discovery and writes to the selected library

- Follow the configured DLC path from boot through content scanning and the store downloader. Scan the local and selected roots, handle the case where both paths refer to the same directory, and use the existing package identity to resolve duplicates. Use the effective writable destination consistently for installs, receipts, and refresh. On a disconnected or read-only external drive, keep the custom path and use the local library for new downloads.
- **Exit gate.** A writable, read-only, and disconnected external library each has predictable scan and download behavior. Reconnecting the drive restores discovery on relaunch, and a song present in both roots appears once.

### 4. Adapt the Linux and macOS launchers

- Route the Linux archive's normal and Advanced entries through the shared window and add Ultimate parity. Qualify portal and Zenity picker behavior on the supported desktop sessions and exercise typed paths when both are unavailable. Audit the launcher, ELF libraries, dynamically loaded providers, and asset paths on the selected distro baselines.
- Use the shared window in both macOS DMG apps and connect the existing Cocoa picker behavior. Give both entry points access to the active per-user or selected portable data root. Preserve setup and Ultimate choices from existing macOS installations. Verify Finder launch and access to a folder on a removable volume. A launch from the mounted DMG must guide the player to copy the apps before beginning setup.
- **Exit gate.** The Linux and Mac packages reach the same setup, repair and warm-launch outcomes as the Windows pilot using their native pickers. Each Advanced entry opens before guest startup.

### 5. Package and qualify each release artifact

- Assemble the Windows ZIP from the audited Windows payload. Assemble the Linux ZIP from the reviewed native stage with relative runtime paths and preserved executable bits. Qualify the macOS app ZIP with Developer ID signing, notarization, and Gatekeeper on a clean Mac. Keep architecture and platform checks independent. [Apple packaging guidance](https://developer.apple.com/documentation/xcode/packaging-mac-software-for-distribution)
- Keep distributables free of the build machine's imported game, Ultimate, user files and machine-specific paths. Audit expanded inventories and dependency closure and publish hashes alongside approved artifacts. Package updates replace managed runtime files and preserve the entire data tree. Verify an update within a portable folder and a Finder replacement of the macOS apps. Document how to move the portable data folder and how to recover or repoint it after moving a disk.
- **Exit gate.** Every published filename matches its audited architecture and platform. Release docs include the package contents, first-launch flow, data locations, update steps, and qualified native configurations. Developer ID access, Linux dependency qualification and untested architectures are reported per artifact.

## 5. Validation and release evidence

| Gate | Checks |
| --- | --- |
| Host tests | Extend the existing importer, paths, DLC and packaging suites for relocation, two-copy isolation, legacy settings, read-only paths, Unicode, corrupt inputs, cancellation, disk-full rollback, concurrent launch/recovery, and upgrades. Use synthetic fixtures for the automated import and package audits. |
| Native release builds | Build Windows with `cmake --build --preset win-amd64-release` and the relevant existing `linux-*-release` and `mac-*-release` presets on native hosts. Run Windows payload executables through the CTest registrations or `rb_blitz_windows_test_runner.exe`. Inspect Windows runtime dependencies, Linux ELF dependency closure, and macOS signatures and dependency resolution. |
| Fresh and warm launch | From the final ZIP on each qualified platform, test an extracted folder and a supported STFS package, Retail and Ultimate, skipping Ultimate, a lost or canceled picker, invalid source, and retry. Remove the original import source after success and relaunch. Test from the file manager with spaces and Unicode in the package and data paths. |
| Shared panels and native pickers | Compare setup, progress, error, confirmation and Advanced screenshots across all three desktops. Check high DPI, narrow windows, long translated labels, visible focus, and keyboard, mouse and controller input on the shared panels. Confirm and cancel native pickers, check focus and held-input release on return, and exercise Linux picker fallbacks. |
| Data and recovery | Save progress, change an option, and install or load a DLC song. Move the portable data and verify the save, settings and library after relaunch. Check an external DLC drive across read-only, disconnect and reconnect states. Run Advanced after a failed game start, repair a damaged import and restore settings, then verify saves and DLC survive. |
| Installed regressions | Check the existing Windows installer and built Linux/macOS installed routes for install, upgrade, launch and preservation of existing paths and data. Verify that the portable release neither claims the installer identity nor requires an installer receipt. |

Record build commands, architecture, OS version, expanded package inventory, test outcomes and pending checks in this plan as work lands. Build before handing off a UI test. Confirm who will drive the game and collect screenshots during any authorized live UI pass. Follow the [custom dialog guidance](../../../.agents/skills/custom-dialogs/SKILL.md) when implementing or verifying startup panels. Publication remains per-platform and per-architecture after native acceptance.
