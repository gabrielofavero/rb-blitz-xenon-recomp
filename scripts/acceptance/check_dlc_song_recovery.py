"""Check the opt-in DLC replacement and content error journeys in guest logs."""

import argparse
from pathlib import Path
import re


def check_in_order(log, checkpoints):
    cursor = 0
    for label, pattern in checkpoints:
        match = re.search(pattern, log[cursor:], re.IGNORECASE)
        if not match:
            raise ValueError(f"Missing checkpoint: {label}")
        cursor += match.end()
    return cursor


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("route", choices=("replacement", "same-stamp-refresh", "missing-chart"))
    args = parser.parse_args()
    log = args.log.read_text(encoding="utf-8", errors="replace")
    select = ("song selection", r"ui_context=song_select_screen/[^\n]+/stable")
    load = ("song loading", r"ui_context=loading_screen/[^\n]+/stable")
    if args.route == "replacement":
        audio = re.search(r"event=file_read phase=(?:song_loading|active_song) [^\n]*"
                          r"Device\\+Content\\+\d+\\+songs\\+theemptinessmachine\\+"
                          r"theemptinessmachine\.mogg[^\n]*success=true", log,
                          re.IGNORECASE)
        if not audio:
            parser.exit(1, "replacement: no successful gameplay audio read for The Emptiness Machine\n")
        start = log.rfind("ui_context=song_select_screen/", 0, audio.start())
        if start < 0:
            parser.exit(1, "replacement: no song-select checkpoint before the audio read\n")
        log = log[start:]
        checkpoints = [load, ("gameplay", r"phase=active_song previous="),
                       ("results", r"ui_context=results_breakdown_screen/[^\n]+/stable")]
        failure = r"NtCreateFile failed [^\n]*theemptmachjim|ui_context=error_screen/"
    elif args.route == "same-stamp-refresh":
        checkpoints = [
            ("warm menu", r"usable menu attempt=1 [^\n]*\bmetadata_reads=0\b"),
            ("deep refresh", r"content_pipeline: attempt 2 started"),
            ("refreshed guest metadata", r"usable menu attempt=2 [^\n]*\bmetadata_reads=[1-9]\d*\b"),
            select,
        ]
        failure = r"==== rb_blitz crash report"
    else:
        checkpoints = [select, load, ("missing chart", r"NtCreateFile failed [^\n]+\.mid'"),
                       ("content error", r"ui_context=error_screen/[^\n]+/stable"),
                       ("Continue pressed", r"ui_context=error_screen/[^\n]+/transition"),
                       ("title menu", r"ui_context=splash_screen/[^\n]+/stable"), select]
        failure = r"==== rb_blitz crash report"
    try:
        end = check_in_order(log, checkpoints)
        if re.search(failure, log[:end], re.IGNORECASE):
            raise ValueError(f"Unexpected failure before {checkpoints[-1][0]}")
    except ValueError as error:
        parser.exit(1, f"{args.route}: {error}\n")
    print(f"{args.route}: verified through {checkpoints[-1][0]}")


if __name__ == "__main__":
    main()
