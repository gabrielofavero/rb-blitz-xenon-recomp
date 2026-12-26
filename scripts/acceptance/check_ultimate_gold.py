# SPDX-License-Identifier: GPL-2.0-only
"""Measure Ultimate's gold-star fill and check that it clears between runs."""

import argparse

from PIL import Image


def is_gold(r, g, b):
    return r > 145 and g > 85 and b < 100 and r > 1.3 * b


def gold_pixels(path, region):
    with Image.open(path) as source:
        image = source.convert("RGB")
    w, h = image.size
    if region is None:
        if w >= h:
            raise ValueError("Pass --region to isolate the star row in landscape")
        # The score occupies the left edge and the Blitz meter sits below the row.
        region = (w // 2, 0, w, round(h * .15))
    left, top, right, bottom = region
    if not (0 <= left < right <= w and 0 <= top < bottom <= h):
        raise ValueError("Star-row region falls outside the capture")
    pixels = image.load()
    gold = {(x, y) for y in range(top, bottom) for x in range(left, right)
            if is_gold(*pixels[x, y])}
    return image.size, gold


def check(paths, region=None, resets=()):
    frames = [gold_pixels(path, region) for path in paths]
    reference_size = frames[0][0]
    if any(size != reference_size for size, _ in frames):
        raise ValueError("Use the same orientation and screen size for all captures")
    earned = frames[-1][1]
    if not earned:
        raise ValueError("Missing the earned gold stars")
    # Calibrate the row from the final frame so the progress bar and safe area
    # can change its size and position between runs.
    left = min(x for x, y in earned)
    right = max(x for x, y in earned) + 1
    partial_only = frames[2][1] - frames[0][1]
    carryover = []
    for baseline_path, next_path in resets:
        baseline_size, baseline = gold_pixels(baseline_path, region)
        next_size, new_run = gold_pixels(next_path, region)
        if baseline_size != reference_size or next_size != reference_size:
            raise ValueError("Use the same orientation and screen size for all captures")
        carryover.append((baseline_path, next_path, (new_run - baseline) & partial_only))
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
        for baseline_path, next_path, excess in carryover:
            leaked = sum(lo <= x < hi for x, y in excess)
            if leaked > max(2, counts[-1] * .03):
                raise ValueError(
                    f"Star {index + 1} retained gold in {next_path} compared with {baseline_path}"
                )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", nargs=4, metavar="PNG",
                        help="Full captures at 5.0, 5.2, 5.8 and 6.0 stars")
    parser.add_argument("--region", nargs=4, type=int, metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"),
                        help="Pixel bounds of the full star row in every capture")
    parser.add_argument("--reset", action="append", nargs=2, default=[], metavar=("CLEAN", "NEW_RUN"),
                        help="Matched pre-five-star frames from a clean session and after a prior "
                             "partial or earned gold run. Repeat for each retry or next song.")
    args = parser.parse_args()
    try:
        check(args.frames, args.region, args.reset)
    except (OSError, ValueError) as error:
        parser.error(str(error))
