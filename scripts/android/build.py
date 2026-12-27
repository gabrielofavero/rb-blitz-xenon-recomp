#!/usr/bin/env python3
"""Build a local Android APK from the pinned runtime and an authorized retail build input."""

import argparse
import ctypes
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "out/android"
NDK_REVISION = "29.0.14206865"
GRADLE_VERSION = "8.13"
WINDOWS_STARTUPINFO = subprocess.STARTUPINFO(
    dwFlags=subprocess.STARTF_USESHOWWINDOW, wShowWindow=subprocess.SW_HIDE
) if os.name == "nt" else None
WINDOWS_CREATIONFLAGS = (
    subprocess.CREATE_NEW_CONSOLE if os.name == "nt" and not ctypes.windll.kernel32.GetConsoleCP() else 0
)
ABIS = {"arm64-v8a": ("arm64", "aarch64-linux-android"),
        "x86_64": ("amd64", "x86_64-linux-android")}
sys.path.insert(0, str(ROOT / "installer/tools"))
sys.path.insert(0, str(ROOT / "scripts"))
from native_assets import controller_entries
from runtime_inventory import vulkan_source
from send_ntfy import notify_build


def run(*command, env=None, capture=False):
    # Hide any newly allocated Windows console while keeping inherited output
    # and a console for descendants of CMake, Ninja and Gradle to share.
    stdout = subprocess.PIPE if capture else (sys.stdout if WINDOWS_CREATIONFLAGS else None)
    return subprocess.run([str(part) for part in command], cwd=ROOT, env=env, check=True,
                          text=True, stdout=stdout, stderr=sys.stderr if WINDOWS_CREATIONFLAGS else None,
                          stdin=sys.stdin if WINDOWS_CREATIONFLAGS else None,
                          startupinfo=WINDOWS_STARTUPINFO, creationflags=WINDOWS_CREATIONFLAGS)


def host_configuration():
    system = platform.system()
    machine = platform.machine().lower()
    if system == "Windows" and machine in {"x86_64", "amd64"}:
        return "win-amd64", ".exe"
    if system == "Linux" and machine in {"x86_64", "amd64"}:
        return "linux-amd64", ""
    if system == "Darwin" and machine in {"arm64", "x86_64"}:
        return ("mac-arm64" if machine == "arm64" else "mac-amd64"), ""
    raise ValueError(f"No Android build host configuration for {system}/{machine}")


def require_file(path):
    if not path.is_file():
        raise ValueError(f"Missing build input {path}")
    return path


def copy_to(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(require_file(source), destination)


def sdk_paths(args):
    sdk = args.sdk.resolve()
    require_file(sdk / "platforms/android-36/android.jar")
    ndk = args.ndk.resolve()
    properties = require_file(ndk / "source.properties").read_text(encoding="utf-8")
    if not re.search(rf"(?m)^Pkg\.Revision\s*=\s*{re.escape(NDK_REVISION)}\s*$", properties):
        raise ValueError(f"The Android NDK must be revision {NDK_REVISION}")
    return sdk, ndk


def stage_game(stage):
    fingerprints = tomllib.loads((ROOT / "config/game_fingerprints.toml").read_text(encoding="utf-8"))
    for record in fingerprints["files"]:
        relative = record["path"]
        copy_to(ROOT / "game" / relative, stage / relative)


def stage_assets(stage, validator, build, ndk):
    runtime = stage / "runtime"
    files = {
        "assets/messages/feed.json": "assets/messages/feed.json",
        "config/graphics_preparation.json": "graphics-preparation.json",
        "LICENSE": "LICENSE",
    }
    for filename in ("Selawik-Regular.ttf", "LiberationSans-Regular.ttf",
                     "RobotoCondensed-Bold.ttf", "LiberationSans-Bold.ttf"):
        files[f"assets/fonts/android/{filename}"] = f"assets/fonts/{filename}"
    scheme_index = ["RBBLITZ_CONTROLLER_INDEX_1"]
    for entry in controller_entries(ROOT, validator, "assets/controller"):
        files[entry["from"]] = entry["to"]
        if re.fullmatch(r"assets/controller/schemes/[a-z0-9-]+/scheme\.toml", entry["to"]):
            manifest = tomllib.loads((ROOT / entry["from"]).read_text(encoding="utf-8"))
            if any(character in manifest["name"] for character in "\r\n\t"):
                raise ValueError(f"Invalid name for controller index: {entry['from']}")
            scheme_index.append(f"{manifest['id']}\t{manifest['name']}")
    licenses = json.loads((ROOT / "installer/config/runtime-licenses.json").read_text(encoding="utf-8"))
    for source, destination in files.items():
        copy_to(ROOT / source, runtime / destination)
    index_path = runtime / "assets/controller/schemes/index.txt"
    index_path.parent.mkdir(parents=True, exist_ok=True)
    index_path.write_text("\n".join(scheme_index) + "\n", encoding="utf-8", newline="\n")
    for entry in licenses:
        if "android" not in entry["platforms"]:
            continue
        source = (ROOT / entry["from"] if "from" in entry
                  else vulkan_source(build, entry["fromVulkanSource"]))
        copy_to(source, runtime / "licenses" / entry["to"])
    copy_to(ndk / "NOTICE", runtime / "licenses/android-ndk/NOTICE")


def stage_native(build, stage, ndk, abi):
    runtime_files = require_file(build / "android-native-files.txt").read_text(encoding="utf-8").splitlines()
    files = [Path(path) for path in runtime_files if path]
    candidates = list(ndk.glob(f"toolchains/llvm/prebuilt/*/sysroot/usr/lib/{ABIS[abi][1]}/libc++_shared.so"))
    if len(candidates) != 1:
        raise ValueError(f"Cannot find a unique NDK libc++_shared.so for {abi}")
    files += candidates
    staged = set()
    for source in files:
        if not source.name.startswith("lib") or not source.name.endswith(".so") or source.name in staged:
            raise ValueError(f"Unexpected Android runtime library {source}")
        staged.add(source.name)
        copy_to(source, stage / abi / source.name)
    if not {"librb_blitz.so", "libblitz_setup.so", "libSDL3.so"} <= staged:
        raise ValueError("Android native stage is missing the title, setup, or SDL3")


def cmake_cache(build):
    cache = build / "CMakeCache.txt"
    settings = {}
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8").splitlines():
            if line and not line.startswith(("#", "//")) and "=" in line:
                key, _, value = line.partition("=")
                settings[key.split(":", 1)[0]] = value
    return settings


def sdk_cache_matches(build, sdk_source):
    settings = cmake_cache(build)
    return (Path(settings.get("REXSDK_DIR", "")).resolve() == sdk_source.resolve()
            and settings.get("RBBLITZ_USE_INSTALLED_SDK") == "OFF")


def build_targets(preset, build, *targets, env=None):
    # CMake can start Ninja without a console on Windows. Ninja's commands
    # then allocate their own console windows. Launch the configured Ninja
    # directly so its children inherit our existing or hidden console.
    settings = cmake_cache(build) if os.name == "nt" else {}
    if settings.get("CMAKE_GENERATOR") == "Ninja" and settings.get("CMAKE_MAKE_PROGRAM"):
        jobs = (env if env is not None else os.environ).get("CMAKE_BUILD_PARALLEL_LEVEL")
        parallel = ["-j", jobs] if jobs else []
        run(settings["CMAKE_MAKE_PROGRAM"], "-C", build, *parallel, *targets, env=env)
    else:
        run("cmake", "--build", "--preset", preset, "--target", *targets, env=env)


def clear_sdk_precompiled_headers(build):
    # A PCH can retain absolute includes from the old SDK even when CMake's
    # generated header is rewritten without invalidating the cached output.
    for header in build.rglob("cmake_pch.*.pch"):
        if header.resolve().is_relative_to(build.resolve()) and header.is_file():
            header.unlink()


def configure_and_build(args, ndk):
    host, suffix = host_configuration()
    host_build = ROOT / f"out/build/{host}-release"
    sdk_source = ROOT / "rexglue-sdk"
    host_rex = sdk_source / f"out/{host}/rexglue{suffix}"
    replay_options = ["--windows-compatible"] if suffix else []
    run(sys.executable, ROOT / "scripts/setup/apply_sdk_patches.py", *replay_options)
    # Both builds use the SDK just audited above. Existing CMake caches may
    # point at a different source checkout or an installed SDK.
    sdk_options = [f"-DREXSDK_DIR={sdk_source}", "-DRBBLITZ_USE_INSTALLED_SDK=OFF"]
    if not sdk_cache_matches(host_build, sdk_source):
        clear_sdk_precompiled_headers(host_build)
        run("cmake", "--preset", f"{host}-release", *sdk_options)
    build_targets(f"{host}-release", host_build, "rexglue",
        "rb_blitz_fingerprint", "rb_blitz_toolchain", "rb_blitz_controller_schemes",
        "rb_blitz_native_embed_config")

    arch = ABIS[args.abi][0]
    target = f"android-{arch}-release"
    build = ROOT / f"out/build/{target}"
    if not sdk_cache_matches(build, sdk_source):
        clear_sdk_precompiled_headers(build)
    env = os.environ | {"ANDROID_NDK_HOME": str(ndk)}
    run("cmake", "--preset", target, *sdk_options, f"-DRBBLITZ_HOST_BUILD_DIR={host_build}",
        f"-DREXGLUE_HOST_EXECUTABLE={require_file(host_rex)}", *args.cmake_arg, env=env)
    build_targets(target, build, "rb_blitz", "blitz_setup", env=env)
    return build, require_file(host_build / f"rb_blitz_controller_schemes{suffix}")


def package(args, sdk, ndk, build, validator):
    version = tomllib.loads((ROOT / "installer/config/pins.toml").read_text(encoding="utf-8"))["installer"]["version"]
    mode_abi = f"{args.mode}-{args.abi}"
    stages = OUT / "stage"
    stage = stages / mode_abi
    stages.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=f"{mode_abi}-", dir=stages) as temp:
        pending = Path(temp) / mode_abi
        stage_native(build, pending / "jniLibs", ndk, args.abi)
        stage_assets(pending / "assets", validator, build, ndk)
        if args.mode == "bundled":
            stage_game(pending / "assets/game")
        if stage.exists():
            stage.rename(Path(temp) / "previous")
        pending.rename(stage)

    gradle = str(require_file(args.gradle.resolve()))
    env = os.environ | {"ANDROID_HOME": str(sdk), "ANDROID_SDK_ROOT": str(sdk)}
    status = run(gradle, "--version", env=env, capture=True).stdout
    if not re.search(rf"(?m)^Gradle {re.escape(GRADLE_VERSION)}\s*$", status):
        raise ValueError(f"Use Gradle {GRADLE_VERSION} with the pinned Android Gradle plugin")
    gradle_build = OUT / "gradle" / mode_abi
    variant = "Release" if args.release else "Debug"
    opts = ["--offline"] if args.offline else []
    run(gradle, "--no-daemon", "-p", ROOT / "installer/android", *opts, f":app:assemble{variant}",
        f"-PblitzAbi={args.abi}", f"-PblitzAssetMode={args.mode}",
        f"-PblitzNativeDir={stage / 'jniLibs'}", f"-PblitzAssetsDir={stage / 'assets'}",
        f"-PblitzNdkDir={ndk}", f"-PblitzBuildDir={gradle_build}",
        f"-PblitzApplicationId={args.application_id}", f"-PblitzVersionCode={args.version_code}", env=env)
    apk_dir = gradle_build / "outputs/apk" / variant.lower()
    candidates = list(apk_dir.glob("*.apk"))
    if len(candidates) != 1:
        raise ValueError(f"Expected exactly one Android APK in {apk_dir}")
    arch = ABIS[args.abi][0]
    suffix = "unsigned" if args.release else f"{args.mode}-debug"
    output = OUT / f"packages/RockBandBlitz-{version}-{arch}-android-{suffix}.apk"
    working = output.with_suffix(".tmp")
    copy_to(candidates[0], working)
    os.replace(working, output)
    print(output)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--ndk", type=Path, required=True)
    parser.add_argument("--gradle", type=Path, required=True)
    parser.add_argument("--mode", choices=("importer", "bundled"), default="importer")
    parser.add_argument("--abi", choices=ABIS, default="arm64-v8a")
    parser.add_argument("--release", action="store_true", help="Build an unsigned ARM64 release candidate")
    parser.add_argument("--application-id", default="")
    parser.add_argument("--version-code", type=int, default=1)
    parser.add_argument("--offline", action="store_true", help="Use the local Gradle dependency cache")
    parser.add_argument("--cmake-arg", action="append", default=[])
    args = parser.parse_args()
    if args.release and (args.mode != "importer" or args.abi != "arm64-v8a" or not args.application_id):
        parser.error("a release requires importer mode, arm64-v8a and an explicit application ID")
    if not 0 < args.version_code <= 2100000000:
        parser.error("version code must be between 1 and 2100000000")
    if not args.application_id:
        args.application_id = "org.rbblitz.android"
    try:
        sdk, ndk = sdk_paths(args)
        build, validator = configure_and_build(args, ndk)
        artifact = package(args, sdk, ndk, build, validator)
    except (OSError, ValueError, subprocess.CalledProcessError) as failure:
        notify_build("Android build", 1)
        parser.exit(1, f"Android build failed: {failure}\n")
    notify_build("Android build", 0, f"Package: {artifact}")


if __name__ == "__main__":
    main()
