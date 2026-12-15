# Android runtime optimization

**Status** — Delivered 2026-12-12. Device acceptance is unverified.

## Baseline

At 2×, the dense Vulkan resolve path requires one 2 GiB allocation. The Android emulator reported a 1 GiB single-allocation limit with SwiftShader and a 1,549 MiB resolve budget with the host GPU. The host GPU run also spent 62.2 seconds in menu services and payload installation and 8.75 seconds in controller discovery and selection. These observations come from the 2026-12-12 emulator logs under `out/android/emulator/`. Physical-device timings are unverified.

## Deliverables and checks

| Step | Deliverable | Evidence required |
| --- | --- | --- |
| A1 | Allocate Vulkan resolve storage on demand on Android devices without sparse buffer residency. | Replay the full SDK stack, validate allocation and retirement behavior, build Android and Windows, and record physical GPU coverage. |
| A2 | Reuse full-import verification for unchanged files in Android app storage. | Verify the full inspection path for changed content, old installs, and interrupted transactions. Preserve the other importers' verification policies. |
| A3 | Reuse generated guest menu files and reduce boot work for controller assets. | Validate cache keys and invalidation, the installed guest routes, and legacy and custom controller scheme discovery. |
| A4 | Reduce copies for compatible Vulkan RGBA8 loads and resolves on Android. | Validate the fallback for incompatible textures. Check image parity, guest readback and bandwidth on physical GPUs. |
| A5 | Integrate Android game audio and performance hints with the activity and frame lifecycle. | Preserve audio timing and frame pacing, validate API admission and lifecycle handling, and record physical latency, underrun and scheduling checks. |

Windows release and Android ARM64 importer builds are required for delivery. Hardware graphics, playback and live UI acceptance remain owner checks.

## Validation evidence

- 2026-12-12, A1. The full pinned SDK replay applied 108 SDK patches, the FFmpeg patch, and the MoltenVK patch. Focused host checks passed 674 resolve-policy checks and 8,785 resolve-segment checks. The Android Vulkan path is selected for devices without sparse buffer residency. Windows and Android ARM64 are the native build targets for this change. Linux, macOS, iOS and hardware rendering are unverified.
- 2026-12-12, A2. The Android setup bridge reuses verified file identities and the committed import marker. The focused import-session executable passed 135 checks through the Windows test runner, including edits that preserve file size and modification time, invalid records, and interrupted setup. The Android JNI boundary, import session and import core passed NDK r29 API 31 syntax checks. See `out/android/import-verification-check/`.
- 2026-12-12, A3. Android validates cached menu records against effective settings and the content read from the current guest archives, then mounts a fresh overlay and publishes live routes. It indexes bundled controller schemes and decodes them when selected. Android batches checksum retargeting into one scan of the mapped guest image. The affected production translation units passed Windows and Android ARM64 syntax checks. Focused tests exercised menu cache invalidation and deferred controller decoding through the Windows test runner. The APK audit suite passed eight checks, and Android asset staging verified all 11 bundled schemes plus touch and keyboard assets. Device timings are pending.
- 2026-12-12, A4. Android's title defaults select the existing direct RGBA8 paths. Format, layout, texture and readback checks retain the normal resolve and load paths for unsupported work. The graphics recovery preset uses the SDK defaults.
- 2026-12-12, A5. The game requests SDL's `Game` audio role. The NDK API 31 syntax check passed for the runtime-loaded Android 13 performance hint API. Hints use guest draw CPU time and the selected frame deadline during foreground songs. Physical audio and scheduling measurements are unverified.
- 2026-12-12, Android native release. `cmake --build --preset android-arm64-release --target rb_blitz blitz_setup` passed with the pinned NDK r29 and the replayed Vulkan patch. The build linked the game, setup and Vulkan backend libraries.
- 2026-12-12, Android package. Gradle 8.13 built the ARM64 importer APK as `org.rbblitz.android.dev`, version code 7. The APK audit passed signature, 16 KiB ZIP alignment, manifest, asset and ELF checks. The delivered APK at `out/android/packages/RockBandBlitz-0.1.0-arm64-android-importer-debug.apk` matches the audit SHA-256.
- 2026-12-12, Windows release. `cmake --build --preset win-amd64-release` passed. The build used a fixed `SOURCE_DATE_EPOCH` for this invocation after a changing SDK build timestamp repeatedly triggered code generation and reconfiguration.
- 2026-12-12, Windows regressions. Thirteen of fifteen CTest suites passed. The Android menu cache checks passed within `menu_payload`. Its existing header-refresh assertion and the `offline_powerup_records` check for `ui/song_select/gen/song_select.dtb` also failed with the original test source at `4cf8786e` linked against the unchanged production objects. Both runs used the Windows test launcher. The 135 import-session checks and eight APK audit unit tests passed separately.

## Device acceptance

- Launch with the existing render settings and reach the splash screens and start menu. Compare cold and repeat startup after setup has verified the imported files.
- Play a complete song with scaled Vulkan rendering, then background and resume the game during a song. Check image correctness, audio sync and stability. Compare peak graphics memory, frame times and audio underruns on the same device and settings.
