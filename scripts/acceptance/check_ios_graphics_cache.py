"""Check two consecutive iOS sessions with the same build, content and settings."""
import argparse
import re
from pathlib import Path


def check_session(path: Path, warm: bool) -> str:
    log = path.read_text(encoding="utf-8", errors="replace")
    checks = {
        "persistent graphics storage": r"iOS shader storage root=.*?/Library/Application Support/rb_blitz/Graphics\s*$",
        "complete preload": r"Vulkan shader storage preload succeeded: ([1-9]\d*) required, \1 succeeded",
        "usable menu": r"content_pipeline: usable menu attempt=",
    }
    if warm:
        checks.update({
            "reused shaders and recipes": r"layers extraction=reused recipes=reused/reused/reused/reused repaired=0",
            "reused native cache": r"Native pipeline cache after preparation: vulkan native pipeline cache: [1-9]\d* reused, 0 absent, 0 rejected",
        })
    else:
        checks["saved native cache"] = r"Native pipeline cache after preparation: .*?\b[1-9]\d* written, 0 refused, 0 write failure"
    for label, pattern in checks.items():
        if not re.search(pattern, log, re.MULTILINE):
            raise ValueError(f"{path} missing {label}")
    generation = re.search(r"owns generation \d+ for configuration ([0-9A-F]+)", log)
    elapsed = re.search(r"released generation \d+ exactly once \((\d+) ms, [1-9]\d* pipelines, ignored=false\)", log)
    if not generation or not elapsed:
        raise ValueError(f"{path} missing completed graphics preparation")
    print(f"{path} prepared graphics in {elapsed[1]} ms")
    return generation[1]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("first", type=Path)
    parser.add_argument("warm", type=Path)
    args = parser.parse_args()
    try:
        if args.first.samefile(args.warm):
            raise ValueError("Provide two distinct session logs")
        if check_session(args.first, False) != check_session(args.warm, True):
            raise ValueError("Graphics configuration changed between launches")
    except (OSError, ValueError) as error:
        parser.error(str(error))
