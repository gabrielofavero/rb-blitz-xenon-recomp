# SPDX-License-Identifier: GPL-2.0-only
"""Opt-in RB4 extracted add-on discovery on an inactive Windows desktop.

Uses an existing Windows build; never builds or changes the source add-ons.
The audio device is a silent sink. Retains guest captures and route receipts.
"""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import tempfile
import time

from acceptance_song_versions import Run, ROOT, MENU, NEXT, A, B, DOWN
from check_dlc_progress import DLC_PLAYBACK, NATIVE_SCAN, verify, verify_native_scan


SUFFIXES = (".songdta_ps4", ".rbmid_ps4", ".mogg", ".mogg.dta", ".png_ps4")


def title_from_metadata(path):
    data = path.read_bytes()
    if len(data) != 1202 or struct.unpack_from("<I", data)[0] != 11:
        raise ValueError(f"Unsupported metadata: {path.name}")
    return data[36:292].split(b"\0", 1)[0].decode("utf-8")


def normalize(text):
    return re.sub(r"[^A-Z0-9]", "", text.upper())


def selected_song_crop(frame, width, height):
    # The artist/album card does not contain the title. Locate the native yellow
    # selection bar instead; the selected row moves while scrolling the list.
    from PIL import Image

    with Image.open(frame) as image:
        pixels = image.convert("RGB")
        left, right = int(width * .20), int(width * .57)
        columns = range(left, right, max(1, width // 400))
        scores = []
        for y in range(int(height * .18), int(height * .86)):
            count = 0
            for x in columns:
                red, green, blue = pixels.getpixel((x, y))
                count += red > 220 and green > 180 and blue < 70
            scores.append((y, count / len(columns)))
    bands, current = [], []
    for y, score in scores:
        if score >= .65:
            if current and y - current[-1][0] > max(4, int(height * .03)):
                bands.append(current)
                current = []
            current.append((y, score))
    if current:
        bands.append(current)
    bands = [band for band in bands if len(band) >= max(3, height // 180)]
    if not bands:
        raise RuntimeError("The native song selection highlight was not found")
    band = max(bands, key=lambda rows: sum(score for _, score in rows) / len(rows))
    top, bottom = max(0, band[0][0] - 2), min(height, band[-1][0] + 3)
    return left, top, right - left, bottom - top


def stage_addons(source, destination, expected):
    titles = []
    for directory, children, names in os.walk(source, followlinks=False):
        parent = Path(directory)
        children[:] = sorted(name for name in children
                             if not (parent / name).is_symlink() and not (parent / name).is_junction())
        files = {name.lower(): parent / name for name in names if not (parent / name).is_symlink()}
        if len(files) != len(names):
            raise ValueError(f"Ambiguous or linked files in {parent}")
        for name, metadata in sorted(files.items()):
            if not name.endswith(".songdta_ps4"):
                continue
            title = title_from_metadata(metadata)
            titles.append(title)
            target = destination / parent.relative_to(source)
            target.mkdir(parents=True, exist_ok=True)
            stem = name.removesuffix(".songdta_ps4")
            for suffix in SUFFIXES:
                asset = files.get(stem + suffix)
                if asset is None:
                    if suffix == ".png_ps4":
                        continue
                    raise ValueError(f"Missing {stem + suffix}")
                shutil.copyfile(asset, target / asset.name)
    if len(titles) != expected or len(set(map(normalize, titles))) != expected:
        raise ValueError(f"Expected {expected} distinct songs, found {len(titles)}")
    return titles


def verify_library(run, titles):
    pending = {normalize(title): title for title in titles}
    seen = []
    for row in range(150):
        text = normalize(run.capture("locate", retain=False, crop=selected_song_crop))
        for key, title in list(pending.items()):
            if key in text:
                run.capture(f"song-{len(seen) + 1:02}", crop=selected_song_crop)
                seen.append(title)
                del pending[key]
        if not pending:
            return seen
        run.tap(DOWN)
    raise RuntimeError(f"Songs absent from the visible library: {list(pending.values())}")


def enter_selected_song(run):
    run.tap(A)
    run.screen(NEXT)
    next_button = 0.0

    def playing():
        nonlocal next_button
        context = run.context()
        if context.startswith("game_screen/"):
            return True
        # A fresh profile can wait on the tutorial's "Press A to begin"
        # prompt after song loading. Stop input as soon as the screen changes.
        if re.fullmatch(NEXT, context) and time.monotonic() >= next_button:
            run.tap(A)
            next_button = time.monotonic() + 1.0
        return False

    run.until(playing, "RB4 song gameplay", 100)
    run.capture("gameplay-start")
    time.sleep(3)
    run.capture("gameplay-advancing")


def refresh_library(run, expected):
    run.tap(B)
    run.screen(MENU)
    for _ in range(3):
        run.tap(DOWN)
    run.capture("refresh-command")
    before = run.read_log().count("content_pipeline: attempt ")
    scan_receipt = f"dlc: native song scan found {expected} package(s)"
    scans = run.read_log().count(scan_receipt)
    run.tap(A)
    run.until(lambda: run.read_log().count("content_pipeline: attempt ") > before,
              "native Refresh Songs discovery", 30)
    run.screen(MENU, 180)
    run.until(lambda: run.read_log().count(scan_receipt) > scans,
              "refreshed RB4 package snapshot", 30)
    run.capture("refreshed-menu")


def capture_counted_scan(run, expected):
    def scanning():
        latest = list(NATIVE_SCAN.finditer(run.read_log()))
        return latest and int(latest[-1][4]) == expected and int(latest[-1][3]) < expected

    run.until(scanning, "counted native song scan", 90)
    text = run.capture("scanning-songs")
    if not re.search(rf"\b\d+\s*/\s*{expected}\b", text):
        raise RuntimeError(f"Native scan count was missing from the guest frame: {text}")


def verify_startup(run, expected, timeout):
    run.until(lambda: DLC_PLAYBACK.search(run.read_log()), "advancing RB4 menu music", timeout)
    log = run.read_log()
    verify(log, ["menu"])
    verify_native_scan(log, expected)
    if re.search(r"shell_music: cannot mount .* as DLC menu music", log):
        raise RuntimeError("Loose add-on assets reached the Xbox package music worker")


def verify_indexed_scan(log, count, warm):
    if not re.search(r"dlc: YARG scan directories=\d+ package_candidates=0 cached=0 native_workers=8\b", log):
        raise RuntimeError("Expected indexed discovery with no Xbox probes for the PS4 fixture")
    hits = count if warm else 0
    if not re.search(rf"dlc: YARG preparation index hits={hits}\b", log):
        raise RuntimeError(f"Expected {hits} preparation index hits")
    if f"dlc: native song scan found {count} package(s)" not in log:
        raise RuntimeError("Indexed scan lost songs")
    if not DLC_PLAYBACK.search(log) or "shell_music: cannot mount " in log:
        raise RuntimeError("Expected advancing imported menu music without mount errors")


def verify_bad_song_report(run, fixture, evidence):
    report = run.log.with_name("badsongs.txt")
    if not report.is_file() or (fixture / report.name).exists():
        raise RuntimeError("Expected badsongs.txt only beside the game log")
    shutil.copyfile(report, evidence / report.name)
    errors = [line for line in report.read_text(encoding="utf-8").splitlines()
              if ": [recovered] " not in line]
    if errors:
        raise RuntimeError(f"Unexpected package rejection {errors[0]}")


def indexed_round_trip(args, scratch, fixture, titles):
    cache = scratch / "shared-cache"
    for phase in ("cold", "warm"):
        work, evidence = scratch / phase, args.evidence.resolve() / phase
        work.mkdir()
        evidence.mkdir()
        run = Run(work, evidence)

        def check_menu():
            run.until(lambda: DLC_PLAYBACK.search(run.read_log()), "RB4 menu stream", args.menu_timeout)
            verify_indexed_scan(run.read_log(), len(titles), phase == "warm")

        try:
            run.start(args.edition, args.backend, False, fixture, args.timeout, indexed=True, cache=cache)
            run.enter_library(menu_timeout=args.menu_timeout, before_library=check_menu)
            seen = verify_library(run, titles)
            verify_bad_song_report(run, fixture, evidence)
            if phase == "warm":
                enter_selected_song(run)
            (evidence / "summary.json").write_text(json.dumps({
                "case": "DLC-YARG-01", "phase": phase, "songs": seen,
                "edition": args.edition, "backend": args.backend,
                "entered_gameplay": phase == "warm", "audio": "silent sink",
            }, indent=2) + "\n", encoding="utf-8")
        finally:
            run.stop()
            (evidence / "discovery.log").write_text(
                "\n".join(line for line in run.read_log().splitlines()
                          if re.search(r"dlc:|content_pipeline:|shell_music:|store_library:|fatal|error",
                                       line, re.I)) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--addons", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--expected-count", type=int, default=10)
    parser.add_argument("--edition", choices=("retail", "ultimate"), default="ultimate")
    parser.add_argument("--backend", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--menu-timeout", type=int, default=300)
    route = parser.add_mutually_exclusive_group()
    route.add_argument("--yarg-scan", action="store_true", help="Check cold and warm indexed playback")
    route.add_argument("--play", action="store_true", help="Enter the final discovered song")
    route.add_argument("--refresh", action="store_true", help="Exercise native Refresh Songs")
    route.add_argument("--startup", action="store_true", help="Verify the cold scan count and advancing menu music")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This runner requires Windows")
    args.evidence.mkdir(parents=True, exist_ok=False)
    scratch_root = ROOT / "out/_scratch"
    scratch_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="rb4-addons-", dir=scratch_root,
                                     ignore_cleanup_errors=True) as temp:
        scratch = Path(temp)
        fixture = scratch / "dlc"
        titles = stage_addons(args.addons.resolve(strict=True), fixture, args.expected_count)
        if args.yarg_scan:
            return indexed_round_trip(args, scratch, fixture, titles)
        run = Run(scratch, args.evidence.resolve())
        case = "DLC-RB4-03" if args.startup else "DLC-RB4-02" if args.refresh else "DLC-RB4-01"
        try:
            run.start(args.edition, args.backend, False, fixture, args.timeout)
            if args.startup:
                run.enter_library(menu_timeout=args.menu_timeout,
                                  during_loading=lambda: capture_counted_scan(run, args.expected_count),
                                  before_library=lambda: verify_startup(run, args.expected_count, args.menu_timeout))
            else:
                run.enter_library(menu_timeout=args.menu_timeout)
            seen = verify_library(run, titles)
            if args.play:
                enter_selected_song(run)
            if args.refresh:
                refresh_library(run, args.expected_count)
            verify_bad_song_report(run, fixture, args.evidence)
            (args.evidence / "summary.json").write_text(json.dumps({
                "case": case,
                "edition": args.edition, "backend": args.backend,
                "songs": seen, "entered_gameplay": args.play,
                "refreshed_library": args.refresh,
                "verified_counted_scan_and_menu_music": args.startup,
                "audio": "silent sink; audible output is not qualified",
            }, indent=2) + "\n", encoding="utf-8")
        except Exception as error:
            try:
                run.capture("blocked-view")
            except Exception:
                pass
            (args.evidence / "blocked.json").write_text(json.dumps({
                "case": case,
                "edition": args.edition, "backend": args.backend,
                "context": run.context(), "error": str(error),
            }, indent=2) + "\n", encoding="utf-8")
            raise
        finally:
            run.stop()
            (args.evidence / "discovery.log").write_text(
                "\n".join(line for line in run.read_log().splitlines()
                          if re.search(r"dlc:|content_pipeline:|shell_music:|native.song|fatal|error", line, re.I)) + "\n",
                encoding="utf-8")


if __name__ == "__main__":
    main()
