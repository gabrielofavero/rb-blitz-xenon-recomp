"""Verify an Xbox startup prepares graphics during native content loading."""

import argparse
from collections import Counter
from datetime import datetime
from pathlib import Path
import re


BOOT = re.compile(r"graphics_loading: boot started generation (\d+) for configuration (\w+)")
START = re.compile(r"graphics_loading: attempt (\d+) owns generation (\d+) "
                   r"for configuration (\w+) \(content=(mounting|boot)\)")
READY = re.compile(r"graphics_loading: attempt (\d+) passed the native content-ready boundary")
RELEASE = re.compile(r"graphics_loading: attempt (\d+) released generation (\d+) exactly once "
                     r"\((\d+) ms, [1-9]\d* pipelines, ignored=false\)")
REQUEST = re.compile(r"xbox_pso: first_request key=([A-Fa-f0-9]{16}) phase=(\d+) ready=(true|false)")
PHASES = ("boot", "pre_a", "post_a_loading", "menu", "song_loading", "active_song", "paused", "unknown")
SKIP = re.compile(r"graphics_loading: attempt (\d+) skipped; .*readiness not certified")
CANCEL = re.compile(r"Shader storage preload is not ready \(cancelled\): (\d+) required, "
                    r"(\d+) succeeded .*?, 0 failed, 0 missing, (\d+) cancelled, 0 queued, 0 running")
RECIPES = re.compile(r"graphics_loading: layers .* records=(\d+)/(\d+)/")
RENDERER = re.compile(r"render_path: backend=d3d12 path=(rtv|rov)\b")
PRELOAD = re.compile(r"Shader storage preload succeeded: (\d+) required, (\d+) succeeded")


def check_catalogue(log: str) -> None:
    recipes, renderer, preload = RECIPES.search(log), RENDERER.search(log), PRELOAD.search(log)
    if not recipes or not renderer or not preload:
        raise ValueError("missing recipe, renderer or preload evidence")
    unique = int(recipes[1 if renderer[1] == "rtv" else 2])
    if not unique or unique != int(preload[1]) or unique != int(preload[2]):
        raise ValueError(f"expected {unique} unique pipelines, got {preload[1]} required, "
                         f"{preload[2]} succeeded")


def check_skip(log: str) -> None:
    """Check a dedicated mid-creation Skip run, including worker retirement."""
    skip = SKIP.search(log)
    if not skip or RELEASE.search(log):
        raise ValueError("expected Skip with no successful release")
    attempt = skip[1]
    if (attempt not in READY.findall(log[:skip.start()]) or
            f"content_pipeline: usable menu attempt={attempt} " not in log[skip.end():]):
        raise ValueError("Skip must follow content readiness and reach the menu")
    cancelled = CANCEL.findall(log)
    if len(cancelled) != 1:
        raise ValueError("missing or ambiguous cancellation accounting")
    required, succeeded, retired = map(int, cancelled[0])
    if not retired or succeeded + retired != required:
        raise ValueError("incomplete cancellation accounting")
    print(f"Skip reached the menu with {succeeded} pipelines completed and {retired} cancelled.")


def demand(log: str, require_song: bool = False) -> None:
    """A preparation call is not evidence that a draw actually requested a PSO."""
    seen = set()
    counts = Counter()
    pending = Counter()
    for key, phase_id, ready in REQUEST.findall(log):
        if key in seen or int(phase_id) >= len(PHASES):
            raise ValueError(f"ambiguous first request for {key} in phase {phase_id}")
        seen.add(key)
        phase = PHASES[int(phase_id)]
        counts[phase] += 1
        if ready == "false":
            pending[phase] += 1
    if counts:
        print(f"First requests by phase: {dict(counts)}. Not yet ready: {dict(pending)}.")
    if require_song:
        if not counts["menu"] or not re.search(r"shader_trace: phase=active_song previous=", log):
            raise ValueError("missing menu demand or active song evidence")
        if any(pending[p] for p in ("menu", "song_loading", "active_song", "paused")):
            raise ValueError("pipeline requested before ready after startup")


def check(log: str, max_wait_ms: int | None = None, require_boot: bool = False) -> None:
    releases = Counter(attempt for attempt, _, _ in RELEASE.findall(log))
    if any(count > 1 for count in releases.values()):
        raise ValueError("multiple releases in the same attempt")
    boots = set()
    starts = {}
    content_ready = {}
    for number, line in enumerate(log.splitlines()):
        if boot := BOOT.search(line):
            boots.add(boot.groups())
        elif start := START.search(line):
            attempt, generation, key, source = start.groups()
            if source == "boot":
                if (generation, key) not in boots:
                    raise ValueError("no matching boot generation and configuration")
            elif require_boot:
                continue
            starts[attempt, generation] = number
        elif ready := READY.search(line):
            content_ready[ready[1]] = (number, datetime.fromisoformat(line[:23]))
        elif release := RELEASE.search(line):
            attempt, generation, elapsed = release.groups()
            start_line = starts.get((attempt, generation))
            if start_line is None or attempt not in content_ready:
                continue
            ready_line, ready_at = content_ready[attempt]
            if start_line < ready_line < number:
                wait = datetime.fromisoformat(line[:23]) - ready_at
                wait_ms = round(wait.total_seconds() * 1000)
                if wait_ms < 0:
                    raise ValueError("release clock precedes content readiness")
                if max_wait_ms is not None and wait_ms > max_wait_ms:
                    raise ValueError(f"graphics-only wait {wait_ms} ms exceeds {max_wait_ms} ms")
                if require_boot:
                    check_catalogue(log)
                print(f"Xbox preparation took {elapsed} ms total and released the menu "
                      f"gate {wait.total_seconds() * 1000:.0f} ms after content was ready.")
                return
    raise ValueError("no completed preparation generation overlapped the native content load")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_log", type=Path)
    parser.add_argument("--max-wait-ms", type=int, help="Limit additional wait after content readiness")
    parser.add_argument("--require-song", action="store_true", help="Check pipeline demand through gameplay")
    parser.add_argument("--require-boot", action="store_true", help="Require adoption of launch work")
    parser.add_argument("--skip", action="store_true", help="Check a dedicated mid-creation Skip run")
    args = parser.parse_args()
    if args.skip and (args.require_song or args.require_boot or args.max_wait_ms is not None):
        parser.error("--skip requires a separate run")
    try:
        log = args.game_log.read_text(encoding="utf-8", errors="replace")
        if args.skip:
            check_skip(log)
        else:
            check(log, args.max_wait_ms, args.require_boot)
            demand(log, args.require_song)
    except (OSError, ValueError) as error:
        parser.error(str(error))
