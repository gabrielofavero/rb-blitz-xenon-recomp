# SPDX-License-Identifier: GPL-2.0-only
"""Detect a missing venue in a consecutive capture of the song finale."""

import argparse
from pathlib import Path
from statistics import median

from PIL import Image


def has_blue_clear(path):
    with Image.open(path) as source:
        width, height = source.size
        # The score, stars, multipliers and progress bar lie outside this region.
        sample = source.convert("RGB").crop(
            (width // 4, height // 4, 3 * width // 4, 4 * height // 5)
        ).resize((48, 32), Image.Resampling.BOX)
        sample_pixels = sample.load()
        pixels = [sample_pixels[x, y] for y in range(sample.height) for x in range(sample.width)]
    red, green, blue = (median(channel) for channel in zip(*pixels))
    if not 12 <= blue <= 96 or blue - max(red, green) < 12:
        return False
    near_clear = sum(max(abs(r - red), abs(g - green), abs(b - blue)) <= 6
                     for r, g, b in pixels)
    return near_clear >= len(pixels) * .97


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=Path,
                        help="directory of numbered PNG frames spanning the finale until Results")
    args = parser.parse_args()
    images = sorted(args.frames.glob("*.png"))
    if len(images) < 2:
        parser.error("the finale check requires a sequence of PNG frames")
    try:
        for path in images:
            if has_blue_clear(path):
                raise ValueError(f"{path.name} shows the blue clear color behind the HUD")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Finale capture failed: {error}\n")
    print(f"No blue clear frames in the {len(images)} finale captures.")


if __name__ == "__main__":
    main()
