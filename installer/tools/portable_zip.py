"""Archive an allowlisted desktop stage without importing any player data."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import tomllib
from zipfile import ZIP_DEFLATED, ZipFile

from native_assets import controller_entries

ROOT = Path(__file__).resolve().parents[2]
DESKTOP = ROOT / "installer/desktop"
MARKER = "rb_blitz_desktop.portable"
README = "Read Me.txt"


def portable_path(platform: str, arch: str, output: Path) -> Path:
    with (ROOT / "installer/config/pins.toml").open("rb") as stream:
        version = tomllib.load(stream)["installer"]["version"]
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("invalid installer version")
    return output / f"RockBandBlitz-{version}-{arch}-{platform}-portable.zip"


def write_zip(stage: Path, artifact: Path) -> None:
    files = []
    for path in sorted(stage.rglob("*")):
        relative = path.relative_to(stage)
        if path.is_symlink() or getattr(path, "is_junction", lambda: False)():
            raise ValueError(f"linked path in portable stage: {relative}")
        if (relative.parts[0].casefold() in {"data", "game", "ultimate"} or
                path.suffix.lower() in {".xex", ".ark", ".hdr", ".zip", ".stfs", ".pdb"}):
            raise ValueError(f"game data or developer file in portable stage: {relative}")
        if path.is_file():
            with path.open("rb") as stream:
                if stream.read(4) in {b"CON ", b"LIVE", b"PIRS", b"XEX2"}:
                    raise ValueError(f"Xbox game data in portable stage: {relative}")
            files.append((path, relative.as_posix()))
    if not files or not any(path.name == MARKER for path, _ in files):
        raise ValueError("portable runtime marker is missing from the stage")
    if len({name.casefold() for _, name in files}) != len(files):
        raise ValueError("portable stage contains conflicting archive paths")
    artifact.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".portable-", dir=artifact.parent) as working:
        candidate = Path(working) / artifact.name
        with ZipFile(candidate, "w", compression=ZIP_DEFLATED) as archive:
            for path, name in files:
                archive.write(path, name)
        with ZipFile(candidate) as archive:
            if archive.namelist() != [name for _, name in files] or archive.testzip() is not None:
                raise ValueError("portable archive verification failed")
        with candidate.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        candidate.replace(artifact)
    print(f"{artifact} ({len(files)} files, SHA-256 {digest})")


def verify_windows_architecture(stage: Path, arch: str) -> None:
    expected = {"amd64": 0x8664, "arm64": 0xAA64}[arch]
    for path in stage.iterdir():
        if path.suffix.lower() not in {".exe", ".dll"}:
            continue
        with path.open("rb") as stream:
            header = stream.read(64)
            if len(header) < 64 or header[:2] != b"MZ":
                raise ValueError(f"invalid PE header: {path.name}")
            stream.seek(struct.unpack_from("<I", header, 60)[0])
            if stream.read(6) != b"PE\0\0" + struct.pack("<H", expected):
                raise ValueError(f"{path.name} is not a Windows {arch} binary")


def package_windows(build: Path, output: Path, arch: str, crt: Path | None, vulkan: Path | None) -> None:
    with tempfile.TemporaryDirectory(prefix="rb-blitz-portable-") as working:
        stage = Path(working) / "stage"
        command = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                   str(ROOT / "installer/tools/make_payload.ps1"), "-SourceDir", str(build),
                   "-PayloadDir", str(stage), "-Architecture", arch]
        if crt:
            command += ["-CrtDir", str(crt.resolve())]
        if vulkan:
            command += ["-VulkanLoaderDir", str(vulkan.resolve())]
        subprocess.run(command, check=True)
        verify_windows_architecture(stage, arch)
        for entry in controller_entries(ROOT, build / "rb_blitz_controller_schemes.exe", "assets/controller"):
            path = stage / entry["to"]
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / entry["from"], path)
        (stage / "payload-manifest.toml").unlink()
        for name in (MARKER, README):
            shutil.copyfile(DESKTOP / name, stage / name)
        write_zip(stage, portable_path("windows", arch, output))


def main() -> None:
    parser = argparse.ArgumentParser(description="Stage and ZIP a native Windows portable build.")
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--arch", choices=("amd64", "arm64"), required=True)
    parser.add_argument("--output", type=Path, default=ROOT / "out/portable")
    parser.add_argument("--crt-dir", type=Path)
    parser.add_argument("--vulkan-loader-dir", type=Path)
    args = parser.parse_args()
    try:
        package_windows(args.build_dir.resolve(), args.output.resolve(), args.arch,
                        args.crt_dir, args.vulkan_loader_dir)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Portable packaging: {error}\n")


if __name__ == "__main__":
    main()
