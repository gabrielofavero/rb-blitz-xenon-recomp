"""Check for two songs played to Results after a high-resolution Xbox menu."""

import argparse
from pathlib import Path
import re


MENU_TIER = re.compile(
    r"render: mobile scale mode=(?:quality|performance) context=interface .*? tier=(\d+)p .*? size="
)
SONG = "shader_trace: phase=active_song previous=song_loading "
RESULTS = re.compile(
    r"shader_trace: ui_context=(?:results_breakdown|song_results|career_results)_screen/[^/]*/[^/]*/stable"
)
FAILURE = re.compile(
    r"Xbox scaled resolve range refused|render allocation failed|DXGI_ERROR_DEVICE_REMOVED"
)


def check(log: str, menu_height: int) -> None:
    reached_menu = False
    in_song = False
    completed_songs = 0
    for line in log.splitlines():
        if not reached_menu:
            tier = MENU_TIER.search(line)
            reached_menu = bool(tier and int(tier[1]) >= menu_height)
        elif FAILURE.search(line):
            raise ValueError(f"graphics failure after reaching the menu tier: {line}")
        elif SONG in line:
            if in_song:
                raise ValueError("a new song started before the previous song reached Results")
            in_song = True
        elif in_song and RESULTS.search(line):
            completed_songs += 1
            in_song = False
    if not reached_menu:
        raise ValueError(f"no adaptive menu tier at or above {menu_height}p")
    if completed_songs < 2 or in_song:
        raise ValueError(f"expected two songs through Results, completed count is {completed_songs}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_log", type=Path)
    parser.add_argument("--menu-height", type=int, required=True)
    args = parser.parse_args()
    try:
        check(args.game_log.read_text(encoding="utf-8", errors="replace"), args.menu_height)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Two songs reached Results after a menu tier of at least {args.menu_height}p.")
