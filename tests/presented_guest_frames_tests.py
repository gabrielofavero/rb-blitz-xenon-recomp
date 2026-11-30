"""Check reciprocal QPC attribution and observed guest-generation counting."""

import csv
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts/diagnostics"))
import presented_guest_frames as frames


class PresentedGuestFramesTests(unittest.TestCase):
    def analyze(self, receipts, presents, *, swapchain=None):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "game.log"
            capture = Path(directory) / "presentmon.csv"
            log.write_text("ordinary log line\n" + "".join(
                f"I gpu gpu_present: backend=vulkan swap={swap} qpc_begin={begin} qpc_end={end} result={result}\n"
                for swap, begin, end, result in receipts), encoding="utf-8")
            with capture.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(("ProcessID", "SwapChainAddress", "QPCTime", "Dropped", "msDisplayTime"))
                writer.writerows((process, chain, qpc, dropped, display / 1000 if display != "NA" else display)
                                 for process, chain, qpc, dropped, display in presents)
            return frames.analyze(log, capture, 42, 100, 200, 100, swapchain=swapchain)

    def test_matches_unique_intervals_and_ignores_other_processes(self):
        result = self.analyze([(5, 109, 110, 0), (6, 120, 121, 1000001003)],
                              [(42, "A", 120, 0, 36.5), (99, "A", 110, 0, 30), (42, "A", 110, 0, 20)])
        self.assertEqual(result["status"], "complete")
        self.assertEqual(result["present_rows"]["matched"], 2)
        self.assertEqual(result["receipt_intervals"]["matched"], 2)
        self.assertEqual(result["submitted_distinct_guest_generations"], 2)
        self.assertEqual(result["distinct_displayed_guest_generations"], 2)
        self.assertEqual(result["confirmed_distinct_generations_per_selected_second"], 2.0)
        intervals = result["first_confirmed_display_intervals_ms"]
        self.assertEqual(intervals["samples"], 1)
        for percentile in ("median", "p95", "p99"):
            self.assertAlmostEqual(intervals[percentile], 16.5)

    def test_duplicate_generations_count_only_confirmed_displays(self):
        receipts = [(1, 110, 110, 0), (1, 120, 120, 0), (2, 130, 130, 0),
                    (3, 140, 140, 0), (4, 150, 150, -1000001004), (5, 160, 160, 0)]
        observations = [(42, "A", 110, 0, 10), (42, "A", 120, 0, 20), (42, "A", 130, 1, "NA"),
                        (42, "A", 140, 0, "NA"), (42, "A", 150, 0, 50), (42, "A", 160, 0, 60)]
        result = self.analyze(receipts, observations)
        self.assertEqual(result["status"], "partial")
        self.assertEqual(result["present_rows"]["dropped"], 1)
        self.assertEqual(result["present_rows"]["matched_dropped"], 1)
        self.assertEqual(result["present_rows"]["matched_missing_display_time"], 1)
        self.assertEqual(result["present_rows"]["matched_failed"], 1)
        self.assertEqual(result["receipt_intervals"]["failed"], 1)
        self.assertEqual(result["present_rows"]["confirmed_displayed"], 3)
        self.assertEqual(result["distinct_displayed_guest_generations"], 2)
        self.assertEqual(result["repeated_guest_generation_displays"], 1)
        self.assertEqual(result["first_confirmed_display_intervals_ms"]["median"], 50)

    def test_overlap_and_unmatched_counts_on_both_sides(self):
        receipts = [(1, 100, 110, 0), (2, 110, 120, 0), (3, 149, 160, 0), (4, 175, 175, 0)]
        observations = [(42, "A", qpc, 0, qpc) for qpc in (110, 120, 130, 150, 155)]
        result = self.analyze(receipts, observations)
        self.assertEqual(result["status"], "unavailable")
        self.assertEqual(result["present_rows"]["ambiguous"], 4)
        self.assertEqual(result["present_rows"]["unmatched"], 1)
        self.assertEqual(result["receipt_intervals"]["ambiguous"], 3)
        self.assertEqual(result["receipt_intervals"]["unmatched"], 1)
        self.assertEqual(result["host_display"]["observations"], 5)
        self.assertEqual(result["submitted_distinct_guest_generations"], 4)
        self.assertEqual(result["distinct_displayed_guest_generations"], 0)
        self.assertIsNone(result["confirmed_distinct_generations_per_selected_second"])

    def test_competing_rows_outside_selection_keep_matches_ambiguous(self):
        result = self.analyze([(1, 98, 101, 0), (2, 139, 141, 0), (3, 198, 201, 0)],
                              [(42, "A", 99, 0, 9), (42, "A", 100, 0, 10),
                               (42, "A", 140, 0, 40), (42, "B", 140, 0, 40), (42, "A", 200, 0, 100)],
                              swapchain="A")
        self.assertEqual(result["present_rows"]["total"], 2)
        self.assertEqual(result["present_rows"]["ambiguous"], 2)
        self.assertEqual(result["receipt_intervals"]["outside_selection"], 1)
        self.assertEqual(result["distinct_displayed_guest_generations"], 0)

    def test_rejects_invalid_records_and_implicit_multi_swapchain_selection(self):
        with self.assertRaisesRegex(ValueError, "Invalid gpu_present values"):
            self.analyze([(1, 110, 109, 0)], [])
        with self.assertRaisesRegex(ValueError, "Invalid PresentMon values"):
            self.analyze([], [(42, "A", 110, 2, "NA")])
        with self.assertRaisesRegex(ValueError, "Select a swapchain explicitly"):
            self.analyze([], [(42, "A", 110, 0, 10), (42, "B", 120, 0, 20)])


if __name__ == "__main__":
    unittest.main()
