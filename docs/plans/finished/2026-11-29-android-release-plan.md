# Android release plan

**Status** — In progress, 2026-12-03. The unsigned ARM64 APK passed its pre-sign checks. The
x86-64 game reached a retail song on the emulator. Full gameplay and lifecycle acceptance,
public signing and physical-device qualification are pending.

## 1. Release scope

Ship a signed, asset-free `arm64-v8a` APK for Android phones and tablets through GitHub Releases,
as part of the project's planned 0.1.0 release. First launch imports a supported retail Xbox 360
package or extracted folder from the player's own storage. The base game must run offline after
import. Include optional Ultimate setup, DLC management, saves, touch and controller gameplay,
and portrait and landscape support. The first public package follows an opt-in prerelease.
[Project release policy](../../../README.md#project-status-and-future-support)

Use a private developer APK with bundled, verified assets to isolate runtime bring-up from the
importer. Keep that build local and preserve it as a documented build option. Google Play is a
separate distribution decision. Android TV, Quest, 32-bit ARM, and x86 device releases are outside
the first release scope.

## 2. Current foundations

| Area | What exists today | Android gap |
| --- | --- | --- |
| Build | iOS runs host-native ReXGlue and validation tools before cross-compiling the target. The root CMake file has target-specific pins and an executable entry point. | Add an Android toolchain record, NDK preset, native shared-library entry point and Gradle application. Keep host tools and target build products separate. [Root CMake](../../../CMakeLists.txt) · [Toolchain guide](../../tech-guides/toolchain.md) |
| Runtime | The SDK has Android platform definitions, partial `ASharedMemory` code and Android Vulkan instance-extension loading. | Complete the memory and threading paths, Android native-window handoff and Vulkan surface creation. Verify GPU feature requirements and allocation behavior on hardware. [POSIX memory](../../../rexglue-sdk/src/base/memory_posix.cpp) · [Vulkan presenter](../../../rexglue-sdk/src/gpu/xenos/host/vulkan/vulkan_presenter.cpp) |
| First launch | The portable importer validates retail content and the iOS importer has transactional setup and an optional Ultimate step. | Reuse import logic and setup state. Bridge Android's document picker, provider URIs and app storage to the native importer. [Retail import core](../../../installer/src/game_import_core.cpp) · [iOS setup](../../../installer/ios/README.md) |
| Play and presentation | Existing title code has Android branches for mobile settings, input defaults and orientation. DLC scanning and song management already serve the guest. | Validate Android input, audio, insets, rotation, process lifetime, and storage-backed song operations. [Presentation](../../../src/ui/gameplay_presentation.cpp) · [Touch controls](../../../src/input/touch_controls.cpp) · [DLC guide](../../tech-guides/dlc.md) |
| Packaging | Desktop and iOS have release inventories and content audits. The current tag publish job builds on Windows. | Audit the final signed APK and add an Android release candidate job with the project's current version and SDK patch stack. [Distributable audit](../../tech-guides/distributable.md) · [Build workflow](../../../.github/workflows/builds.yml) |

## 3. Decisions

| ID | Decision |
| --- | --- |
| D1 | Start with `arm64-v8a` and system Vulkan. Use the pinned SDL3 `SDLActivity` and a minimal Java/Kotlin bridge for Android services. Start the compatibility spike at Android 12 (API 31) as a provisional `minSdk`, with API 36 as the initial `compileSdk` and `targetSdk`. Confirm the published minimum against the tested OS, GPU feature and memory requirements. |
| D2 | Pin the NDK, Android Gradle Plugin, Gradle wrapper, JDK and SDK components. Use NDK r28 or newer with a compiler that satisfies the pinned ReXGlue build, and AGP 8.5.1 or newer. Require both 4 KiB and 16 KiB host page sizes and check every shipped ELF and the final APK's native-library alignment. [Android page-size guide](https://developer.android.com/guide/practices/page-sizes) |
| D3 | Use the Storage Access Framework for first-launch import, DLC import, and export. Copy selected content into app-owned storage for the first release. Keep the portable scanner on ordinary paths and preserve in-place mounting of staged STFS packages. Direct access to external provider libraries is an independent follow-up. [Android document picker](https://developer.android.com/training/data-storage/shared/documents-files) |
| D4 | Keep verified base assets, Ultimate files, DLC, settings and saves in persistent app storage. Keep shader caches and generated data regenerable. Provide user-initiated save and settings export/import and bounded diagnostics export. Set explicit backup rules so Android backups exclude large game content and sensitive configuration. |
| D5 | Use distinct developer and public package IDs and signing identities. Choose the public ID, release signing certificate and `versionCode` policy before the first tester build expected to upgrade in place. Keep signing material outside the repository and retain access for future updates. [Android app signing](https://developer.android.com/studio/publish/app-signing) |
| D6 | Scope SDK changes to the owning patch and the supported platforms and backends. Replay the full stack, record available desktop and iOS regressions, and keep an explicit list of configurations still untested. [SDK patch ledger](https://github.com/gabrielofavero/rb-blitz-xenon-recomp/blob/c84757c93c715efb9c73584d80ae333e43a4ae9a/patches/README.md) |

## 4. Implementation and exit gates

### A1 — Native build, memory and Vulkan spike

- Add a host generation and fingerprint verification stage using the pinned SDK and verified build input. Cross-compile the title and runtime with the NDK, package the native dependencies with the SDL activity, and prove module discovery and `DT_NEEDED` closure from the installed APK. Replace desktop Vulkan loader and relaunch assumptions in the Android path.
- Resolve the current compile-time physical-view offset before committing to device support. CMake forces the offset-in-code mode off for Android, and the SDK memory initializer requires it on hosts with pages above 4 KiB. Prove one APK on both page sizes, including guest virtual address reservation, alias mappings, generated and native memory accesses, alignment, protection transitions and commitment. Measure reserved address space and actual memory use independently. [Physical-view offset configuration](../../../rexglue-sdk/cmake/rexglue_physical_offset.cmake) · [Guest memory initialization](../../../rexglue-sdk/src/kernel/memory.cpp)
- Connect SDL window ownership to `VkSurfaceKHR` creation and destruction using the Android Vulkan loader and `VK_KHR_android_surface`. Log selected GPU, driver, missing features and memory budget. Test repeated surface recreation before adding gameplay. Exercise the renderer's sparse and non-sparse capabilities as available. [Android Vulkan engine guidance](https://developer.android.com/games/develop/vulkan/native-engine-support) · [SDL Android integration](https://wiki.libsdl.org/SDL3/README-android)
- **Exit gate.** A reproducible private APK starts, passes the native memory probe in both page-size configurations and presents a Vulkan frame on physical Adreno and Mali hardware. Missing requirements produce a readable failure. Record the feature floor before treating either GPU family as supported.

### A2 — Private APK to playable base game

- Mount verified retail assets from an app-readable location. Bring up menu, one retail song, results, save and cold restart. Stage licensed project resources via an explicit inventory, with an APK asset reader or read-only materialization for resources the runtime requires by path. Resolve writable paths and relaunch through Android platform APIs.
- Handle Activity start, stop and recreation, surface loss, backgrounding, process death, audio focus and route changes. Pause active gameplay on interruption, reset held input, and recover cleanly or return to a safe menu with durable saves intact. Cover touch lanes, power-ups and calibration, Android Back, text entry and physical controllers. Recheck viewport and touch mapping across orientation changes, cutouts and gesture insets.
- Measure shader preparation, cold/warm startup, frame pacing, audio underruns, input timing, peak memory and sustained thermal behavior. Start with a conservative render tier and derive defaults from real hardware. Keep shader caches tied to compatible build, device and driver identities. A stable 60 FPS at the published default quality is the target for listed devices. Validate rhythm timing separately from render rate.
- **Exit gate.** The private build plays through results, retains settings and scores across relaunch, and survives the lifecycle matrix on both target GPU families. Record stable quality tiers, known driver limits, and the devices that meet the gameplay target.

### A3 — Asset-free first launch and song library

- Offer document/file and folder selection before starting the guest. Read picker URIs through the platform API, including providers that return streams with unknown size or without seeking. Use bounded staging on the destination filesystem, capacity checks, fingerprint verification, and a success record published only after the verified import is ready. Preserve the last usable install across cancellation, corruption, permission loss, provider errors, or process death.
- Offer retail-only, local Ultimate import, or an explicit download of the supported upstream Ultimate release. Keep the verified retail installation playable if optional setup fails. Reuse the existing Ultimate compatibility and user-content policies. [iOS import behavior](../../../installer/ios/README.md) · [Ultimate compatibility](../../tech-guides/ultimate-compat.md)
- Add song import and refresh to the existing management flow. Exercise STFS, supported PS3 and PC formats, package discovery, playback and library removal. Limit removal to app-owned imports. Validate the current download provider with working TLS, interrupted downloads and retry. Keep staging outside the visible song library until validation completes. [Song management](2026-10-26-in-game-song-management-plan.md) · [Extra song formats](2026-10-26-extra-song-formats-plan.md)
- **Exit gate.** A clean install imports retail from a local provider and plays offline after restart. Exercise extracted folders, provider errors, low storage, retry, both Ultimate routes, DLC refresh and playback, and export/restore before external testing. Keep a simple checklist for provider-specific behavior that still lacks coverage.

### A4 — Public candidate, beta and release

- Produce a signed release APK named `RockBandBlitz-<version>-arm64-android.apk`, its SHA-256, a package inventory, and a build record tying native build IDs to retained symbols for crash diagnosis. Use a clean candidate build and the existing tagged release version. Verify the certificate with `apksigner`, inspect the production manifest and native dependencies, check ELF load-segment alignment, and run `zipalign -c -P 16 -v 4` on the final APK. Verify developer registration and installation requirements for the intended release regions. [Android developer verification](https://developer.android.com/developer-verification)
- Audit the final APK, including native binaries and embedded resources, for retail or Ultimate payloads, DLC, proprietary symbols, credentials, keys and machine paths. Use an allowlist and fingerprint/signature checks from the existing distributable policy. Keep the bundled build and its inputs out of the public artifact upload route.
- Release through an opt-in GitHub prerelease. Document supported devices, install/update steps, required retail input, app-data export, graphics defaults and how to send diagnostics. Prove a same-certificate upgrade with a higher `versionCode` preserves the imported library, settings and scores. Promote the tested APK by digest once the gates pass. Hold promotion for repeatable crashes, broken install/upgrade, data loss or impaired rhythm timing on supported devices. Keep the last good APK available and use a higher `versionCode` for a corrective build.
- **Exit gate.** Public APK audit, clean install and in-place upgrade pass, and the hardware record covers the proposed support list. If Play is approved separately, recheck target API and developer requirements, plan AAB and signing continuity, and test Play-generated splits in an internal track. [Play target API requirements](https://developer.android.com/google/play/requirements/target-sdk) · [Android app signing](https://developer.android.com/studio/publish/app-signing)

## 5. Device acceptance and evidence

| Coverage | Required run |
| --- | --- |
| Runtime | Physical Adreno and Mali devices. Cover the oldest supported Android version and a current version. Exercise 4 KiB and 16 KiB, with a physical 16 KiB run before advertising support. Use an emulator for build, picker and lifecycle regression checks. |
| Display and input | A phone and a tablet or comparable large-screen device. Cover both supported orientations, rotation during song/menu transitions, touch-only play, Android Back and one Bluetooth controller, including reconnect. |
| Import and update | Clean install and offline return, failed then successful import, local/provider-folder and package routes, Ultimate and representative DLC, followed by a signed in-place upgrade with saves and library intact. |
| Gameplay and recovery | Repeat cold and warm shader starts, then play a 30-minute session including menu, retail and DLC songs, pause, results and resume. Exercise home/lock, audio interruption, surface recreation and a process kill followed by relaunch. Compare frame times, audio underruns, timing and memory against the declared support tier. |

Save dated logs, frame-time traces, artifact hashes and pass/fail results under `out/android/`.
Each record should identify the build, package certificate, device, OS, GPU and driver, page size,
refresh rate, render settings and content mode. Collect CPU/GPU frame times and Android lifecycle
logs for failures. Build the current candidate before requesting owner UI acceptance and confirm
who will perform it before driving the game. Win/Android build validation and hardware acceptance
are separate evidence entries.

## 6. Open decisions

- Which Adreno and Mali devices, minimum Android version and physical 16 KiB device are available for qualification?
- What public application ID and release certificate will own sideload updates, and is future Play compatibility required for that identity?
- Which measured GPU capabilities, RAM floor and render defaults define the initial support list? Decide after A1 and A2, before publishing the beta.

## 7. Implementation and validation record

| Gate | 2026-12-02 evidence | Remaining acceptance |
| --- | --- | --- |
| A1 | Both title ABIs built with NDK r29 (Clang 21.0.0), native host code generation, and system Vulkan. The API 37 emulator presented guest frames with SwiftShader and 4 KiB pages. A standalone native probe reserved 4.5 GiB, checked the guest physical alias and memory protections, and completed eight fiber switches. The loader exposed Android surface creation and a Vulkan 1.2 device with the required blend and shader atomic features. [SDK patch](https://github.com/gabrielofavero/rexglue-sdk-blitz/commit/8cefd2fb22d7cf355e6923aab6c99a5b5330b2a5) | Record physical Adreno/Mali and 16 KiB runs, including device capabilities and surface recreation. Probe results are in `out/android/sdk-fiber-memory-api37.log` and `out/android/sdk-vulkan-api37.log`. |
| A2 | Added SDL activity paths, platform HTTPS transport, and mobile lifecycle handling that requests pause through the guest. The Android transport translation unit passed an NDK syntax check. | Play a song through results, verify save/relaunch, and measure lifecycle and timing on physical hardware. |
| A3 | Added Android document-provider setup and transactional retail/Ultimate preparation, with an Android import action in Manage Songs and pre-game save/settings transfer. Both setup ABIs linked with NDK r29. The signed setup fixture rejected an empty folder, imported the supported retail folder through the emulator picker, matched all three installed SHA-256 fingerprints, and saved the retail choice. A backup restored the original test settings after they were changed and preserved the retail marker. The full game also imported retail through the picker and retained the installation and local save across a debug upgrade. Evidence is under `out/android/emulator/`. | Exercise Ultimate, DLC, and save backup with the full title, along with a cold launch with the device offline. |
| A4 | Added signed APK audit and manual candidate workflow. Eight audit tests passed. Gradle assembled the Android shell with synthetic native libraries, and the final signing and audit flow verified 20 ARM64 ELF files and 1,243 APK entries using a disposable test certificate. A separate audit fixture rejected a modified staged asset. Evidence is under `out/android/gradle-smoke-candidate/` and `out/android/audit-fixture-signed/`. | Audit the real signed APK with the approved public identity and key. Verify install, upgrade and hardware acceptance before publication. |

The first x86-64 game APK assembled with real title binaries, passed the development APK audit,
and installed on the API 37 emulator. The actual game app imported the retail folder through the
Android picker and persisted the retail choice before starting `SDL_main`. The first run exposed a
C++ allocator mismatch between the SDK's global operators and Android's shared C++ runtime.
The owning SDK patch now uses Android's global allocator and routes SDK startup logging to logcat.
The first-run tombstone is in `out/android/emulator/game-crash.log`.

The version-code 2 x86-64 debug upgrade passed the APK audit and retained the imported retail
installation and version choice. The upgraded app mapped guest memory, initialized Vulkan 1.2
through SwiftShader and presented startup frames. The portrait menu then refused the retail disk's
song panel, which lacked the search-list load handler. Portrait layout now composes the retail
search lifecycle before rewriting selection and adding the library guards. Evidence for the
upgrade and startup is in `out/android/emulator/game-upgrade-logcat.txt`.

Both title ABIs rebuilt with the allocator, portrait and Android touch fixes. The version-code 3
x86-64 debug upgrade kept the verified retail installation. It generated and mounted the portrait
menu payload, launched the guest, started Android audio and drew the retail startup logo.
Touch to Start reached the native content-discovery screen and the local DLC scan completed.
The Vulkan preloader then crashed when Android rejected the worker's requested scheduling
priority. Android now creates prioritized threads with inherited scheduling and adjusts the
worker's nice value. The Vulkan pool also handles thread creation failure through its existing
processor-thread fallback. The engine log and tombstone are in
`out/android/emulator/game-portrait-v3-engine.log` and
`out/android/emulator/game-portrait-v3-crash.log`.

The 1080×2400 emulator clipped the sides of the retail autosave warning. SwiftShader logged
long frame times and audio starvation during startup. Verify the autosave layout and rhythm
timing on the target hardware.

In the worker-fix smoke test, the 540×1200 emulator prepared 417 Vulkan pipelines in 132 seconds
and reached the retail main menu. Touching Play opened the portrait song library. The game
loaded “One Week,” rendered active gameplay and changed lanes after a touch swipe. Android
returned to the same process after Home, but the display stayed black during the foreground
check. A complete song, results, touch pause and surface recovery remain unverified. The original
emulator display size has been restored. Evidence is in
`out/android/emulator/game-worker-v4-engine.log` and
`out/android/emulator/game-worker-v4-foreground-logcat.txt`.

The headless API 37 probe reproduced `EPERM` for the previous scheduling request and verified
the final SDK starts a below-normal worker at nice +8. Both final APKs include the scheduling
change. The log is in `out/android/sdk-thread-priority-api37.log`.

The rebuilt unsigned ARM64 importer passed manifest, native dependency, content-inventory and
16 KiB ELF and APK alignment checks for 20 native libraries and 1,243 package entries. The
current APK, SHA-256 and pre-sign audit are under `out/android/packages/`.

The final version-code 5 x86-64 debug APK passed its audit and installed over the earlier debug
build. The save SHA-256 matched before and after the upgrade, all three imported files matched
the retail fingerprints, and the application retained the retail choice. It relaunched, mapped
guest memory, created the Vulkan swapchain and installed the menu payload. Evidence is in
`out/android/emulator/final-upgrade.txt` and
`out/android/emulator/game-version5-launch-logcat.txt`.

The Windows release preset built successfully. The portrait regression passed against both the
retail and Ultimate archives. Twelve of 13 selected CTest cases passed. The
`offline_powerup_records` case rejected the generated retail song-selection handoff. The
separate extracted-record portrait check reported three label mismatches before a C++
exception. Its output is in `out/android/windows-portrait-layout.log`; CTest output is in
`out/android/windows-regression-portrait-tests.log`.

The Windows builder used the installed LLVM 20.1.8 linker and archiver for local Android
diagnostics after its bundled NDK linker stalled. The tracked presets retain the NDK tools for
release builds. The full SDK patch stack replayed in isolation. The local SDK replay check found
an existing iOS-only difference in `src/base/memory_posix.cpp`. Android configure and native build
logs are under `out/android/`.
