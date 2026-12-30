"""Check native discovery progress receipts in a game log from an opt-in live run."""

import argparse
import re
from pathlib import Path


START = re.compile(r"content_pipeline: attempt (\d+) started\b")
FILL = re.compile(r"content_pipeline: progress attempt=(\d+) phase=(\w+) percent=(-?\d+)\b")
END = re.compile(r"content_pipeline: (usable menu|abandoned) attempt=(\d+)\b.*\bprogress=(-?\d+)\b")
CATALOG_PENDING = "dlc: native discovery started; catalog_ready=false"
DLC_PLAYBACK = re.compile(r"shell_music: .* started playback .* source_kind=dlc\b")
NATIVE_SCAN = re.compile(r"content_pipeline: progress attempt=(\d+) phase=scanning "
                         r"percent=(\d+) scanned=(\d+)/(\d+)\b")


def verify_early_dlc_music(log):
    cold_opening = False
    for line in log.splitlines():
        if "shell_music: cold opening draw:" in line:
            cold_opening = True
        if cold_opening and DLC_PLAYBACK.search(line):
            return
        if ("shell_music: complete catalog ready:" in line or
                "content_pipeline: guest subphase complete" in line or
                END.search(line)):
            break
    raise ValueError("no cold DLC opener advanced before the music catalog and guest mounting finished")


def verify_native_scan(log, expected_total):
    previous = None
    moved = False
    for match in NATIVE_SCAN.finditer(log):
        attempt, percent, current, total = map(int, match.groups())
        if total == 0:
            continue
        if total != expected_total or not 0 <= current <= total:
            raise ValueError(f"attempt {attempt} reported {current}/{total}, expected {expected_total} sources")
        if previous and previous[0] == attempt:
            if current < previous[2] or percent < previous[1]:
                raise ValueError(f"attempt {attempt} regressed in the native song scan")
            moved |= previous[2] < current and previous[1] < percent and previous[2] < total
        previous = attempt, percent, current
    if not moved:
        raise ValueError("no measured native song scan advanced the loading bar")


def verify(log, expected, require_mount=False, require_catalog_overlap=False):
    outcomes = []
    last_attempt = 0
    active = None
    percent = -1
    samples = 0
    mounted = False
    catalog_pending = False
    catalog_overlapped = False
    for line in log.splitlines():
        if match := START.search(line):
            attempt = int(match[1])
            if active is not None or attempt != last_attempt + 1:
                raise ValueError(f"unexpected start for attempt {attempt}")
            active = last_attempt = attempt
            percent = -1
            samples = 0
            catalog_pending = False
        elif CATALOG_PENDING in line and active is not None:
            catalog_pending = True
        elif match := FILL.search(line):
            attempt, value = int(match[1]), int(match[3])
            if attempt != active or not percent <= value < 100:
                raise ValueError(f"attempt {attempt} changed from {percent}% to {value}% before the menu")
            percent = value
            samples += 1
            mounted |= match[2] == "mounting" and value > 45
        elif match := END.search(line):
            attempt, value = int(match[2]), int(match[3])
            outcome = "menu" if match[1] == "usable menu" else "abandoned"
            if attempt != active or not samples:
                raise ValueError(f"attempt {attempt} ended without panel progress receipts")
            if (outcome == "menu" and value != 100) or (
                outcome == "abandoned" and not percent <= value < 100
            ):
                raise ValueError(f"attempt {attempt} ended as {outcome} at {value}%")
            outcomes.append(outcome)
            catalog_overlapped |= outcome == "menu" and catalog_pending
            active = None
    if active is not None:
        raise ValueError(f"attempt {active} has no terminal receipt")
    if outcomes != expected:
        raise ValueError(f"expected {', '.join(expected)}; got {', '.join(outcomes) or 'no attempts'}")
    if require_mount and not mounted:
        raise ValueError("no mounting-phase receipts in the recorded attempts")
    if require_catalog_overlap and not catalog_overlapped:
        raise ValueError("no completed attempt started native discovery with the song catalog pending")
    return len(outcomes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--expect", nargs="+", choices=("menu", "abandoned"), default=["menu"],
                        help="ordered outcomes, one for each attempt in the log")
    parser.add_argument("--require-mount", action="store_true",
                        help="require at least one measured native mounting phase")
    parser.add_argument("--require-catalog-overlap", action="store_true",
                        help="require native discovery to start before the catalog in a completed attempt")
    parser.add_argument("--require-early-dlc-music", action="store_true",
                        help="require a cold DLC opener to advance before the catalog and mounting finish")
    parser.add_argument("--native-scan-total", type=int,
                        help="verify the native song scan advances with this source count")
    args = parser.parse_args()
    try:
        log = args.log.read_text(encoding="utf-8", errors="replace")
        count = verify(log, args.expect, args.require_mount, args.require_catalog_overlap)
        if args.require_early_dlc_music:
            verify_early_dlc_music(log)
        if args.native_scan_total is not None:
            verify_native_scan(log, args.native_scan_total)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Verified monotonic discovery progress for {count} attempt(s).")


if __name__ == "__main__":
    main()
