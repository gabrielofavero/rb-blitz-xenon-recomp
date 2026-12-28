# Android build and acceptance

Android uses a pinned NDK build of the ReXGlue title, an SDL3 activity, and a separate native setup
library. The public APK uses ARM64 and imports retail assets on first launch. The development-only
x86-64 build runs on a matching emulator image. See the [release plan](../../docs/plans/finished/2026-11-29-android-release-plan.md)
for the currently verified gates.

## Build a development APK

Prepare the SDK's pinned third-party submodules, the supported retail build input under `game/`, the Android
SDK with platform 36 and Build Tools 36.1.0, NDK r29 (`29.0.14206865`), JDK 17 or 21, and Gradle 8.13.
Use the normal host Clang/CMake/Ninja prerequisites. The APK uses Android API 31 for native
compilation and targets API 36. [Toolchain guide](../../docs/tech-guides/toolchain.md)

```powershell
python scripts/android/build.py --sdk '<sdk>' --ndk '<ndk>' --gradle '<gradle>/bin/gradle.bat' `
  --mode importer --abi x86_64
```

The script uses the SDK in this project to build native host tools, cross-compile the Android title and
setup libraries, and stage the APK. Use `--abi arm64-v8a` for an ARM64 development device. The
current APK is written to `out/android/packages/` and the stage to `out/android/stage/`.

`--mode bundled` produces a private debug APK with the verified base assets. The importer mode is
the public packaging path. Its build still uses retail content to generate native code on the
host. The APK has its own audited resource stage. [Content policy](../../docs/tech-guides/distributable.md)

## Install and collect evidence

```text
adb devices -l
adb shell getprop ro.product.cpu.abilist
adb shell getconf PAGE_SIZE
adb install -r <development-apk>
adb logcat -d
```

Open the application and use the Android document picker to select the supported retail package or
extracted folder. After setup recognizes the source, choose **Download Ultimate**,
**Play without Ultimate**, or **Install Ultimate manually**. The manual menu opens the document
picker for an Ultimate ZIP or extracted folder. **Back** returns to the previous setup screen.
Setup installs and verifies the data, then offers **Start Game**. Later launches use the saved import.

Touch and hold the app icon and select **Advanced** to restore default settings or enable
**Performance+**. Enabling Performance+ changes only the graphics mode when
returning to an open game or starting it. Restore default settings applies on reopen.

Saves and imported content reside in the application data directory. Use the app's storage tools
before uninstalling. **Save Screenshot** on the results screen adds a PNG to the device's
Screenshots album. Capture the device model, OS, GPU driver, page size, APK digest and logs for
release evidence. An x86-64 emulator can verify setup and functional regressions. The release
support list also needs ARM64 hardware with Adreno and Mali drivers.

## Prepare a release candidate

Supply the approved application ID, a greater Android `versionCode`, and the protected release key.
First build an unsigned importer APK using `--mode importer --abi arm64-v8a --release --application-id`
and `--version-code`. The signing command accepts the password through environment variables and
checks the expected certificate before the candidate can pass the final audit.
Run `python scripts/android/package_release.py --help` for inputs, or use the protected,
manually dispatched [`android-candidate` workflow](../../.github/workflows/android-candidate.yml).

The candidate includes the signed APK, its digest and audit inventory. Keep the unstripped native
stage accessible privately by build ID for symbolication. Promote the tested APK by digest after
device acceptance and in-place upgrade verification. [Android app signing](https://developer.android.com/studio/publish/app-signing)
