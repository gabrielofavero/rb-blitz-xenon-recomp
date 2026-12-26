# SPDX-License-Identifier: GPL-2.0-only
"""Measure the gold fill of each star in four portrait screenshots of one song."""

import argparse

from PIL import Image


def is_gold(r, g, b):
    return r > 145 and g > 85 and b < 100 and r > 1.3 * b


def gold_pixels(path):
    with Image.open(path) as source:
        image = source.convert("RGB")
    w, h = image.size
    if w >= h:
        raise ValueError("Expected portrait gameplay")
    # The score occupies the left edge. The Blitz meter sits below the star row.
    pixels = image.load()
    gold = {(x, y) for y in range(round(h * .15)) for x in range(w // 2, w)
            if is_gold(*pixels[x, y])}
    return image.size, gold


def check(paths):
    frames = [gold_pixels(path) for path in paths]
    if any(size != frames[0][0] for size, _ in frames):
        raise ValueError("Use the same orientation and screen size for all four captures")
    earned = frames[-1][1]
    if not earned:
        raise ValueError("Missing the earned gold stars")
    # Calibrate the row from the final frame so the progress bar and safe area
    # can change its size and position between runs.
    left = min(x for x, y in earned)
    right = max(x for x, y in earned) + 1
    for index in range(5):
        lo = left + index * (right - left) / 5
        hi = left + (index + 1) * (right - left) / 5
        counts = [sum(lo <= x < hi for x, y in gold) for _, gold in frames]
        if counts[-1] < 20:
            raise ValueError(f"Missing earned star {index + 1}")
        before, early, late, full = [count / counts[-1] for count in counts]
        print(f"Star {index + 1}  {before:.0%}  {early:.0%}  {late:.0%}  {full:.0%}")
        if not (before < .1 and early > before + .02 and late > early + .1 and late < .95):
            raise ValueError(f"Star {index + 1} did not fill progressively before gold")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", nargs=4, metavar="PNG",
                        help="Full captures at 5.0, 5.2, 5.8 and 6.0 stars")
    args = parser.parse_args()
    try:
        check(args.frames)
    except (OSError, ValueError) as error:
        parser.error(str(error))
