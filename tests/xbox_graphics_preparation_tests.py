"""Offline Xbox preparation receipts. No title launch or device access."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts" / "acceptance"))
from check_xbox_graphics_overlap import check, check_skip, demand


LOG = """2027-01-02 03:24:30.266 graphics_loading: attempt 1 owns generation 1 for configuration ABC (content=mounting)
2027-01-02 03:24:31.930 graphics_loading: attempt 1 passed the native content-ready boundary
2027-01-02 03:25:15.884 graphics_loading: attempt 1 released generation 1 exactly once (45605 ms, 437 pipelines, ignored=false)
2027-01-02 03:25:15.902 xbox_pso: first_request key=0000000000000001 phase=3 ready=true
2027-01-02 03:26:00.902 shader_trace: phase=active_song previous=song_loading
"""


class GraphicsPreparation(unittest.TestCase):
    def test_boot_handoff(self):
        boot = "2027-01-02 03:24:21.000 graphics_loading: boot started generation 1 for configuration ABC\n"
        evidence = """graphics_loading: layers extraction=reused records=437/219/444/228
render_path: backend=d3d12 path=rtv
Shader storage preload succeeded: 437 required, 437 succeeded
"""
        adopted = evidence + LOG.replace("content=mounting", "content=boot")
        check(boot + adopted, require_boot=True)
        for bad in (LOG, adopted, boot + LOG, boot.replace("ABC", "DEF") + adopted,
                    boot + adopted.replace("437 required", "451 required"),
                    boot + adopted.replace("path=rtv", "path=rov"),
                    boot.replace("generation 1", "generation 2") + adopted):
            with self.assertRaises(ValueError):
                check(bad, require_boot=True)

    def test_wait_starts_at_native_ready(self):
        check(LOG, 43954)
        with self.assertRaisesRegex(ValueError, "43954"):
            check(LOG, 5000)

    def test_no_false_release(self):
        with self.assertRaisesRegex(ValueError, "multiple releases"):
            check(LOG + LOG)
        for bad in ("released generation 2", "released generation 0"):
            with self.assertRaises(ValueError):
                check(LOG.replace("released generation 1", bad))
        with self.assertRaises(ValueError):
            check(LOG.replace("ignored=false", "ignored=true"))

    def test_skip(self):
        log = LOG.split("2027-01-02 03:25")[0] + """graphics_loading: attempt 1 skipped; continuing, readiness not certified
Shader storage preload is not ready (cancelled): 438 required, 194 succeeded (1 already present), 0 failed, 0 missing, 244 cancelled, 0 queued, 0 running
content_pipeline: usable menu attempt=1 total_ms=8259
"""
        check_skip(log)
        for bad in (log + LOG, log.replace("244", "243"), log.replace("0 running", "1 running"),
                    log.replace("menu attempt=1", "menu attempt=2")):
            with self.assertRaises(ValueError):
                check_skip(bad)

    def test_first_use(self):
        demand(LOG, True)
        for bad in (LOG.replace("ready=true", "ready=false"), LOG + LOG,
                    LOG.replace("phase=3", "phase=8"), LOG.replace("active_song", "menu")):
            with self.assertRaises(ValueError):
                demand(bad, True)


if __name__ == "__main__":
    unittest.main()
