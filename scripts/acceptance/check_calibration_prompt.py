#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the center Xbox Series A cue in consecutive calibration screenshots."""

import argparse
from pathlib import Path

from PIL import Image


def pixel_data(image):
    return getattr(image, "get_flattened_data", image.getdata)()


def pixels(path, box):
    with Image.open(path) as image:
        if box[0] < 0 or box[1] < 0 or box[2] > image.width or box[3] > image.height:
            raise ValueError(f"The prompt bounds fall outside {path}")
        return pixel_data(image.crop(box).convert("RGB"))


def fit(reference, frame, background):
    # Fit a single material opacity over the settled background. Use the
    # texture's own alpha so transparent corners carry no template signal.
    signal = residual = agreement = 0.0
    for (r, g, b, a), actual, base in zip(reference, frame, background):
        for art, sample, backdrop in zip((r, g, b), actual, base):
            expected = (art - backdrop) * a / 255
            observed = sample - backdrop
            signal += expected * expected
            residual += observed * observed
            agreement += expected * observed
    opacity = max(0, agreement / signal) if signal else 0.0
    return opacity, residual - 2 * opacity * agreement + opacity**2 * signal


def check(box, paths, retry):
    left, top, right, bottom = box
    if right - left < 24 or bottom - top < 24:
        raise ValueError("The capture must resolve the full prompt texture at 24 × 24 pixels or more")
    art = Path(__file__).resolve().parents[2] / "assets/controller/xbox-series/calibration"
    templates = []
    for state in ("released", "pressed"):
        with Image.open(art / f"a_button-{state}.png") as icon:
            template = icon.convert("RGBA").resize(
                (right - left, bottom - top), Image.Resampling.LANCZOS)
            templates.append(pixel_data(template))
    frames = [pixels(path, box) for path in paths]
    background = frames[-1]
    fits = [[fit(template, frame, background) for template in templates] for frame in frames]
    released, pressed = fits[0]
    if released[0] < .65 or released[1] >= pressed[1]:
        raise ValueError("The idle frame must show the released prompt")
    transitions = [index for index, (released, pressed) in enumerate(fits)
                   if .18 < pressed[0] < .85 and pressed[1] < released[1]]
    if not transitions:
        raise ValueError("No partially faded frame shows the pressed prompt")
    if len(fits) - transitions[-1] < 4 or any(
            max(released[0], pressed[0]) > .16 for released, pressed in fits[-4:]):
        raise ValueError("The prompt must disappear and stay hidden in the settled frames")
    retry_frame = pixels(retry, box)
    released, pressed = (fit(template, retry_frame, background) for template in templates)
    if released[0] < .65 or released[1] >= pressed[1]:
        raise ValueError("Retry must restore the released prompt")
    print(f"Released prompt, pressed fade at frame {transitions[0]}, hidden prompt, and retry verified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--box", type=int, nargs=4, required=True, metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"),
                        help="Pixel bounds of the entire 256-square texture in the idle screenshot")
    parser.add_argument("--retry", required=True, help="Idle screenshot from a second attempt")
    parser.add_argument("frames", nargs="+", help="Ordered PNGs from idle through the settled countdown")
    args = parser.parse_args()
    try:
        if len(args.frames) < 8:
            raise ValueError("Pass at least eight frames, including four after the fade")
        check(args.box, args.frames, args.retry)
    except (OSError, ValueError) as error:
        parser.error(str(error))
