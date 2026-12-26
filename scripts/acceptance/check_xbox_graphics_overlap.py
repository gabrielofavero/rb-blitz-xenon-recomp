"""Verify an Xbox startup prepares graphics during native content loading."""

import argparse
from datetime import datetime
from pathlib import Path
import re


START = re.compile(r"graphics_loading: attempt (\d+) owns generation (\d+) "
                   r"for configuration \w+ \(content=mounting\)")
READY = re.compile(r"graphics_loading: attempt (\d+) passed the native content-ready boundary")
RELEASE = re.compile(r"graphics_loading: attempt (\d+) released generation (\d+) exactly once "
                     r"\((\d+) ms, [1-9]\d* pipelines, ignored=false\)")


def check(log: str) -> None:
    starts = {}
    content_ready = {}
    for number, line in enumerate(log.splitlines()):
        if start := START.search(line):
            starts[start.groups()] = number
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
                print(f"Xbox preparation took {elapsed} ms total and released the menu "
                      f"gate {wait.total_seconds() * 1000:.0f} ms after content was ready.")
                return
    raise ValueError("no completed preparation generation overlapped the native content load")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_log", type=Path)
    args = parser.parse_args()
    try:
        check(args.game_log.read_text(encoding="utf-8", errors="replace"))
    except (OSError, ValueError) as error:
        parser.error(str(error))
