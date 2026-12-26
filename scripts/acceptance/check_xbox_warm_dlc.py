"""Compare cold and warm Xbox discovery logs from the same STFS fixture."""

import argparse
import re
from pathlib import Path


CATALOG = re.compile(r"store_library: Xbox song catalog packages=(\d+) cache_hits=(\d+) "
                     r"package_reads=(\d+) indexed=(\d+) saved=(true|false)")
MENU = re.compile(r"content_pipeline: usable menu attempt=1 total_ms=([\d.]+)")
MUSIC_SAVED = re.compile(r"shell_music: background catalog complete; \d+ packages; saved=true")
MUSIC_REUSED = re.compile(r"shell_music: (?:catalog reused|early catalog published) "
                          r"(\d+)/(\d+) (?:validated )?packages")


def discovery(path, log):
    catalogs = list(CATALOG.finditer(log))
    menu = MENU.search(log)
    if len(catalogs) != 1 or not menu or catalogs[0].end() > menu.start():
        raise ValueError(f"{path} needs a single startup catalog followed by a usable menu")
    packages, hits, reads, indexed, saved = catalogs[0].groups()
    return int(packages), int(hits), int(reads), int(indexed), saved, float(menu[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cold_log", type=Path)
    parser.add_argument("warm_log", type=Path)
    parser.add_argument("--menu-music", action="store_true",
                        help="also verify DLC menu-music cache reuse")
    args = parser.parse_args()
    try:
        cold = args.cold_log.read_text(encoding="utf-8", errors="replace")
        warm = args.warm_log.read_text(encoding="utf-8", errors="replace")
        cold_packages, cold_hits, cold_reads, cold_indexed, saved, cold_ms = discovery(args.cold_log, cold)
        warm_packages, warm_hits, warm_reads, warm_indexed, _, warm_ms = discovery(args.warm_log, warm)
        if (not cold_packages or not cold_indexed or cold_hits or
                cold_reads != cold_packages or saved != "true"):
            raise ValueError("the cold run must read and save the uncached STFS fixture")
        if ((warm_packages, warm_hits, warm_reads, warm_indexed) !=
                (cold_packages, cold_packages, 0, cold_indexed)):
            raise ValueError("the warm run must reuse every package in the unchanged fixture")
        if args.menu_music:
            complete = any(cached == total and int(total) > 0
                           for cached, total in MUSIC_REUSED.findall(warm))
            if not MUSIC_SAVED.search(cold) or not complete:
                raise ValueError("DLC menu music must save the cold catalog and reuse it on the warm launch")
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"Xbox catalog reused {warm_hits} packages. "
          f"Discovery to menu: {cold_ms:.0f} ms cold, {warm_ms:.0f} ms warm.")


if __name__ == "__main__":
    main()
