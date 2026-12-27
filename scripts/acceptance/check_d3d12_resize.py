#!/usr/bin/env python3
"""Check a D3D12 render-scale run recorded after graphics preparation."""

import argparse
from pathlib import Path
import re


RESIZE = re.compile(
    r"D3D12 frontbuffer resized (\d+)x(\d+) -> (\d+)x(\d+); published=(true|false)"
)
RETIREMENT = "Render target cache cleanup: retired "
FAILURE = re.compile(
    r"GPU cache cleanup queued|RequestSwapTexture failed|"
    r"D3D12 texture allocation:|Xbox D3D12 render target allocation:|"
    r"Xbox scaled resolve range refused|Failed to create a D3D upload buffer|"
    r"D3D12 device removed|PM4_DRAW_INDX.*failed in the driver"
)
XBOX_COMPACT = re.compile(r"Xbox D3D12 scaled resolve compact retry: merged=(\d+) compact=(\d+) bytes")
XBOX_MENU_RESIZE = re.compile(
    r"render: mobile resize mode=(quality|performance) context=interface tier=(\d+)p "
    r"size=\d+x\d+ status=applied"
)
XBOX_MENU_SAMPLE = re.compile(
    r"render: mobile scale mode=(quality|performance) context=interface route=\d+ "
    r"tier=(\d+)p ceiling=\d+p size=\d+x(\d+) guest_fps=[\d.]+ ui_present_fps=([\d.]+)"
)


def check(log):
    increases = decreases = retirements = 0
    previous = None
    for number, line in enumerate(log, 1):
        if FAILURE.search(line):
            raise ValueError(f"line {number}: {line.rstrip()}")
        if RETIREMENT in line and increases + decreases:
            retirements += 1
        if not (resize := RESIZE.search(line)):
            continue
        old_width, old_height, width, height = map(int, resize.groups()[:4])
        if resize[5] != "true":
            raise ValueError(f"line {number}: resized frame was not published")
        if previous and previous != (old_width, old_height):
            raise ValueError(f"line {number}: resize sequence has a gap")
        previous = width, height
        increases += height > old_height
        decreases += height < old_height
    if not (increases and decreases and retirements):
        raise ValueError(
            f"expected increases, decreases and fence retirement, saw "
            f"{increases} increases, {decreases} decreases and {retirements} follow-ups"
        )
    return increases, decreases, retirements


def check_xbox_compact(log, minimum_height):
    trial = None
    compact_trial = None
    confirmed = False
    for number, line in enumerate(log, 1):
        if re.search(r"Xbox scaled resolve range refused|render allocation failed|"
                     r"D3D12 device removed|DXGI_ERROR_DEVICE_REMOVED", line):
            raise ValueError(f"line {number}: {line.rstrip()}")
        if resize := XBOX_MENU_RESIZE.search(line):
            trial = (resize[1], int(resize[2]))
        elif (compact := XBOX_COMPACT.search(line)) and trial and trial[1] >= minimum_height:
            if not 0 < int(compact[2]) < int(compact[1]):
                raise ValueError(f"line {number}: the compact allocation did not save memory")
            compact_trial = trial
        elif (sample := XBOX_MENU_SAMPLE.search(line)) and compact_trial:
            if (sample[1] == compact_trial[0] and int(sample[2]) >= compact_trial[1]
                    and int(sample[3]) >= minimum_height and float(sample[4]) > 0):
                confirmed = True
    if not confirmed:
        raise ValueError(f"no presented adaptive menu cadence after a compact retry at {minimum_height}p or higher")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--xbox-compact-minimum-height", type=int, metavar="HEIGHT",
                        help="check a menu capture for a successful compact resolve retry at this tier or higher")
    args = parser.parse_args()
    try:
        with args.log.open(encoding="utf-8-sig", errors="replace") as log:
            if args.xbox_compact_minimum_height is not None:
                check_xbox_compact(log, args.xbox_compact_minimum_height)
                print("Xbox adaptive menu continued presenting after a compact resolve retry.")
                return
            increases, decreases, retirements = check(log)
    except (OSError, ValueError) as error:
        parser.exit(1, f"D3D12 resize check failed: {error}\n")
    print(f"D3D12 resize: {increases} increases, {decreases} decreases, "
          f"{retirements} retirement follow-ups")


if __name__ == "__main__":
    main()
