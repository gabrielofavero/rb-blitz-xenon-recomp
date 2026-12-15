"""Capture attribution, frame selection and isolated matched-run ordering."""
import csv
from datetime import datetime, timedelta, timezone
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

TOOL = Path(__file__).resolve().parents[1] / "scripts/diagnostics/matched_performance.py"
spec = importlib.util.spec_from_file_location("matched_performance", TOOL)
perf = importlib.util.module_from_spec(spec)
spec.loader.exec_module(perf)
spec = importlib.util.spec_from_file_location("pm4_capture", TOOL.with_name("pm4_capture.py"))
pm4 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pm4)


class PerformanceTests(unittest.TestCase):
    def scheduled_capture(self, sample_costs, duration=2, interval=.25, exit_after=None):
        clock = SimpleNamespace(now=0.0)
        sampled_at, sleeps = [], []
        sampler = Mock(image=None, frequency=1000)

        def sample():
            index = len(sampled_at)
            clock.now += sample_costs[index] if index < len(sample_costs) else 0
            sampled_at.append(clock.now)
            exited = exit_after is not None and len(sampled_at) >= exit_after
            return dict(utc=str(clock.now), monotonic_ns=round(clock.now * 1e9),
                        qpc=round(clock.now * 1000), exit_100ns=int(exited), exit_code=0 if exited else 259)

        def sleep(delay):
            self.assertGreaterEqual(delay, 0)
            sleeps.append(delay)
            clock.now += delay

        sampler.sample.side_effect = sample
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "capture"
            args = SimpleNamespace(interval=interval, duration=duration, output=output,
                                   pid=123, presentmon=None)
            with patch.object(perf, "WindowsSampler", return_value=sampler), \
                 patch.object(perf.time, "perf_counter", side_effect=lambda: clock.now), \
                 patch.object(perf.time, "sleep", side_effect=sleep):
                perf.capture(args)
            metadata = json.loads((output / "capture.json").read_text())
            with (output / "process.csv").open(newline="") as stream:
                rows = list(csv.DictReader(stream))
        sampler.close.assert_called_once()
        self.assertEqual([float(row["utc"]) for row in rows], sampled_at)
        self.assertEqual([int(row["qpc"]) for row in rows], [round(value * 1000) for value in sampled_at])
        self.assertEqual(metadata["sample_rows"], len(sampled_at))
        return sampled_at, sleeps, metadata

    def test_capture_stall_skips_missed_absolute_slots_without_catchup_rows(self):
        sampled_at, sleeps, metadata = self.scheduled_capture([0, 0, 1])
        self.assertEqual(sampled_at, [0, .25, 1.5, 1.75, 2])
        self.assertEqual(sleeps, [.25, .25, .25, .25])
        self.assertEqual(metadata["stop_reason"], "time limit; target was not terminated")

    def test_capture_normal_cadence_stays_absolute_despite_sample_cost(self):
        sampled_at, sleeps, metadata = self.scheduled_capture([.05] * 5, duration=1)
        for actual, expected in zip(sampled_at, [.05, .30, .55, .80, 1.05]):
            self.assertAlmostEqual(actual, expected)
        self.assertEqual(len(sampled_at), 5)
        for delay in sleeps:
            self.assertAlmostEqual(delay, .20)
        self.assertEqual(metadata["stop_reason"], "time limit; target was not terminated")

    def test_capture_duration_deadline_and_normal_exit_keep_actual_final_sample(self):
        sampled_at, _, metadata = self.scheduled_capture([], duration=.6)
        self.assertEqual(sampled_at, [0, .25, .5, .6])
        self.assertEqual(metadata["stop_reason"], "time limit; target was not terminated")
        sampled_at, sleeps, metadata = self.scheduled_capture([], duration=10, exit_after=3)
        self.assertEqual(sampled_at, [0, .25, .5])
        self.assertEqual(sleeps, [.25, .25])
        self.assertEqual(metadata["stop_reason"], "process exited")
        self.assertEqual(metadata["target_exit_code"], 0)

    def finish_fixture(self, folder):
        session = "rb-blitz-" + "a" * 32
        metadata = dict(stop_reason="process exited", target_exit_code=0,
                        presentmon=dict(session_name=session))
        recorder = Mock()
        recorder.poll.return_value = None
        recorder.wait.return_value = 0
        return session, metadata, recorder, Path(folder)

    def stop_cli(self, code=0, text=""):
        def run(command, **kwargs):
            self.assertEqual(command[-3:], ["--session_name", "rb-blitz-" + "a" * 32,
                                            "--terminate_existing_session"])
            kwargs["stdout"].write(text.encode())
            return subprocess.CompletedProcess(command, code)
        return run

    def test_owned_session_stop_preserves_command_exit_and_raw_console(self):
        with tempfile.TemporaryDirectory() as folder:
            session, metadata, recorder, output = self.finish_fixture(folder)
            with patch.object(perf, "sha256", return_value=perf.PRESENTMON_SHA256), \
                 patch.object(perf.subprocess, "run", side_effect=self.stop_cli()) as stop:
                perf.finish_presentmon(recorder, metadata, "pinned.exe", session, output)
            stop.assert_called_once()
            self.assertEqual(metadata["presentmon"]["exit_code"], 0)
            self.assertEqual(metadata["presentmon"]["session_stop"]["exit_code"], 0)
            self.assertTrue((output / "presentmon-stop-console.raw").is_file())
            self.assertNotIn("forced_stop", metadata["presentmon"])
            recorder.terminate.assert_not_called()

    def test_recorder_already_exited_or_abnormal_target_never_stops_session(self):
        for already_exited, target_code in ((0, 0), (1, 0), (None, 1)):
            with tempfile.TemporaryDirectory() as folder:
                session, metadata, recorder, output = self.finish_fixture(folder)
                recorder.poll.return_value = already_exited
                metadata["target_exit_code"] = target_code
                with patch.object(perf.subprocess, "run") as stop:
                    perf.finish_presentmon(recorder, metadata, "pinned.exe", session, output)
                stop.assert_not_called()

    def test_session_missing_race_requires_exact_error_and_clean_recorder_exit(self):
        for recorder_code, message, accepted in ((0, "error: no existing sessions found: ", True),
                (1, "error: no existing sessions found: ", False), (0, "error: failed to terminate: ", False)):
            with tempfile.TemporaryDirectory() as folder:
                session, metadata, recorder, output = self.finish_fixture(folder)
                recorder.poll.side_effect = [None, recorder_code]
                with patch.object(perf, "sha256", return_value=perf.PRESENTMON_SHA256), \
                     patch.object(perf.subprocess, "run", side_effect=self.stop_cli(7, message + session + "\n")):
                    perf.finish_presentmon(recorder, metadata, "pinned.exe", session, output)
                stop = metadata["presentmon"]["session_stop"]
                self.assertEqual(stop["recorder_already_exited_race"], accepted)
                self.assertEqual(bool(stop.get("failed")), not accepted)

    def test_stop_failure_or_recorder_timeout_remains_unacceptable(self):
        with tempfile.TemporaryDirectory() as folder:
            session, metadata, recorder, output = self.finish_fixture(folder)
            recorder.wait.side_effect = [subprocess.TimeoutExpired("recorder", 10), 1]
            with patch.object(perf, "sha256", return_value=perf.PRESENTMON_SHA256), \
                 patch.object(perf.subprocess, "run", side_effect=self.stop_cli(7, "error: failed stop\n")):
                perf.finish_presentmon(recorder, metadata, "pinned.exe", session, output)
            self.assertTrue(metadata["presentmon"]["forced_stop"])
            self.assertTrue(metadata["presentmon"]["session_stop"]["failed"])
            recorder.terminate.assert_called_once()
            (output / "capture.json").write_text(json.dumps(metadata))
            (output / "presentmon-console.raw").write_bytes(b"Started recording.\n")
            (output / "presentmon.csv").write_text("placeholder")
            self.assertFalse(perf.capture_quality(output)["raw_capture_complete"])

    def test_unowned_session_is_never_stopped(self):
        with tempfile.TemporaryDirectory() as folder:
            session, metadata, recorder, output = self.finish_fixture(folder)
            with patch.object(perf.subprocess, "run") as stop:
                with self.assertRaisesRegex(ValueError, "unowned"):
                    perf.finish_presentmon(recorder, metadata, "pinned.exe", "PresentMon", output)
            stop.assert_not_called()

    def test_exception_or_time_limit_cleanup_stops_only_owned_session_and_cannot_pass(self):
        for reason in (None, "time limit; target was not terminated"):
            with tempfile.TemporaryDirectory() as folder:
                session, metadata, recorder, output = self.finish_fixture(folder)
                metadata.pop("stop_reason")
                if reason:
                    metadata["stop_reason"] = reason
                with patch.object(perf, "sha256", return_value=perf.PRESENTMON_SHA256), \
                     patch.object(perf.subprocess, "run", side_effect=self.stop_cli()) as stop:
                    perf.finish_presentmon(recorder, metadata, "pinned.exe", session, output, cleanup=True)
                stop.assert_called_once()
                self.assertIn("cleanup after", metadata["presentmon"]["session_stop"]["purpose"])
                (output / "capture.json").write_text(json.dumps(metadata))
                (output / "presentmon-console.raw").write_bytes(b"Started recording.\n")
                (output / "presentmon.csv").write_text("placeholder")
                self.assertFalse(perf.capture_quality(output)["raw_capture_complete"])

    def test_stop_timeout_is_recorded_before_forced_recorder_cleanup(self):
        with tempfile.TemporaryDirectory() as folder:
            session, metadata, recorder, output = self.finish_fixture(folder)
            recorder.wait.side_effect = [subprocess.TimeoutExpired("recorder", 10), 1]
            with patch.object(perf, "sha256", return_value=perf.PRESENTMON_SHA256), \
                 patch.object(perf.subprocess, "run", side_effect=subprocess.TimeoutExpired("stop", 10)):
                perf.finish_presentmon(recorder, metadata, "pinned.exe", session, output, cleanup=True)
            self.assertTrue(metadata["presentmon"]["session_stop"]["failed"])
            self.assertTrue(metadata["presentmon"]["forced_stop"])

    def test_capture_exception_preserves_original_failure_and_closes_owned_session(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "capture"
            sampler = Mock(image=None, frequency=100)
            sampler.sample.side_effect = RuntimeError("original sampler failure")
            recorder = Mock()
            recorder.poll.side_effect = [None, None, 0]
            recorder.wait.return_value = 0
            args = SimpleNamespace(interval=.25, duration=10, output=output, pid=123, presentmon="pinned.exe")
            def stop_cli(command, **kwargs):
                self.assertEqual(command[-1], "--terminate_existing_session")
                kwargs["stdout"].write(b"stopped own session\n")
                return subprocess.CompletedProcess(command, 0)
            with patch.object(perf, "WindowsSampler", return_value=sampler), \
                 patch.object(perf, "sha256", return_value=perf.PRESENTMON_SHA256), \
                 patch.object(perf.subprocess, "Popen", return_value=recorder), \
                 patch.object(perf.subprocess, "run", side_effect=stop_cli) as stop:
                with self.assertRaisesRegex(RuntimeError, "original sampler failure"):
                    perf.capture(args)
            stop.assert_called_once()
            recorder.terminate.assert_not_called()
            metadata = json.loads((output / "capture.json").read_text())
            self.assertEqual(metadata["presentmon"]["session_stop"]["exit_code"], 0)
            self.assertNotIn("stop_reason", metadata)
    def make_csv(self, path, rows):
        with path.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)

    def frame(self, qpc, duration, pid="22", chain="0x1", displayed="16.67"):
        return dict(ProcessID=pid, SwapChainAddress=chain, CPUStartQPC=str(qpc),
                    FrameTime=str(duration), CPUBusy="NA", GPUTime="5.5",
                    DisplayedTime=displayed, PresentRuntime="DXGI", PresentMode="Composed: Flip")

    def song_probe(self, stamp, clock, samples, iterations):
        return (f"{stamp.strftime('%Y-%m-%d %H:%M:%S.%f')} I framerate_probe: window_ms=1000 "
                f"song_clock_samples={samples} song_clock_raw={clock} "
                f"total_iterations={iterations} total_present_calls={iterations}\n")

    def test_song_report_uses_same_clock_interval_for_process_and_gpu(self):
        with tempfile.TemporaryDirectory() as folder:
            capture = Path(folder)
            log = capture / "game.log"
            origin = datetime(2026, 11, 29, 12)
            log.write_text("".join(self.song_probe(origin + timedelta(seconds=i), 10000 + 1000*i, 60, 60*i)
                                   for i in range(4)), encoding="utf-8")
            frequency = 10_000_000
            rows = [dict(utc=(origin + timedelta(seconds=i/2)).astimezone(timezone.utc).isoformat(),
                         qpc=100_000_000 + i*frequency//2, creation_100ns=123, exit_100ns=0,
                         process_cpu_100ns=i*frequency//4, system_kernel_100ns=i*frequency,
                         system_user_100ns=i*frequency//2, system_idle_100ns=i*frequency,
                         working_set_bytes=20+i, private_bytes=40+i,
                         gpu_engine_running_100ns=json.dumps({"engtype_3D": i*frequency//8}),
                         gpu_sample_age_ns=0) for i in range(7)]
            self.make_csv(capture / "process.csv", rows)
            (capture / "capture.json").write_text(json.dumps({"pid": 22, "qpc_frequency": frequency,
                                                           "stop_reason": "process exited"}), encoding="utf-8")
            result = perf.analyze_song(capture, log, 10.25, 12.25)
            self.assertAlmostEqual(result["observed_seconds"], 2)
            self.assertAlmostEqual(result["process_cpu_seconds"], 1)
            self.assertAlmostEqual(result["process_cpu_ms_per_guest_draw"], 1000/120)
            self.assertAlmostEqual(result["gpu_engines"]["summed_engine_seconds"], .5)
            self.assertAlmostEqual(result["gpu_engines"]["summed_engine_ms_per_guest_draw"], 500/120)
            self.assertEqual(result["working_set_bytes_maximum"], 24)
            self.assertFalse(result["capture_quality"]["raw_capture_complete"])
            self.assertNotIn("presentmon", result)
            self.assertNotIn("gpu_timing", result)
            with_gpu = perf.analyze_song(capture, log, 10.25, 12.25, gpu_timing=True)
            self.assertEqual(with_gpu["gpu_timing"]["status"], "unavailable")
            frames = capture / "guest-frame-timing.csv"
            anchor = round(origin.timestamp() * 1e6)
            self.make_csv(frames, [dict(anchor_unix_us=anchor, anchor_steady_us=1_000_000,
                begin_us=1_000_000 + i*500_000, end_us=1_005_000 + i*500_000,
                begin_route="active_song", end_route="active_song", begin_attempt=7, end_attempt=7,
                event="draw") for i in range(7)])
            checkpoints = capture / "checkpoints.jsonl"
            checkpoints.write_text(
                '{"checkpoint":"active_gameplay","trace_us":1100000}\n'
                '{"checkpoint":"results","trace_us":3800000,"status":"passed","render_verified":true}\n',
                encoding="utf-8")
            full = perf.analyze_song(capture, log, 10.25, 12.25, guest_frames=frames,
                                     full_song_checkpoints=checkpoints)["full_song_route"]
            self.assertEqual(full["guest_frames"]["attempt"], 7)
            self.assertEqual(full["guest_frames"]["draw_count"], 5)
            self.assertAlmostEqual(full["observed_seconds"], 2.7, places=6)
            self.assertAlmostEqual(full["process_cpu_seconds"], 1.35, places=6)

            log.write_text("".join(self.song_probe(origin + timedelta(seconds=i), clock, 60, 60*i)
                                   for i, clock in enumerate((10000, 11000, 10500, 13000))), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "song or UTC clock did not advance"):
                perf.analyze_song(capture, log, 10.25, 12.25)
            report = perf.analyze_song(capture, log, 10.25, 12.25, guest_frames=frames,
                                       full_song_checkpoints=checkpoints)
            self.assertEqual(report["fixed_song_window"]["status"], "unavailable")
            self.assertEqual(report["fixed_song_window"]["song_seconds"], [10.25, 12.25])
            self.assertEqual(report["full_song_route"], full)

    def test_full_song_route_uses_guest_clock_and_requires_verified_results(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "checkpoints.jsonl"
            rows = [
                dict(checkpoint="active_gameplay", trace_us=2_500_000),
                dict(checkpoint="results", trace_us=8_000_000, status="passed", render_verified=True),
            ]
            anchor = dict(unix_us=1_000_000_000, steady_us=2_000_000)

            def write_rows():
                path.write_text("\n".join(json.dumps(row) for row in rows), encoding="utf-8")

            write_rows()
            route = perf.full_song_route_window(path, anchor)
            self.assertEqual((route["utc_begin"], route["utc_end"]), (1000.5, 1006.0))
            self.assertEqual(route["checkpoints_sha256"], perf.sha256(path))
            rows.insert(1, dict(checkpoint="pause", trace_us=5_000_000))
            write_rows()
            with self.assertRaisesRegex(ValueError, "uninterrupted"):
                perf.full_song_route_window(path, anchor)
            rows.pop(1)
            rows[-1]["render_verified"] = False
            write_rows()
            with self.assertRaisesRegex(ValueError, "verified Results"):
                perf.full_song_route_window(path, anchor)

    def test_song_window_rejects_ambiguous_attempts_and_stalled_clock(self):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            origin = datetime(2026, 11, 29, 12)
            def points(clocks):
                return "".join(self.song_probe(origin + timedelta(seconds=i), clock, samples, i*60)
                               for i, (clock, samples) in enumerate(clocks))
            log.write_text(points([(10000, 60), (11000, 60), (11000, 0), (10000, 60), (11000, 60)]),
                           encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "one song-clock attempt"):
                perf.select_song_window(log, 10.25, 10.75)
            log.write_text(points([(10000, 60), (10750, 60), (10750, 60), (11000, 60)]),
                           encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "did not advance"):
                perf.select_song_window(log, 10.25, 10.9)

            log.write_text(points([(5000, 60), (4000, 60), (10000, 60), (11000, 60),
                                   (12000, 60)]), encoding="utf-8")
            window = perf.select_song_window(log, 10.25, 11.75)
            self.assertAlmostEqual(window["utc_end"] - window["utc_begin"], 1.5)

    def test_gpu_engine_report_requires_stable_instances_and_monotonic_counters(self):
        rows = [{"qpc": 100 + i,
                 "gpu_engine_running_100ns": json.dumps(engines)} for i, engines in enumerate(
                    ({"3D": 100}, {"3D": 101, "Compute": 1}, {"3D": 102}))]
        self.assertIsNone(perf.analyze_gpu_engine_window(rows, 100, 102, 1000, 20))
        rows[1]["gpu_engine_running_100ns"] = json.dumps({"3D": 103})
        self.assertIsNone(perf.analyze_gpu_engine_window(rows, 100, 102, 1000, 20))

    def test_guest_frames_filter_other_attempts_and_boundary_spanning_draws(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "guest.csv"
            self.make_csv(path, [dict(anchor_unix_us=10_000_000, anchor_steady_us=2000,
                begin_us=a, end_us=b, event=event, begin_route="active_song", end_route="active_song",
                begin_attempt=attempt, end_attempt=attempt) for a, b, event, attempt in (
                    (2100, 3001, "draw", 1), (3100, 3350, "draw", 2), (3400, 3500, "swap", 2),
                    (3550, 3850, "draw", 2), (3900, 4020, "draw", 3))])
            result = perf.analyze_guest_frame_window(path, {"utc_begin": 10.001, "utc_end": 10.002})
            self.assertEqual((result["attempt"], result["draw_count"], result["swap_count"]), (2, 2, 1))
            self.assertAlmostEqual(result["draw_wall_ms"]["p95"], .3)
            self.assertAlmostEqual(result["draw_interval_ms"]["p95"], .45)

    def test_guest_song_cli_reports_guest_and_gpu_domains_without_sampler(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            log = root / "game.log"
            frames = root / "guest-frame-timing.csv"
            output = root / "report.json"
            start = datetime(2026, 11, 30, 12)
            log.write_text("".join(
                f"{(start + timedelta(seconds=i)).isoformat(sep=' ', timespec='milliseconds')} "
                f"I core framerate_probe: song_clock_samples=60 song_clock_raw={10000 + i * 1000} "
                f"total_iterations={60 * i} total_present_calls={60 * i}\n"
                for i in range(4)) + "gpu_timing_unavailable: backend=vulkan reason=queue_timestamps\n")
            self.make_csv(frames, [
                dict(anchor_unix_us=round(start.timestamp() * 1e6), anchor_steady_us=1000,
                     begin_us=1000 + offset, end_us=1000 + offset + duration,
                     begin_route="active_song", end_route="active_song",
                     begin_attempt=1, end_attempt=1, event=event)
                for event, offset, duration in (
                    ("draw", 0, 2000), ("draw", 1_000_000, 5000), ("swap", 1_004_000, 0),
                    ("draw", 1_017_000, 3000), ("swap", 1_019_000, 0), ("draw", 3_000_000, 2000))
            ])
            subprocess.run([sys.executable, str(TOOL), "guest-song", "--log", str(log),
                            "--guest-frames", str(frames), "--window", "11", "12",
                            "--gpu-timing", "--output", str(output)], check=True)
            report = json.loads(output.read_text())
            self.assertEqual(report["guest_draws_per_second"], 2)
            self.assertEqual(report["guest_swaps_per_second"], 2)
            self.assertEqual(report["guest_frames"]["swap_interval_ms"]["p99"], 15)
            self.assertEqual(report["display"]["status"], "unmeasured")
            self.assertEqual(report["gpu_timing"]["unavailable"], {"vulkan": "queue_timestamps"})

    def test_apple_display_counts_distinct_frames_and_reports_missing_observations(self):
        anchor = dict(unix_us=10_000_000, steady_us=1_000_000)
        window = dict(utc_begin=10.0, utc_end=10.1)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "display.csv"
            rows = [
                (0, 990_000, 0, 900_000_000),
                (100, 1_000_000, 0, 1_010_000_000),
                (100, 1_016_000, 0, 1_026_000_000),
                (101, 1_033_000, 1000001003, 1_044_000_000),
                (102, 1_049_000, 0, 0),
                (103, 1_064_000, 0, 1_073_000_000),
                (104, 1_065_000, 0, 1_073_000_000),
                (105, 1_080_000, -1000001004, 0),
                (106, 1_101_000, 0, 1_128_000_000),
            ]
            self.make_csv(path, [dict(present_id=i + 50, guest_swap=swap, submit_steady_us=submit,
                                      result=result, actual_present_ns=display)
                                 for i, (swap, submit, result, display) in enumerate(rows)])
            report = perf.analyze_apple_display_window(path, window, anchor)
            self.assertEqual(report["status"], "partial")
            self.assertTrue(report["bracketed"])
            self.assertEqual(report["overwritten_rows"], 49)
            self.assertEqual(report["successful_guest_presents"], 6)
            self.assertEqual(report["missing_display_times"], 1)
            self.assertEqual(report["ambiguous_display_times"], 1)
            self.assertEqual(report["displayed_guest_frames"], 3)
            self.assertEqual(report["repeated_guest_frames"], 1)
            self.assertEqual(report["distinct_guest_frames"], 2)
            self.assertEqual(report["distinct_guest_frames_per_second"], 20)
            self.assertEqual(report["distinct_guest_interval_ms"]["p99"], 34)
            self.assertEqual(report["distinct_guest_interval_ms"]["above_33_4_ms"], 1)
            self.assertNotIn("host_paint", report)

    def test_apple_display_reports_host_paint_even_without_native_timestamps(self):
        anchor = dict(unix_us=10_000_000, steady_us=1_000_000)
        window = dict(utc_begin=10.0, utc_end=10.1)
        rows = [
            dict(present_id=i, guest_swap=100 + i, submit_steady_us=timestamp, result=result,
                 actual_present_ns=0, fence_wait_us=0, acquire_us=i * 100,
                 record_us=1200, overlay_us=500 if i == 2 else 0, submit_us=200,
                 queue_present_us=300, drawable_width=1206, drawable_height=2622,
                 mailbox_width=330 if i < 3 else 412, mailbox_height=720 if i < 3 else 900,
                 overlays=int(i == 2))
            for i, (timestamp, result) in enumerate(
                ((990_000, 0), (1_000_000, 0), (1_030_000, 0), (1_060_000, 1000001003),
                 (1_080_000, -1000001004), (1_101_000, 0)), 1)
        ]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "display.csv"
            self.make_csv(path, rows)
            report = perf.analyze_apple_display_window(path, window, anchor)
            self.assertEqual(report["status"], "unavailable")
            host = report["host_paint"]
            self.assertEqual(host["stage_ms"]["acquire"]["median"], 0.3)
            self.assertEqual(host["stage_ms"]["queue_present"]["p99"], 0.3)
            self.assertEqual(host["stage_ms"]["overlay"]["median"], 0.5)
            self.assertEqual(host["overlay_presents"], 1)
            self.assertEqual(host["extents"], [
                dict(drawable=[1206, 2622], mailbox=[330, 720], presents=1),
                dict(drawable=[1206, 2622], mailbox=[412, 900], presents=2),
            ])
            rows[2]["acquire_us"] = -1
            self.make_csv(path, rows)
            with self.assertRaisesRegex(ValueError, "invalid host paint metrics"):
                perf.analyze_apple_display_window(path, window, anchor)

    def test_compare_native_orientations_matches_rotated_extent_and_reports_draw_bounds(self):
        with tempfile.TemporaryDirectory() as folder:
            def capture(orientation, width, height, duration):
                path = Path(folder) / f"{orientation}.log"
                path.write_text("".join(
                    f"2026-12-15 10:00:00.{frame}00 I gpu gpu_timing_frame: backend=vulkan "
                    f"frame={frame} first_submission={frame} last_submission={frame} "
                    f"width={width} height={height} scale_x=2 scale_y=2\n"
                    f"gpu_timing: backend=vulkan frame={frame} submission={frame} scope=submission "
                    f"begin_tick=0 end_tick=1 duration_ns={duration}\n"
                    f"gpu_timing: backend=vulkan frame={frame} submission={frame} scope=draw "
                    "begin_tick=0 end_tick=1 duration_ns=3000000\n"
                    f"gpu_timing_bounds: backend=vulkan frame={frame} uses=10 multisampled_uses=10 "
                    "compact_uses=0 physical_pixels=100 raster_bound_pixels=25\n"
                    for frame in range(1, 6)))
                return path, "2026-12-15T10:00:00.2", "2026-12-15T10:00:00.5"

            portrait = capture("portrait", 603, 1311, 20000000)
            landscape = capture("landscape", 1311, 603, 16000000)
            result = perf.compare_native_orientation_gpu(dict(portrait=portrait, landscape=landscape))
            self.assertEqual(result["status"], "complete")
            self.assertEqual(result["portrait_minus_landscape_gpu_median_ms"], 4)
            counts = result["orientations"]["portrait"]
            self.assertEqual(counts["draw_attachment_bounds"]["raster_fraction"], .25)
            self.assertEqual(counts["per_frame_scope_ms"]["draw"]["median"], 3)
            mismatched = capture("landscape-smaller", 1200, 600, 15000000)
            self.assertEqual(perf.compare_native_orientation_gpu(
                dict(portrait=portrait, landscape=mismatched))["status"], "unmatched")

    def test_native_gpu_timing_uses_guest_clock_and_sums_fenced_submissions(self):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            log.write_text(
                "gpu_timing_config: backend=vulkan timestamp_bits=32 period_ns=2.5 "
                "native_2x_attachments=0 skip_known_zero_stencil_transfers=1 swap_post_effect=0\n"
                "gpu_timing_frame: backend=vulkan frame=9 first_submission=119 last_submission=119 host_us=2999\n"
                "gpu_timing: backend=vulkan frame=10 submission=120 scope=submission "
                "begin_tick=4294967200 end_tick=2399904 duration_ns=6000000\n"
                "gpu_timing_frame: backend=vulkan frame=10 first_submission=120 last_submission=121 "
                "host_us=3000 swap=8 frontbuffer_addr=16384 width=960 height=540 scale_x=2 scale_y=2 "
                "draw_pass_starts=22 draw_entry_barrier_breaks=3\n"
                "gpu_timing_pm4: host_us=3100 swap=8 packets=120 dwords=480 draw_packets=40 "
                "issued_draws=32 copy_draws=4 indirect_packets=18 wait_packets=3 indices_bytes=1024 "
                "width=960 height=540\n"
                "gpu_timing_frame: backend=vulkan frame=11 first_submission=122 last_submission=122 host_us=4000\n"
                "gpu_timing: backend=vulkan frame=10 submission=120 scope=attachment "
                "begin_tick=10 end_tick=600010 duration_ns=1500000\n"
                "gpu_timing: backend=vulkan frame=10 submission=120 scope=draw "
                "begin_tick=600010 end_tick=1400010 duration_ns=2000000\n"
                "gpu_timing: backend=vulkan frame=10 submission=121 scope=resolve "
                "begin_tick=600 end_tick=800600 duration_ns=2000000\n"
                "gpu_timing: backend=vulkan frame=10 submission=121 scope=submission "
                "begin_tick=500 end_tick=1600500 duration_ns=4000000\n"
                "gpu_timing: backend=vulkan frame=11 submission=122 scope=submission "
                "begin_tick=2000 end_tick=1002000 duration_ns=2500000\n", encoding="utf-8")
            report = perf.analyze_gpu_timing_window(
                log, {"utc_begin": 10.001, "utc_end": 10.002},
                {"clock_anchor": {"unix_us": 10_000_000, "steady_us": 2000}, "attempt": 4})
        self.assertEqual(report["status"], "complete")
        self.assertEqual(report["guest_attempt"], 4)
        self.assertEqual(report["configuration"]["vulkan"], dict(timestamp_bits=32, period_ns=2.5,
            native_2x_attachments=0, skip_known_zero_stencil_transfers=1, swap_post_effect=0))
        backend = report["backends"]["vulkan"]
        self.assertTrue(backend["marker_window_bracketed"])
        self.assertEqual(backend["complete_frames"], 1)
        self.assertEqual(backend["frame_gpu_ms"]["median"], 10)
        self.assertEqual(backend["frame_budget_counts"]["60"]["within_budget"], 1)
        self.assertEqual(backend["scopes_ms"]["submission"]["samples"], 2)
        self.assertEqual(backend["scopes_ms"]["resolve"]["p95"], 2)
        self.assertEqual(backend["scopes_ms"]["present"]["samples"], 0)
        self.assertEqual(backend["scopes_ms"]["draw"]["median"], 2)
        self.assertEqual(backend["pm4_linked_frames"], 1)
        self.assertEqual(backend["draw_passes"], dict(samples=1, draw_pass_starts=22, draw_entry_barrier_breaks=3))
        self.assertNotIn("draw_pass_exits", backend)
        receipt, = backend["frame_receipts"]
        self.assertEqual((receipt["frame"], receipt["frontbuffer_addr"], receipt["scale_y"]), (10, 16384, 2))
        self.assertEqual(receipt["scope_sum_ms"], {"attachment": 1.5, "draw": 2.0, "resolve": 2.0})
        self.assertEqual(report["pm4"]["totals"]["issued_draws"], 32)
        self.assertEqual(backend["attachment_work"]["status"], "unavailable")

    def test_draw_pass_exit_counters_preserve_zeros_and_legacy_samples(self):
        def frame(number, counters):
            return (f"gpu_timing_frame: backend=vulkan frame={number} first_submission={number} "
                    f"last_submission={number} host_us={3000 + number} {counters}\n")

        complete = ("draw_pass_end_shared_upload=4 draw_pass_end_draw_barrier=1 "
                    "draw_pass_end_draw_target=2 draw_pass_end_attachment=3 "
                    "draw_pass_end_texture=0 draw_pass_end_submission=1 draw_pass_end_other=0")
        zeros = " ".join(f"{word.split('=')[0]}=0" for word in complete.split())
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            log.write_text(
                frame(1, "draw_pass_starts=5 draw_entry_barrier_breaks=0")
                + frame(2, "draw_pass_starts=12 draw_entry_barrier_breaks=2 " + complete)
                + frame(3, zeros)
                + frame(4, "draw_pass_end_shared_upload=99"), encoding="utf-8")
            report = perf.analyze_gpu_timing_window(log, {"utc_begin": 10.001, "utc_end": 10.002},
                {"clock_anchor": {"unix_us": 10_000_000, "steady_us": 2000}})

        backend = report["backends"]["vulkan"]
        self.assertEqual(backend["draw_passes"], dict(samples=2, draw_pass_starts=17, draw_entry_barrier_breaks=2))
        self.assertEqual(backend["draw_pass_exits"], dict(samples=2, draw_pass_end_shared_upload=4,
            draw_pass_end_draw_barrier=1, draw_pass_end_draw_target=2, draw_pass_end_attachment=3,
            draw_pass_end_texture=0, draw_pass_end_submission=1, draw_pass_end_other=0))
        self.assertEqual(backend["frame_receipts"][2]["draw_pass_end_shared_upload"], 0)

    def test_snapshot_deltas_use_only_monotonic_samples_inside_the_window(self):
        stamp = datetime(2026, 11, 30, 12)

        def row(second, reused, uploaded):
            when = (stamp + timedelta(seconds=second)).isoformat(sep=" ", timespec="milliseconds")
            return (f"{when} shared_memory_snapshots: capacity_bytes=67108864 "
                    f"reused_pages={reused} uploaded_pages={uploaded}\n")

        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            window = {"utc_begin": stamp.timestamp() + 5, "utc_end": stamp.timestamp() + 30}
            samples = row(0, 1, 1) + row(10, 1000, 100) + row(20, 9000, 200)
            log.write_text(samples + row(30, 15000, 300), encoding="utf-8")
            report = perf.analyze_gpu_timing_window(log, window)["upload_snapshots"]
            self.assertEqual((report["status"], report["samples"], report["backend"]), ("sampled", 2, "vulkan"))
            self.assertEqual(report["delta"], {"reused_pages": 8000, "uploaded_pages": 100})

            log.write_text(samples + row(25, 2, 300), encoding="utf-8")
            report = perf.analyze_gpu_timing_window(log, window)["upload_snapshots"]
            self.assertEqual(report["status"], "invalid")
            self.assertNotIn("delta", report)

    def test_tagged_upload_snapshot_controls_and_counter_validation(self):
        stamp = datetime(2026, 11, 30, 12)
        window = {"utc_begin": stamp.timestamp(), "utc_end": stamp.timestamp() + 30}

        def row(second, backend, capacity, reused, uploaded):
            when = (stamp + timedelta(seconds=second)).isoformat(sep=" ", timespec="milliseconds")
            return (f"{when} shared_memory_snapshots: backend={backend} capacity_bytes={capacity} "
                    f"reused_pages={reused} uploaded_pages={uploaded}\n")

        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            control = row(10, "d3d12", 0, 0, 100)
            log.write_text(control + row(20, "d3d12", 0, 0, 210), encoding="utf-8")
            report = perf.analyze_gpu_timing_window(log, window)["upload_snapshots"]
            self.assertEqual((report["status"], report["backend"], report["capacity_bytes"]),
                             ("sampled", "d3d12", 0))
            self.assertEqual(report["delta"], {"reused_pages": 0, "uploaded_pages": 110})

            for changed in (row(20, "d3d12", 0, 0, 99), row(20, "d3d12", 0, 1, 210),
                            row(20, "d3d12", 33554432, 0, 210), row(20, "vulkan", 0, 0, 210)):
                with self.subTest(changed=changed):
                    log.write_text(control + changed, encoding="utf-8")
                    report = perf.analyze_gpu_timing_window(log, window)["upload_snapshots"]
                    self.assertEqual(report["status"], "invalid")
                    self.assertNotIn("delta", report)

    def test_attachment_work_joins_fenced_spans_without_double_counting_owner_time(self):
        frame = "gpu_timing_frame: backend=vulkan frame=10 first_submission=120 last_submission=120 host_us=3000"
        query = "gpu_timing: backend=vulkan frame=10 submission=120 begin_tick=10 end_tick=100"
        owner = "gpu_timing_attachment: backend=vulkan frame=10 submission=120"
        work = ("pitch_tiles=12 guest_samples=1 prefix_copy_bytes=0 depth_snapshot_bytes=0 "
                "transfer_draws=1 stencil_draws=0 pass_starts=1 pass_pixels=480")
        rows = [
            frame,
            f"{query} scope=submission duration_ns=10000000 span=0 owners=0",
            f"{query} scope=attachment duration_ns=3000000 span=1 owners=2",
            f"{owner} span=1 owners=2 slot=0 base_tiles=10 depth=0 format=0 transfer_bytes=80 clear_bytes=0 {work}",
            f"{owner} span=1 owners=2 slot=1 base_tiles=30 depth=1 format=1 transfer_bytes=64 clear_bytes=160 "
            f"stencil_zero_transfer_bytes=64 {work}",
            f"{query} scope=attachment duration_ns=1000000 span=2 owners=1",
            f"{owner} span=2 owners=1 slot=0 base_tiles=10 depth=0 format=0 transfer_bytes=40 clear_bytes=0 {work}",
        ]
        window = {"utc_begin": 10.001, "utc_end": 10.0015}
        guest = {"clock_anchor": {"unix_us": 10_000_000, "steady_us": 2000}}
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            log.write_text("\n".join(rows), encoding="utf-8")
            result = perf.analyze_gpu_timing_window(log, window, guest)
            coverage = result["backends"]["vulkan"]["attachment_work"]
            self.assertEqual(coverage["status"], "observed")
            self.assertEqual(coverage["attributed_spans"], 2)
            self.assertEqual(coverage["multi_owner_span_ms"]["median"], 3)
            color, depth = coverage["by_owner"]
            self.assertEqual((color["transfer_bytes"], color["pass_starts"], color["pass_pixels"]), (120, 2, 960))
            self.assertEqual(color["single_owner_span_ms"]["median"], 1)
            self.assertEqual(depth["clear_bytes"], 160)
            self.assertEqual(depth["stencil_zero_transfer_bytes"], 64)
            self.assertNotIn("stencil_zero_transfer_bytes", color)
            self.assertEqual(depth["single_owner_span_ms"]["samples"], 0)

            log.write_text("\n".join(rows[:-1] + [rows[4]]), encoding="utf-8")
            result = perf.analyze_gpu_timing_window(log, window, guest)
            coverage = result["backends"]["vulkan"]["attachment_work"]
            self.assertEqual(result["malformed_records"], 1)
            self.assertEqual(coverage["status"], "partial")
            self.assertEqual(coverage["rejected_batches"], 2)
            self.assertEqual(coverage["by_owner"], [])

    def test_pm4_draw_inventory_uses_the_correct_initiator_and_frame(self):
        def packet(opcode, offset, payload, predicated=False):
            word = (3 << 30) | ((len(payload) - 1) << 16) | (opcode << 8) | predicated
            return pm4.PACKET.pack(1, 0x1000, offset, word, len(payload)) + b"".join(
                value.to_bytes(4, "big") for value in payload)

        auto_rect = 8 | (2 << 6) | (3 << 16)
        dma_triangle = 4 | (1 << 11) | (9 << 16)
        packets = (packet(0x22, 0, [0x1234, auto_rect]) +
                   packet(0x36, 12, [auto_rect]) +
                   packet(0x64, 20, [0]) +
                   packet(0x22, 28, [0x5678, dma_triangle], predicated=True) +
                   packet(0x61, 40, [4]) +
                   packet(0x51, 48, [4, 0]) +
                   packet(0x22, 60, [0x5678, dma_triangle], predicated=True) +
                   packet(0x22, 72, [0]) +
                   packet(0x64, 80, [0]))
        header = pm4.HEADER.pack(b"RXPM4V1\0", 50, 0, 2, 2, 0, pm4.REGISTER_COUNT, len(packets),
                                 0, 0, 0, 0)
        with tempfile.TemporaryDirectory() as folder:
            capture = Path(folder) / "commands.pm4"
            capture.write_bytes(header + bytes(pm4.REGISTER_COUNT * 4) + packets)
            result = pm4.analyze(capture)
        self.assertTrue(result["complete"])
        inventory = result["draw_inventory"]
        self.assertEqual((inventory["packets"], inventory["missing_initiators"]), (4, 1))
        rectangle, triangle = inventory["shapes"]
        self.assertEqual(inventory["three_vertex_auto_index_packets"], 2)
        self.assertEqual([seed["opcode"] for seed in inventory["three_vertex_auto_index_locations"]],
                         [0x22, 0x36])
        self.assertEqual(inventory["omitted_three_vertex_locations"], 0)
        self.assertEqual(rectangle["packets"], 2)
        self.assertEqual(rectangle["first_packet"], dict(swap=50, stream="indirect", address=0x1000, offset=0))
        self.assertEqual(triangle["first_packet"]["swap"], 51)
        self.assertEqual(triangle["index_bits"], 32)
        self.assertTrue(triangle["predicated"])
        self.assertEqual((triangle["packets"], triangle["bin_allowed_packets"]), (2, 1))

    def test_pm4_surface_inventory_preserves_binding_sources_across_draws_and_swaps(self):
        def record(word, offset, payload):
            return pm4.PACKET.pack(1, 0x1000, offset, word, len(payload)) + b"".join(
                value.to_bytes(4, "big") for value in payload)

        def type3(opcode, offset, *payload, predicated=False):
            return record((3 << 30) | ((len(payload) - 1) << 16) | (opcode << 8) | predicated,
                          offset, payload)

        auto_rect = 8 | (2 << 6) | (3 << 16)
        packets = (
            type3(0x36, 0, auto_rect) +
            type3(0x2d, 8, 4 << 16, (2 << 16) | 480, predicated=True) +
            type3(0x36, 20, auto_rect) +
            type3(0x2d, 28, 4 << 16, (2 << 16) | 480) +
            type3(0x36, 40, auto_rect) +
            type3(0x2f, 48, 0, (4 << 16) | 2, 1) +
            type3(0x36, 64, auto_rect) +
            record((1 << 16) | 0x8000 | 0x2000, 72, [0, (1 << 16) | 480]) +
            type3(0x55, 84, 0x2002, 0x10668) +
            type3(0x36, 96, auto_rect) +
            type3(0x64, 104, 0) +
            type3(0x45, 112, 0x13, 0, 0, 0, 0x2208, 6) +
            type3(0x36, 140, auto_rect) +
            type3(0x56, 148, 0x2208, 6) +
            type3(0x36, 160, auto_rect) +
            type3(0x64, 168, 0)
        )
        registers = bytearray(pm4.REGISTER_COUNT * 4)
        for index, value in [(0x2000, 960), (0x2001, 1232), (0x2002, 0x10668), (0x2208, 4)]:
            registers[index * 4:(index + 1) * 4] = value.to_bytes(4, "little")
        header = pm4.HEADER.pack(b"RXPM4V1\0", 50, 0, 2, 2, 0, pm4.REGISTER_COUNT, len(packets),
                                 0, 0, 0, 0)
        with tempfile.TemporaryDirectory() as folder:
            capture = Path(folder) / "commands.pm4"
            capture.write_bytes(header + registers + packets)
            result = pm4.analyze(capture)

        inventory = result["surface_inventory"]
        states = inventory["states"]
        self.assertEqual([(s["swap"], s["offset"], s["pitch_pixels"], s["guest_samples"],
                           s["color_base_tiles"], s["depth_base_tiles"], s["mode"]) for s in states],
                         [(50, 0, 960, 1, 1232, 1640, 4), (50, 40, 480, 4, 1232, 1640, 4),
                          (50, 64, 480, 4, 1232, None, 4), (50, 96, 480, 2, 1232, 1640, 4),
                          (51, 140, 480, 2, 1232, 1640, None)])
        self.assertEqual(states[0]["registers"], inventory["initial_register_state"]["registers"])
        self.assertEqual(states[2]["registers"]["depth_info"], dict(value=None, source="unknown"))
        self.assertEqual(states[3]["registers"]["depth_info"], dict(value=0x10668, source="packet"))
        self.assertEqual(states[4]["registers"]["color_info"], dict(value=1232, source="snapshot"))
        seeds = result["draw_inventory"]["three_vertex_auto_index_locations"]
        self.assertEqual(seeds[-1]["surface_state"]["mode"], 6)

    def test_native_gpu_timing_exposes_missing_duplicate_and_dropped_queries(self):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "game.log"
            origin = datetime(2026, 11, 30, 12)
            stamp = origin.strftime("%Y-%m-%d %H:%M:%S.%f")
            instant = origin.timestamp()
            log.write_text(
                "gpu_timing_config: backend=d3d12 timestamp_bits=64 frequency_hz=1000000\n"
                f"{stamp} gpu_timing_frame: backend=d3d12 frame=10 first_submission=120 last_submission=121\n"
                f"{stamp} gpu_timing_frame: backend=d3d12 frame=12 first_submission=123 last_submission=123\n"
                "gpu_timing: backend=d3d12 frame=10 submission=120 scope=submission "
                "begin_tick=10 end_tick=20 duration_ns=10000\n"
                "gpu_timing: backend=d3d12 frame=12 submission=123 scope=submission "
                "begin_tick=30 end_tick=40 duration_ns=10000\n"
                "gpu_timing: backend=d3d12 frame=12 submission=123 scope=submission "
                "begin_tick=34 end_tick=40 duration_ns=6000\n"
                "gpu_timing_dropped: backend=d3d12 frame=10 submission=121 scope=submission count=1\n"
                "gpu_timing_dropped: backend=d3d12 frame=10 submission=120 scope=present count=2\n"
                "gpu_timing: backend=d3d12 frame=12 submission=123 scope=resolve "
                "begin_tick=1 end_tick=2 duration_ns=-1000\n", encoding="utf-8")
            report = perf.analyze_gpu_timing_window(log, {"utc_begin": instant - 1, "utc_end": instant + 1})
        self.assertEqual(report["status"], "partial")
        self.assertEqual(report["malformed_records"], 1)
        backend = report["backends"]["d3d12"]
        self.assertFalse(backend["marker_window_bracketed"])
        self.assertEqual(backend["incomplete_frames"], 2)
        self.assertEqual(backend["missing_frame_markers"], 1)
        self.assertEqual(backend["missing_submissions"], 1)
        self.assertEqual(backend["frames_with_duplicate_submissions"], 1)
        self.assertEqual(backend["dropped_spans"], {"submission": 1, "present": 2})
        self.assertIsNone(backend["frame_gpu_ms"]["median"])

    def test_thread_cpu_prorates_boundaries_without_reused_thread_ids(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "threads.ndjson"

            def thread(tid, creation, name, cpu):
                return dict(tid=tid, creation_100ns=creation, name=name, user_100ns=cpu, kernel_100ns=0)

            rows = [dict(pid=22, process_creation_100ns=1000, qpc=100 + i*100,
                         sample_duration_ns=100000, unreadable_threads=0, threads=[
                             thread(10, 1000, "Main XThread (00000000)", i*10000000),
                             thread(11, 1111, None, i*2000000),
                             thread(15, 1222, "Audio Worker", 100000000) if i == 0 else
                             thread(15, 1333, "D3D12 Prep Pipelines", (i-1)*5000000)])
                    for i in range(3)]
            path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
            window = {"qpc_begin": 150, "qpc_end": 275}
            result = perf.analyze_thread_cpu_window(path, 22, 1000, window, 100, 2.1)
            with self.assertRaisesRegex(ValueError, "captured process instance"):
                perf.analyze_thread_cpu_window(path, 22, 999, window, 100, 2.1)
        self.assertEqual(result["status"], "partial")
        self.assertEqual(result["thread_appearances"], 1)
        self.assertEqual(result["thread_disappearances"], 1)
        self.assertAlmostEqual(result["covered_seconds"], 1.25)
        self.assertAlmostEqual(result["by_role"]["guest_main"]["cpu_seconds"], 1.25)
        self.assertAlmostEqual(result["by_role"]["shader_compile"]["cpu_seconds"], .375)
        self.assertAlmostEqual(result["by_role"]["unattributed"]["cpu_seconds"], .25)
        self.assertAlmostEqual(result["process_minus_observed_cpu_seconds"], .225)
        self.assertIn("audio", result["unobserved_roles"])
        self.assertNotIn(1222, {row["creation_100ns"] for row in result["threads"]})
        self.assertEqual(result["threads"][0]["name_source"], "GetThreadDescription")

    def test_thread_role_names_use_sourced_sdk_and_sdl_formats(self):
        for name, role in (
                ("GPU Commands (00000000)", "gpu_commands"), ("GPU VSync", "gpu_vsync"),
                ("Main XThread (00000000)", "guest_main"), ("XThread3CFC (F8000090)", "guest_worker"),
                ("Audio Worker (00000000)", "audio"), ("XMA Decoder", "audio"),
                ("SDLAudioP19", "audio"), ("SDLAudioC20", "audio"), ("SDLWASAPIMgmt", "audio"),
                ("Vulkan Storage writer", "io"), ("Vulkan Prep Pipelines", "shader_compile"),
                ("Kernel Dispatch (00000000)", "kernel_dispatch"),
                ("GPU Commands (invalid)", "unattributed"), ("XThreadSomething", "unattributed"),
                ("SDLAudioPrototype", "unattributed"), (None, "unattributed")):
            with self.subTest(name=name):
                self.assertEqual(perf.describe_thread_role(name), role)

    def test_nearest_rank_uses_full_selected_rows_and_retains_not_displayed(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "present.csv"
            rows = [self.frame(n, n, displayed="NA" if n == 99 else "16.67") for n in range(1, 101)]
            self.make_csv(path, rows)
            result = perf.analyze_presentmon(path, qpc_begin=1, qpc_end=101)
            metric = result["metrics_ms"]["FrameTime"]
            self.assertEqual((metric["median"], metric["p95"], metric["p99"]), (50, 95, 99))
            self.assertEqual(result["selected_rows"], 100)
            self.assertEqual(result["not_displayed_rows"], 1)
            self.assertEqual(result["budget_misses"], 84)
            self.assertEqual(result["stalls"], {"50": 51, "100": 1, "250": 0})
            self.assertEqual(result["metrics_ms"]["CPUBusy"]["samples"], 0)
            self.assertIsNone(result["metrics_ms"]["CPUBusy"]["p99"])

    def test_mixed_processes_or_swapchains_require_selection(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "present.csv"
            self.make_csv(path, [self.frame(1, 500, "21"), self.frame(2, 16),
                                 self.frame(3, 18, chain="0x2"), self.frame(4, 20)])
            with self.assertRaisesRegex(ValueError, "--pid"):
                perf.analyze_presentmon(path)
            with self.assertRaisesRegex(ValueError, "--swapchain"):
                perf.analyze_presentmon(path, pid=22)
            result = perf.analyze_presentmon(path, 22, "0x1", 2, 4)
            self.assertEqual(result["selected_rows"], 1)
            self.assertEqual(result["metrics_ms"]["FrameTime"]["median"], 16)
            with self.assertRaisesRegex(ValueError, "increasing"):
                perf.analyze_presentmon(path, 22, "0x1", 5, 4)
            with self.assertRaisesRegex(ValueError, "no frames"):
                perf.analyze_presentmon(path, 22, "0x1", 5, 6)

    def test_wrong_schema_and_missing_frame_values_fail_or_remain_unknown(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "present.csv"
            self.make_csv(path, [dict(ProcessID="22", MsBetweenPresents="16")])
            with self.assertRaisesRegex(ValueError, "v2_metrics"):
                perf.analyze_presentmon(path)
            self.make_csv(path, [self.frame(1, "NA"), self.frame(2, "nan"), self.frame(3, 16.70)])
            result = perf.analyze_presentmon(path)
            self.assertEqual(result["invalid_frame_time_rows"], 2)
            self.assertEqual(result["budget_misses"], 0)  # 0.05 ms declared tolerance
            self.assertEqual(result["metrics_ms"]["FrameTime"]["samples"], 1)

    def test_cpu_units_system_idle_and_os_peak_are_distinct(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "process.csv"
            def row(t, cpu, idle, kernel, user, working, peak):
                return dict(monotonic_ns=t, process_cpu_100ns=cpu, creation_100ns=7,
                            exit_100ns=0, system_idle_100ns=idle, system_kernel_100ns=kernel,
                            system_user_100ns=user, working_set_bytes=working,
                            private_bytes=working * 2, peak_working_set_bytes=peak,
                            peak_commit_bytes=peak * 2)
            self.make_csv(path, [row(1_000_000_000, 30_000_000, 100, 200, 100, 10, 100),
                                 row(3_000_000_000, 40_000_000, 150, 300, 200, 20, 100)])
            result = perf.analyze_process(path)
            self.assertEqual(result["process_cpu_observed_seconds"], 1)
            self.assertEqual(result["process_cpu_lifetime_seconds"], 4)
            self.assertEqual(result["process_cpu_core_percent"], 50)
            self.assertEqual(result["host_busy_percent_mean"], 75)
            self.assertEqual(result["working_set_bytes_maximum"], 20)
            self.assertEqual(result["peak_working_set_bytes_maximum"], 100)

    def test_schedule_alternates_builds_and_seeds_warm_only_from_same_build(self):
        result = perf.schedule(5, ["d3d12", "vulkan"])
        self.assertEqual(len(result["runs"]), 40)
        self.assertEqual([r["build"] for r in result["runs"][:8]],
                         ["baseline", "baseline", "upgraded", "upgraded",
                          "upgraded", "upgraded", "baseline", "baseline"])
        for row in result["runs"]:
            self.assertEqual(row["status"], "pending")
            if row["cache_state"] == "warm":
                cold = next(r for r in result["runs"] if r["name"] == row["warm_from"])
                self.assertEqual((cold["backend"], cold["build"], cold["pair"]),
                                 (row["backend"], row["build"], row["pair"]))
        with self.assertRaisesRegex(ValueError, "five"):
            perf.schedule(4, ["d3d12"])

    def test_etw_lost_events_or_missing_frame_csv_prevent_acceptance(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "capture.json").write_text(json.dumps(dict(stop_reason="process exited",
                presentmon=dict(exit_code=0))), encoding="utf-8")
            (root / "presentmon-console.raw").write_bytes("warning: 12 ETW events were lost.\n".encode("utf-16"))
            quality = perf.capture_quality(root)
            self.assertFalse(quality["raw_capture_complete"])
            self.assertEqual(len(quality["acceptance_issues"]), 2)
            self.assertIn("lost ETW", quality["acceptance_issues"][0])
            (root / "presentmon-console.raw").write_bytes("Started recording.\nStopped recording.\n".encode())
            (root / "presentmon.csv").write_text("placeholder", encoding="utf-8")
            self.assertTrue(perf.capture_quality(root)["raw_capture_complete"])
            (root / "presentmon-console.raw").write_bytes(b"warning: 2 ETW buffers were lost.\n")
            self.assertFalse(perf.capture_quality(root)["raw_capture_complete"])

    def test_trace_summary_is_cumulative_and_audio_records_are_not_summed(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "game.log"
            path.write_text("\n".join([
                "shader_trace: summary snapshot=1 phase=active_song event=gpu_frame count=20 suppressed=0",
                "shader_trace: summary snapshot=2 phase=active_song event=gpu_frame count=50 suppressed=0",
                "Audio starvation: 3 missing frame(s) (16 ms)",
                "Audio starvation: 5 missing frame(s) (26 ms)",
                "Audio queue totals: 100 submitted, 5 starved frame(s)",
                "Audio device largest callback gap 7.2 ms",
                "framerate_probe: window_ms=1000 guest_iterations=60 guest_present_calls=60",
            ]), encoding="utf-8")
            result = perf.analyze_logs(path)
            self.assertEqual(result["trace"]["latest_cumulative_counters"]["active_song/gpu_frame"]["count"], "50")
            self.assertEqual(len(result["audio_records"]), 4)
            self.assertEqual(len(result["framerate_windows"]), 1)
            self.assertNotIn("p99", result)

    @unittest.skipUnless(sys.platform == "win32", "native Windows API sampler")
    def test_attach_sampler_observes_exit_and_preserves_raw_identity(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "capture"
            child = subprocess.Popen([sys.executable, "-c", "import time; p=bytearray(1048576); time.sleep(.6)"])
            try:
                run = subprocess.run([sys.executable, str(TOOL), "capture", "--pid", str(child.pid),
                                      "--thread-cpu",
                                      "--interval", ".05", "--duration", "3", "--output", str(output)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 0, run.stderr)
                metadata = json.loads((output / "capture.json").read_text())
                self.assertEqual(metadata["stop_reason"], "process exited")
                self.assertGreater(metadata["qpc_frequency"], 0)
                result = perf.analyze_process(output / "process.csv")
                self.assertTrue(result["process_exited"])
                self.assertGreater(result["samples"], 2)
                rows = [json.loads(line) for line in (output / "threads.ndjson").read_text().splitlines()]
                self.assertEqual(metadata["thread_cpu"]["sample_rows"], len(rows))
                self.assertTrue(any(row["threads"] for row in rows), rows)
                self.assertEqual({row["pid"] for row in rows}, {child.pid})
                self.assertGreater(result["peak_working_set_bytes_maximum"], 0)
            finally:
                child.wait(timeout=5)


if __name__ == "__main__":
    unittest.main()
