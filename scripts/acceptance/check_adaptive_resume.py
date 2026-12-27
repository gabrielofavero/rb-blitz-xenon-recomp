"""Check a Performance+ round trip in one menu or gameplay capture."""
import argparse
import re
from pathlib import Path


def check(log: str, context: str, mode: str, minimum_height: int = 721,
          *, from_recovery: bool = False) -> None:
    startup = re.compile(r"render: mobile active mode=(\w+) startup_interface=(\d+)p "
                         r"startup_gameplay=(\d+)p")
    if log.count("render: mobile active mode=") > 1:
        raise ValueError("the capture contains more than one startup")
    if from_recovery and "Xbox graphics recovery selected Performance+" not in log:
        raise ValueError("missing the Xbox Performance+ graphics recovery")
    switch = re.compile(r"render: mobile mode (\w+) at interface=(\d+)p gameplay=(\d+)p")
    restart = re.compile(r"settings_apply: request mobile_render_scale_mode .*?"
                         rf"boundary=process_restart .*?new='{mode}'")
    resize = re.compile(rf"render: mobile resize mode=(\w+) context={context} tier=(\d+)p "
                        r"size=\d+x(\d+) status=applied")
    active = ""
    fixed = False
    resumed = False
    last_hold = ""
    for line in log.splitlines():
        if restart.search(line):
            raise ValueError(f"switching to {mode} requested a process restart")
        if started := startup.search(line):
            active = started[1]
            tier = int(started[2 if context == "interface" else 3])
            fixed = active == "performance_plus" and tier == 720
        elif change := switch.search(line):
            active = change[1]
            tier = int(change[2 if context == "interface" else 3])
            resumed = active == mode and fixed and tier == 720
            fixed = active == "performance_plus" and tier == 720
        elif applied := resize.search(line):
            if applied[1] != active:
                continue
            tier, height = int(applied[2]), int(applied[3])
            if active == "performance_plus":
                if tier != 720 or height != 720:
                    raise ValueError("Performance+ applied a non-720p target")
                fixed = True
            elif resumed and tier >= minimum_height and height >= minimum_height:
                print(f"{context} resumed {mode} at {height}p after Performance+")
                return
        elif resumed and (f"mobile scale mode={mode} context={context}" in line or
                          f"mobile {context} deferred" in line):
            last_hold = line.strip()
    detail = f" Last sample: {last_hold}" if last_hold else ""
    raise ValueError(f"Missing {context} promotion from Performance+ to {mode} at {minimum_height}p or higher.{detail}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("context", choices=["interface", "gameplay"])
    parser.add_argument("mode", choices=["quality", "performance"])
    parser.add_argument("--minimum-height", type=int, default=721,
                        help="require this applied height after adaptive mode resumes")
    parser.add_argument("--from-recovery", action="store_true",
                        help="require an Xbox graphics recovery session")
    args = parser.parse_args()
    if args.minimum_height <= 720:
        parser.error("minimum height must be above the fixed 720p tier")
    try:
        check(args.log.read_text(encoding="utf-8", errors="replace"), args.context,
              args.mode, args.minimum_height, from_recovery=args.from_recovery)
    except (OSError, ValueError) as error:
        parser.error(str(error))
