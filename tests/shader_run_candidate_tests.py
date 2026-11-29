"""Exercise Shader Run's offline evidence and candidate flow with SDK recipe hashes."""

import argparse
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts/shaders"))
import shader_run_candidate as run
import shader_coverage_tools_tests as fixtures
import shader_pipeline_catalogue_tests as stores


class ShaderRunCandidateTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.manifest = self.root / "manifest.json"
        self.manifest.write_text(json.dumps(fixtures.manifest()), encoding="utf-8")
        self.output = self.root / "candidate.json"
        self.report = self.root / "report.json"

    def store(self, directory, records, kind="fbo"):
        path = self.root / directory / f"5841122D.{kind}.vk.xpso"
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(stores.store_bytes("vulkan", kind, records))
        return path

    def journal(self, *rows):
        path = self.root / "journal.jsonl"
        path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
        return path

    def run_tool(self, *options):
        arguments = ["--manifest", self.manifest, "--hash-helper", fixtures.HELPER,
                     "--report-out", self.report, "--candidate-out", self.output, *options]
        with contextlib.redirect_stdout(io.StringIO()):
            result = run.main([str(argument) for argument in arguments])
        return result, json.loads(self.report.read_text(encoding="utf-8"))

    def test_snapshot_delta_and_journal_deduplication_are_backend_path_specific(self):
        raw = stores.vulkan_description()
        row = fixtures.record(raw)
        before = self.store("before", [raw])
        other_path = self.store("after", [raw], "fsi")
        result, report = self.run_tool("--before-store", before, "--store", other_path,
                                       "--journal", self.journal(row, row))
        self.assertEqual(result, 0)
        self.assertEqual(report["new_recipe_keys"], {"vulkan/fsi": [row["hash"]]})
        candidate = json.loads(self.output.read_text(encoding="utf-8"))
        self.assertEqual(candidate["paths"]["vulkan/fsi"], [{"hash": row["hash"], "raw": raw.hex()}])
        self.assertFalse(candidate["paths"]["vulkan/fbo"])

    def test_unresolved_recipe_blocks_a_candidate_and_is_keyed_in_report(self):
        row = fixtures.record(stores.vulkan_description(vertex=0x3333))
        result, report = self.run_tool("--journal", self.journal(row))
        self.assertEqual(result, 2)
        self.assertFalse(self.output.exists())
        self.assertEqual(report["unresolved_recipes"], [{"path": "vulkan/fbo", "hash": row["hash"],
                                                         "sources": ["vertex:0000000000003333"]}])

    def test_selection_stages_only_the_requested_verified_recipe(self):
        supported = fixtures.record()
        unknown = fixtures.record(stores.vulkan_description(vertex=0x3333))
        result, report = self.run_tool("--journal", self.journal(unknown, supported),
                                       "--only-key", f"vulkan/fbo/{supported['hash']}")
        self.assertEqual(result, 0)
        self.assertEqual(report["new_recipe_keys"], {"vulkan/fbo": [supported["hash"]]})
        self.assertFalse(report["unresolved_recipes"])
        self.assertTrue(self.output.is_file())

    def test_invalid_store_is_reported_and_suppresses_output(self):
        path = self.store("after", [stores.vulkan_description()])
        path.write_bytes(path.read_bytes() + b"unverified")
        result, report = self.run_tool("--store", path, "--journal", self.journal(fixtures.record()))
        self.assertEqual(result, 1)
        self.assertEqual(len(report["invalid_evidence"]), 1)
        self.assertIn("trailing", report["invalid_evidence"][0]["error"])
        self.assertFalse(self.output.exists())

    def test_snapshot_conflict_is_refused(self):
        key = ("vulkan/fbo", "0000000000001111")
        with self.assertRaisesRegex(ValueError, "conflicting portable recipe bytes"):
            run.discovery_delta({key: b"one"}, {key: b"two"})


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--hash-helper", required=True)
    args, rest = parser.parse_known_args()
    fixtures.HELPER = stores.HELPER = args.hash_helper
    unittest.main(argv=[sys.argv[0], *rest], verbosity=2)
