"""Check Xbox D3D12 frame pacing and the swap chain used during discovery."""

import argparse
from datetime import datetime
from pathlib import Path
import re


SWAP_CHAIN = re.compile(r"Xbox D3D12 swap chain: (\d+)x(\d+) buffers=(\d+)")
PHASE = re.compile(r"shader_trace: phase=(\w+) previous=")
SUMMARY = re.compile(
    r"shader_trace: summary snapshot=(\d+) reason=periodic phase=(\w+) "
    r"event=(guest_frame|present) count=(\d+) failed=\d+ total_us=(\d+) "
    r"max_us=\d+ ge50=\d+ ge100=\d+ ge250=(\d+)"
)


def check_series_layout(log: str) -> str:
    times = re.findall(r"controller_schemes: selected 'xbox-series' with 4 prepared "
                       r"pad texture\(s\) in (\d+) ms", log)
    if not times:
        raise ValueError("missing Xbox Series pad texture selection")
    worst = max(map(int, times))
    if worst >= 17:
        raise ValueError(f"Series texture selection exceeded a 60 Hz frame ({worst} ms)")
    return f"Series pad texture selection: {len(times)} samples, worst {worst} ms"


def check(log: str, phase: str, min_seconds: float, *, fixed_height: int | None = None,
          guide_cycles: int = 0, after_guide: bool = False) -> str:
    if any(marker in log for marker in ("gpu_fault: device removed", "SIGABRT",
                                        "D3D12 fence synchronization failed", "Graphics device lost")):
        raise ValueError("device loss or abort in this session")
    if log.count("boot identity: build:") > 1:
        raise ValueError("supply logs from one launch")
    modes = SWAP_CHAIN.findall(log)
    if not modes:
        raise ValueError("missing Xbox D3D12 swap-chain configuration")
    series_s = 'cpu_model="Microsoft Xbox Series S CPU"' in log
    for width, height, buffers in modes:
        expected = 2 if series_s and int(height) > 1080 else 3
        if int(buffers) != expected:
            raise ValueError(f"expected {expected} buffers at {width}x{height}, got {buffers}")
    if series_s and "window policy: window_height = 1440" in log and ("2560", "1440", "2") not in modes:
        raise ValueError("Series S requested 1440p but did not present at 1440p")
    if fixed_height is not None:
        if series_s and fixed_height >= 1080 and any(
                (w, h) != ("1920", "1080") for w, h, _ in modes):
            raise ValueError("Series S presets must use the native 1080p CoreWindow")
        if f"startup_interface={fixed_height}p startup_gameplay={fixed_height}p" not in log:
            raise ValueError(f"missing fixed {fixed_height}p preset for both contexts")
        if re.search(r"render: mobile resize|render: mobile scale .*status=trial", log):
            raise ValueError("unexpected resize in fixed-preset session")
        for height in re.findall(r"render: (?:interface|gameplay) profile \d+x(\d+) ->", log):
            if int(height) != fixed_height:
                raise ValueError(f"unexpected {height}p render profile")

    active = False
    snapshots = {}
    fences = 0
    last_mode = None
    sync_change = None
    deactivated = False
    returns = []
    for line in log.splitlines():
        if "content_progress: the frame rate is " in line:
            sync_change = datetime.fromisoformat(line[:23])
        if chain := SWAP_CHAIN.search(line):
            mode = chain.groups()
            if mode == last_mode and sync_change is not None:
                elapsed = (datetime.fromisoformat(line[:23]) - sync_change).total_seconds()
                if 0 <= elapsed < 1:
                    raise ValueError("same-size swap chain rebuilt during discovery V-Sync change")
            last_mode = mode
        if transition := PHASE.search(line):
            if active:
                break
            active = transition[1] == phase
        if not active:
            continue
        if "Xbox CoreWindow focus=false" in line:
            deactivated = True
        elif deactivated and "Xbox CoreWindow focus=true" in line:
            returns.append(datetime.fromisoformat(line[:23]))
            deactivated = False
        if match := SUMMARY.search(line):
            snapshot, row_phase, event, count, total_us, stalls = match.groups()
            if row_phase == phase:
                rows = snapshots.setdefault(snapshot, {})
                rows[event] = (datetime.fromisoformat(line[:23]), int(count), int(total_us),
                               int(stalls))
        if "D3D12 fence wait: scope=submission" in line:
            # Include waits at entry, before the first periodic snapshot.
            fences += 1

    samples = [rows for rows in snapshots.values() if "guest_frame" in rows]
    if len(samples) < 2:
        raise ValueError(f"need two periodic guest frame snapshots in {phase}")
    transition = ""
    if after_guide:
        if not returns or deactivated:
            raise ValueError("missing completed Guide return")
        before = samples[0]["guest_frame"]
        samples = [row for row in samples if row["guest_frame"][0] > returns[-1]]
        if len(samples) < 2:
            raise ValueError("need two periodic snapshots after the last Guide return")
        transition = (f", {samples[0]['guest_frame'][3] - before[3]} guest intervals >=250 ms "
                      "before the post-Guide window")
    first, last = samples[0], samples[-1]
    first_time, first_count, first_us, first_stalls = first["guest_frame"]
    last_time, last_count, last_us, last_stalls = last["guest_frame"]
    seconds = (last_us - first_us) / 1_000_000
    frames = last_count - first_count
    if seconds < min_seconds or frames <= 0 or last_time <= first_time:
        raise ValueError(f"only {seconds:.1f} s and {frames} guest frames sampled in {phase}")
    if guide_cycles:
        cycles = [t for t in returns if (after_guide or first_time < t) and t < last_time]
        if deactivated or len(cycles) < guide_cycles:
            raise ValueError(f"need {guide_cycles} completed Guide cycles inside the sampled {phase} window")
        if (last_time - cycles[-1]).total_seconds() < 10:
            raise ValueError("need ten seconds of frames after the last Guide return")
    guest_stalls = last_stalls - first_stalls
    # Short present operations are omitted entirely by the trace.
    present_stalls = last.get("present", (None, 0, 0, 0))[3] - first.get(
        "present", (None, 0, 0, 0))[3]
    result = (f"{phase}: {seconds:.1f} s, {frames / seconds:.2f} guest FPS, "
              f"{guest_stalls} guest intervals and {present_stalls} present spans >=250 ms, "
              f"{fences} submission fence warnings in phase ({width}x{height}, {buffers} buffers)")
    if guest_stalls or present_stalls or fences:
        raise ValueError(result)
    if guide_cycles:
        result += f", {len(cycles)} focus returns"
    return result + transition


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_logs", nargs="+", type=Path, help="one session in chronological order")
    parser.add_argument("--phase", choices=("pre_a", "post_a_loading", "menu", "active_song"),
                        default="pre_a")
    parser.add_argument("--min-seconds", type=float, default=30)
    parser.add_argument("--fixed-height", type=int, help="require one render height for the entire session")
    parser.add_argument("--guide-cycles", type=int, default=0, help="minimum Guide focus returns in phase")
    parser.add_argument("--after-guide", action="store_true",
                        help="measure recovery after the last focus return and report earlier gaps separately")
    parser.add_argument("--series-pad", action="store_true",
                        help="require the four Series pad textures within one 60 Hz frame")
    args = parser.parse_args()
    if not 0 < args.min_seconds < float("inf"):
        parser.error("--min-seconds must be positive and finite")
    if args.guide_cycles < 0:
        parser.error("--guide-cycles must be nonnegative")
    try:
        log = "\n".join(path.read_text(encoding="utf-8-sig", errors="replace")
                        for path in args.game_logs)
        if args.series_pad:
            print(check_series_layout(log))
        print(check(log, args.phase, args.min_seconds, fixed_height=args.fixed_height,
                    guide_cycles=args.guide_cycles, after_guide=args.after_guide))
    except (OSError, ValueError) as error:
        parser.error(str(error))
