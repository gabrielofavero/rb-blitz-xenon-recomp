# SPDX-License-Identifier: GPL-2.0-only
"""Check unannotated portrait captures from the settled, five-lane finale."""

import argparse
from collections import Counter

from PIL import Image


def edge(image, region, matches, *, horizontal=False, last=False):
    """Ignore isolated highlights by requiring enough pixels in a row or column."""
    w, h = image.size
    left, top, right, bottom = (round(v * size) for v, size in zip(region, (w, h, w, h)))
    pixels = image.load()
    counts = Counter(
        x if horizontal else y
        for y in range(top, bottom)
        for x in range(left, right)
        if matches(*pixels[x, y])
    )
    minimum = max(3, round((h if horizontal else w) * .005))
    positions = [pos for pos, count in counts.items() if count >= minimum]
    if not positions:
        raise ValueError(f"Missing expected artwork in {region}")
    return max(positions) if last else min(positions)


def check(path, blitz):
    with Image.open(path) as source:
        image = source.convert("RGB")
    w, h = image.size
    if not 2.1 < h / w < 2.25:
        raise ValueError("Expected a tall phone capture near 414 × 900")

    # The red end caps bound the marquee even when the points animation covers its letters.
    def red(r, g, b):
        return r > 110 and r > 1.7 * g and r > 1.7 * b

    left = edge(image, (.12, .47, .36, .62), red, horizontal=True)
    right = edge(image, (.64, .47, .88, .62), red, horizontal=True, last=True)
    width = (right - left + 1) / w
    print(f"{path}  FINISH width {width:.1%}")
    if not .54 <= width <= .69:
        raise ValueError("Expected the sign to span about 61% of the screen")

    def white(r, g, b):
        return min(r, g, b) > 140 and max(r, g, b) - min(r, g, b) < 60

    def star(r, g, b):
        return white(r, g, b) or (r > 150 and g > 95 and b < 90)

    def cyan(r, g, b):
        return g > 70 and b > 70 and r < .6 * min(g, b)

    score = edge(image, (.02, .045, .4, .12), white, last=True)
    stars = edge(image, (.6, .045, .99, .12), star, last=True)
    row = max(score, stars) * 480 / h
    if not blitz:
        return row
    logo = edge(image, (.47, .06, .55, .16), cyan)
    gap = logo * 480 / h - row
    print(f"Clearance above the I in BLITZ  {gap:.1f} HUD units")
    if not 1 <= gap <= 8:
        raise ValueError("Expected the score and stars just above the Blitz logo")
    return row


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("blitz", help="Screenshot with the Blitz logo fully visible")
    parser.add_argument("regular", help="Screenshot with Blitz inactive")
    args = parser.parse_args()
    try:
        blitz_row = check(args.blitz, True)
        regular_row = check(args.regular, False)
        if abs(blitz_row - regular_row) > 3:
            raise ValueError("The score and star row shifted between the two runs")
    except (OSError, ValueError) as error:
        parser.error(str(error))
