"""Check RB4 acceptance fixtures and native selection recognition without a game."""

from pathlib import Path
import struct
import sys
import tempfile
import unittest

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts/acceptance"))
from acceptance_rb4_addons import selected_song_crop, stage_addons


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


if __name__ == "__main__":
    unittest.main()
