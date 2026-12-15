"""Windows performance capture and cross-platform guest timing analysis.

Raw samples, PresentMon CSV and tool identities remain beside each report.
The guest-song command reads existing game logs and frame receipts. Guest draw
and swap intervals measure guest work. Display intervals require a native
display capture. Use schedule to create an alternating cold/warm run inventory.
"""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
import csv
import ctypes as C
from ctypes import wintypes as W
from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import uuid

PRESENTMON_SHA256 = "364e5d98d4d134bd54dd25c22ed2ca2f4883f8bc3ed6502bee0c151e3436d30c"
PRESENTMON_SOURCE = "https://github.com/GameTechDev/PresentMon/releases/tag/v2.3.1"
LOG_TIMESTAMP = re.compile(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+")
GPU_TIMING_RECORD = re.compile(
    r"\b(gpu_timing(?:_frame|_dropped|_config|_unavailable|_pm4|_attachment|_bounds)?|shared_memory_snapshots):\s+")
GPU_TIMING_MARKERS = ("gpu_timing_frame", "gpu_timing_config", "gpu_timing_unavailable", "gpu_timing_pm4",
                      "shared_memory_snapshots")
GPU_TIMING_SCOPES = ("submission", "resolve", "attachment", "present", "draw")
SNAPSHOT_PAGE_COUNTERS = ("reused_pages", "uploaded_pages")
ATTACHMENT_OWNER_FIELDS = ("base_tiles", "pitch_tiles", "format", "guest_samples", "depth")
ATTACHMENT_WORK_FIELDS = ("transfer_bytes", "clear_bytes", "depth_snapshot_bytes", "prefix_copy_bytes",
                          "transfer_draws", "stencil_draws", "pass_starts", "pass_pixels")
DRAW_ATTACHMENT_BOUNDS_FIELDS = ("uses", "multisampled_uses", "compact_uses",
                                 "physical_pixels", "raster_bound_pixels")
DRAW_PASS_COUNTERS = ("draw_pass_starts", "draw_entry_barrier_breaks")
DRAW_PASS_EXIT_COUNTERS = ("draw_pass_end_shared_upload", "draw_pass_end_draw_barrier",
                           "draw_pass_end_draw_target", "draw_pass_end_attachment",
                           "draw_pass_end_texture", "draw_pass_end_submission", "draw_pass_end_other")
GPU_TIMING_PM4_COUNTERS = ("packets", "dwords", "draw_packets", "issued_draws", "copy_draws",
                           "indirect_packets", "wait_packets", "indices_bytes")
THREAD_CPU_INTERVAL_SECONDS = 1
THREAD_ROLES = {
    "main xthread": "guest_main",
    "gpu commands": "gpu_commands",
    "gpu vsync": "gpu_vsync",
    "audio worker": "audio",
    "xma decoder": "audio",
    "sdlwasapimgmt": "audio",
    "shader translation": "shader_compile",
    "vulkan pipelines": "shader_compile",
    "vulkan prep pipelines": "shader_compile",
    "d3d12 pipelines": "shader_compile",
    "d3d12 prep pipelines": "shader_compile",
    "vulkan storage writer": "io",
    "kernel dispatch": "kernel_dispatch",
}
SDK_THREAD_HANDLE_SUFFIX = re.compile(r" \([0-9a-f]{8}\)$")
SDK_GUEST_WORKER_NAME = re.compile(r"xthread[0-9a-f]{4,8}")
SDL_AUDIO_THREAD_NAME = re.compile(r"sdlaudio[cp][0-9]+")


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def write_json(path, value):
    with Path(path).open("x", encoding="utf-8") as stream:
        json.dump(value, stream, indent=2, allow_nan=False)
        stream.write("\n")


def utc_now():
    return datetime.now(timezone.utc).isoformat()


class MemoryCounters(C.Structure):
    _fields_ = [("cb", W.DWORD), ("PageFaultCount", W.DWORD)] + [
        (name, C.c_size_t) for name in (
            "PeakWorkingSetSize", "WorkingSetSize", "QuotaPeakPagedPoolUsage",
            "QuotaPagedPoolUsage", "QuotaPeakNonPagedPoolUsage", "QuotaNonPagedPoolUsage",
            "PagefileUsage", "PeakPagefileUsage", "PrivateUsage")]


def filetime(value):
    return (value.dwHighDateTime << 32) | value.dwLowDateTime


class RawGpuCounter(C.Structure):
    _fields_ = [("status", W.DWORD), ("timestamp", W.FILETIME),
                ("first", C.c_longlong), ("second", C.c_longlong), ("multiplicity", W.DWORD)]


class RawGpuInstance(C.Structure):
    _fields_ = [("name", W.LPWSTR), ("value", RawGpuCounter)]


class GpuEngineSampler:
    """Windows GPU engine running-time counters for one process, without ETW."""

    def __init__(self, pid):
        self.api = C.WinDLL("pdh", use_last_error=True)
        signatures = {
            "PdhOpenQueryW": [W.LPCWSTR, C.c_size_t, C.POINTER(W.HANDLE)],
            "PdhAddEnglishCounterW": [W.HANDLE, W.LPCWSTR, C.c_size_t, C.POINTER(W.HANDLE)],
            "PdhCollectQueryData": [W.HANDLE],
            "PdhGetRawCounterArrayW": [W.HANDLE, C.POINTER(W.DWORD), C.POINTER(W.DWORD),
                                       C.POINTER(RawGpuInstance)],
            "PdhCloseQuery": [W.HANDLE],
        }
        for name, args in signatures.items():
            function = getattr(self.api, name)
            function.argtypes, function.restype = args, C.c_uint32
        self.prefix = f"pid_{pid}_"
        self.query = W.HANDLE()
        self.counter = W.HANDLE()
        self.check(self.api.PdhOpenQueryW(None, 0, C.byref(self.query)))
        try:
            self.check(self.api.PdhAddEnglishCounterW(
                self.query, r"\GPU Engine(*)\Running Time", 0, C.byref(self.counter)))
        except OSError:
            self.close()
            raise

    @staticmethod
    def check(status):
        if status:
            raise OSError(f"GPU Engine performance counter returned 0x{status:08x}")

    def sample(self):
        if self.api.PdhCollectQueryData(self.query) != 0:
            return None
        size, count = W.DWORD(), W.DWORD()
        for _ in range(3):
            status = self.api.PdhGetRawCounterArrayW(self.counter, C.byref(size), C.byref(count), None)
            if status != 0x800007D2 or not size.value:
                return None
            buffer = C.create_string_buffer(size.value)
            items = C.cast(buffer, C.POINTER(RawGpuInstance))
            status = self.api.PdhGetRawCounterArrayW(self.counter, C.byref(size), C.byref(count), items)
            if status == 0:
                return {item.name: item.value.first for item in items[:count.value]
                        if item.name and item.name.startswith(self.prefix) and item.value.status in (0, 1)
                        and item.value.first >= 0}
            if status != 0x800007D2:
                return None
        return None

    def close(self):
        if self.query:
            self.api.PdhCloseQuery(self.query)
            self.query = None


class WindowsSampler:
    def __init__(self, pid=None):
        if sys.platform != "win32":
            raise RuntimeError("Windows process/QPC capture requires Windows")
        self.api = C.WinDLL("kernel32", use_last_error=True)
        self.psapi = C.WinDLL("psapi", use_last_error=True)
        signatures = {
            "OpenProcess": ([W.DWORD, W.BOOL, W.DWORD], W.HANDLE),
            "CloseHandle": ([W.HANDLE], W.BOOL),
            "GetProcessTimes": ([W.HANDLE] + [C.POINTER(W.FILETIME)] * 4, W.BOOL),
            "GetSystemTimes": ([C.POINTER(W.FILETIME)] * 3, W.BOOL),
            "GetExitCodeProcess": ([W.HANDLE, C.POINTER(W.DWORD)], W.BOOL),
            "QueryPerformanceCounter": ([C.POINTER(C.c_longlong)], W.BOOL),
            "QueryPerformanceFrequency": ([C.POINTER(C.c_longlong)], W.BOOL),
            "QueryFullProcessImageNameW": ([W.HANDLE, W.DWORD, W.LPWSTR, C.POINTER(W.DWORD)], W.BOOL),
        }
        for name, (args, result) in signatures.items():
            function = getattr(self.api, name)
            function.argtypes, function.restype = args, result
        self.psapi.GetProcessMemoryInfo.argtypes = [W.HANDLE, C.POINTER(MemoryCounters), W.DWORD]
        self.psapi.GetProcessMemoryInfo.restype = W.BOOL
        frequency = C.c_longlong()
        self.check(self.api.QueryPerformanceFrequency(C.byref(frequency)))
        self.frequency = frequency.value
        self.handle = None
        self.image = None
        if pid is not None:
            # Query information + VM read, no terminate/suspend/write access.
            self.handle = self.api.OpenProcess(0x0400 | 0x0010, False, pid)
            self.check(self.handle)
            size = W.DWORD(32768)
            path = C.create_unicode_buffer(size.value)
            self.check(self.api.QueryFullProcessImageNameW(self.handle, 0, path, C.byref(size)))
            self.image = path.value

    @staticmethod
    def check(value):
        if not value:
            raise C.WinError(C.get_last_error())

    def sample(self):
        before = time.perf_counter_ns()
        qpc = C.c_longlong()
        self.check(self.api.QueryPerformanceCounter(C.byref(qpc)))
        utc = utc_now()
        after = time.perf_counter_ns()
        idle, kernel, user = W.FILETIME(), W.FILETIME(), W.FILETIME()
        self.check(self.api.GetSystemTimes(C.byref(idle), C.byref(kernel), C.byref(user)))
        row = dict(monotonic_ns=(before + after) // 2, utc=utc, qpc=qpc.value,
                   clock_bracket_ns=after - before, system_idle_100ns=filetime(idle),
                   system_kernel_100ns=filetime(kernel), system_user_100ns=filetime(user))
        if self.handle:
            creation, exit_time, kernel, user = (W.FILETIME() for _ in range(4))
            self.check(self.api.GetProcessTimes(self.handle, C.byref(creation), C.byref(exit_time),
                                               C.byref(kernel), C.byref(user)))
            code = W.DWORD()
            self.check(self.api.GetExitCodeProcess(self.handle, C.byref(code)))
            row.update(creation_100ns=filetime(creation), exit_100ns=filetime(exit_time),
                       process_cpu_100ns=filetime(kernel) + filetime(user), exit_code=code.value)
            memory = MemoryCounters()
            memory.cb = C.sizeof(memory)
            available = self.psapi.GetProcessMemoryInfo(self.handle, C.byref(memory), memory.cb)
            for field, source in (("working_set_bytes", "WorkingSetSize"),
                                  ("peak_working_set_bytes", "PeakWorkingSetSize"),
                                  ("private_bytes", "PrivateUsage"),
                                  ("peak_commit_bytes", "PeakPagefileUsage")):
                row[field] = getattr(memory, source) if available else None
        return row

    def close(self):
        if self.handle:
            self.api.CloseHandle(self.handle)
            self.handle = None


class ThreadEntry(C.Structure):
    _fields_ = [("size", W.DWORD), ("usage", W.DWORD), ("tid", W.DWORD), ("owner_pid", W.DWORD),
                ("base_priority", W.LONG), ("priority_delta", W.LONG), ("flags", W.DWORD)]


class WindowsThreadSampler:
    """Read running CPU time without suspending or synchronizing with the game."""

    def __init__(self, pid):
        self.pid = pid
        self.api = C.WinDLL("kernel32", use_last_error=True)
        signatures = {
            "CreateToolhelp32Snapshot": ([W.DWORD, W.DWORD], W.HANDLE),
            "Thread32First": ([W.HANDLE, C.POINTER(ThreadEntry)], W.BOOL),
            "Thread32Next": ([W.HANDLE, C.POINTER(ThreadEntry)], W.BOOL),
            "OpenThread": ([W.DWORD, W.BOOL, W.DWORD], W.HANDLE),
            "GetProcessIdOfThread": ([W.HANDLE], W.DWORD),
            "GetThreadTimes": ([W.HANDLE] + [C.POINTER(W.FILETIME)] * 4, W.BOOL),
            "CloseHandle": ([W.HANDLE], W.BOOL),
            "LocalFree": ([C.c_void_p], C.c_void_p),
        }
        for name, (arguments, result) in signatures.items():
            function = getattr(self.api, name)
            function.argtypes, function.restype = arguments, result
        self.get_description = getattr(self.api, "GetThreadDescription", None)
        if self.get_description is None:
            try:
                self.get_description = getattr(C.WinDLL("KernelBase", use_last_error=True),
                                               "GetThreadDescription", None)
            except OSError:
                pass
        if self.get_description:
            self.get_description.argtypes = [W.HANDLE, C.POINTER(C.c_void_p)]
            self.get_description.restype = W.LONG

    def read_thread(self, tid):
        handle = self.api.OpenThread(0x0800, False, tid)  # THREAD_QUERY_LIMITED_INFORMATION
        if not handle:
            return None
        try:
            # The snapshot entry can race a thread exiting and its ID being reused.
            if self.api.GetProcessIdOfThread(handle) != self.pid:
                return None
            creation, exit_time, kernel, user = (W.FILETIME() for _ in range(4))
            if not self.api.GetThreadTimes(handle, C.byref(creation), C.byref(exit_time),
                                           C.byref(kernel), C.byref(user)):
                return None
            name = None
            description = C.c_void_p()
            if self.get_description and self.get_description(handle, C.byref(description)) >= 0 and description:
                try:
                    name = C.wstring_at(description, -1)[:256].strip() or None
                finally:
                    self.api.LocalFree(description)
            return dict(tid=tid, creation_100ns=filetime(creation), kernel_100ns=filetime(kernel),
                        user_100ns=filetime(user), name=name)
        finally:
            self.api.CloseHandle(handle)

    def sample(self):
        snapshot = self.api.CreateToolhelp32Snapshot(4, 0)  # TH32CS_SNAPTHREAD
        if snapshot == C.c_void_p(-1).value:
            raise C.WinError(C.get_last_error())
        try:
            entry = ThreadEntry(C.sizeof(ThreadEntry))
            present = self.api.Thread32First(snapshot, C.byref(entry))
            threads, unreadable = [], 0
            while present:
                if entry.size >= ThreadEntry.owner_pid.offset + C.sizeof(W.DWORD) and entry.owner_pid == self.pid:
                    thread = self.read_thread(entry.tid)
                    if thread is None:
                        unreadable += 1
                    else:
                        threads.append(thread)
                entry.size = C.sizeof(ThreadEntry)
                present = self.api.Thread32Next(snapshot, C.byref(entry))
            # ERROR_NO_MORE_FILES is the normal end of a Tool Help inventory.
            if C.get_last_error() != 18:
                raise C.WinError(C.get_last_error())
            return dict(threads=threads, unreadable_threads=unreadable)
        finally:
            self.api.CloseHandle(snapshot)


def sample_thread_cpu(thread_sampler, row, frequency):
    before = time.perf_counter_ns()
    try:
        sample = thread_sampler.sample()
    except OSError as error:
        sample = dict(threads=[], error=str(error))
    after = time.perf_counter_ns()
    sample.update(pid=thread_sampler.pid, process_creation_100ns=row["creation_100ns"],
                  qpc=row["qpc"] + round(((before + after) // 2 - row["monotonic_ns"]) * frequency / 1e9),
                  sample_duration_ns=after - before)
    return sample


def presentmon_command(tool, pid, output, duration, session, guest_frames=False):
    if sha256(tool) != PRESENTMON_SHA256:
        raise ValueError("PresentMon must match the pinned official 2.3.1 x64 binary")
    metrics = ["--v1_metrics", "--write_display_time"] if guest_frames else ["--v2_metrics"]
    return [str(Path(tool).resolve()), "--process_id", str(pid), "--output_file", str(output),
            "--no_console_stats", "--qpc_time", *metrics, "--session_name", session,
            "--timed", str(math.ceil(duration)), "--terminate_after_timed", "--terminate_on_proc_exit"]


def decode_console(raw):
    return raw.decode("utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8",
                      errors="replace")


def finish_presentmon(presentmon, metadata, tool, session, output, cleanup=False):
    """Close this capture's ETW session after normal target exit, then drain it."""
    recorder = metadata["presentmon"]
    normal_exit = metadata.get("stop_reason") == "process exited" and metadata.get("target_exit_code") == 0
    if (normal_exit or cleanup) and presentmon.poll() is None and "session_stop" not in recorder:
        if not re.fullmatch(r"rb-blitz-[0-9a-f]{32}", session) or recorder.get("session_name") != session:
            raise ValueError("Refusing to stop an unowned PresentMon session")
        if sha256(tool) != PRESENTMON_SHA256:
            raise ValueError("PresentMon release hash changed before session stop")
        command = [str(Path(tool).resolve()), "--session_name", session, "--terminate_existing_session"]
        stop = recorder["session_stop"] = dict(command=command, raw_console="presentmon-stop-console.raw",
            purpose="normal target exit" if normal_exit else "cleanup after " + metadata.get("stop_reason", "sampler exception"))
        raw_path = output / stop["raw_console"]
        try:
            with raw_path.open("xb") as console:
                result = subprocess.run(command, stdout=console, stderr=subprocess.STDOUT,
                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), timeout=10)
            stop["exit_code"] = result.returncode
            # Process exit can close the session between poll() and this CLI.
            text = decode_console(raw_path.read_bytes())
            missing = "error: no existing sessions found: " + session
            errors = [line.strip() for line in text.splitlines() if "error:" in line.lower()]
            race = (result.returncode == 7 and presentmon.poll() == 0 and errors == [missing])
            stop["recorder_already_exited_race"] = race
            if (result.returncode != 0 or errors) and not race:
                stop["failed"] = True
        except (OSError, subprocess.TimeoutExpired) as error:
            stop.update(failed=True, error=str(error))
        finally:
            if raw_path.is_file():
                stop["raw_console_sha256"] = sha256(raw_path)
    try:
        recorder["exit_code"] = presentmon.wait(timeout=10)
    except subprocess.TimeoutExpired:
        # Terminate only our own recorder; this capture remains unacceptable.
        presentmon.terminate()
        recorder["exit_code"] = presentmon.wait(timeout=5)
        recorder["forced_stop"] = True


def capture_quality(folder):
    metadata = json.loads((Path(folder) / "capture.json").read_text(encoding="utf-8"))
    presentmon = metadata.get("presentmon")
    issues = []
    if metadata.get("stop_reason") != "process exited":
        issues.append("process sampling did not observe normal process exit")
    if metadata.get("target_exit_code", 0) != 0:
        issues.append("target process exited with an error")
    for name, expected in metadata.get("raw_files", {}).items():
        path = Path(folder) / name
        if not path.is_file() or sha256(path) != expected:
            issues.append("raw capture file changed: " + name)
    if not presentmon:
        issues.append("PresentMon was not enabled")
    else:
        if presentmon.get("exit_code") != 0 or presentmon.get("forced_stop"):
            issues.append("PresentMon did not finish successfully")
        stop = presentmon.get("session_stop")
        if stop:
            raw = Path(folder) / "presentmon-stop-console.raw"
            if (stop.get("failed") or not raw.is_file() or
                    sha256(raw) != stop.get("raw_console_sha256")):
                issues.append("PresentMon owned-session stop failed or its diagnostics changed")
        console = Path(folder) / "presentmon-console.raw"
        if not console.is_file():
            issues.append("raw PresentMon console missing")
        elif re.search(r"(?:\d+ ETW (?:events|buffers) were lost|\berror:)", decode_console(console.read_bytes()), re.I):
            issues.append("PresentMon reports lost ETW events or an error")
        if not (Path(folder) / "presentmon.csv").is_file():
            issues.append("PresentMon emitted no frame CSV")
    return dict(acceptance_issues=issues, raw_capture_complete=not issues,
                caveat="complete capture still requires idle-host, matched-route and segment validation")


def capture(args):
    if args.interval <= 0 or args.duration <= 0:
        raise ValueError("interval and duration must be positive")
    gpu_enabled = getattr(args, "gpu_engines", False)
    thread_enabled = getattr(args, "thread_cpu", False)
    presentmon_guest_frames = getattr(args, "presentmon_guest_frames", False)
    if presentmon_guest_frames and not args.presentmon:
        raise ValueError("Guest-frame display observation requires PresentMon")
    if args.pid is None and gpu_enabled:
        raise ValueError("GPU Engine sampling requires the actual rendering child --pid")
    if args.pid is None and thread_enabled:
        raise ValueError("thread CPU sampling requires the actual rendering child --pid")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    sampler = WindowsSampler(args.pid)
    metadata = dict(schema=1, started_utc=utc_now(), pid=args.pid, image=sampler.image,
                    image_sha256=sha256(sampler.image) if sampler.image else None,
                    sampler_sha256=sha256(__file__), qpc_frequency=sampler.frequency,
                    logical_cpus=os.cpu_count(), interval_seconds=args.interval,
                    maximum_seconds=args.duration, platform=sys.platform,
                    argv=sys.argv, purpose="attach-only; no game launch or UI input")
    presentmon = None
    console = None
    gpu = None
    thread_sampler = None
    thread_stream = None
    try:
        if gpu_enabled:
            try:
                gpu = GpuEngineSampler(args.pid)
                metadata["gpu_engines"] = {"counter": r"\GPU Engine(*)\Running Time", "units": "100 ns"}
            except OSError as error:
                metadata["gpu_engines"] = {"unavailable": str(error)}
        if thread_enabled:
            try:
                thread_sampler = WindowsThreadSampler(args.pid)
                thread_stream = (output / "threads.ndjson").open("x", encoding="utf-8")
                metadata["thread_cpu"] = dict(interval_seconds=THREAD_CPU_INTERVAL_SECONDS,
                                              thread_descriptions=bool(thread_sampler.get_description),
                                              sample_rows=0)
            except (AttributeError, OSError) as error:
                thread_sampler = None
                metadata["thread_cpu"] = {"unavailable": str(error)}
        if args.presentmon:
            if args.pid is None:
                raise ValueError("PresentMon requires the actual rendering child --pid")
            session = "rb-blitz-" + uuid.uuid4().hex
            command = presentmon_command(args.presentmon, args.pid, output / "presentmon.csv",
                                         args.duration, session, presentmon_guest_frames)
            metadata["presentmon"] = dict(command=command, sha256=PRESENTMON_SHA256,
                                         source=PRESENTMON_SOURCE, session_name=session,
                                         guest_frames=presentmon_guest_frames)
            console = (output / "presentmon-console.raw").open("xb")
            presentmon = subprocess.Popen(command, stdout=console, stderr=subprocess.STDOUT,
                                         creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        start = time.perf_counter()
        next_thread_sample = start
        rows = 0
        sample_slot = 0
        with (output / "process.csv").open("x", newline="", encoding="utf-8") as stream:
            writer = None
            while True:
                row = sampler.sample()
                if gpu:
                    before_gpu = time.perf_counter_ns()
                    engines = gpu.sample()
                    after_gpu = time.perf_counter_ns()
                    row["gpu_engine_running_100ns"] = json.dumps(engines, separators=(",", ":"))
                    row["gpu_sample_age_ns"] = (after_gpu + before_gpu) // 2 - row["monotonic_ns"]
                if writer is None:
                    writer = csv.DictWriter(stream, fieldnames=list(row))
                    writer.writeheader()
                writer.writerow(row)
                stream.flush()
                rows += 1
                if thread_sampler and not row["exit_100ns"] and time.perf_counter() >= next_thread_sample:
                    snapshot = sample_thread_cpu(thread_sampler, row, sampler.frequency)
                    thread_stream.write(json.dumps(snapshot, separators=(",", ":")) + "\n")
                    thread_stream.flush()
                    metadata["thread_cpu"]["sample_rows"] += 1
                    thread_slot = (time.perf_counter() - start) // THREAD_CPU_INTERVAL_SECONDS + 1
                    next_thread_sample = start + thread_slot * THREAD_CPU_INTERVAL_SECONDS
                if args.pid is not None and row["exit_100ns"]:
                    metadata["stop_reason"] = "process exited"
                    metadata["target_exit_code"] = row["exit_code"]
                    break
                elapsed = time.perf_counter() - start
                if elapsed >= args.duration:
                    metadata["stop_reason"] = "time limit; target was not terminated"
                    break
                # Keep absolute cadence, skipping missed slots rather than catching up.
                sample_slot = max(sample_slot + 1, math.floor(elapsed / args.interval) + 1)
                time.sleep(max(0, min(start + sample_slot * args.interval - time.perf_counter(),
                                      args.duration - elapsed)))
        metadata["sample_rows"] = rows
        if presentmon:
            finish_presentmon(presentmon, metadata, args.presentmon, session, output, cleanup=True)
    finally:
        sampler.close()
        if gpu:
            gpu.close()
        if thread_stream:
            thread_stream.close()
        if presentmon and presentmon.poll() is None:
            try:
                finish_presentmon(presentmon, metadata, args.presentmon, session, output, cleanup=True)
            except Exception as error:
                metadata["presentmon"]["cleanup_error"] = str(error)
            if presentmon.poll() is None:
                presentmon.terminate()
                metadata["presentmon"]["exit_code"] = presentmon.wait(timeout=5)
                metadata["presentmon"]["forced_stop"] = True
        if console:
            console.close()
            raw = (output / "presentmon-console.raw").read_bytes()
            (output / "presentmon-console.txt").write_text(decode_console(raw), encoding="utf-8")
        metadata["finished_utc"] = utc_now()
        metadata["raw_files"] = {p.name: sha256(p) for p in output.iterdir() if p.is_file()}
        write_json(output / "capture.json", metadata)
    if presentmon:
        quality = capture_quality(output)
        write_json(output / "quality.json", quality)
        if quality["acceptance_issues"]:
            raise RuntimeError("capture incomplete: " + "; ".join(quality["acceptance_issues"]) +
                               "; raw console and process samples preserved")


def nearest_rank(values, percentile):
    values = sorted(values)
    return values[max(0, math.ceil(len(values) * percentile) - 1)] if values else None


def numeric(value):
    try:
        result = float(value)
        return result if math.isfinite(result) and result >= 0 else None
    except (TypeError, ValueError):
        return None


def summarize_values(values):
    return dict(samples=len(values), median=nearest_rank(values, .5),
                p95=nearest_rank(values, .95), p99=nearest_rank(values, .99),
                maximum=max(values) if values else None)


def analyze_presentmon(path, pid=None, swapchain=None, qpc_begin=None, qpc_end=None,
                       budget_ms=1000 / 60, tolerance_ms=.05):
    with Path(path).open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        required = {"ProcessID", "SwapChainAddress", "CPUStartQPC", "FrameTime", "DisplayedTime"}
        if not required.issubset(reader.fieldnames or []):
            raise ValueError("expected PresentMon 2.3.1 --v2_metrics --qpc_time CSV")
        rows = list(reader)
    if (qpc_begin is None) != (qpc_end is None) or (qpc_begin is not None and qpc_begin >= qpc_end):
        raise ValueError("provide an increasing --qpc-begin/--qpc-end pair")
    pids = sorted({r["ProcessID"] for r in rows})
    if pid is None and len(pids) != 1:
        raise ValueError("select --pid explicitly for empty or multiple-process CSV")
    pid = str(pid) if pid is not None else pids[0]
    process_rows = [r for r in rows if r["ProcessID"] == pid]
    chains = sorted({r["SwapChainAddress"] for r in process_rows})
    if swapchain is None and len(chains) != 1:
        raise ValueError("select --swapchain explicitly for empty or multiple-swapchain CSV")
    swapchain = swapchain or chains[0]
    selected = []
    for row in process_rows:
        if row["SwapChainAddress"] != swapchain:
            continue
        try:
            qpc = int(row["CPUStartQPC"])
        except ValueError:
            continue
        if qpc_begin is None or qpc_begin <= qpc < qpc_end:
            selected.append(row)
    if not selected:
        raise ValueError("no frames match the explicit capture selection")
    metrics = {name: summarize_values([value for row in selected
                                     if (value := numeric(row.get(name))) is not None])
               for name in ("FrameTime", "CPUBusy", "CPUWait", "GPUTime", "GPUBusy",
                            "GPUWait", "DisplayLatency", "DisplayedTime")}
    frames = [value for row in selected if (value := numeric(row["FrameTime"])) is not None]
    return dict(source_sha256=sha256(path), process_id=pid, swapchain=swapchain,
                qpc_begin=qpc_begin, qpc_end=qpc_end, source_rows=len(rows), selected_rows=len(selected),
                invalid_frame_time_rows=len(selected) - len(frames), metrics_ms=metrics,
                percentile_method="nearest rank", frame_budget_ms=budget_ms,
                budget_tolerance_ms=tolerance_ms,
                budget_misses=sum(v > budget_ms + tolerance_ms for v in frames),
                stalls={str(limit): sum(v >= limit for v in frames) for limit in (50, 100, 250)},
                not_displayed_rows=sum(numeric(r["DisplayedTime"]) is None for r in selected),
                presentation_modes=sorted({r.get("PresentMode", "") for r in selected}),
                runtimes=sorted({r.get("PresentRuntime", "") for r in selected}))


def analyze_process(path):
    with Path(path).open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) < 2:
        raise ValueError("at least two process samples are required")
    elapsed = (int(rows[-1]["monotonic_ns"]) - int(rows[0]["monotonic_ns"])) / 1e9
    host = []
    for before, after in zip(rows, rows[1:]):
        total = sum(int(after[k]) - int(before[k]) for k in ("system_kernel_100ns", "system_user_100ns"))
        idle = int(after["system_idle_100ns"]) - int(before["system_idle_100ns"])
        if total > 0:
            host.append((100 * (1 - idle / total), total))
    result = dict(source_sha256=sha256(path), samples=len(rows), observed_seconds=elapsed,
                  host_busy_percent_mean=(sum(p * w for p, w in host) / sum(w for _, w in host)) if host else None,
                  host_busy_percent_max=max((p for p, _ in host), default=None))
    if "process_cpu_100ns" in rows[0]:
        identities = {r["creation_100ns"] for r in rows}
        if len(identities) != 1:
            raise ValueError("process creation identity changed")
        cpu = (int(rows[-1]["process_cpu_100ns"]) - int(rows[0]["process_cpu_100ns"])) / 1e7
        result.update(process_cpu_observed_seconds=cpu,
                      process_cpu_core_percent=100 * cpu / elapsed if elapsed else None,
                      process_cpu_lifetime_seconds=int(rows[-1]["process_cpu_100ns"]) / 1e7,
                      process_exited=bool(int(rows[-1]["exit_100ns"])))
        for name in ("working_set_bytes", "private_bytes", "peak_working_set_bytes", "peak_commit_bytes"):
            values = [int(r[name]) for r in rows if r.get(name)]
            result[name + "_maximum"] = max(values, default=None)
    return result


def bracket(rows, stamps, target):
    index = bisect_left(stamps, target)
    if index < len(stamps) and stamps[index] == target:
        return rows[index], rows[index], 0
    if not 0 < index < len(stamps):
        raise ValueError("requested window does not fit the captured samples")
    return rows[index - 1], rows[index], (target - stamps[index - 1]) / (stamps[index] - stamps[index - 1])


def interpolate(boundary, field):
    before, after, fraction = boundary
    return before[field] + fraction * (after[field] - before[field])


def select_song_window(log, begin, end):
    if not (math.isfinite(begin) and math.isfinite(end) and 0 <= begin < end):
        raise ValueError("song window requires increasing nonnegative seconds")
    attempts = [[]]
    with Path(log).open(encoding="utf-8-sig", errors="replace") as stream:
        for line in stream:
            if "framerate_probe:" not in line:
                continue
            fields = dict(re.findall(r"(\w+)=([^\s]+)", line))
            if not int(fields["song_clock_samples"]):
                if attempts[-1]:
                    attempts.append([])
                continue
            stamp = LOG_TIMESTAMP.search(line)
            if not stamp:
                raise ValueError("song-clock probe has no wall timestamp")
            point = dict(utc=datetime.fromisoformat(stamp[0]).astimezone(timezone.utc).timestamp(),
                         song=float(fields["song_clock_raw"]) / 1000,
                         iterations=int(fields["total_iterations"]), presents=int(fields["total_present_calls"]))
            if not math.isfinite(point["song"]):
                raise ValueError("song-clock probe must be finite")
            attempts[-1].append(point)
    candidates = [points for points in attempts if points and points[0]["song"] <= begin <= end <= points[-1]["song"]]
    if len(candidates) != 1:
        raise ValueError("one song-clock attempt must bracket both bounds; check probe and route duration")
    attempt = candidates[0]
    first = next(i for i, point in enumerate(attempt) if point["song"] >= begin)
    last = next(i for i in range(first, len(attempt)) if attempt[i]["song"] >= end)
    # Keep both boundary brackets. A rebase before the measured interval can
    # differ between runs, while a rebase inside it makes that run incomparable.
    points = attempt[max(0, first - 1):last + 1]
    for a, b in zip(points, points[1:]):
        if b["song"] <= a["song"] or b["utc"] <= a["utc"]:
            raise ValueError("song or UTC clock did not advance within the selected attempt")
        if a["song"] < end and b["song"] > begin and (
                b["song"] - a["song"] > 3 or b["utc"] - a["utc"] > 2.5):
            raise ValueError("song window crosses a missing or stalled probe interval")
    clocks = [point["song"] for point in points]
    first, last = (bracket(points, clocks, bound) for bound in (begin, end))
    return dict(song_seconds=[begin, end], utc_begin=interpolate(first, "utc"),
                utc_end=interpolate(last, "utc"),
                estimated_guest_draws=interpolate(last, "iterations") - interpolate(first, "iterations"),
                estimated_guest_presents=interpolate(last, "presents") - interpolate(first, "presents"),
                source_sha256=sha256(log))


def normalize_process_samples(rows):
    for row in rows:
        row.update(utc=datetime.fromisoformat(row["utc"]).timestamp(), qpc=int(row["qpc"]))
        for field in ("process_cpu_100ns", "system_idle_100ns", "system_kernel_100ns", "system_user_100ns"):
            row[field] = int(row[field])
    if len(rows) < 2 or len({row["creation_100ns"] for row in rows}) != 1:
        raise ValueError("capture requires two or more samples from the same process")
    if any(a["utc"] >= b["utc"] or a["qpc"] >= b["qpc"] for a, b in zip(rows, rows[1:])):
        raise ValueError("process clock calibration must increase")


def selected_process_windows(rows, window, frequency):
    if not isinstance(frequency, int) or frequency <= 0:
        raise ValueError("capture has no valid QPC frequency")
    utc = [row["utc"] for row in rows]
    first, last = (bracket(rows, utc, window[field]) for field in ("utc_begin", "utc_end"))
    selected = [row for row in rows if first[0]["qpc"] <= row["qpc"] <= last[1]["qpc"]]
    skew = max(abs((b["utc"] - a["utc"]) - (b["qpc"] - a["qpc"]) / frequency)
               for a, b in zip(selected, selected[1:]))
    if skew > .05:
        raise ValueError("process clock calibration changed by over 50ms inside the selected window")
    if any(int(row["exit_100ns"]) for row in selected[:-1]):
        raise ValueError("target stopped inside the selected window")
    window.update(qpc_begin=round(interpolate(first, "qpc")), qpc_end=round(interpolate(last, "qpc")),
                  max_adjacent_clock_skew_seconds=skew)
    return first, last, selected


def analyze_gpu_engine_window(rows, first, last, frequency, frame_count):
    samples = []
    for row in rows:
        engines = json.loads(row.get("gpu_engine_running_100ns") or "null")
        if not engines:
            continue
        delay = int(row.get("gpu_sample_age_ns") or 0)
        samples.append(dict(engines=engines, qpc=row["qpc"] + round(delay * frequency / 1e9)))
    if len(samples) < 2:
        return None
    clocks = [row["qpc"] for row in samples]
    if clocks != sorted(set(clocks)):
        return None
    try:
        start, stop = bracket(samples, clocks, first), bracket(samples, clocks, last)
    except ValueError:
        return None
    selected = [row for row in samples if start[0]["qpc"] <= row["qpc"] <= stop[1]["qpc"]]
    # An active instance added or lost inside the window cannot be attributed
    # across both boundaries. Report incomplete coverage rather than dropping it.
    names = set(selected[0]["engines"])
    if any(set(row["engines"]) != names for row in selected):
        return None
    elapsed = (last - first) / frequency
    engine_seconds = {}
    for name in sorted(names):
        if any(b["engines"][name] < a["engines"][name] for a, b in zip(selected, selected[1:])):
            return None
        def value(boundary):
            before, after, fraction = boundary
            a, b = before["engines"][name], after["engines"][name]
            return a + fraction * (b - a)
        engine_seconds[name] = (value(stop) - value(start)) / 1e7
    busiest = max(engine_seconds.values())
    total = sum(engine_seconds.values())
    sample_gap = max((b["qpc"] - a["qpc"] for a, b in zip(selected, selected[1:])), default=0)
    return dict(engine_seconds=engine_seconds, summed_engine_seconds=total,
                busiest_engine_seconds=busiest, busiest_engine_percent=100 * busiest / elapsed,
                summed_engine_ms_per_guest_draw=1000 * total / frame_count if frame_count > 0 else None,
                samples=len(selected),
                largest_sample_gap_seconds=sample_gap / frequency,
                scope="Per-process Windows GPU Engine running time. Engines may overlap. This is not per-frame GPU timing.")


def read_guest_frame_capture(path):
    with Path(path).open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    if not rows:
        raise ValueError("guest frame capture is empty")
    anchors = {(int(row["anchor_unix_us"]), int(row["anchor_steady_us"])) for row in rows}
    if len(anchors) != 1:
        raise ValueError("guest frame capture contains incompatible clocks")
    anchor_utc, anchor_steady = anchors.pop()
    return rows, dict(unix_us=anchor_utc, steady_us=anchor_steady)


def analyze_guest_frame_window(path, window):
    rows, anchor = read_guest_frame_capture(path)
    anchor_utc, anchor_steady = anchor["unix_us"], anchor["steady_us"]
    begin, end = [round(window[field] * 1e6) - anchor_utc + anchor_steady for field in ("utc_begin", "utc_end")]
    if min(int(row["begin_us"]) for row in rows) > begin or max(int(row["end_us"]) for row in rows) < end:
        raise ValueError("guest frame capture does not bracket the song window")
    samples = [row for row in rows if begin <= int(row["begin_us"]) <= int(row["end_us"]) <= end
               and row["begin_route"] == row["end_route"] == "active_song"
               and row["begin_attempt"] == row["end_attempt"] and int(row["begin_attempt"]) > 0]
    attempts = {int(row["begin_attempt"]) for row in samples}
    if len(attempts) != 1:
        raise ValueError("expected one active song attempt in the captured frame records")
    draws = [row for row in samples if row["event"] == "draw"]
    draw_starts = sorted(int(row["begin_us"]) for row in draws)
    swaps = sorted(int(row["end_us"]) for row in samples if row["event"] == "swap")
    return dict(source_sha256=sha256(path), attempt=attempts.pop(), draw_count=len(draws),
                clock_anchor=anchor, swap_count=len(swaps),
                draw_wall_ms=summarize_values([(int(row["end_us"]) - int(row["begin_us"])) / 1000
                                               for row in draws]),
                draw_interval_ms=summarize_values([(b - a) / 1000
                                                   for a, b in zip(draw_starts, draw_starts[1:])]),
                swap_interval_ms=summarize_values([(b - a) / 1000 for a, b in zip(swaps, swaps[1:])]))


def analyze_apple_display_window(path, window, anchor):
    fields = ("present_id", "guest_swap", "submit_steady_us", "result", "actual_present_ns")
    stage_fields = ("fence_wait_us", "acquire_us", "record_us", "overlay_us", "submit_us",
                    "queue_present_us")
    extent_fields = ("drawable_width", "drawable_height", "mailbox_width", "mailbox_height")
    paint_fields = stage_fields + extent_fields + ("overlays",)
    with Path(path).open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        has_host_paint = reader.fieldnames == list(fields + paint_fields)
        if not has_host_paint and reader.fieldnames != list(fields):
            raise ValueError("invalid Apple display timing receipt header")
        rows = [tuple(int(row[field]) for field in reader.fieldnames) for row in reader]
    if not rows:
        return dict(status="unavailable", reason="no Apple display timing receipts")

    prior_id, prior_submit = rows[0][0] - 1, 0
    for present_id, swap, submit_us, result, actual_ns, *paint in rows:
        if (present_id != prior_id + 1 or present_id < 1 or swap < 0 or submit_us <= 0 or
                submit_us < prior_submit or not -2**31 <= result < 2**31 or actual_ns < 0):
            raise ValueError("invalid sequence in Apple display timing receipts")
        prior_id, prior_submit = present_id, submit_us
        if has_host_paint and (any(not 0 <= value < 2**32 for value in paint) or
                               paint[-1] not in (0, 1)):
            raise ValueError("invalid host paint metrics in Apple display timing receipts")

    begin, end = [round(window[field] * 1e6) - anchor["unix_us"] + anchor["steady_us"]
                  for field in ("utc_begin", "utc_end")]
    if end <= begin:
        raise ValueError("Apple display timing window must span at least one microsecond")
    selected = [row for row in rows if begin <= row[2] < end and row[1] and row[3] in (0, 1000001003)]
    displayed = defaultdict(set)
    for _, swap, _, _, actual_ns, *_ in selected:
        if actual_ns:
            displayed[actual_ns].add(swap)

    display_times, distinct_times, seen_swaps = [], [], set()
    ambiguous = 0
    for actual_ns, swaps in sorted(displayed.items()):
        if len(swaps) != 1:
            ambiguous += 1
            continue
        swap, = swaps
        display_times.append(actual_ns)
        if swap not in seen_swaps:
            distinct_times.append(actual_ns)
            seen_swaps.add(swap)

    def intervals(times):
        values = [(b - a) / 1e6 for a, b in zip(times, times[1:])]
        return dict(**summarize_values(values), above_33_4_ms=sum(value > 33.4 for value in values),
                    above_50_ms=sum(value > 50 for value in values))

    elapsed = (end - begin) / 1e6
    missing = sum(not row[4] for row in selected)
    bracketed = rows[0][2] <= begin and end <= rows[-1][2]
    status = "complete" if bracketed and not (missing or ambiguous) else "partial"
    report = dict(status=status if display_times else "unavailable", source_sha256=sha256(path),
                  runtime_requirement="Display qualification requires a verified patched MoltenVK binary.",
                  window_selection="Present submissions inside the guest song-clock window.",
                  bracketed=bracketed, retained_rows=len(rows), overwritten_rows=rows[0][0] - 1,
                  successful_guest_presents=len(selected), missing_display_times=missing,
                  ambiguous_display_times=ambiguous, displayed_guest_frames=len(display_times),
                  repeated_guest_frames=len(display_times) - len(distinct_times),
                  distinct_guest_frames=len(distinct_times),
                  distinct_guest_frames_per_second=len(distinct_times) / elapsed,
                  display_interval_ms=intervals(display_times),
                  distinct_guest_interval_ms=intervals(distinct_times))
    if has_host_paint:
        paint_rows = [row[len(fields):] for row in selected]
        overlay_rows = [paint for paint in paint_rows if paint[-1]]
        extents = Counter(paint[len(stage_fields):-1] for paint in paint_rows)
        report["host_paint"] = dict(
            stage_ms={field.removesuffix("_us"): summarize_values(
                [paint[index] / 1000 for paint in (overlay_rows if field == "overlay_us" else paint_rows)])
                for index, field in enumerate(stage_fields)},
            overlay_presents=len(overlay_rows),
            extents=[dict(drawable=[dw, dh], mailbox=[mw, mh], presents=count)
                     for (dw, dh, mw, mh), count in sorted(extents.items())])
    return report


def analyze_guest_song(log, guest_frames, begin, end, gpu_timing=False, apple_display=None):
    window = select_song_window(log, begin, end)
    guest = analyze_guest_frame_window(guest_frames, window)
    elapsed = window["utc_end"] - window["utc_begin"]
    result = dict(schema=1, window=window, guest_frames=guest, observed_seconds=elapsed,
                  guest_draws_per_second=guest["draw_count"] / elapsed,
                  guest_swaps_per_second=guest["swap_count"] / elapsed,
                  display=dict(status="unmeasured", reason="requires native display observations"))
    if gpu_timing:
        result["gpu_timing"] = analyze_gpu_timing_window(log, window, guest)
    if apple_display:
        result["display"] = analyze_apple_display_window(apple_display, window, guest["clock_anchor"])
    return result


def describe_thread_role(name):
    # KernelThread::SetName adds a formatted guest handle to the host description.
    normalized = SDK_THREAD_HANDLE_SUFFIX.sub("", (name or "").strip().casefold())
    if SDK_GUEST_WORKER_NAME.fullmatch(normalized):
        return "guest_worker"
    if SDL_AUDIO_THREAD_NAME.fullmatch(normalized):
        return "audio"
    return THREAD_ROLES.get(normalized, "unattributed")


def analyze_thread_cpu_window(path, pid, process_creation, window, frequency, process_cpu_seconds):
    with Path(path).open(encoding="utf-8") as stream:
        snapshots = [json.loads(line) for line in stream if line.strip()]
    if any((row["pid"], row["process_creation_100ns"]) != (pid, process_creation) for row in snapshots):
        raise ValueError("thread samples do not belong to the captured process instance")
    if any(before["qpc"] >= after["qpc"] for before, after in zip(snapshots, snapshots[1:])):
        raise ValueError("thread sample clock must increase")
    begin, end = window["qpc_begin"], window["qpc_end"]
    covered_qpc = 0
    skipped_intervals = 0
    thread_appearances = 0
    thread_disappearances = 0
    thread_rows = {}
    role_cpu = defaultdict(Counter)
    roles_seen = set()
    encountered = set()

    def index(sample):
        threads = {(t["tid"], t["creation_100ns"]): t for t in sample["threads"]}
        if len(threads) != len(sample["threads"]):
            raise ValueError("duplicate thread identity in one snapshot")
        return threads

    for before, after in zip(snapshots, snapshots[1:]):
        overlap = min(after["qpc"], end) - max(before["qpc"], begin)
        if overlap <= 0:
            continue
        encountered.update((before["qpc"], after["qpc"]))
        if "error" in before or "error" in after:
            skipped_intervals += 1
            continue
        lifetime_begin, lifetime_end = index(before), index(after)
        covered_qpc += overlap
        fraction = overlap / (after["qpc"] - before["qpc"])
        thread_appearances += len(lifetime_end.keys() - lifetime_begin.keys())
        thread_disappearances += len(lifetime_begin.keys() - lifetime_end.keys())
        for identity in lifetime_begin.keys() & lifetime_end.keys():
            first, last = lifetime_begin[identity], lifetime_end[identity]
            kernel = last["kernel_100ns"] - first["kernel_100ns"]
            user = last["user_100ns"] - first["user_100ns"]
            if kernel < 0 or user < 0:
                raise ValueError("thread CPU counters decreased inside one lifetime")
            first_role = describe_thread_role(first["name"])
            last_role = describe_thread_role(last["name"])
            role = first_role if first_role == last_role else "unattributed"
            roles_seen.add(role)
            kernel, user = kernel * fraction / 1e7, user * fraction / 1e7
            row = thread_rows.setdefault(identity, dict(tid=identity[0], creation_100ns=identity[1],
                name=None, kernel_cpu_seconds=0, user_cpu_seconds=0, observed_seconds=0, roles=set()))
            row["name"] = last["name"] or first["name"] or row["name"]
            row["kernel_cpu_seconds"] += kernel
            row["user_cpu_seconds"] += user
            row["observed_seconds"] += overlap / frequency
            row["roles"].add(role)
            role_cpu[role].update(kernel_cpu_seconds=kernel, user_cpu_seconds=user)

    selected = [sample for sample in snapshots if sample["qpc"] in encountered]
    unreadable = sum(sample.get("unreadable_threads", 0) for sample in selected)
    threads = sorted(thread_rows.values(), key=lambda r: (
        -r["kernel_cpu_seconds"] - r["user_cpu_seconds"], r["tid"], r["creation_100ns"]))
    for row in threads:
        row["roles"] = sorted(row["roles"])
        row["name_source"] = "GetThreadDescription" if row["name"] else None
        row["cpu_seconds"] = row["kernel_cpu_seconds"] + row["user_cpu_seconds"]
    observed_cpu = sum(row["cpu_seconds"] for row in threads)
    partial = (covered_qpc != end - begin or unreadable or skipped_intervals or
               thread_appearances or thread_disappearances)
    return dict(status=("partial" if partial else "complete") if threads else "unavailable",
                source_sha256=sha256(path), snapshots=len(selected), covered_seconds=covered_qpc / frequency,
                max_snapshot_ms=max((r["sample_duration_ns"] / 1e6 for r in selected), default=None),
                unreadable_thread_snapshots=unreadable, skipped_intervals=skipped_intervals,
                thread_appearances=thread_appearances, thread_disappearances=thread_disappearances,
                observed_cpu_seconds=observed_cpu, process_minus_observed_cpu_seconds=process_cpu_seconds-observed_cpu,
                by_role={role: dict(kernel_cpu_seconds=cpu["kernel_cpu_seconds"],
                                   user_cpu_seconds=cpu["user_cpu_seconds"],
                                   cpu_seconds=cpu["kernel_cpu_seconds"] + cpu["user_cpu_seconds"])
                         for role, cpu in sorted(role_cpu.items())},
                unobserved_roles=sorted((set(THREAD_ROLES.values()) | {"guest_worker"}) - roles_seen), threads=threads,
                scope=("Running kernel and user CPU time of observed Windows thread lifetimes. "
                       "Boundary intervals are prorated. Threads that start or exit between snapshots may be missed. "
                       "GetThreadDescription supplies the names. Generic XThread names identify guest workers "
                       "without assigning a subsystem. Wait time and work within unnamed threads are unavailable."))


def gpu_timing_records(log, markers):
    with Path(log).open(encoding="utf-8-sig", errors="replace") as stream:
        for line in stream:
            tag = GPU_TIMING_RECORD.search(line)
            if tag and (tag[1] in GPU_TIMING_MARKERS) == markers:
                yield tag[1], line[:tag.start()], dict(re.findall(r"(\w+)=([^\s]+)", line[tag.end():]))


def gpu_timing_uint(fields, name):
    value = fields[name]
    if not value.isascii() or not value.isdecimal() or len(value) > 20 or int(value) >= 2**64:
        raise ValueError(f"invalid GPU timing field {name}")
    return int(value)


def gpu_timing_marker_us(prefix, fields, anchor):
    stamp = LOG_TIMESTAMP.search(prefix)
    wall_us = round(datetime.fromisoformat(stamp[0]).timestamp() * 1e6) if stamp else None
    if anchor and "host_us" in fields:
        host_us = gpu_timing_uint(fields, "host_us") - anchor["steady_us"] + anchor["unix_us"]
        return host_us, "guest_steady", abs(host_us - wall_us) if wall_us is not None else None
    if wall_us is None:
        raise ValueError("GPU frame marker has no host timestamp")
    return wall_us, "log_wall", None


def gpu_attachment_owner(fields):
    count = gpu_timing_uint(fields, "owners")
    slot = gpu_timing_uint(fields, "slot")
    owner = tuple(gpu_timing_uint(fields, name) for name in ATTACHMENT_OWNER_FIELDS)
    _, pitch, _, samples, depth = owner
    if not 1 <= count <= 5 or slot >= 5 or not pitch or samples not in (1, 2, 4) or depth > 1:
        raise ValueError("invalid GPU attachment owner")
    work = Counter({name: gpu_timing_uint(fields, name) for name in ATTACHMENT_WORK_FIELDS})
    if "stencil_zero_transfer_bytes" in fields:
        work["stencil_zero_transfer_bytes"] = gpu_timing_uint(fields, "stencil_zero_transfer_bytes")
    return count, slot, owner, work


def summarize_gpu_attachment_work(timings, batches, invalid_batches):
    owners = defaultdict(Counter)
    owner_times = defaultdict(list)
    multi_owner_times = []
    attributed_spans = 0
    rejected = set(invalid_batches)
    for span, (count, slots) in batches.items():
        if span in rejected or len(slots) != count or span not in timings or timings[span][1] != count:
            rejected.add(span)
            continue
        if not count:
            continue
        attributed_spans += 1
        duration_ms = timings[span][0] / 1e6
        if count == 1:
            owner_times[next(iter(slots.values()))[0]].append(duration_ms)
        else:
            multi_owner_times.append(duration_ms)
        for owner, work in slots.values():
            owners[owner].update(work)
            owners[owner]["batches"] += 1

    return dict(
        status="partial" if rejected else "observed" if attributed_spans else "unavailable",
        attributed_spans=attributed_spans,
        unattributed_indexed_spans=len(timings) - attributed_spans,
        rejected_batches=len(rejected),
        multi_owner_span_ms=summarize_values(multi_owner_times),
        by_owner=[dict(**dict(zip(ATTACHMENT_OWNER_FIELDS, owner)), **work,
                       single_owner_span_ms=summarize_values(owner_times[owner]))
                  for owner, work in sorted(owners.items())],
        measurement_scope=("Logical destination bytes at guest format and draw scale. Transfer coverage "
                           "excludes stencil-only redraws. Pass starts and render-area pixels are Vulkan "
                           "transfer/clear passes. Timestamps are inclusive per batch. A shared span "
                           "appears once in the multi-owner distribution.")
    )


def summarize_gpu_timing_backend(frames, spans, dropped, duplicates):
    frame_ns = []
    scope_ns = defaultdict(list)
    dropped_scopes = Counter()
    missing = 0
    discarded = 0
    for frame, receipt in sorted(frames.items()):
        frame_spans = spans.get(frame, {})
        frame_drops = dropped.get(frame, Counter())
        dropped_scopes.update(frame_drops)
        for scope, durations in frame_spans.items():
            if scope == "submission":
                durations = list(durations.values())
            scope_ns[scope].extend(durations)
        expected = receipt["last_submission"] - receipt["first_submission"] + 1
        returned = len(frame_spans.get("submission", {}))
        missing += expected - returned
        complete = returned == expected and frame not in duplicates and not frame_drops["submission"]
        duration = sum(frame_spans["submission"].values()) if complete else None
        if duration is not None:
            frame_ns.append(duration)
        else:
            discarded += 1
        receipt.update(expected_submissions=expected, returned_submissions=returned,
                       gpu_ms=duration / 1e6 if duration is not None else None,
                       scope_sum_ms={scope: sum(values) / 1e6 for scope, values in frame_spans.items()
                                     if scope != "submission"},
                       dropped_spans=dict(frame_drops))

    def summarize_ns(values):
        return summarize_values([value / 1e6 for value in values])

    return dict(frames=len(frames), complete_frames=len(frame_ns),
                incomplete_frames=discarded, missing_frame_markers=max(frames) - min(frames) + 1 - len(frames),
                missing_submissions=missing, dropped_spans=dict(dropped_scopes),
                frames_with_duplicate_submissions=len(duplicates),
                frame_gpu_ms=summarize_ns(frame_ns),
                frame_budget_counts={str(hz): dict(budget_ms=1000 / hz,
                    within_budget=sum(duration * hz <= 10**9 for duration in frame_ns)) for hz in (30, 60)},
                scopes_ms={scope: summarize_ns(scope_ns[scope]) for scope in GPU_TIMING_SCOPES
                           if scope != "draw" or scope in scope_ns},
                frame_receipts=[receipt for _, receipt in sorted(frames.items())])


def summarize_upload_snapshots(samples, malformed):
    report = dict(samples=len(samples), status="unavailable")
    if malformed:
        return {**report, "status": "invalid", "malformed_records": malformed}
    if len(samples) < 2:
        return report
    first, last = samples[0], samples[-1]
    backend = first["backend"]
    capacity = first["capacity_bytes"]
    for previous, current in zip(samples, samples[1:]):
        if (current["backend"] != backend or current["capacity_bytes"] != capacity or
                (capacity == 0 and (previous["reused_pages"] or current["reused_pages"])) or
                current["utc_us"] <= previous["utc_us"] or
                any(current[field] < previous[field] for field in SNAPSHOT_PAGE_COUNTERS)):
            return {**report, "status": "invalid",
                    "reason": "snapshot backend, time, capacity or counters changed unexpectedly"}
    return dict(status="sampled", samples=len(samples), backend=backend, capacity_bytes=capacity,
                first_sample_utc_us=first["utc_us"], last_sample_utc_us=last["utc_us"],
                delta={field: last[field] - first[field] for field in SNAPSHOT_PAGE_COUNTERS},
                scope="Cumulative snapshot counters between the first and last samples inside the window.")


def analyze_gpu_timing_window(log, window, guest=None):
    begin, end = (round(window[field] * 1e6) for field in ("utc_begin", "utc_end"))
    anchor = guest.get("clock_anchor") if guest else None
    frames = defaultdict(dict)
    configuration = {}
    unavailable = {}
    marker_bounds = {}
    maximum_clock_skew_us = {}
    pm4 = {}
    snapshot_samples = []
    malformed_snapshots = 0
    malformed = 0
    for tag, prefix, fields in gpu_timing_records(log, markers=True):
        try:
            if tag == "gpu_timing_unavailable":
                unavailable[fields["backend"]] = fields["reason"]
                continue
            if tag == "gpu_timing_config":
                backend = fields["backend"]
                bits = gpu_timing_uint(fields, "timestamp_bits")
                if backend not in ("vulkan", "d3d12") or not 1 <= bits <= 64:
                    raise ValueError("invalid GPU timing configuration")
                config = {"timestamp_bits": bits}
                if "frequency_hz" in fields:
                    config["frequency_hz"] = gpu_timing_uint(fields, "frequency_hz")
                if "period_ns" in fields:
                    config["period_ns"] = numeric(fields["period_ns"])
                if any(not value for value in config.values()):
                    raise ValueError("timestamp period and frequency must be positive")
                for field in ("native_2x_attachments", "skip_known_zero_stencil_transfers"):
                    if field in fields:
                        value = gpu_timing_uint(fields, field)
                        if value > 1:
                            raise ValueError(f"invalid GPU timing configuration field {field}")
                        config[field] = value
                if "swap_post_effect" in fields:
                    config["swap_post_effect"] = gpu_timing_uint(fields, "swap_post_effect")
                if backend in configuration and configuration[backend] != config:
                    raise ValueError("GPU timestamp configuration changed during the run")
                configuration[backend] = config
                continue
            utc_us, clock_source, clock_skew_us = gpu_timing_marker_us(prefix, fields, anchor)
            if tag == "shared_memory_snapshots":
                if begin <= utc_us < end:
                    backend = fields.get("backend", "vulkan")  # Older Vulkan logs have no tag.
                    if backend not in ("vulkan", "d3d12"):
                        raise ValueError("unknown upload snapshot backend")
                    snapshot_samples.append(dict(utc_us=utc_us, backend=backend, **{
                        field: gpu_timing_uint(fields, field)
                        for field in ("capacity_bytes", *SNAPSHOT_PAGE_COUNTERS)}))
                continue
            if tag == "gpu_timing_pm4":
                if not begin <= utc_us < end:
                    continue
                swap = gpu_timing_uint(fields, "swap")
                if swap in pm4:
                    raise ValueError("duplicate PM4 swap ID")
                pm4[swap] = dict(swap=swap, utc_us=utc_us, **{
                    field: gpu_timing_uint(fields, field)
                    for field in ("host_us", "width", "height", *GPU_TIMING_PM4_COUNTERS)})
                continue
            backend = fields["backend"]
            if backend not in ("vulkan", "d3d12"):
                raise ValueError("unknown GPU timing backend")
            first_us, last_us = marker_bounds.get(backend, (utc_us, utc_us))
            marker_bounds[backend] = (min(first_us, utc_us), max(last_us, utc_us))
            if not begin <= utc_us < end:
                continue
            frame = gpu_timing_uint(fields, "frame")
            first = gpu_timing_uint(fields, "first_submission")
            last = gpu_timing_uint(fields, "last_submission")
            if last < first or frame in frames.get(backend, {}):
                raise ValueError("invalid GPU frame submission range or duplicate frame")
            receipt = dict(frame=frame, utc_us=utc_us, clock_source=clock_source,
                           first_submission=first, last_submission=last)
            for name in ("host_us", "swap", "frontbuffer_addr", "width", "height", "scale_x", "scale_y",
                         *DRAW_PASS_COUNTERS, *DRAW_PASS_EXIT_COUNTERS):
                if name in fields:
                    receipt[name] = gpu_timing_uint(fields, name)
            frames[backend][frame] = receipt
            if clock_skew_us is not None:
                maximum_clock_skew_us[backend] = max(maximum_clock_skew_us.get(backend, 0), clock_skew_us)
        except (KeyError, ValueError, OverflowError):
            if tag == "shared_memory_snapshots":
                malformed_snapshots += 1
            else:
                malformed += 1

    spans = defaultdict(lambda: defaultdict(dict))
    dropped = defaultdict(lambda: defaultdict(Counter))
    duplicate_submissions = defaultdict(set)
    attachment_timings = defaultdict(dict)
    attachment_batches = defaultdict(dict)
    invalid_attachment_batches = defaultdict(set)
    for tag, _, fields in gpu_timing_records(log, markers=False):
        try:
            backend = fields["backend"]
            frame = gpu_timing_uint(fields, "frame")
            receipt = frames.get(backend, {}).get(frame)
            if receipt is None:
                continue
            if tag == "gpu_timing_bounds":
                bounds = {field: gpu_timing_uint(fields, field) for field in DRAW_ATTACHMENT_BOUNDS_FIELDS}
                if ("draw_attachment_bounds" in receipt or
                    bounds["raster_bound_pixels"] > bounds["physical_pixels"] or
                    max(bounds["compact_uses"], bounds["multisampled_uses"]) > bounds["uses"]):
                    raise ValueError("invalid or duplicate draw attachment bounds")
                receipt["draw_attachment_bounds"] = bounds
                continue
            submission = gpu_timing_uint(fields, "submission")
            if not receipt["first_submission"] <= submission <= receipt["last_submission"]:
                raise ValueError("GPU submission is outside the frame")
            if tag == "gpu_timing_attachment":
                span = (frame, submission, gpu_timing_uint(fields, "span"))
                try:
                    count, slot, owner, work = gpu_attachment_owner(fields)
                    batch_count, slots = attachment_batches[backend].setdefault(span, (count, {}))
                    if count != batch_count or slot in slots:
                        raise ValueError("inconsistent GPU attachment batch")
                    slots[slot] = (owner, work)
                except (KeyError, ValueError):
                    invalid_attachment_batches[backend].add(span)
                    raise
                continue
            scope = fields["scope"]
            if scope not in GPU_TIMING_SCOPES:
                raise ValueError("unknown GPU scope")
            if tag == "gpu_timing_dropped":
                dropped[backend][frame][scope] += gpu_timing_uint(fields, "count")
                continue
            gpu_timing_uint(fields, "begin_tick")
            gpu_timing_uint(fields, "end_tick")
            duration = gpu_timing_uint(fields, "duration_ns")
            if scope == "attachment" and "span" in fields:
                span = (frame, submission, gpu_timing_uint(fields, "span"))
                if span in attachment_timings[backend]:
                    invalid_attachment_batches[backend].add(span)
                    raise ValueError("duplicate GPU attachment span")
                count = gpu_timing_uint(fields, "owners")
                if count > 5:
                    invalid_attachment_batches[backend].add(span)
                    raise ValueError("invalid GPU attachment batch size")
                attachment_timings[backend][span] = (duration, count)
                attachment_batches[backend].setdefault(span, (count, {}))
            frame_spans = spans[backend][frame]
            if scope == "submission":
                submission_ns = frame_spans.setdefault(scope, {})
                if submission in submission_ns:
                    duplicate_submissions[backend].add(frame)
                else:
                    submission_ns[submission] = duration
            else:
                frame_spans.setdefault(scope, []).append(duration)
        except (KeyError, ValueError):
            malformed += 1

    backends = {backend: summarize_gpu_timing_backend(
        markers, spans[backend], dropped[backend], duplicate_submissions[backend])
        for backend, markers in frames.items()}
    for backend, report in backends.items():
        first_us, last_us = marker_bounds[backend]
        report.update(marker_window_bracketed=first_us <= begin and end <= last_us,
                      first_marker_utc_us=first_us, last_marker_utc_us=last_us)
        skew_us = maximum_clock_skew_us.get(backend)
        report["max_frame_marker_clock_skew_ms"] = skew_us / 1000 if skew_us is not None else None
        report["pm4_linked_frames"] = sum(receipt.get("swap") in pm4 for receipt in report["frame_receipts"])
        for name, fields in (("draw_passes", DRAW_PASS_COUNTERS), ("draw_pass_exits", DRAW_PASS_EXIT_COUNTERS)):
            samples = [receipt for receipt in report["frame_receipts"] if all(field in receipt for field in fields)]
            if samples:
                report[name] = dict(samples=len(samples), **{
                    field: sum(receipt[field] for receipt in samples) for field in fields})
        report["attachment_work"] = summarize_gpu_attachment_work(
            attachment_timings[backend], attachment_batches[backend], invalid_attachment_batches[backend])
    pm4_summary = None
    if pm4:
        pm4_summary = dict(swaps=len(pm4), missing_swap_markers=max(pm4) - min(pm4) + 1 - len(pm4),
                           totals={field: sum(row[field] for row in pm4.values())
                                   for field in GPU_TIMING_PM4_COUNTERS},
                           swap_receipts=[row for _, row in sorted(pm4.items())])
    partial = malformed or any(skew > 50_000 for skew in maximum_clock_skew_us.values()) or any(
        report["incomplete_frames"] or report["missing_frame_markers"] or
        not report["marker_window_bracketed"] or any(report["dropped_spans"].values()) or
        report["attachment_work"]["rejected_batches"]
        for report in backends.values())
    return dict(status=("partial" if partial else "complete") if backends else "unavailable",
                malformed_records=malformed, guest_attempt=guest.get("attempt") if guest else None,
                backends=backends, configuration=configuration, unavailable=unavailable, pm4=pm4_summary,
                upload_snapshots=summarize_upload_snapshots(snapshot_samples, malformed_snapshots),
                frame_selection="Guest swap submission closes in the half-open song-clock window.",
                measurement_scope=("Native graphics queue timestamps. Frame GPU time sums complete submission "
                                   "spans. Pass scopes are inclusive and may overlap. Presentation spans cover "
                                   "guest output preparation. Host display observation is separate."))


def compare_native_orientation_gpu(log_windows):
    """Compare portrait and landscape windows selected from the same stable scene."""
    orientations = {}
    for orientation, (log, begin, end) in log_windows.items():
        start, stop = (datetime.fromisoformat(value).timestamp() for value in (begin, end))
        if stop <= start:
            raise ValueError(f"{orientation} window must have positive duration")
        timing = analyze_gpu_timing_window(log, dict(utc_begin=start, utc_end=stop))
        backend = timing["backends"].get("vulkan")
        result = dict(log=str(log), window=(begin, end), status=timing["status"],
                      reason=timing["unavailable"].get("vulkan"))
        orientations[orientation] = result
        if not backend:
            continue

        # Every receipt must identify the same target and scale. Never average
        # across an adaptive resize or compare two different pixel workloads.
        extents = {tuple(row.get(key) for key in ("width", "height", "scale_x", "scale_y"))
                   for row in backend["frame_receipts"]}
        if len(extents) != 1 or not all(next(iter(extents))):
            result.update(status="invalid", reason="target or draw scale changed or is missing")
            continue
        width, height, scale_x, scale_y = next(iter(extents))
        actual = (width * scale_x, height * scale_y)
        if actual[0] == actual[1] or (actual[0] < actual[1]) != (orientation == "portrait"):
            result.update(status="invalid", reason="guest target has the wrong orientation")
            continue
        rows = backend["frame_receipts"]
        bounds = [row["draw_attachment_bounds"] for row in rows if "draw_attachment_bounds" in row]
        if bounds:
            totals = {field: sum(row[field] for row in bounds) for field in DRAW_ATTACHMENT_BOUNDS_FIELDS}
            result["draw_attachment_bounds"] = dict(
                frames=len(bounds), **totals,
                raster_fraction=(totals["raster_bound_pixels"] / totals["physical_pixels"]
                                 if totals["physical_pixels"] else None),
                scope="Guest-pixel bounds summed per draw and bound attachment. "
                      "Repeated coverage counts again. This is not a fragment or memory-traffic count.")
        result.update(guest_size=(width, height), render_size=actual, draw_scale=(scale_x, scale_y),
                      frames=backend["frames"], complete_frames=backend["complete_frames"],
                      frame_gpu_ms=backend["frame_gpu_ms"], frame_budget_counts=backend["frame_budget_counts"],
                      per_frame_scope_ms={
                          scope: summarize_values([row["scope_sum_ms"].get(scope, 0.)
                                                   for row in rows if row["gpu_ms"] is not None and
                                                   not row["dropped_spans"].get(scope)])
                          for scope in ("draw", "resolve", "attachment", "present")
                          if any(scope in row["scope_sum_ms"] for row in rows)
                      },
                      attachment_work=backend["attachment_work"],
                      dropped_spans=backend["dropped_spans"])

    portrait, landscape = orientations["portrait"], orientations["landscape"]
    matched = (portrait.get("render_size") and landscape.get("render_size") and
               portrait["render_size"] == landscape["render_size"][::-1] and
               portrait["draw_scale"] == landscape["draw_scale"])
    valid = matched and all(row.get("complete_frames") for row in orientations.values())
    return dict(status=("complete" if all(row["status"] == "complete" for row in orientations.values())
                        else "partial") if valid else "unmatched",
                orientations=orientations,
                portrait_minus_landscape_gpu_median_ms=(
                    portrait["frame_gpu_ms"]["median"] - landscape["frame_gpu_ms"]["median"]
                    if valid else None),
                measurement_scope=("Operator selects the same scene in both windows. GPU scopes can overlap. "
                                   "Presentation measures guest output preparation; host display is separate."))


def full_song_route_window(checkpoints, clock_anchor):
    with Path(checkpoints).open(encoding="utf-8-sig") as stream:
        rows = [json.loads(line) for line in stream if line.strip()]
    active = [row for row in rows if row["checkpoint"] == "active_gameplay"]
    results = [row for row in rows if row["checkpoint"] == "results"]
    if (len(active) != 1 or len(results) != 1 or
            any(row["checkpoint"] in ("pause", "resume") for row in rows) or
            results[0]["status"] != "passed" or results[0]["render_verified"] is not True):
        raise ValueError("full-song capture requires one uninterrupted attempt and verified Results")
    begin, end = active[0]["trace_us"], results[0]["trace_us"]
    if not (isinstance(begin, int) and isinstance(end, int) and 0 < begin < end):
        raise ValueError("full-song checkpoint trace clocks must increase")
    utc_offset = clock_anchor["unix_us"] - clock_anchor["steady_us"]
    return dict(utc_begin=(utc_offset + begin) / 1e6, utc_end=(utc_offset + end) / 1e6,
                checkpoints_sha256=sha256(checkpoints),
                selection="Guest active-gameplay checkpoint through verified Results, including the finish transition.")


def analyze_song(capture_dir, log, begin, end, swapchain=None, guest_frames=None, gpu_timing=False,
                 full_song_checkpoints=None):
    capture_dir = Path(capture_dir)
    metadata = json.loads((capture_dir / "capture.json").read_text(encoding="utf-8"))
    path = capture_dir / "process.csv"
    with path.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    normalize_process_samples(rows)
    full = None
    if full_song_checkpoints:
        if not guest_frames:
            raise ValueError("full-song capture requires guest frame receipts")
        _, anchor = read_guest_frame_capture(guest_frames)
        route = full_song_route_window(full_song_checkpoints, anchor)
        full = analyze_performance_window(capture_dir, path, metadata, rows, log, route,
                                          swapchain, guest_frames, gpu_timing, require_guest=True)
    try:
        window = select_song_window(log, begin, end)
    except ValueError as error:
        if full is None:
            raise
        return dict(schema=1, full_song_route=full, fixed_song_window=dict(
            status="unavailable", song_seconds=[begin, end], reason=str(error)))
    result = analyze_performance_window(capture_dir, path, metadata, rows, log, window,
                                        swapchain, guest_frames, gpu_timing, require_guest=full is not None)
    if full is not None:
        if not route["utc_begin"] <= window["utc_begin"] < window["utc_end"] <= route["utc_end"]:
            raise ValueError("the matched interval lies outside the full-song route")
        if full["guest_frames"]["attempt"] != result["guest_frames"]["attempt"]:
            raise ValueError("full-song and matched intervals disagree on the gameplay attempt")
        result["full_song_route"] = full
    return result


def analyze_performance_window(capture_dir, path, metadata, rows, log, window, swapchain,
                               guest_frames, gpu_timing, require_guest=False):
    frequency = metadata["qpc_frequency"]
    first, last, samples = selected_process_windows(rows, window, frequency)
    elapsed = (window["qpc_end"] - window["qpc_begin"]) / frequency
    def delta(field):
        return (interpolate(last, field) - interpolate(first, field)) / 1e7
    cpu = delta("process_cpu_100ns")
    system = delta("system_kernel_100ns") + delta("system_user_100ns")
    idle = delta("system_idle_100ns")
    guest = None
    guest_capture_issue = None
    if guest_frames:
        try:
            guest = analyze_guest_frame_window(guest_frames, window)
        except (OSError, ValueError) as error:
            guest_capture_issue = str(error)
    if require_guest and guest is None:
        raise ValueError(f"full-song guest frame receipts are unavailable: {guest_capture_issue}")
    draws = guest["draw_count"] if guest else window["estimated_guest_draws"]
    if elapsed <= 0 or draws <= 0 or cpu < 0 or system <= 0 or not 0 <= idle <= system:
        raise ValueError("invalid time or counter delta in the selected window")
    # Include one adjacent process sample at each edge for the GPU counter,
    # since PDH is collected after the process QPC snapshot.
    gpu_samples = [row for row in rows if first[0]["qpc"] - frequency <= row["qpc"] <= last[1]["qpc"]]
    result = dict(schema=1, window=window, process_id=metadata["pid"], guest_frames=guest,
                  guest_frame_capture_issue=guest_capture_issue,
                  image_sha256=metadata.get("image_sha256"), source_sha256=sha256(path),
                  observed_seconds=elapsed, process_cpu_seconds=cpu,
                  process_cpu_ms_per_guest_draw=1000 * cpu / draws,
                  guest_draws_per_second=draws / elapsed,
                  guest_draw_count_source="recorded frames" if guest else "interpolated probe totals",
                  non_game_cpu_percent=max(0, 100 * (system - idle - cpu) / system),
                  process_samples=len(samples), capture_quality=capture_quality(capture_dir),
                  gpu_engines=analyze_gpu_engine_window(gpu_samples, window["qpc_begin"], window["qpc_end"],
                                                        frequency, draws),
                  limitations=["QPC bounds use interpolated process sample timestamps.",
                               "Per-draw wall time includes waits. Process CPU includes all target threads.",
                               "PresentMon rows describe presentation, not distinct guest frames."])
    for name in ("working_set_bytes", "private_bytes"):
        result[name + "_maximum"] = max((int(row[name]) for row in samples if row.get(name) and
            window["qpc_begin"] <= row["qpc"] < window["qpc_end"]), default=None)
    if gpu_timing:
        result["gpu_timing"] = analyze_gpu_timing_window(log, window, guest)
    if "thread_cpu" in metadata:
        try:
            reason = metadata["thread_cpu"].get("unavailable")
            if reason:
                raise ValueError(reason)
            result["thread_cpu"] = analyze_thread_cpu_window(capture_dir / "threads.ndjson", metadata["pid"],
                int(rows[0]["creation_100ns"]), window, frequency, cpu)
        except (KeyError, OSError, ValueError) as error:
            result["thread_cpu"] = dict(status="unavailable", reason=str(error))
    presentmon_path = capture_dir / "presentmon.csv"
    if metadata.get("presentmon", {}).get("guest_frames"):
        import presented_guest_frames

        if result["capture_quality"]["raw_capture_complete"]:
            try:
                result["presentmon_guest_frames"] = presented_guest_frames.analyze(
                    log, presentmon_path, metadata["pid"], window["qpc_begin"], window["qpc_end"],
                    frequency, swapchain=swapchain)
            except (OSError, ValueError) as error:
                result["presentmon_guest_frames"] = dict(status="unavailable", reason=str(error))
        else:
            result["presentmon_guest_frames"] = dict(
                status="unavailable", capture_issues=result["capture_quality"]["acceptance_issues"])
    elif presentmon_path.is_file() and result["capture_quality"]["raw_capture_complete"]:
        result["presentmon"] = analyze_presentmon(presentmon_path, metadata["pid"], swapchain,
                                                 window["qpc_begin"], window["qpc_end"])
    return result


def analyze_logs(path):
    lines = Path(path).read_text(encoding="utf-8-sig", errors="replace").splitlines()
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "shaders"))
    import shader_cache_trace as trace
    # The maintained report deliberately retains uncertainty and cumulative counters.
    import tempfile
    with tempfile.TemporaryDirectory() as temporary:
        output = Path(temporary) / "trace.json"
        trace.report_file(Path(path), output)
        compiled = json.loads(output.read_text(encoding="utf-8"))
    audio = [line for line in lines if re.search(
        r"Audio (?:starvation|queue totals|device largest callback gap|queue overflow)", line)]
    cache = [line for line in lines if "native pipeline cache" in line.lower()]
    probe = [dict(re.findall(r"(\w+)=([^\s]+)", line)) for line in lines if "framerate_probe:" in line]
    totals, gaps, phase_intervals = [], [], []
    for line in audio:
        total = re.search(r"Audio queue totals: (\d+) submitted, (\d+) starved frame\(s\)", line)
        if total:
            totals.append(dict(submitted_frames=int(total[1]), starved_frames=int(total[2]), raw=line))
        gap = re.search(r"(?:Audio device largest callback gap|largest callback gap) ([\d.]+) ms", line)
        if gap:
            gaps.append(dict(milliseconds=float(gap[1]), raw=line))
    for before, after in zip(compiled["phases"], compiled["phases"][1:]):
        if "t_us" in before and "t_us" in after:
            phase_intervals.append(dict(phase=before["phase"], begin_us=int(before["t_us"]),
                end_us=int(after["t_us"]), duration_us=int(after["t_us"]) - int(before["t_us"])))
    return dict(source_sha256=sha256(path), trace=compiled, audio_records=audio,
                audio_queue_totals=totals, audio_callback_gaps=gaps, phase_intervals=phase_intervals,
                native_cache_records=cache, framerate_windows=probe,
                limitations=["audio totals may be per-client or aggregate; never sum cumulative warnings",
                             "framerate windows and thresholded trace details cannot supply full frame quantiles",
                             "song_loading includes route/press-A waits; active_song is an input-enabled proxy"])


def schedule(pairs, backends):
    if pairs < 5:
        raise ValueError("matched acceptance requires at least five pairs per backend and cache state")
    result = []
    for backend in backends:
        for pair in range(1, pairs + 1):
            for build in (("baseline", "upgraded") if pair % 2 else ("upgraded", "baseline")):
                cold = f"{backend}-pair{pair:02d}-{build}-cold"
                for state in ("cold", "warm"):
                    result.append(dict(name=f"{backend}-pair{pair:02d}-{build}-{state}", backend=backend,
                                       pair=pair, build=build, cache_state=state,
                                       warm_from=cold if state == "warm" else None,
                                       workloads=["startup", "post_start_preparation", "song_load",
                                                  "steady_song", "menu_music_loading"],
                                       status="pending"))
    return dict(schema=1, created_utc=utc_now(), pairs=pairs, runs=result,
                requirement="same-build cold cache seeds its warm run only after a valid completed route")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    run = commands.add_parser("capture", help="attach sampler and optional pinned PresentMon; never launch game")
    run.add_argument("--pid", type=int)
    run.add_argument("--presentmon", type=Path)
    run.add_argument("--presentmon-guest-frames", action="store_true",
                     help="collect raw PresentMon QPC and display times for Vulkan guest swap attribution")
    run.add_argument("--gpu-engines", action="store_true", help="sample per-process GPU Engine time without ETW")
    run.add_argument("--thread-cpu", action="store_true", help="sample running CPU time of target threads")
    run.add_argument("--output", type=Path, required=True)
    run.add_argument("--interval", type=float, default=.25)
    run.add_argument("--duration", type=float, default=600)
    report = commands.add_parser("analyze")
    report.add_argument("--log", type=Path)
    report.add_argument("--samples", type=Path)
    report.add_argument("--presentmon", type=Path)
    report.add_argument("--capture", type=Path, help="capture directory for ETW integrity/exit checks")
    report.add_argument("--pid", type=int)
    report.add_argument("--swapchain")
    report.add_argument("--qpc-begin", type=int)
    report.add_argument("--qpc-end", type=int)
    report.add_argument("--budget-ms", type=float, default=1000 / 60)
    report.add_argument("--tolerance-ms", type=float, default=.05)
    report.add_argument("--output", type=Path, required=True)
    song = commands.add_parser("song", help="align process and GPU capture to an observed guest-song interval")
    song.add_argument("--log", type=Path, required=True)
    song.add_argument("--capture", type=Path, required=True)
    song.add_argument("--window", type=float, nargs=2, metavar=("BEGIN", "END"), required=True)
    song.add_argument("--swapchain")
    song.add_argument("--guest-frames", type=Path, help="optional guest-frame-timing.csv receipt")
    song.add_argument("--gpu-timing", action="store_true", help="report native GPU timestamp receipts")
    song.add_argument("--full-song-checkpoints", type=Path,
                      help="also report the verified uninterrupted route using checkpoints.jsonl")
    song.add_argument("--output", type=Path, required=True)
    guest_song = commands.add_parser("guest-song", help="analyze guest timing without a host sampler")
    guest_song.add_argument("--log", type=Path, required=True)
    guest_song.add_argument("--guest-frames", type=Path, required=True, help="guest-frame-timing.csv receipt")
    guest_song.add_argument("--window", type=float, nargs=2, metavar=("BEGIN", "END"), required=True)
    guest_song.add_argument("--gpu-timing", action="store_true", help="report native GPU timestamp receipts")
    guest_song.add_argument("--apple-display", type=Path, help="Apple native display timing CSV")
    guest_song.add_argument("--output", type=Path, required=True)
    orientation = commands.add_parser("orientation-gpu", help="compare two stable Vulkan frame windows")
    for name in ("portrait", "landscape"):
        orientation.add_argument(f"--{name}", nargs=3, required=True, metavar=("LOG", "BEGIN", "END"),
                                 help="game log and two ISO date-times in the log time zone")
    orientation.add_argument("--output", type=Path, required=True)
    plan = commands.add_parser("schedule", help="write inert ordered run inventory")
    plan.add_argument("--pairs", type=int, default=5)
    plan.add_argument("--backend", action="append", choices=("d3d12", "vulkan"))
    plan.add_argument("--output", type=Path, required=True)
    idle = commands.add_parser("idle", help="sample host CPU only and record a bounded idle preflight")
    idle.add_argument("--output", type=Path, required=True)
    idle.add_argument("--duration", type=float, default=15)
    idle.add_argument("--interval", type=float, default=.5)
    idle.add_argument("--mean-limit", type=float, default=5)
    idle.add_argument("--peak-limit", type=float, default=10)
    mark = commands.add_parser("mark", help="append an operator/harness workload boundary; no UI input")
    mark.add_argument("--label", required=True)
    mark.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "capture":
        capture(args)
    elif args.command == "idle":
        args.pid, args.presentmon = None, None
        capture(args)
        result = analyze_process(args.output / "process.csv")
        result.update(mean_limit=args.mean_limit, peak_limit=args.peak_limit)
        result["idle"] = (result["host_busy_percent_mean"] is not None and
                          result["host_busy_percent_mean"] <= args.mean_limit and
                          result["host_busy_percent_max"] <= args.peak_limit)
        write_json(args.output / "idle.json", result)
        if not result["idle"]:
            raise SystemExit(2)
    elif args.command == "schedule":
        write_json(args.output, schedule(args.pairs, list(dict.fromkeys(args.backend or ["d3d12", "vulkan"]))))
    elif args.command == "song":
        write_json(args.output, analyze_song(args.capture, args.log, *args.window, swapchain=args.swapchain,
                                            guest_frames=args.guest_frames, gpu_timing=args.gpu_timing,
                                            full_song_checkpoints=args.full_song_checkpoints))
    elif args.command == "guest-song":
        write_json(args.output, analyze_guest_song(args.log, args.guest_frames, *args.window,
                                                    gpu_timing=args.gpu_timing,
                                                    apple_display=args.apple_display))
    elif args.command == "orientation-gpu":
        write_json(args.output, compare_native_orientation_gpu(
            dict(portrait=args.portrait, landscape=args.landscape)))
    elif args.command == "mark":
        clock = WindowsSampler()
        try:
            row = clock.sample()
            row.update(label=args.label, qpc_frequency=clock.frequency)
            with args.output.open("a", encoding="utf-8") as stream:
                stream.write(json.dumps(row) + "\n")
        finally:
            clock.close()
    else:
        result = dict(schema=1, generated_utc=utc_now(), analyzer_sha256=sha256(__file__),
                      present_frame_quantiles="unmeasured")
        if args.samples:
            result["process"] = analyze_process(args.samples)
        if args.log:
            result["game"] = analyze_logs(args.log)
        if args.presentmon:
            if args.budget_ms <= 0 or args.tolerance_ms < 0:
                parser.error("budget must be positive and tolerance nonnegative")
            if args.capture and args.presentmon.resolve() != (args.capture / "presentmon.csv").resolve():
                parser.error("--presentmon must refer to the specified --capture directory")
            result["presentmon"] = analyze_presentmon(args.presentmon, args.pid, args.swapchain,
                args.qpc_begin, args.qpc_end, args.budget_ms, args.tolerance_ms)
            result["present_frame_quantiles"] = "measured from selected PresentMon rows only"
        if args.capture:
            result["capture_quality"] = capture_quality(args.capture)
        if len(result) == 4:
            parser.error("analyze needs --samples, --log or --presentmon")
        write_json(args.output, result)


if __name__ == "__main__":
    main()
