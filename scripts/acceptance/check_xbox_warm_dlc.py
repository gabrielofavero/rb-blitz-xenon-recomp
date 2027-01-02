"""Check a cold or upgraded catalog and optional warm reuse for the same STFS fixture."""

import argparse
import re
from dataclasses import dataclass
from pathlib import Path


CATALOG = re.compile(r"store_library: (Xbox )?song catalog packages=(\d+) cache_hits=(\d+) "
                     r"package_reads=(\d+) indexed=(\d+) saved=(true|false)(?: read_workers=(\d+))?")
MENU = re.compile(r"content_pipeline: usable menu attempt=1 total_ms=([\d.]+)")
CATALOG_WAIT = re.compile(r"dlc: song catalog ready after native content; wait_ms=([\d.]+)")
MUSIC_SAVED = re.compile(r"shell_music: background catalog complete; (\d+) packages; saved=true")
MUSIC_REUSED = re.compile(r"shell_music: (?:catalog reused|early catalog published) "
                          r"(\d+)/(\d+) (?:validated )?packages")
MUSIC_SHARED = re.compile(r"dlc_timing: menu_music_catalog packages=(\d+) visited=(\d+) "
                          r"reads=(\d+) shared_hits=(\d+) work_ms=[\d.]+ complete=true")


@dataclass(frozen=True)
class Discovery:
    provider: str
    packages: int
    hits: int
    reads: int
    indexed: int
    saved: bool
    menu_ms: float
    wait_ms: float | None
    workers: int | None


def discovery(path, log):
    catalogs = list(CATALOG.finditer(log))
    menus = list(MENU.finditer(log))
    if len(catalogs) != 1 or len(menus) != 1:
        raise ValueError(f"{path} needs one startup catalog receipt and one usable menu receipt")
    xbox, packages, hits, reads, indexed, saved, workers = catalogs[0].groups()
    waits = list(CATALOG_WAIT.finditer(log, 0, menus[0].start()))
    if len(waits) > 1:
        raise ValueError(f"{path} has multiple catalog waits before the usable menu")
    return Discovery("Xbox" if xbox else "Host", int(packages), int(hits), int(reads),
                     int(indexed), saved == "true", float(menus[0][1]),
                     float(waits[0][1]) if waits else None, int(workers) if workers else None)


def check_aggregate(log, result, max_ms=None):
    """Both populated title enumerators must drain the whole STFS fixture."""
    receipts = re.findall(
        r"content_pipeline: enumeration attempt=1 batch=\d+ handle=(\w+) "
        r"completed=(\d+)/(\d+) result=80070012 elapsed_ms=([\d.]+)", log)
    populated = [(handle, int(done), int(total), float(ms))
                 for handle, done, total, ms in receipts if int(total)]
    if (len(populated) != 2 or len({item[0] for item in populated}) != 2 or
            any(done != result.packages or total != done or ms > result.menu_ms
                for _, done, total, ms in populated)):
        raise ValueError("expected two complete aggregate enumerators for this fixture")
    if not re.search(r"content_pipeline: usable menu attempt=1 .* successful=" +
                     str(2 * result.packages) + r" failures=0 .* progress=100\b", log):
        raise ValueError("incomplete discovery or failed package enumeration")
    first = re.search(r"content_pipeline: enumeration attempt=1 batch=\d+ handle=\w+ "
                      r"completed=1/\d+ result=00000000 elapsed_ms=([\d.]+)", log)
    if not first:
        raise ValueError("missing first nonempty aggregate record")
    duration = max(item[3] for item in populated) - float(first[1])
    if duration < 0 or (max_ms is not None and duration > max_ms):
        raise ValueError(f"aggregate duration outside expected range ({duration:.0f} ms)")
    print(f"Both aggregate passes took {duration:.0f} ms from the first result.")


def print_timing(leg, result):
    wait = (f" Catalog wait after native content: {result.wait_ms:.0f} ms."
            if result.wait_ms is not None else "")
    print(f"{leg} discovery to menu: {result.menu_ms:.0f} ms.{wait}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cold_log", type=Path)
    parser.add_argument("warm_log", type=Path, nargs="?",
                        help="unchanged relaunch using the same build, files, and profile")
    parser.add_argument("--expected-retries", type=int, default=0,
                        help="known rejected STFS packages to reread on warm startup")
    parser.add_argument("--recover-dta", type=int, metavar="COUNT",
                        help="first log upgrades a saved catalog with COUNT rejected packages")
    parser.add_argument("--require-parallel-reads", action="store_true",
                        help="verify the Xbox cold catalog used 2 to 4 package readers")
    parser.add_argument("--check-aggregate", action="store_true",
                        help="verify both full native passes for an Xbox STFS fixture")
    parser.add_argument("--max-enumeration-ms", type=int,
                        help="check both aggregate passes against a fixture-specific time budget")
    parser.add_argument("--menu-music", action="store_true",
                        help="also verify DLC menu-music cache reuse")
    parser.add_argument("--expected-music-retries", type=int, default=0,
                        help="known packages the menu-music catalog must inspect again")
    parser.add_argument("--require-shared-music", action="store_true",
                        help="require cold menu-music reads reused from the store scan (DLC timing enabled)")
    args = parser.parse_args()
    if args.recover_dta is not None and (args.recover_dta <= 0 or not args.warm_log or
            args.expected_retries or args.require_parallel_reads or args.menu_music or args.require_shared_music):
        parser.error("--recover-dta needs a positive count and a warm log without cold-only options or retries")
    if args.max_enumeration_ms is not None:
        if args.max_enumeration_ms <= 0:
            parser.error("--max-enumeration-ms must be positive")
        args.check_aggregate = True
    if args.expected_retries < 0:
        parser.error("--expected-retries cannot be negative")
    if args.expected_music_retries < 0:
        parser.error("--expected-music-retries cannot be negative")
    if args.expected_music_retries and not args.menu_music:
        parser.error("--expected-music-retries requires --menu-music")
    if args.menu_music and not args.warm_log:
        parser.error("--menu-music requires a warm log")
    shared_hits = 0
    warm_result = None
    warm_music = None
    try:
        cold = args.cold_log.read_text(encoding="utf-8", errors="replace")
        cold_result = discovery(args.cold_log, cold)
        if args.check_aggregate:
            check_aggregate(cold, cold_result, args.max_enumeration_ms)
        if args.recover_dta:
            if (not cold_result.saved or not cold_result.hits or
                    cold_result.hits + args.recover_dta != cold_result.packages or
                    cold_result.reads != args.recover_dta or cold_result.indexed != cold_result.packages or
                    cold.count("dlc_song_metadata: using validated static copy of ") < args.recover_dta):
                raise ValueError("expected all previously rejected packages to join the saved catalog")
        elif (not cold_result.indexed or cold_result.hits or not cold_result.saved or
                cold_result.reads != cold_result.packages or
                cold_result.indexed + args.expected_retries != cold_result.packages):
            raise ValueError("the cold run must read the uncached fixture and save its catalog "
                             f"with {args.expected_retries} rejected packages")
        if args.require_parallel_reads and (cold_result.provider != "Xbox" or
                                            not 2 <= (cold_result.workers or 0) <= 4):
            raise ValueError("the cold run must report 2 to 4 Xbox catalog read workers")
        if args.warm_log:
            warm = args.warm_log.read_text(encoding="utf-8", errors="replace")
            warm_result = discovery(args.warm_log, warm)
            if args.recover_dta and any(
                marker in log for log in (cold, warm)
                for marker in ("dlc_song_metadata: cannot mount ", " is not mounted, ", "device removed")):
                raise ValueError("unexpected mount or device failure during DTA recovery")
            if args.check_aggregate:
                check_aggregate(warm, warm_result, args.max_enumeration_ms)
            if cold_result.provider != warm_result.provider:
                raise ValueError("the logs must use the same catalog provider")
            if ((warm_result.packages, warm_result.hits, warm_result.reads, warm_result.indexed) !=
                    (cold_result.packages, cold_result.indexed, args.expected_retries,
                     cold_result.indexed)):
                raise ValueError("the warm run must reuse all indexed packages and reread only "
                                 f"the {args.expected_retries} expected retries")
            if args.menu_music:
                saved_counts = MUSIC_SAVED.findall(cold)
                cold_hits = sum(int(cached) for cached, _ in MUSIC_REUSED.findall(cold))
                if len(saved_counts) != 1 or cold_hits:
                    raise ValueError("DLC menu music must save one catalog from a cold start")
                music_total = int(saved_counts[0])
                music_hits = music_total - args.expected_music_retries
                if music_hits <= 0 or (str(music_hits), str(music_total)) not in MUSIC_REUSED.findall(warm):
                    raise ValueError("DLC menu music must reuse the cold catalog with "
                                     f"{args.expected_music_retries} expected metadata retries")
                warm_music = (music_hits, music_total)
        if args.require_shared_music:
            completions = MUSIC_SHARED.findall(cold)
            if len(completions) != 1:
                raise ValueError("the cold run needs one completed menu-music timing receipt")
            packages, visited, reads, shared_hits = map(int, completions[0])
            if visited != packages or not shared_hits or reads + shared_hits > visited:
                raise ValueError("the cold menu-music pass must reuse at least one store package inspection")
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"{cold_result.provider} catalog saved {cold_result.indexed}/{cold_result.packages} packages.")
    first_leg = "Upgrade" if args.recover_dta else "Cold"
    if cold_result.workers is not None:
        print(f"{first_leg} catalog read workers: {cold_result.workers}.")
    print_timing(first_leg, cold_result)
    if warm_result:
        print(f"Warm catalog reused {warm_result.hits} packages and retried {warm_result.reads}.")
        print_timing("Warm", warm_result)
    if warm_music:
        print(f"Warm menu music reused {warm_music[0]}/{warm_music[1]} package records.")
    if args.require_shared_music:
        print(f"Cold menu music reused {shared_hits} store package inspections.")


if __name__ == "__main__":
    main()
