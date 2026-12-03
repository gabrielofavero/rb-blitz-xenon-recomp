#!/usr/bin/env python3
"""Sign and audit an Android importer release candidate without publishing it."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile
import tomllib
import zipfile


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "installer/android"))

import audit_apk


def package(args: argparse.Namespace) -> Path:
    pins = tomllib.loads((ROOT / "installer/config/pins.toml").read_text(encoding="utf-8"))
    version = pins["installer"]["version"]
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError("installer version must be a three-part version")
    if args.tag and args.tag.removeprefix("v") != version:
        raise ValueError("release tag differs from the pinned installer version")
    if not args.unsigned_apk.is_file() or not args.keystore.is_file():
        raise ValueError("unsigned APK or release keystore is missing")
    if not os.environ.get("BLITZ_ANDROID_KEYSTORE_PASSWORD"):
        raise ValueError("BLITZ_ANDROID_KEYSTORE_PASSWORD is required")
    key_options = ["--key-pass", "env:BLITZ_ANDROID_KEY_PASSWORD"] if os.environ.get("BLITZ_ANDROID_KEY_PASSWORD") else []
    name = f"RockBandBlitz-{version}-arm64-android.apk"
    outputs = (name, name + ".sha256", name + ".audit.json")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    if any((args.output_dir / file).exists() for file in outputs):
        raise ValueError("candidate files already exist in the chosen output directory")
    with tempfile.TemporaryDirectory(prefix="android-candidate-", dir=args.output_dir) as scratch:
        work = Path(scratch)
        aligned = work / "aligned.apk"
        signer = audit_apk.signer_command(args.build_tools)
        audit_apk.run(audit_apk.sdk_tool(args.build_tools, "zipalign"), "-P", "16", "-f", "-v", "4",
                      args.unsigned_apk, aligned)
        candidate = work / name
        audit_apk.run(*signer, "sign", "--ks", args.keystore, "--ks-key-alias", args.key_alias,
                      "--ks-pass", "env:BLITZ_ANDROID_KEYSTORE_PASSWORD", *key_options,
                      "--v1-signing-enabled", "false", "--v2-signing-enabled", "true",
                      "--v4-signing-enabled", "false", "--out", candidate, aligned)
        args.apk = candidate
        args.abi, args.asset_mode, args.emulator_debug = "arm64-v8a", "importer", False
        result = audit_apk.audit(args)
        (work / outputs[1]).write_text(f'{result["apkSha256"]}  {name}\n', encoding="utf-8")
        (work / outputs[2]).write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        published = []
        try:
            for file in (*outputs[1:], name):
                destination = args.output_dir / file
                # A concurrent build must never replace an existing candidate or its audit.
                with destination.open("xb") as output, (work / file).open("rb") as source:
                    published.append(destination)
                    shutil.copyfileobj(source, output)
        except OSError:
            for file in published:
                file.unlink(missing_ok=True)
            raise
    return args.output_dir / name


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    audit_apk.add_inputs(parser)
    parser.add_argument("--unsigned-apk", type=Path, required=True)
    parser.add_argument("--keystore", type=Path, required=True)
    parser.add_argument("--key-alias", required=True)
    parser.add_argument("--cert-sha256", required=True)
    parser.add_argument("--tag", help="check a release tag against the installer version")
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    try:
        candidate = package(args)
    except (ValueError, OSError, zipfile.BadZipFile) as error:
        parser.exit(1, f"Android release packaging failed: {error}\n")
    print(f"Audited Android release candidate: {candidate}")


if __name__ == "__main__":
    main()
