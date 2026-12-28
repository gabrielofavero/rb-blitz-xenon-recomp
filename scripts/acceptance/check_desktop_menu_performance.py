#!/usr/bin/env python3
"""Compare traced song-selection stalls and check the desktop cadence safeguard."""

import argparse
from collections import Counter
from pathlib import Path
import re


CONTEXT = re.compile(r"ui_context=(\S+) t_us=(\d+)")
EVENT = re.compile(
    r'event=(file_read|guest_frame) phase=menu end_phase=menu site="([^"]*)" '
    r'.* begin_us=(\d+) end_us=(\d+) duration_us=(\d+) success=true'
)
CADENCE = re.compile(
    r"render: desktop cadence mode=(quality|performance) context=interface "
    r"fps=([\d.]+) tier=(\d+)p trial=(\d+)p"
)


def summarize(lines):
    contexts = []
    events = []
    warmed = 0
    for line in lines:
        if match := CONTEXT.search(line):
            contexts.append((match[1], int(match[2])))
        if match := EVENT.search(line):
            events.append(match.groups())
        warmed += "menu_archive: read-ahead offset=" in line
    windows = [(start, contexts[i + 1][1] if i + 1 < len(contexts) else float("inf"))
               for i, (context, start) in enumerate(contexts)
               if context == "song_select_screen/song_select_panel/songs.lst/stable"]
    if not windows:
        raise ValueError("no stable song-selection context in the trace")

    counts = Counter(read_ahead=warmed)
    for kind, path, begin, end, duration in events:
        begin, end, duration = int(begin), int(end), int(duration)
        if not any(start <= begin <= end < stop for start, stop in windows):
            continue
        if kind == "guest_frame":
            for ms in (50, 100, 250):
                if duration >= ms * 1000:
                    counts[f"guest_gaps_{ms}ms"] += 1
        elif duration >= 50_000:
            if path.lower().endswith("\\\\gen\\\\main_xbox_0.ark"):
                counts["archive_reads_50ms"] += 1
                counts["archive_max_us"] = max(counts["archive_max_us"], duration)
            elif path.lower().endswith(".mogg"):
                counts["preview_reads_50ms"] += 1
            elif path.lower().endswith("_keep.png_xbox"):
                counts["artwork_reads_50ms"] += 1
    return counts


def check_cadence(lines, mode, expect_downshift):
    held = lowered = 0
    for number, line in enumerate(lines, 1):
        match = CADENCE.search(line)
        if not match or match[1] != mode:
            continue
        fps, tier, trial = float(match[2]), int(match[3]), int(match[4])
        if fps >= 30 and trial < tier:
            raise ValueError(f"line {number}: interface proposed {tier}p to {trial}p at {fps:g} FPS")
        held += 30 <= fps < 60 and tier > 720
        lowered += fps < 30 and trial < tier
    if held < 2 or (expect_downshift and not lowered):
        raise ValueError("capture needs two 30–60 FPS samples above 720p and any requested sub-30 FPS downshift")
    return held, lowered


def read(path):
    return path.read_text(encoding="utf-8-sig", errors="replace").splitlines()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--baseline", type=Path, help="matched run with archive read-ahead disabled")
    group.add_argument("--cadence", choices=("quality", "performance"))
    parser.add_argument("--expect-downshift", action="store_true", help="require a sub-30 FPS cadence trial")
    args = parser.parse_args()
    if args.expect_downshift and not args.cadence:
        parser.error("--expect-downshift requires --cadence")
    try:
        lines = read(args.log)
        if args.cadence:
            held, lowered = check_cadence(lines, args.cadence, args.expect_downshift)
            print(f"{args.cadence}: {held} samples at 30–60 FPS above 720p, {lowered} sub-30 FPS trials")
            return
        candidate = summarize(lines)
        print(f"Candidate {dict(sorted(candidate.items()))}")
        if args.baseline:
            control = summarize(read(args.baseline))
            print(f"Baseline  {dict(sorted(control.items()))}")
            if control["read_ahead"] or not candidate["read_ahead"]:
                raise ValueError("expected read-ahead receipts only in the candidate")
            if candidate["archive_reads_50ms"] >= control["archive_reads_50ms"]:
                raise ValueError("candidate needs fewer blocking archive reads in the matched song-selection route")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Desktop menu check failed: {error}\n")


if __name__ == "__main__":
    main()
