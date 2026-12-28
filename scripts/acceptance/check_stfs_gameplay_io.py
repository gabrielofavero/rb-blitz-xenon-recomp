#!/usr/bin/env python3
"""Check traced gameplay for blocking STFS audio reads."""

import argparse
from itertools import chain
from pathlib import Path
import re


CACHE_HIT = re.compile(r"STFS read-ahead served '.*\.mogg' from the background cache", re.IGNORECASE)
ACTIVE_MOGG_READ = re.compile(
    r'shader_trace: event=file_read phase=active_song end_phase=active_song '
    r'site="[^"]*\.mogg" .* duration_us=(\d+)', re.IGNORECASE
)


def check(lines, max_read_ms):
    active = False
    cache_hit = False
    for number, line in enumerate(lines, 1):
        active |= "shader_trace: phase=active_song " in line
        cache_hit |= bool(CACHE_HIT.search(line))
        if read := ACTIVE_MOGG_READ.search(line):
            read_ms = int(read[1]) / 1000
            if read_ms > max_read_ms:
                raise ValueError(f"line {number}: active-song MOGG read took {read_ms:.2f} ms "
                                 f"(budget {max_read_ms:g} ms)")
    if not (active and cache_hit):
        raise ValueError("expected a traced active song and a MOGG read-ahead hit")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+", help="include rotated logs in chronological order")
    parser.add_argument("--max-read-ms", type=float, default=50,
                        help="maximum directly traced active-song MOGG read in milliseconds (default 50)")
    args = parser.parse_args()
    if not args.max_read_ms >= 50:
        parser.error("the default compile trace reports file reads of at least 50 ms")
    try:
        lines = chain.from_iterable(path.read_text(encoding="utf-8-sig", errors="replace").splitlines()
                                    for path in args.logs)
        check(lines, args.max_read_ms)
    except (OSError, ValueError) as error:
        parser.exit(1, f"STFS gameplay check failed: {error}\n")
    print("STFS read-ahead served MOGG data and the traced gameplay reads met the latency budget.")


if __name__ == "__main__":
    main()
