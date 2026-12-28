"""Check for two songs played to Results after a high-resolution Xbox menu."""

import argparse
from pathlib import Path
import re

from check_d3d12_resize import RESIZE, STAGED


MENU_TIER = re.compile(
    r"render: mobile scale mode=(?:quality|performance) context=interface .*? tier=(\d+)p .*? size="
)
MENU_DELIVERY = re.compile(r"ui_present_fps=([\d.]+).*?app_mib=(\d+)")
SONG = "shader_trace: phase=active_song previous=song_loading "
RESULTS = re.compile(
    r"shader_trace: ui_context=(?:results_breakdown|song_results|career_results)_screen/[^/]*/[^/]*/stable"
)
FAILURE = re.compile(
    r"Xbox scaled resolve range refused|render allocation failed|DXGI_ERROR_DEVICE_REMOVED|"
    r"D3D12 fence synchronization failed|rb_blitz crash report|ACCESS_VIOLATION"
)


def check(log: str, menu_height: int, gameplay_height: int | None = None, *,
          menu_samples: int = 1, menu_headroom_mib: int | None = None) -> None:
    lines = log.splitlines()
    for line in lines:
        if FAILURE.search(line):
            raise ValueError(f"graphics failure in the session: {line}")

    reached_menu = False
    qualifying_samples = 0
    in_song = False
    completed_songs = 0
    gameplay_extent = None
    published_gameplay_tier = False
    for line in lines:
        if not reached_menu:
            if tier := MENU_TIER.search(line):
                delivery = MENU_DELIVERY.search(line)
                qualifies = int(tier[1]) >= menu_height
                if menu_samples > 1 or menu_headroom_mib is not None:
                    qualifies &= bool(delivery and float(delivery[1]) > 0 and
                                      int(delivery[2]) >= (menu_headroom_mib or 0))
                qualifying_samples = qualifying_samples + 1 if qualifies else 0
                reached_menu = qualifying_samples >= menu_samples
        elif SONG in line:
            if in_song:
                raise ValueError("a new song started before the previous song reached Results")
            in_song = True
        elif in_song and RESULTS.search(line):
            completed_songs += 1
            in_song = False
            gameplay_extent = None
        elif in_song and gameplay_height is not None:
            if trial := STAGED.search(line):
                gameplay_extent = ((trial[3], trial[4])
                                   if trial[1] == "gameplay" and int(trial[2]) >= gameplay_height
                                   else None)
            if resize := RESIZE.search(line):
                if gameplay_extent == (resize[3], resize[4]) and resize[5] == "true":
                    published_gameplay_tier = True
    if not reached_menu:
        raise ValueError(f"no run of {menu_samples} qualifying menu samples at or above {menu_height}p")
    if completed_songs < 2 or in_song:
        raise ValueError(f"expected two songs through Results, completed count is {completed_songs}")
    if gameplay_height is not None and not published_gameplay_tier:
        raise ValueError(f"no in-song adaptive frame published at {gameplay_height}p or higher")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_log", type=Path)
    parser.add_argument("--menu-height", type=int, required=True)
    parser.add_argument("--gameplay-height", type=int,
                        help="require a staged in-song tier at or above this height to publish")
    parser.add_argument("--menu-samples", type=int, default=1,
                        help="require consecutive published menu samples at the target tier")
    parser.add_argument("--menu-headroom-mib", type=int,
                        help="minimum reported app headroom in each qualifying menu sample")
    args = parser.parse_args()
    if args.menu_samples < 1 or (args.menu_headroom_mib is not None and args.menu_headroom_mib < 1):
        parser.error("menu samples and menu headroom must be positive")
    try:
        check(args.game_log.read_text(encoding="utf-8", errors="replace"), args.menu_height,
              args.gameplay_height, menu_samples=args.menu_samples,
              menu_headroom_mib=args.menu_headroom_mib)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Two songs reached Results after a menu tier of at least {args.menu_height}p.")
