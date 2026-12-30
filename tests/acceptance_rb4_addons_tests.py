"""Check RB4 acceptance fixtures and native selection recognition without a game."""

from pathlib import Path
import struct
import sys
import tempfile
import unittest

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts/acceptance"))
from acceptance_rb4_addons import (
    A, enter_selected_song, selected_song_crop, stage_addons, verify_indexed_scan, verify_startup,
)
from unittest.mock import patch


class AddonRunnerTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / "out/_scratch"
        scratch.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="rb4-runner-check-", dir=scratch)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def song(self, index):
        folder = self.root / "source/CUSA02084/collection" / str(index) / "songs" / f"fixture{index}"
        folder.mkdir(parents=True)
        metadata = bytearray(1202)
        struct.pack_into("<I", metadata, 0, 11)
        name = f"Fixture {index}".encode()
        metadata[36:36 + len(name)] = name
        for suffix in (".songdta_ps4", ".rbmid_ps4", ".mogg", ".mogg.dta"):
            (folder / (f"fixture{index}" + suffix)).write_bytes(
                metadata if suffix == ".songdta_ps4" else b"fixture")
        return folder

    def test_nested_staging_preserves_sources_and_optional_artwork(self):
        for i in range(10):
            self.song(i)
        source = self.root / "source"
        before = {p.relative_to(source): p.read_bytes() for p in source.rglob("*") if p.is_file()}
        titles = stage_addons(source, self.root / "staged", 10)
        self.assertEqual(len(titles), 10)
        self.assertEqual(len(list((self.root / "staged").rglob("*.songdta_ps4"))), 10)
        self.assertEqual(before, {p.relative_to(source): p.read_bytes()
                                  for p in source.rglob("*") if p.is_file()})

    def test_missing_audio_layout_fails_before_game_launch(self):
        folder = self.song(0)
        (folder / "fixture0.mogg.dta").unlink()
        with self.assertRaisesRegex(ValueError, "Missing"):
            stage_addons(self.root / "source", self.root / "staged", 1)

    def test_selection_crop_includes_text_between_yellow_bands(self):
        for width, height in ((1280, 720), (2560, 1080)):
            frame = self.root / f"{width}.png"
            image = Image.new("RGB", (width, height))
            draw = ImageDraw.Draw(image)
            top, bottom = int(height * .55), int(height * .60)
            draw.rectangle((int(width * .18), top, int(width * .58), bottom), fill=(255, 224, 0))
            center = (top + bottom) // 2
            draw.rectangle((int(width * .22), center - 6, int(width * .55), center + 6), fill=(0, 0, 0))
            image.save(frame)
            _, y, _, h = selected_song_crop(frame, width, height)
            self.assertLessEqual(y, top)
            self.assertGreaterEqual(y + h, bottom)

    def test_unselected_view_is_not_accepted_as_a_song(self):
        frame = self.root / "blank.png"
        Image.new("RGB", (1280, 720)).save(frame)
        with self.assertRaisesRegex(RuntimeError, "highlight"):
            selected_song_crop(frame, 1280, 720)

    def test_fresh_profile_confirms_loading_prompt_then_stops_input(self):
        class Run:
            taps = []
            captures = []

            def tap(self, button):
                self.taps.append(button)

            def screen(self, pattern):
                self.prompt = "loading_screen/loading_panel//stable"

            def context(self):
                return self.prompt if len(self.taps) < 2 else "game_screen/game_panel//stable"

            def until(self, condition, *args):
                if not any(condition() for _ in range(3)):
                    raise RuntimeError("Tutorial prompt was never confirmed")

            def capture(self, name):
                self.captures.append(name)

        run = Run()
        with patch("acceptance_rb4_addons.time.sleep"):
            enter_selected_song(run)
        self.assertEqual(run.taps, [A, A])
        self.assertEqual(run.captures, ["gameplay-start", "gameplay-advancing"])

    def test_indexed_receipts_require_correct_loader_hits_and_music(self):
        log = (
            "dlc: YARG scan directories=31 package_candidates=0 cached=0 native_workers=8\n"
            "dlc: YARG preparation index hits=0\n"
            "dlc: native song scan found 10 package(s)\n"
            'shell_music: "Fixture" started playback 3 ms (R9) source_kind=dlc\n'
        )
        verify_indexed_scan(log, 10, False)
        verify_indexed_scan(log.replace("hits=0", "hits=10"), 10, True)
        for bad in ("hits=0", "source_kind=dlc", "package_candidates=0", "found 10"):
            with self.assertRaises(RuntimeError):
                verify_indexed_scan(log.replace(bad, "missing"), 10, False)

    def test_counted_scan_and_imported_music(self):
        class Run:
            log = (
                "content_pipeline: attempt 1 started\n"
                "content_pipeline: progress attempt=1 phase=scanning percent=10 scanned=0/10\n"
                "content_pipeline: progress attempt=1 phase=scanning percent=17 scanned=5/10\n"
                "content_pipeline: usable menu attempt=1 progress=100\n"
                'shell_music: "Fixture" started playback 3 ms (R9) source_kind=dlc\n'
            )

            def read_log(self):
                return self.log

            def until(self, predicate, description, timeout):
                if not predicate():
                    raise RuntimeError(f"Timed out waiting for {description}")

        run = Run()
        verify_startup(run, 10, 1)
        with self.assertRaisesRegex(ValueError, "expected 11 sources"):
            verify_startup(run, 11, 1)
        run.log += "shell_music: cannot mount song.mogg as DLC menu music (invalid argument)\n"
        with self.assertRaisesRegex(RuntimeError, "Loose add-on assets"):
            verify_startup(run, 10, 1)


if __name__ == "__main__":
    unittest.main()
