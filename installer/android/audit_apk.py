#!/usr/bin/env python3
"""Audit a signed Android package against its staged release inputs."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import tempfile
import tomllib
import zipfile


ROOT = Path(__file__).resolve().parents[2]
MODE_KEY = "org.rbblitz.android.ASSET_MODE"
ANDROID_XML_NAMESPACE = r"(?:android|http://schemas\.android\.com/apk/res/android):"
CHUNK = 1024 * 1024
ABI_MACHINES = {"arm64-v8a": {"AArch64"}, "x86_64": {"Advanced Micro Devices X86-64", "AMD x86-64"}}
SYSTEM_LIBRARIES = {
    "libaaudio.so", "libandroid.so", "libc.so", "libdl.so", "libEGL.so", "libGLESv1_CM.so",
    "libGLESv2.so", "libGLESv3.so", "libjnigraphics.so", "liblog.so", "libm.so", "libmediandk.so",
    "libnativewindow.so", "libOpenSLES.so", "libstdc++.so", "libvulkan.so", "libz.so",
}
REQUIRED_LIBRARIES = {"libblitz_setup.so", "librb_blitz.so", "libSDL3.so"}
ANDROID_FONT_RESOURCES = {
    "runtime/assets/fonts/Selawik-Regular.ttf", "runtime/assets/fonts/LiberationSans-Regular.ttf",
    "runtime/assets/fonts/RobotoCondensed-Bold.ttf", "runtime/assets/fonts/LiberationSans-Bold.ttf",
}
ANDROID_FONT_LICENSES = {
    "runtime/licenses/fonts/Selawik-LICENSE.txt", "runtime/licenses/fonts/Liberation-LICENSE.txt",
    "runtime/licenses/fonts/Roboto-LICENSE.txt",
}
RUNTIME_RESOURCES = ANDROID_FONT_RESOURCES | {
    "runtime/LICENSE", "runtime/graphics-preparation.json", "runtime/assets/messages/feed.json",
    "runtime/assets/controller/Attributions.txt", "runtime/assets/controller/README.md",
}
OPTIONAL_RUNTIME_RESOURCES = {"runtime/assets/controller/schemes/index.txt"}
CONTENT_EXTENSIONS = {
    ".ark", ".bak", ".con", ".god", ".hdr", ".iso", ".live", ".pdb", ".pirs", ".pkg",
    ".rba", ".rbpkg", ".stfs", ".xex", ".zip",
}
CONTENT_MAGIC = {b"XEX2", b"LIVE", b"PIRS", b"CON ", b"XESH", b"XEPS", b"RBNP"}
SECRET_PATTERNS = (
    rb"-----BEGIN [A-Z0-9 ]{0,48}PRIVATE KEY-----",
    rb"(?:ghp_|github_pat_)[A-Za-z0-9_]{20,128}",
    rb"AKIA[0-9A-Z]{16}",
    rb"xox[baprs]-[A-Za-z0-9-]{8,128}",
    rb"AIza[0-9A-Za-z_-]{35}",
    rb"Authorization: Bearer [A-Za-z0-9._-]{8,256}",
    rb"eyJ[A-Za-z0-9_-]{8,256}\.[A-Za-z0-9_-]{8,256}\.[A-Za-z0-9_-]{8,256}",
)
MACHINE_PATH_PATTERNS = (
    rb"(?i)(?:[a-z]:[\\/]Users[\\/]|/(?:home|Users)/)[a-z0-9_.-]{1,96}[\\/]",
    rb"(?i)[a-z]:[\\/][a-z0-9_. -]{1,96}[\\/][a-z0-9_. -]{1,96}[\\/][^\x00\r\n]{1,96}\.(?:cpp|cc|cxx|hpp|pdb|toml)(?=\x00|\r|\n)",
)


def sha256(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run(*command: str | Path) -> str:
    args = [str(argument) for argument in command]
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            text=True, encoding="utf-8", errors="replace")
    if result.returncode:
        raise ValueError(f"{Path(args[0]).name} failed ({result.returncode}): {result.stderr.strip() or result.stdout.strip()}")
    return result.stdout


def sdk_tool(directory: Path, name: str) -> Path:
    tool = directory / (name + ".exe" if os.name == "nt" else name)
    if not tool.is_file():
        raise ValueError(f"SDK build tool missing: {tool}")
    return tool


def signer_command(directory: Path) -> tuple[str, str, Path]:
    signer = directory / "lib/apksigner.jar"
    if not signer.is_file():
        raise ValueError(f"SDK build tool missing: {signer}")
    return "java", "-jar", signer


def signed_certificate(build_tools: Path, apk: Path, debug: bool, expected: str | None) -> str:
    report = run(*signer_command(build_tools), "verify", "--verbose", "--print-certs", apk)
    signers = re.findall(r"(?m)^Signer #\d+ certificate SHA-256 digest: ([0-9a-fA-F]{64})$", report)
    verified_scheme = re.search(r"(?m)^Verified using v(?:2|3(?:\.1)?) scheme \(APK Signature Scheme [^)]+\): true$", report)
    if len(signers) != 1 or not verified_scheme:
        raise ValueError("APK needs one verified signer and a valid v2 or v3 signature")
    certificate = signers[0].lower()
    if expected and certificate != expected.lower():
        raise ValueError("APK certificate SHA-256 differs from the approved signing certificate")
    if not debug and (not expected or re.search(r"(?im)^Signer #\d+ certificate DN: .*\bCN=Android Debug\b", report)):
        raise ValueError("public APK requires the approved production certificate")
    return certificate


def required_value(pattern: str, text: str, description: str) -> str:
    matches = re.findall(pattern, text, re.MULTILINE)
    if len(matches) != 1:
        raise ValueError(f"expected one {description}")
    return matches[0]


def audit_manifest(args: argparse.Namespace, aapt2: Path) -> dict:
    badging = run(aapt2, "dump", "badging", args.apk)
    xml = run(aapt2, "dump", "xmltree", "--file", "AndroidManifest.xml", args.apk)
    fields = dict(re.findall(r"(\w+)='([^']*)'", required_value(r"^package: (.+)$", badging, "package record")))
    version = tomllib.loads((ROOT / "installer/config/pins.toml").read_text(encoding="utf-8"))["installer"]["version"]
    if fields.get("name") != args.application_id or fields.get("versionName") != version:
        raise ValueError("APK package ID or version name differs from the release inputs")
    if not fields.get("versionCode", "").isdecimal() or int(fields["versionCode"]) != args.version_code:
        raise ValueError("APK versionCode differs from the requested version code")
    minimum = required_value(r"^(?:minSdkVersion|sdkVersion):'(\d+)'$", badging, "minimum SDK")
    target = required_value(r"^targetSdkVersion:'(\d+)'$", badging, "target SDK")
    if int(minimum) != args.min_sdk or int(target) != args.target_sdk:
        raise ValueError("APK declares unexpected minimum or target Android API")
    native = re.findall(r"'([^']+)'", required_value(r"^native-code: (.+)$", badging, "native ABI record"))
    if native != [args.abi]:
        raise ValueError(f"APK manifest reports unexpected native ABIs: {native}")
    permissions = re.findall(r"^uses-permission[^:]*: name='([^']+)'", badging, re.M)
    if set(permissions) - {"android.permission.INTERNET", "android.permission.VIBRATE"}:
        raise ValueError(f"unexpected Android permissions: {', '.join(sorted(set(permissions)))}")
    mode = required_value(
        rf'^\s*A: {ANDROID_XML_NAMESPACE}name[^\n]*="{re.escape(MODE_KEY)}"[^\n]*\n'
        rf'\s*A: {ANDROID_XML_NAMESPACE}value[^\n]*="([a-z]+)"',
        xml, "asset mode metadata field")
    if mode != args.asset_mode:
        raise ValueError(f"expected asset mode {args.asset_mode}, found {mode}")
    if not args.emulator_debug:
        if "application-debuggable" in badging or re.search(
                rf"{ANDROID_XML_NAMESPACE}(?:debuggable|testOnly)[^\n]*=(?:true|\(type 0x12\)0xffffffff)\b", xml):
            raise ValueError("public APK enables debugging or test-only installs")
        for attribute in ("allowBackup", "usesCleartextTraffic"):
            if not re.search(rf"{ANDROID_XML_NAMESPACE}{attribute}[^\n]*=(?:false|\(type 0x12\)0x0)\b", xml):
                raise ValueError(f"public APK must explicitly disable {attribute}")
    return {"applicationId": fields["name"], "versionName": version, "versionCode": args.version_code,
            "minSdk": int(minimum), "targetSdk": int(target), "permissions": sorted(set(permissions))}


def fingerprints(path: Path) -> list[dict]:
    return tomllib.loads(path.read_text(encoding="utf-8"))["files"]


def scan_patterns() -> list[tuple[str, re.Pattern[bytes]]]:
    roots = {str(ROOT), ROOT.as_posix()}
    home = Path.home()
    if home.parent != home:
        roots.update({str(home), home.as_posix()})
    patterns = [("credential-shaped text", rule) for rule in SECRET_PATTERNS]
    patterns += [("machine-specific path", rule) for rule in MACHINE_PATH_PATTERNS]
    patterns += [("local checkout or home path", re.escape(root.encode())) for root in sorted(roots)]
    return [(description, re.compile(rule)) for description, rule in patterns]


def staged_files(directory: Path) -> dict[str, Path]:
    if not directory.is_dir():
        raise ValueError(f"missing stage directory: {directory}")
    files = {}
    for path in directory.rglob("*"):
        if path.is_symlink() or not path.resolve().is_relative_to(directory.resolve()):
            raise ValueError(f"linked or escaping stage path: {path}")
        if path.is_file():
            files[path.relative_to(directory).as_posix()] = path
    return files


def validate_stage(assets: dict[str, Path], native: dict[str, Path], debug: bool) -> None:
    if not any(name.startswith("runtime/") for name in assets):
        raise ValueError("stage is missing packaged runtime resources")
    if REQUIRED_LIBRARIES - native.keys():
        raise ValueError(f"stage is missing required runtime libraries: {sorted(REQUIRED_LIBRARIES - native.keys())}")
    if (ANDROID_FONT_RESOURCES | ANDROID_FONT_LICENSES) - assets.keys():
        raise ValueError("stage is missing an approved runtime font or license")
    if debug:
        return
    modules = json.loads((ROOT / "installer/config/runtime-modules.json").read_text(encoding="utf-8"))
    runtime_libraries = {f"lib{name}.so" for name in modules["core"] + modules["conditional"]["vulkan"]}
    if (runtime_libraries | REQUIRED_LIBRARIES | {"libc++_shared.so"}) != native.keys():
        raise ValueError("stage has a missing or undeclared Android runtime library")
    licenses = json.loads((ROOT / "installer/config/runtime-licenses.json").read_text(encoding="utf-8"))
    runtime_licenses = {f"runtime/licenses/{entry['to']}" for entry in licenses if "android" in entry["platforms"]}
    runtime_licenses.add("runtime/licenses/android-ndk/NOTICE")
    if (RUNTIME_RESOURCES | runtime_licenses) - assets.keys():
        raise ValueError("stage is missing an approved runtime resource or license")
    for name in assets.keys() - RUNTIME_RESOURCES - OPTIONAL_RUNTIME_RESOURCES - runtime_licenses:
        if not re.fullmatch(
                r"runtime/assets/controller/(?:keyboard-mouse|touch|schemes/[a-z0-9-]+)/"
                r"(?:scheme\.toml|[A-Za-z0-9_.+/-]+\.png)", name):
            raise ValueError(f"undeclared release asset in stage: {name}")


def archive_path(name: str) -> PurePosixPath:
    path = PurePosixPath(name)
    if (not path.parts or path.is_absolute() or path.as_posix() != name.rstrip("/")
            or ".." in path.parts or any(char in name for char in "\\:\x00")):
        raise ValueError(f"unsafe APK path: {name!r}")
    return path


def validate_entry(info: zipfile.ZipInfo, assets: dict[str, Path], native: dict[str, Path],
                   abi: str, asset_mode: str) -> str:
    path = archive_path(info.filename)
    if info.orig_filename != info.filename or stat.S_ISLNK(info.external_attr >> 16) or info.flag_bits & 1:
        raise ValueError(f"linked or encrypted APK entry: {path}")
    if info.is_dir():
        raise ValueError(f"unexpected directory record in APK: {path}")
    if path.parts[0] == "assets":
        asset = "/".join(path.parts[1:])
        if asset not in assets or len(path.parts) < 3:
            raise ValueError(f"asset differs from the stage inventory: {path}")
        if path.parts[1] == "game" and asset_mode == "bundled":
            return "bundled"
        if path.parts[1] != "runtime":
            raise ValueError(f"unexpected asset root: {path}")
        return "asset"
    if path.parts[0] == "lib":
        if len(path.parts) != 3 or path.parts[1] != abi or path.name not in native or not path.name.endswith(".so"):
            raise ValueError(f"unexpected native library: {path}")
        if info.compress_type != zipfile.ZIP_STORED:
            raise ValueError(f"native library must be stored uncompressed: {path}")
        return "native"
    if path.as_posix() in {"AndroidManifest.xml", "resources.arsc"} or re.fullmatch(r"classes(?:\d+)?\.dex", path.as_posix()):
        return "app"
    if re.fullmatch(r"res/[A-Za-z0-9_.+/-]+\.(?:xml|png|webp|jpg)", path.as_posix()):
        return "app"
    if re.fullmatch(r"META-INF/(?:com/android/build/gradle/app-metadata\.properties|version-control-info\.textproto|MANIFEST\.MF|[A-Z0-9_-]+\.(?:RSA|DSA|EC|SF))", path.as_posix()):
        return "metadata"
    raise ValueError(f"undeclared APK entry: {path}")


def inspect_contents(archive: zipfile.ZipFile, info: zipfile.ZipInfo, fingerprints_by_size: dict,
                     needles: tuple[bytes, ...], patterns: list[tuple[str, re.Pattern[bytes]]],
                     content_mode: str) -> str:
    if content_mode != "bundled" and PurePosixPath(info.filename).suffix.lower() in CONTENT_EXTENSIONS:
        raise ValueError(f"game data or nested archive in APK: {info.filename}")
    digest = hashlib.sha256()
    tail = b""
    with archive.open(info) as stream:
        for chunk in iter(lambda: stream.read(CHUNK), b""):
            if content_mode != "bundled" and not tail and chunk[:4] in CONTENT_MAGIC:
                raise ValueError(f"game container signature in {info.filename}")
            digest.update(chunk)
            view = tail + chunk
            if content_mode != "bundled" and any(needle in view for needle in needles):
                raise ValueError(f"verified retail entrypoint bytes in {info.filename}")
            if content_mode != "bundled":
                no_nuls = view.replace(b"\0", b"") if b"\0" in view else view
                for description, rule in patterns:
                    if rule.search(view) or (no_nuls is not view and rule.search(no_nuls)):
                        raise ValueError(f"{description} in {info.filename}")
            tail = view[-4096:]
    value = digest.hexdigest()
    matches = {item["sha256"]: item["path"] for item in fingerprints_by_size.get(info.file_size, [])}
    if content_mode == "bundled" and matches.get(value) != info.filename.removeprefix("assets/game/"):
        raise ValueError(f"bundled game file differs from the approved retail build input: {info.filename}")
    if content_mode != "bundled" and value in matches:
        raise ValueError(f"verified private payload in {info.filename}")
    return value


def elf_reports(readelf: Path, paths: list[Path]) -> dict[Path, str]:
    report = run(readelf, "--file-header", "--program-headers", "--dynamic", "--notes", "--sections", "--wide", *paths)
    if len(paths) == 1:
        return {paths[0].resolve(): report}
    sections = re.split(r"(?m)^File: (.+)$", report)
    files = {Path(name).resolve(): body for name, body in zip(sections[1::2], sections[2::2])}
    if files.keys() != {path.resolve() for path in paths}:
        raise ValueError("llvm-readelf did not return reports for the staged and packaged ELF files")
    return files


def elf_image(path: Path, report: str, abi: str, published: bool, min_sdk: int) -> dict:
    machine = required_value(r"^\s*Machine:\s*(.+)$", report, "ELF machine")
    if (machine not in ABI_MACHINES[abi] or not re.search(r"^\s*Class:\s+ELF64\s*$", report, re.M)
            or not re.search(r"^\s*Type:\s+DYN\b", report, re.M)):
        raise ValueError(f"unexpected ELF machine or kind in {path.name}: {machine}")
    segments = [line.split() for line in report.splitlines() if line.strip().startswith("LOAD ")]
    if not segments or any(int(parts[-1], 16) < 16384 or
                           (int(parts[1], 16) - int(parts[2], 16)) % 16384 for parts in segments):
        raise ValueError(f"ELF LOAD segments lack 16 KiB alignment: {path.name}")
    soname = re.findall(r"\(SONAME\).*\[([^]]+)\]", report)
    if soname and soname != [path.name]:
        raise ValueError(f"wrong ELF SONAME for {path.name}: {soname}")
    search_paths = re.findall(r"\((?:RPATH|RUNPATH)\).*\[([^]]+)\]", report)
    if (set(search_paths) - {"$ORIGIN"} or re.search(r"\(TEXTREL\)", report)
            or re.search(r"^\s*INTERP\b", report, re.M)):
        raise ValueError(f"ELF has an undeclared search path, text relocations or executable interpreter: {path.name}")
    api_note = required_value(r"NT_ANDROID_TYPE_IDENT\n\s+description data: ((?:[\da-fA-F]{2}(?: |$)){4})",
                              report, "Android native API note")
    api = int.from_bytes(bytes.fromhex(api_note), "little")
    if not 21 <= api <= min_sdk:
        raise ValueError(f"{path.name} requires Android API {api}, beyond the declared minimum {min_sdk}")
    symbols = bool(re.search(r"\]\s+\.(?:symtab|debug_info|zdebug_info)\s", report))
    if published and re.search(r"\]\s+\.(?:symtab\b|z?debug[_\w]*\b|gdb_index\b)", report):
        raise ValueError(f"public ELF contains debugging or unstripped symbol sections: {path.name}")
    return {"buildId": required_value(r"^\s*Build ID: ([a-fA-F0-9]+)\s*$", report, "ELF build ID").lower(),
            "androidApi": api,
            "needed": sorted(re.findall(r"\(NEEDED\).*\[([^]]+)\]", report)), "retainedSymbols": symbols}


def audit_zip(args: argparse.Namespace) -> tuple[list[dict], dict[str, dict]]:
    assets = staged_files(args.stage / "assets")
    native = staged_files(args.stage / "jniLibs" / args.abi)
    validate_stage(assets, native, args.emulator_debug)
    retail = fingerprints(ROOT / "config/game_fingerprints.toml")
    ultimate = fingerprints(ROOT / "installer/config/ultimate_fingerprints.toml")
    files_by_size: dict[int, list[dict]] = {}
    for item in retail + ultimate:
        files_by_size.setdefault(item["size"], []).append(item)
    game_stage = {name for name in assets if name.startswith("game/")}
    expected_game = {"game/" + item["path"] for item in retail} if args.asset_mode == "bundled" else set()
    if game_stage != expected_game:
        raise ValueError("unexpected private asset inventory in the selected package mode")
    needles = ()
    if args.retail_xex.is_file():
        expected = next(item for item in retail if item["path"] == "default.xex")
        if args.retail_xex.stat().st_size != expected["size"] or sha256(args.retail_xex) != expected["sha256"]:
            raise ValueError("retail XEX audit input differs from the pinned fingerprint")
        with args.retail_xex.open("rb") as stream:
            first = stream.read(4096)
            stream.seek(-4096, os.SEEK_END)
            last = stream.read(4096)
        needles = (first, last)
    elif not args.emulator_debug:
        raise ValueError("verified retail XEX input is needed to check embedded entrypoint bytes")
    patterns = scan_patterns()
    records, extracted_images, images, seen = [], {}, {}, set()
    with zipfile.ZipFile(args.apk) as archive, tempfile.TemporaryDirectory(prefix="android-audit-") as scratch:
        for info in archive.infolist():
            name = info.filename
            if name.casefold() in seen:
                raise ValueError(f"duplicate APK entry: {name}")
            seen.add(name.casefold())
            kind = validate_entry(info, assets, native, args.abi, args.asset_mode)
            digest = inspect_contents(archive, info, files_by_size, needles, patterns, kind)
            if kind in {"asset", "bundled"} and digest != sha256(assets[name.removeprefix("assets/")]):
                raise ValueError(f"asset bytes differ from the stage inventory: {name}")
            if kind == "native":
                filename = PurePosixPath(name).name
                extracted = Path(scratch) / filename
                with archive.open(info) as source, extracted.open("wb") as destination:
                    shutil.copyfileobj(source, destination)
                extracted_images[filename] = extracted
            records.append({"path": name, "size": info.file_size, "sha256": digest})
        if extracted_images.keys() != native.keys():
            raise ValueError("APK is missing libraries from the staged native inventory")
        reports = elf_reports(args.readelf, [*extracted_images.values(), *native.values()])
        for filename, extracted in extracted_images.items():
            source = native[filename]
            image = elf_image(extracted, reports[extracted.resolve()], args.abi, not args.emulator_debug, args.min_sdk)
            staged = elf_image(source, reports[source.resolve()], args.abi, False, args.min_sdk)
            if image["buildId"] != staged["buildId"] or (not args.emulator_debug and not staged["retainedSymbols"]):
                raise ValueError(f"native build ID lacks corresponding local symbols: {filename}")
            image["retainedSymbols"] = staged["retainedSymbols"]
            image["symbolFileSha256"] = sha256(source)
            images[filename] = image
    if {"androidmanifest.xml", "classes.dex"} - seen:
        raise ValueError("APK is missing its Android manifest or application dex")
    if {row["path"].removeprefix("assets/") for row in records if row["path"].startswith("assets/")} != assets.keys():
        raise ValueError("APK is missing files from the staged asset inventory")
    for name, image in images.items():
        missing = set(image["needed"]) - images.keys() - SYSTEM_LIBRARIES
        if missing:
            raise ValueError(f"unresolved native dependencies in {name}: {sorted(missing)}")
    return sorted(records, key=lambda row: row["path"]), dict(sorted(images.items()))


def sdk_source_revision() -> str:
    entry = run("git", "-C", ROOT, "ls-files", "--stage", "--", "rexglue-sdk/CMakeLists.txt").split()
    if len(entry) != 4 or entry[0] != "100644" or entry[2:] != ["0", "rexglue-sdk/CMakeLists.txt"]:
        raise ValueError("expected SDK source tracked in the project index")
    dependencies = run("git", "-C", ROOT, "submodule", "status", "--recursive",
                       "--", "rexglue-sdk/thirdparty").splitlines()
    if not dependencies or any(not line.startswith(" ") for line in dependencies):
        raise ValueError("SDK dependency checkout differs from the project pins")
    return run("git", "-C", ROOT, "write-tree", "--prefix=rexglue-sdk/").strip()


def audit(args: argparse.Namespace) -> dict:
    if not 0 < args.version_code <= 2100000000 or not re.fullmatch(
            r"[A-Za-z][\w]*(?:\.[A-Za-z][\w]*)+", args.application_id, re.ASCII):
        raise ValueError("version code or application ID is invalid")
    if args.cert_sha256 is not None and not re.fullmatch(r"[0-9a-fA-F]{64}", args.cert_sha256):
        raise ValueError("certificate SHA-256 must be 64 hexadecimal digits")
    if not args.emulator_debug and (args.asset_mode != "importer" or args.abi != "arm64-v8a" or
                                    args.application_id.endswith((".dev", ".bundledev"))):
        raise ValueError("public builds require the ARM64 importer and a production application ID")
    apk = args.apk.resolve()
    if not apk.is_file() or not args.readelf.is_file():
        raise ValueError("APK or target llvm-readelf is missing")
    certificate = signed_certificate(args.build_tools, apk, args.emulator_debug, args.cert_sha256)
    run(sdk_tool(args.build_tools, "zipalign"), "-c", "-P", "16", "-v", "4", apk)
    manifest = audit_manifest(args, sdk_tool(args.build_tools, "aapt2"))
    records, images = audit_zip(args)
    sdk_revision = sdk_source_revision()
    return {"schemaVersion": 2, "package": apk.name, "apkSha256": sha256(apk), "apkSize": apk.stat().st_size,
            "assetMode": args.asset_mode, "publicCandidate": not args.emulator_debug,
            "containsPrivateGameData": args.asset_mode == "bundled", "abi": args.abi,
            "certificateSha256": certificate, "buildRevision": run("git", "-C", ROOT, "rev-parse", "HEAD").strip(),
            "sourceTreeClean": not bool(run("git", "-C", ROOT, "status", "--porcelain", "--ignore-submodules=untracked").strip()),
            "sdkRevision": sdk_revision,
            "manifest": manifest, "files": records, "nativeImages": images}


def add_inputs(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--stage", required=True, type=Path, help="directory containing assets and jniLibs")
    parser.add_argument("--build-tools", required=True, type=Path, help="pinned Android SDK Build Tools directory")
    parser.add_argument("--readelf", required=True, type=Path, help="llvm-readelf from the target NDK")
    parser.add_argument("--application-id", required=True)
    parser.add_argument("--version-code", required=True, type=int)
    parser.add_argument("--min-sdk", default=31, type=int)
    parser.add_argument("--target-sdk", default=36, type=int)
    parser.add_argument("--retail-xex", default=ROOT / "game/default.xex", type=Path)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    add_inputs(parser)
    parser.add_argument("apk", type=Path)
    parser.add_argument("--output", type=Path, required=True, help="audit JSON path")
    parser.add_argument("--cert-sha256")
    parser.add_argument("--abi", default="arm64-v8a", choices=ABI_MACHINES)
    parser.add_argument("--asset-mode", default="importer", choices=("importer", "bundled"))
    parser.add_argument("--emulator-debug", action="store_true", help="local QA only; permit development APKs")
    args = parser.parse_args()
    try:
        result = audit(args)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    except (ValueError, OSError, zipfile.BadZipFile) as error:
        parser.exit(1, f"Android APK audit failed: {error}\n")
    print(f"Android APK audit passed: {args.output}")


if __name__ == "__main__":
    main()
