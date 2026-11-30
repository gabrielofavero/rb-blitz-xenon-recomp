"""Join Vulkan guest-generation receipts to Windows display observations."""

from bisect import bisect_left, bisect_right
from collections import Counter
import csv
from itertools import accumulate
import math
from pathlib import Path
import re
from typing import NamedTuple


PRESENT_MARKER = re.compile(r"\bgpu_present:\s*")
VULKAN_RECEIPT = re.compile(
    r"backend=vulkan swap=([0-9]+) qpc_begin=([0-9]+) qpc_end=([0-9]+) result=(-?[0-9]+)")
SUCCESS_OR_SUBOPTIMAL = {0, 1000001003}
PRESENTMON_COLUMNS = {"ProcessID", "SwapChainAddress", "QPCTime", "Dropped", "msDisplayTime"}


class Receipt(NamedTuple):
    swap: int
    begin: int
    end: int
    result: int


class Present(NamedTuple):
    qpc: int
    swapchain: str
    dropped: bool
    display_ms: float | None


def read_receipts(path):
    receipts = []
    with Path(path).open(encoding="utf-8-sig", errors="replace") as stream:
        for line_number, line in enumerate(stream, 1):
            if "gpu_present:" not in line:
                continue
            marker = PRESENT_MARKER.search(line)
            if not marker:
                continue
            record = VULKAN_RECEIPT.fullmatch(line[marker.end():].strip())
            if not record:
                raise ValueError(f"Invalid gpu_present receipt at log line {line_number}")
            receipt = Receipt(*(int(value) for value in record.groups()))
            if (not 0 < receipt.swap < 2**64 or not 0 < receipt.begin <= receipt.end < 2**64 or
                    not -2**31 <= receipt.result < 2**31):
                raise ValueError(f"Invalid gpu_present values at log line {line_number}")
            receipts.append(receipt)
    return receipts


def read_presents(path, pid):
    presents = []
    with Path(path).open(encoding="utf-8-sig", newline="") as stream:
        rows = csv.DictReader(stream)
        if not PRESENTMON_COLUMNS.issubset(rows.fieldnames or ()):
            raise ValueError("Expected PresentMon 2.3.1 --v1_metrics --qpc_time --write_display_time CSV")
        for row in rows:
            try:
                if int(row["ProcessID"]) != pid:
                    continue
                qpc = int(row["QPCTime"])
                dropped = row["Dropped"]
                chain = row["SwapChainAddress"]
                display = row["msDisplayTime"]
                # The pinned v1 writer emits seconds since trace start under this column name.
                display_ms = None if display == "NA" else 1000 * float(display)
                if (not 0 < qpc < 2**64 or dropped not in ("0", "1") or not chain or
                        (display_ms is not None and (not math.isfinite(display_ms) or display_ms < 0))):
                    raise ValueError
            except (TypeError, ValueError) as error:
                raise ValueError(f"Invalid PresentMon values at CSV line {rows.line_num}") from error
            presents.append(Present(qpc, chain, dropped == "1", display_ms))
    return sorted(presents, key=lambda row: row.qpc)


def receipt_ranges(receipts, presents):
    timestamps = [row.qpc for row in presents]
    ranges = []
    row_changes = [0] * (len(presents) + 1)
    single_row_receipts = {}
    for index, receipt in enumerate(receipts):
        first = bisect_left(timestamps, receipt.begin)
        stop = bisect_right(timestamps, receipt.end)
        ranges.append((first, stop))
        row_changes[first] += 1
        row_changes[stop] -= 1
        if stop - first == 1:
            single_row_receipts[first] = index
    # An interval with one row is reciprocal only if that row also has one interval.
    row_degrees = list(accumulate(row_changes))
    links = {row: receipt for row, receipt in single_row_receipts.items() if row_degrees[row] == 1}
    return ranges, row_degrees, links


def interval_summary(display_times):
    times = sorted(display_times)
    intervals = sorted(later - earlier for earlier, later in zip(times, times[1:]))
    return dict(samples=len(intervals), **{
        name: intervals[math.ceil(len(intervals) * percentile) - 1] if intervals else None
        for name, percentile in (("median", .50), ("p95", .95), ("p99", .99))})


def analyze(log_path, presentmon_path, pid, qpc_begin, qpc_end, qpc_frequency, swapchain=None):
    """Count only uniquely linked displays in the half-open present-start window."""
    if (any(type(value) is not int for value in (pid, qpc_begin, qpc_end, qpc_frequency)) or
            pid <= 0 or not 0 <= qpc_begin < qpc_end < 2**64 or qpc_frequency <= 0):
        raise ValueError("Provide a positive process ID and QPC frequency and an increasing QPC window")
    receipts = read_receipts(log_path)
    presents = read_presents(presentmon_path, pid)
    chains = {row.swapchain for row in presents if qpc_begin <= row.qpc < qpc_end}
    if swapchain is None:
        if len(chains) > 1:
            raise ValueError("Select a swapchain explicitly for a multi-swapchain QPC window")
        swapchain = next(iter(chains), None)
    selected = {index for index, row in enumerate(presents)
                if row.swapchain == swapchain and qpc_begin <= row.qpc < qpc_end}
    ranges, row_degrees, links = receipt_ranges(receipts, presents)

    receipt_counts = dict(total=0, matched=0, failed=0, unmatched=0, ambiguous=0, outside_selection=0)
    submitted_swaps = set()
    for index, (receipt, (first, stop)) in enumerate(zip(receipts, ranges)):
        if receipt.begin >= qpc_end or receipt.end < qpc_begin:
            continue
        receipt_counts["total"] += 1
        if receipt.result not in SUCCESS_OR_SUBOPTIMAL:
            receipt_counts["failed"] += 1
        elif qpc_begin <= receipt.begin < qpc_end:
            submitted_swaps.add(receipt.swap)
        if first == stop:
            receipt_counts["unmatched"] += 1
        elif links.get(first) != index:
            receipt_counts["ambiguous"] += 1
        elif first not in selected:
            receipt_counts["outside_selection"] += 1
        else:
            receipt_counts["matched"] += 1

    row_counts = Counter(total=len(selected), matched=0, unmatched=0, ambiguous=0, dropped=0,
                         matched_dropped=0, matched_failed=0, matched_missing_display_time=0,
                         confirmed_displayed=0)
    first_displays = {}
    host_display_times = []
    for index in selected:
        row = presents[index]
        row_counts["dropped"] += row.dropped
        if not row.dropped and row.display_ms is not None:
            host_display_times.append(row.display_ms)
        if not row_degrees[index]:
            row_counts["unmatched"] += 1
        elif index not in links:
            row_counts["ambiguous"] += 1
        else:
            row_counts["matched"] += 1
            receipt = receipts[links[index]]
            if row.dropped:
                row_counts["matched_dropped"] += 1
            elif receipt.result not in SUCCESS_OR_SUBOPTIMAL:
                row_counts["matched_failed"] += 1
            elif row.display_ms is None:
                row_counts["matched_missing_display_time"] += 1
            else:
                row_counts["confirmed_displayed"] += 1
                first_displays[receipt.swap] = min(first_displays.get(receipt.swap, row.display_ms), row.display_ms)

    seconds = (qpc_end - qpc_begin) / qpc_frequency
    distinct = len(first_displays)
    if not row_counts["matched"]:
        status = "unavailable"
    elif (row_counts["unmatched"] or row_counts["ambiguous"] or row_counts["matched_missing_display_time"] or
          row_counts["matched_failed"] or receipt_counts["unmatched"] or receipt_counts["ambiguous"]):
        status = "partial"
    else:
        status = "complete"
    return dict(status=status, process_id=pid, swapchain=swapchain, qpc_begin=qpc_begin, qpc_end=qpc_end,
                qpc_frequency=qpc_frequency, selected_seconds=seconds, present_rows=dict(row_counts),
                receipt_intervals=receipt_counts, submitted_distinct_guest_generations=len(submitted_swaps),
                host_display=dict(observations=len(host_display_times),
                                  observations_per_selected_second=(len(host_display_times) / seconds
                                                                    if selected else None),
                                  intervals_ms=interval_summary(host_display_times)),
                distinct_displayed_guest_generations=distinct,
                repeated_guest_generation_displays=row_counts["confirmed_displayed"] - distinct,
                confirmed_distinct_generations_per_selected_second=distinct / seconds if row_counts["matched"] else None,
                first_confirmed_display_intervals_ms=interval_summary(first_displays.values()),
                scope=("Only mutually unique QPC interval matches across the target process qualify. "
                       "The window selects host present starts. Host display observations and submitted guest "
                       "generations are counted independently. Confirmed guest intervals can span unobserved displays."))
