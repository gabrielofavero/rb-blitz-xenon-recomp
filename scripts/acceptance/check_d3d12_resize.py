#!/usr/bin/env python3
"""Check a D3D12 render-scale run recorded after graphics preparation."""

import argparse
from bisect import bisect_left
from contextlib import ExitStack
import csv
from datetime import datetime
from itertools import chain, pairwise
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
    r"D3D12 device removed|PM4_DRAW_INDX.*failed in the driver|"
    r"D3D12 resize waiting for complete source|guest output resize waiting for retirement"
)
STAGED = re.compile(
    r"D3D12 (?:adaptive|profile) resize context=(interface|gameplay) tier=(\d+)p guest=(\d+)x(\d+) "
    r"boundary=frame_reset steps=(\d+) max_guest_prepare_ms=([\d.]+) "
    r"guest_commit_ms=([\d.]+) prepare_us=(\d+) commit_us=(\d+)"
)
XBOX_DOWNSHIFT = re.compile(
    r"render: mobile scale mode=(?:quality|performance) context=interface "
    r"route=\d+ tier=(\d+)p .* status=trial next=(\d+)p"
)
XBOX_PREPARED_ATTACHMENT = "Xbox D3D12 resize used prepared attachment:"
XBOX_UNPREPARED_ATTACHMENT = "Xbox D3D12 resize attachment requires first-use allocation:"
XBOX_PREFLIGHT_BUDGET = re.compile(
    r"Xbox D3D12 resize preflight: (\d+x\d+) output=(\d+)/\d+ attachments=(\d+)/\d+ "
    r"status=failed reason=budget"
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
XBOX_HEADROOM_DEFERRED = re.compile(r"render: mobile (interface|gameplay) deferred (\d+)p \(app_headroom;")
XBOX_RECLAIM = re.compile(r"Xbox D3D12 adaptive resolve reclaim: reclaimed=(\d+) bytes")
XBOX_TARGET_RECLAIM = re.compile(r"Xbox D3D12 render target reclaim: released=(\d+) safe_submission=(\d+)")
XBOX_BUDGET_ACCEPTED = re.compile(
    r"render: Xbox promotion budget accepted context=(interface|gameplay) tier=(\d+)p next=(\d+)p "
    r"app_bytes=(\d+) additional_bytes=(\d+) allowed_bytes=(\d+)"
)
XBOX_RESIZE_RECLAIM_REQUEST = re.compile(
    r"render: Xbox resize reclaim requested context=(interface|gameplay) route=(\d+) output=(\d+x\d+)"
)
XBOX_SONG_ENTRY_RECLAIM_REQUEST = re.compile(
    r"render: Xbox song-entry reclaim requested route=\d+ texture_bytes=\d+"
)
SONG_LOADING = re.compile(r"shader_trace: phase=song_loading .* reason=loading_screen\b")
ACTIVE_SONG_START = re.compile(r"shader_trace: phase=active_song .* t_us=(\d+)")
PROFILE_CHANGED = re.compile(r"render: (interface|gameplay) profile \d+x\d+ -> guest (\d+)x(\d+) ")


def check(log, *, require_gameplay_trial=False, frame_timing=None, max_frame_ms=None,
          xbox_max_publication_ms=None, require_xbox_preflight=False):
    increases = decreases = retirements = 0
    previous = None
    pending = []
    gameplay_trials = []
    reused_gameplay_attachment = False
    for number, line in enumerate(log, 1):
        if xbox_max_publication_ms is not None and (shift := XBOX_DOWNSHIFT.search(line)):
            old_tier, new_tier = map(int, shift.groups())
            if old_tier - new_tier > 90:
                raise ValueError(f"line {number}: Xbox downshift skipped tiers ({old_tier}p to {new_tier}p)")
        if FAILURE.search(line):
            raise ValueError(f"line {number}: {line.rstrip()}")
        if RETIREMENT in line and increases + decreases:
            retirements += 1
        if trial := STAGED.search(line):
            context, tier, width, height, steps, _, _, begin, end = trial.groups()
            if int(steps) < 2 or int(begin) >= int(end):
                raise ValueError(f"line {number}: invalid staged resize timing")
            commit_time = datetime.fromisoformat(line[:23]) if xbox_max_publication_ms is not None else None
            if require_xbox_preflight and " preflight=ready" not in line:
                raise ValueError(f"line {number}: committed resize before Xbox preflight was ready")
            pending.append((number, (int(width), int(height)), commit_time, context))
            if context == "gameplay":
                gameplay_trials.append((int(tier), int(begin), int(end)))
        if XBOX_PREPARED_ATTACHMENT in line and pending and pending[0][3] == "gameplay":
            reused_gameplay_attachment = True
        if require_xbox_preflight and pending and XBOX_UNPREPARED_ATTACHMENT in line:
            raise ValueError(f"line {number}: allocated an attachment after Xbox resize commit")
        if not (resize := RESIZE.search(line)):
            continue
        old_width, old_height, width, height = map(int, resize.groups()[:4])
        if resize[5] != "true":
            raise ValueError(f"line {number}: resized frame was not published")
        if previous and previous != (old_width, old_height):
            raise ValueError(f"line {number}: resize sequence has a gap")
        previous = width, height
        if pending and pending[0][1] == previous:
            _, _, commit_time, _ = pending.pop(0)
            if commit_time is not None:
                elapsed_ms = (datetime.fromisoformat(line[:23]) - commit_time).total_seconds() * 1000
                if not 0 <= elapsed_ms <= xbox_max_publication_ms:
                    raise ValueError(f"line {number}: Xbox resize took {elapsed_ms:.0f} ms to publish "
                                     f"(budget {xbox_max_publication_ms:g} ms)")
        increases += height > old_height
        decreases += height < old_height
    if not (increases and decreases and retirements):
        raise ValueError(
            f"expected increases, decreases and fence retirement, saw "
            f"{increases} increases, {decreases} decreases and {retirements} follow-ups"
        )
    if pending:
        raise ValueError(f"line {pending[0][0]}: staged resize never published at {pending[0][1]}")
    if require_gameplay_trial and not gameplay_trials:
        raise ValueError("no staged adaptive resize during gameplay")
    if require_xbox_preflight and not reused_gameplay_attachment:
        raise ValueError("no prepared attachment used during a gameplay resize")
    if frame_timing is not None:
        check_gameplay_cadence(frame_timing, gameplay_trials, max_frame_ms)
    return increases, decreases, retirements


def check_gameplay_cadence(frame_timing, trials, max_frame_ms):
    if not trials:
        raise ValueError("no staged gameplay resize in the timing window")
    swaps = sorted(int(row["end_us"]) for row in csv.DictReader(frame_timing)
                   if row["event"] == "swap" and int(row["draw_id"]) > 0 and
                   row["begin_phase"] == row["end_phase"] == "active_song")
    for tier, begin, end in trials:
        first = bisect_left(swaps, begin)
        after_commit = bisect_left(swaps, end)
        # Include the interval containing the first preparation step and
        # three completed swaps at or after commit, including first-use work.
        if first == 0 or after_commit + 3 > len(swaps):
            raise ValueError(f"capture does not bracket the {tier}p gameplay resize")
        window = swaps[first - 1:after_commit + 3]
        peak_ms = max(b - a for a, b in zip(window, window[1:])) / 1000
        if peak_ms > max_frame_ms:
            raise ValueError(f"{tier}p gameplay resize peaked at {peak_ms:.2f} ms "
                             f"(budget {max_frame_ms:.2f} ms)")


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


def check_xbox_preflight_budget(log, *, require_reclaim_dedup=False):
    rejected = 0
    requests = {}
    pending = {}
    reused_reclaim = False
    for number, line in enumerate(log, 1):
        if require_reclaim_dedup:
            if commit := (STAGED.search(line) or PROFILE_CHANGED.search(line)):
                context = commit[1]
                requests = {request: count for request, count in requests.items() if request[0] != context}
                pending = {extent: request for extent, request in pending.items() if request[0] != context}
            if reclaim := XBOX_RESIZE_RECLAIM_REQUEST.search(line):
                request = reclaim.groups()
                if request in requests:
                    raise ValueError(f"line {number}: resize requested reclaim twice for the same candidate")
                requests[request] = 0
                pending[reclaim[3]] = request
        if match := XBOX_PREFLIGHT_BUDGET.search(line):
            if int(match[2]) or int(match[3]):
                raise ValueError(f"line {number}: over-budget plan allocated GPU resources")
            rejected += 1
            if request := pending.get(match[1]):
                requests[request] += 1
                reused_reclaim |= requests[request] >= 2
    if not rejected:
        raise ValueError("no Xbox resize preflight rejected by the attachment budget")
    if require_reclaim_dedup and not reused_reclaim:
        raise ValueError("no Xbox resize candidate retried a rejected plan after one reclaim request")
    return rejected


def check_xbox_song_entry(log, frame_timing, max_frame_ms):
    loading = False
    reclaim_requested = False
    start_us = start_time = None
    profile = publication = None
    for number, line in enumerate(log, 1):
        if SONG_LOADING.search(line):
            loading = True
            reclaim_requested = False
            profile = publication = None
        if not loading:
            continue
        if start_us is None and XBOX_SONG_ENTRY_RECLAIM_REQUEST.search(line):
            reclaim_requested = True
        if (configured := PROFILE_CHANGED.search(line)) and configured[1] == "gameplay":
            profile = configured.groups()[1:]
        if (resized := RESIZE.search(line)) and resized.groups()[2:4] == profile and resized[5] == "true":
            publication = datetime.fromisoformat(line[:23])
        if active := ACTIVE_SONG_START.search(line):
            if start_us is not None:
                break
            if not reclaim_requested:
                raise ValueError(f"line {number}: no graphics reclaim requested during first song loading")
            start_us = int(active[1])
            start_time = datetime.fromisoformat(line[:23])
        if publication is not None and start_time is not None:
            break
    if start_time is None or publication is None or (publication - start_time).total_seconds() > 1:
        raise ValueError("no published resize during first song entry")

    swaps = sorted(int(row["end_us"]) for row in csv.DictReader(frame_timing)
                   if row["event"] == "swap" and int(row["draw_id"]) > 0
                   and row["end_phase"] == "active_song")
    first = bisect_left(swaps, start_us)
    after_window = bisect_left(swaps, start_us + 1_000_000)
    if first == after_window or after_window == len(swaps):
        raise ValueError("guest timing does not cover the first second of active gameplay")
    window = [start_us, *swaps[first:after_window + 1]]
    peak_ms = max(current - previous for previous, current in pairwise(window)) / 1000
    if peak_ms > max_frame_ms:
        raise ValueError(f"first song entry peaked at {peak_ms:.2f} ms (budget {max_frame_ms:g} ms)")
    return peak_ms


def check_xbox_reclaim(log, context):
    reclaim_count = 0
    deferred = {}
    admitted = set()
    extent = None
    for number, line in enumerate(log, 1):
        if (match := XBOX_HEADROOM_DEFERRED.search(line)) and match[1] == context:
            deferred[int(match[2])] = reclaim_count
        if (match := XBOX_RECLAIM.search(line)) and int(match[1]) > 0:
            reclaim_count += 1
        if (match := XBOX_TARGET_RECLAIM.search(line)) and int(match[1]) > 0 and int(match[2]) > 0:
            reclaim_count += 1
        if (match := XBOX_BUDGET_ACCEPTED.search(line)) and match[1] == context:
            tier, next_tier, headroom, additional, allowed = map(int, match.groups()[1:])
            if not (tier < next_tier and 0 < additional <= allowed == headroom * 75 // 100):
                raise ValueError(f"line {number}: promotion exceeds the 75% app headroom rule")
            if next_tier in deferred and deferred.pop(next_tier) < reclaim_count:
                admitted.add(next_tier)
        if match := STAGED.search(line):
            extent = (match[3], match[4]) if match[1] == context and int(match[2]) in admitted else None
        if extent and (match := RESIZE.search(line)) and (match[3], match[4]) == extent and match[5] == "true":
            return
    raise ValueError(f"no {context} promotion published after graphics reclaim and renewed memory admission")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+", help="include rotated logs in chronological order")
    xbox_checks = parser.add_mutually_exclusive_group()
    xbox_checks.add_argument("--xbox-compact-minimum-height", type=int, metavar="HEIGHT",
                             help="check a menu capture for a successful compact resolve retry at this tier or higher")
    xbox_checks.add_argument("--xbox-reclaim-context", choices=("interface", "gameplay"),
                             help="verify a deferred promotion publishes after unused graphics memory is reclaimed")
    xbox_checks.add_argument("--xbox-preflight-budget", action="store_true",
                             help="require an over-budget plan to be rejected before allocating GPU resources")
    xbox_checks.add_argument("--xbox-preflight-reclaim", action="store_true",
                             help="require a budget rejection and retry without repeated reclaim")
    xbox_checks.add_argument("--xbox-song-entry", action="store_true",
                             help="check graphics reclaim, first publication and guest cadence at song entry")
    parser.add_argument("--require-gameplay-trial", action="store_true",
                        help="require a staged adaptive change during the song")
    parser.add_argument("--frame-timing", type=Path, help="guest-frame-timing.csv from this run")
    parser.add_argument("--max-frame-ms", type=float,
                        help="maximum guest swap interval during the checked resize or first second of song entry")
    parser.add_argument("--xbox-max-publication-ms", type=float,
                        help="check adjacent Xbox menu downshifts and limit the commit-to-publication interval")
    parser.add_argument("--require-xbox-preflight", action="store_true",
                        help="require ready preflight at commit and a prepared attachment used in gameplay")
    args = parser.parse_args()
    if (args.frame_timing is None) != (args.max_frame_ms is None):
        parser.error("--frame-timing and --max-frame-ms must be supplied together")
    if args.xbox_song_entry and args.frame_timing is None:
        parser.error("--xbox-song-entry requires --frame-timing and --max-frame-ms")
    if args.max_frame_ms is not None and not args.max_frame_ms > 0:
        parser.error("--max-frame-ms must be positive")
    if args.xbox_max_publication_ms is not None and not args.xbox_max_publication_ms > 0:
        parser.error("--xbox-max-publication-ms must be positive")
    try:
        with ExitStack() as stack:
            log = chain.from_iterable(stack.enter_context(path.open(encoding="utf-8-sig", errors="replace"))
                                      for path in args.logs)
            if args.xbox_preflight_budget or args.xbox_preflight_reclaim:
                rejected = check_xbox_preflight_budget(log, require_reclaim_dedup=args.xbox_preflight_reclaim)
                print(f"Xbox resize rejected {rejected} over-budget plans before GPU allocation.")
                if args.xbox_preflight_reclaim:
                    print("A rejected Xbox resize candidate retried without repeating its reclaim request.")
                return
            if args.xbox_song_entry:
                timing = stack.enter_context(args.frame_timing.open(encoding="utf-8-sig", newline=""))
                peak_ms = check_xbox_song_entry(log, timing, args.max_frame_ms)
                print(f"Xbox song entry requested graphics reclaim before gameplay, published a resized frame "
                      f"and peaked at {peak_ms:.2f} ms between guest swaps during the first second.")
                return
            if args.xbox_compact_minimum_height is not None:
                check_xbox_compact(log, args.xbox_compact_minimum_height)
                print("Xbox adaptive menu continued presenting after a compact resolve retry.")
                return
            if args.xbox_reclaim_context:
                check_xbox_reclaim(log, args.xbox_reclaim_context)
                print(f"Xbox {args.xbox_reclaim_context} promotion published after graphics reclamation.")
                return
            if args.frame_timing:
                with args.frame_timing.open(encoding="utf-8-sig", newline="") as timing:
                    increases, decreases, retirements = check(
                        log, require_gameplay_trial=True, frame_timing=timing,
                        max_frame_ms=args.max_frame_ms,
                        xbox_max_publication_ms=args.xbox_max_publication_ms,
                        require_xbox_preflight=args.require_xbox_preflight)
            else:
                increases, decreases, retirements = check(
                    log, require_gameplay_trial=args.require_gameplay_trial,
                    xbox_max_publication_ms=args.xbox_max_publication_ms,
                    require_xbox_preflight=args.require_xbox_preflight)
    except (KeyError, OSError, ValueError) as error:
        parser.exit(1, f"D3D12 resize check failed: {error}\n")
    print(f"D3D12 resize: {increases} increases, {decreases} decreases, "
          f"{retirements} retirement follow-ups")


if __name__ == "__main__":
    main()
