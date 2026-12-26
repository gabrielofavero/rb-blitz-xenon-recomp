"""Check a Performance+ round trip in one iOS menu or gameplay capture."""
import argparse
import re
from pathlib import Path


def check(log: str, context: str, mode: str) -> None:
    switch = re.compile(r"render: mobile mode (\w+) at interface=(\d+)p gameplay=(\d+)p")
    resize = re.compile(rf"render: mobile resize mode=(\w+) context={context} tier=(\d+)p "
                        r"size=\d+x(\d+) status=applied")
    active = ""
    fixed = False
    resumed = False
    last_hold = ""
    for line in log.splitlines():
        if change := switch.search(line):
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
            elif resumed and tier > 720 and height > 720:
                print(f"{context} resumed {mode} at {height}p after Performance+")
                return
        elif resumed and (f"mobile scale mode={mode} context={context}" in line or
                          f"mobile {context} deferred" in line):
            last_hold = line.strip()
    detail = f" Last sample: {last_hold}" if last_hold else ""
    raise ValueError(f"Missing {context} promotion from Performance+ to {mode}.{detail}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("context", choices=["interface", "gameplay"])
    parser.add_argument("mode", choices=["quality", "performance"])
    args = parser.parse_args()
    try:
        check(args.log.read_text(encoding="utf-8", errors="replace"), args.context, args.mode)
    except (OSError, ValueError) as error:
        parser.error(str(error))
