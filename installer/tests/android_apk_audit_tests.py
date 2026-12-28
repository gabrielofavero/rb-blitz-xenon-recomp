"""Reject private or malformed content before promoting an Android candidate."""

import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch
import zipfile


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "android"))

import audit_apk


class ApkAuditTests(unittest.TestCase):
    def test_sdk_provenance_requires_tracked_source_and_pinned_dependencies(self):
        revision = "a" * 40
        source = f"100644 {'c' * 40} 0\trexglue-sdk/CMakeLists.txt\n"
        dependency = f"{'b' * 40} rexglue-sdk/thirdparty/sdl3\n"
        with patch.object(audit_apk, "run", side_effect=(source, " " + dependency, revision + "\n")):
            self.assertEqual(audit_apk.sdk_source_revision(), revision)
        with patch.object(audit_apk, "run", return_value=""):
            with self.assertRaisesRegex(ValueError, "expected SDK source"):
                audit_apk.sdk_source_revision()
        with patch.object(audit_apk, "run", side_effect=(source, "+" + dependency)):
            with self.assertRaisesRegex(ValueError, "differs from the project pins"):
                audit_apk.sdk_source_revision()

    def inspect(self, name: str, data: bytes, kind: str = "asset", needles: tuple[bytes, ...] = ()):
        with zipfile.ZipFile(io.BytesIO(), "w") as archive:
            archive.writestr(name, data)
            return audit_apk.inspect_contents(archive, archive.getinfo(name), {}, needles,
                                              audit_apk.scan_patterns(), kind)

    def test_rejects_private_file_even_if_declared_in_public_stage(self):
        name = "assets/game/gen/main_xbox_0.ark"
        with self.assertRaisesRegex(ValueError, "asset root"):
            audit_apk.validate_entry(zipfile.ZipInfo(name), {name[7:]: Path("fixture.ark")}, {},
                                     "arm64-v8a", "importer")

    def test_rejects_renamed_game_container(self):
        with self.assertRaisesRegex(ValueError, "game container signature"):
            self.inspect("assets/runtime/fixture.bin", b"CON " + b"\0" * 8)

    def test_rejects_embedded_entrypoint_at_chunk_boundary(self):
        token = b"x" * 2048 + b"y" * 2048
        data = b"a" * (audit_apk.CHUNK - 100) + token
        with self.assertRaisesRegex(ValueError, "verified retail entrypoint bytes"):
            self.inspect("lib/arm64-v8a/libfixture.so", data, "native", (token,))

    def test_rejects_wide_machine_path(self):
        path = "\\".join(("D:", "Users", "builder", "source", "fixture"))
        with self.assertRaisesRegex(ValueError, "machine-specific path"):
            self.inspect("classes.dex", path.encode("utf-16le"), "app")

    def test_rejects_wrong_abi_and_compressed_native_entry(self):
        libraries = {"libfixture.so": Path("libfixture.so")}
        with self.assertRaisesRegex(ValueError, "unexpected native library"):
            audit_apk.validate_entry(zipfile.ZipInfo("lib/x86_64/libfixture.so"), {}, libraries,
                                     "arm64-v8a", "importer")
        lib = zipfile.ZipInfo("lib/arm64-v8a/libfixture.so")
        lib.compress_type = zipfile.ZIP_DEFLATED
        with self.assertRaisesRegex(ValueError, "must be stored uncompressed"):
            audit_apk.validate_entry(lib, {}, libraries, "arm64-v8a", "importer")

    def test_rejects_noncanonical_archive_paths(self):
        for path in ("assets//a.txt", "assets/../a.txt", "assets\\a.txt", "/assets/a.txt", "C:/a.txt"):
            with self.subTest(path=path), self.assertRaisesRegex(ValueError, "unsafe APK path"):
                audit_apk.archive_path(path)

    def test_accepts_current_android_v3_signature_report(self):
        digest = "a9" * 32
        report = ("Verified using v2 scheme (APK Signature Scheme v2): false\n"
                  "Verified using v3 scheme (APK Signature Scheme v3): true\n"
                  "Signer #1 certificate DN: CN=Audit Fixture\n"
                  f"Signer #1 certificate SHA-256 digest: {digest}\n")
        with patch.object(audit_apk, "run", return_value=report), patch.object(
                audit_apk, "signer_command", return_value=("apksigner",)):
            self.assertEqual(audit_apk.signed_certificate(Path(), Path("candidate.apk"), False, digest), digest)

    def test_android_stage_requires_vulkan_and_ndk_notices(self):
        licenses = json.loads((audit_apk.ROOT / "installer/config/runtime-licenses.json").read_text(encoding="utf-8"))
        notice = "runtime/licenses/android-ndk/NOTICE"
        vulkan = next(f"runtime/licenses/{entry['to']}" for entry in licenses
                      if "android" in entry["platforms"] and "fromVulkanSource" in entry)
        assets = {path: Path(path) for path in audit_apk.RUNTIME_RESOURCES | {notice}}
        assets.update({f"runtime/licenses/{entry['to']}": Path(entry["to"]) for entry in licenses
                       if "android" in entry["platforms"]})
        modules = json.loads((audit_apk.ROOT / "installer/config/runtime-modules.json").read_text(encoding="utf-8"))
        expected = {f"lib{name}.so" for name in modules["core"] + modules["conditional"]["vulkan"]}
        native = {name: Path(name) for name in expected | audit_apk.REQUIRED_LIBRARIES | {"libc++_shared.so"}}
        audit_apk.validate_stage(assets, native, False)
        for missing in (notice, vulkan):
            with self.subTest(path=missing), self.assertRaisesRegex(ValueError, "missing an approved runtime resource or license"):
                audit_apk.validate_stage({path: value for path, value in assets.items() if path != missing}, native, False)
        assets["runtime/licenses/cereal/LICENSE"] = Path("undeclared-license")
        with self.assertRaisesRegex(ValueError, "undeclared release asset"):
            audit_apk.validate_stage(assets, native, False)

    def test_android_stage_requires_packaged_fonts_and_licenses_in_debug(self):
        required = audit_apk.ANDROID_FONT_RESOURCES | audit_apk.ANDROID_FONT_LICENSES
        assets = {path: Path(path) for path in required}
        native = {path: Path(path) for path in audit_apk.REQUIRED_LIBRARIES}
        audit_apk.validate_stage(assets, native, True)
        for missing in required:
            with self.subTest(path=missing), self.assertRaisesRegex(ValueError, "missing an approved runtime font or license"):
                audit_apk.validate_stage({path: value for path, value in assets.items() if path != missing}, native, True)


if __name__ == "__main__":
    unittest.main()
