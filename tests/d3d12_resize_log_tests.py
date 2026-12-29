"""Verify Xbox resize receipts without running the game."""

from io import StringIO
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts" / "acceptance"))
from check_d3d12_resize import check_xbox_preflight_budget, check_xbox_song_entry


RECLAIM = "render: Xbox resize reclaim requested context=gameplay route=7 output=2721x1530"
BUDGET_REJECTION = (
    "Xbox D3D12 resize preflight: 2721x1530 output=0/3 attachments=0/4 "
    "status=failed reason=budget attachment_bytes=489000000 budget_bytes=465000000"
)
GAMEPLAY_PROFILE = "render: gameplay profile 2560x1440 -> guest 853x480 at 3x"
SONG_ENTRY = [
    "2026-12-28 19:35:41.901 shader_trace: phase=song_loading previous=menu t_us=1000000 reason=loading_screen",
    "2026-12-28 19:35:41.902 render: Xbox song-entry reclaim requested route=7 texture_bytes=0",
    f"2026-12-28 19:35:44.499 {GAMEPLAY_PROFILE}",
    "2026-12-28 19:35:44.513 shader_trace: phase=active_song previous=song_loading t_us=3000000 reason=song controller enabled",
    "2026-12-28 19:35:44.536 D3D12 frontbuffer resized 960x540 -> 853x480; published=true",
]


def guest_timing(first_ms=16, last_ms=1024):
    swaps = [
        f"swap,{draw},active_song,{3000000 + elapsed * 1000}"
        for draw, elapsed in enumerate(range(first_ms, last_ms + 1, 16), 1)
    ]
    return StringIO("event,draw_id,end_phase,end_us\n" + "\n".join(swaps))


class XboxResizeLogTests(unittest.TestCase):
    def test_retries_rejected_candidate_without_reclaiming_again(self):
        lines = [RECLAIM, BUDGET_REJECTION, BUDGET_REJECTION]
        self.assertEqual(check_xbox_preflight_budget(lines, require_reclaim_dedup=True), 2)

    def test_rejects_duplicate_requests_and_partial_allocations(self):
        with self.assertRaisesRegex(ValueError, "requested reclaim twice"):
            check_xbox_preflight_budget([RECLAIM, BUDGET_REJECTION, RECLAIM], require_reclaim_dedup=True)
        partial = BUDGET_REJECTION.replace("output=0/3", "output=1/3")
        with self.assertRaisesRegex(ValueError, "allocated GPU resources"):
            check_xbox_preflight_budget([RECLAIM, partial], require_reclaim_dedup=True)

    def test_candidate_must_retry_in_the_same_route(self):
        new_route = RECLAIM.replace("route=7", "route=9")
        with self.assertRaisesRegex(ValueError, "no Xbox resize candidate retried"):
            check_xbox_preflight_budget([RECLAIM, BUDGET_REJECTION, new_route, BUDGET_REJECTION],
                                        require_reclaim_dedup=True)

    def test_profile_commit_rearms_reclaim(self):
        lines = [RECLAIM, BUDGET_REJECTION, GAMEPLAY_PROFILE, RECLAIM, BUDGET_REJECTION, BUDGET_REJECTION]
        self.assertEqual(check_xbox_preflight_budget(lines, require_reclaim_dedup=True), 3)

    def test_song_entry_checks_reclaim_and_publication(self):
        self.assertEqual(check_xbox_song_entry(SONG_ENTRY, guest_timing(), 33.3), 16)
        with self.assertRaisesRegex(ValueError, "no graphics reclaim requested"):
            check_xbox_song_entry([SONG_ENTRY[0], *SONG_ENTRY[2:]], guest_timing(), 33.3)
        wrong_extent = SONG_ENTRY[-1].replace("853x480", "960x540")
        with self.assertRaisesRegex(ValueError, "no published resize"):
            check_xbox_song_entry([*SONG_ENTRY[:-1], wrong_extent], guest_timing(), 33.3)

    def test_song_entry_rejects_a_hitch_or_incomplete_timing(self):
        with self.assertRaisesRegex(ValueError, "peaked at 320.00 ms"):
            check_xbox_song_entry(SONG_ENTRY, guest_timing(first_ms=320), 33.3)
        with self.assertRaisesRegex(ValueError, "does not cover the first second"):
            check_xbox_song_entry(SONG_ENTRY, guest_timing(last_ms=992), 33.3)


if __name__ == "__main__":
    unittest.main()
