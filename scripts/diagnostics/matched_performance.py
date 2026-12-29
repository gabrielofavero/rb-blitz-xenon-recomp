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
import shutil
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
DRAW_PASS_PIXEL_COUNTERS = ("draw_pass_full_pixels", "draw_pass_render_pixels")
DRAW_PASS_STORE_COUNTERS = ("draw_pass_store_color_total", "draw_pass_store_depth_stencil_total",
                            "draw_pass_store_color_eligible", "draw_pass_store_depth_stencil_eligible",
                            "draw_pass_store_none_color", "draw_pass_store_none_depth_stencil")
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
WINDOWS_RENDER_ARMS = {
    "d3d12-auto": ("d3d12", "", ("rtv", "rov")),
    "d3d12-rtv": ("d3d12", "rtv", ("rtv",)),
    "vulkan-fbo": ("vulkan", "fbo", ("fbo",)),
}
WINDOWS_RENDER_PATH = re.compile(
    r"\brender_path: backend=(\w+) path=(\w+) native_2x_attachments=([01])\b")
WINDOWS_MSAA_2X_BACKING = re.compile(
    r"\bmsaa_2x_backing: backend=(\w+) attachment=(color|depth_stencil) host_samples=(\d+) "
    r"width=(\d+) height=(\d+) format=(\d+) allocation_bytes=(\d+)\b")
WINDOWS_RENDER_BACKEND = re.compile(r"\bhost_system: renderer_selected=(\w+)\b")
WINDOWS_STALL_TRACE = re.compile(
    r'shader_trace: event=\w+ phase=\w+ end_phase=\w+ site="?([^"\s]+)"? '
    r'key=\w+ variant=\w+ begin_us=(\d+) end_us=(\d+) duration_us=(\d+)')
WINDOWS_STALL_SITES = frozenset(("gpu.command_ring_empty", "d3d12.queue_execute", "d3d12.dxgi_present",
                                "submission", "out-of-submission", "audio.driver_callback"))
WINDOWS_STALL_THRESHOLD_US = 50_000
WINDOWS_ADAPTER_LOGS = {
    "d3d12": re.compile(r"\bDXGI adapter: (.+) \(vendor 0x([\da-fA-F]+), device 0x([\da-fA-F]+)\)"),
    "vulkan": re.compile(r"\bVulkan device '(.+)': API [\d.]+, vendor 0x([\da-fA-F]+), device 0x([\da-fA-F]+)"),
}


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


class GlobalMemoryStatus(C.Structure):
    _fields_ = [("length", W.DWORD), ("memory_load", W.DWORD)] + [
        (name, C.c_ulonglong) for name in (
            "total_physical", "available_physical", "total_pagefile", "available_pagefile",
            "total_virtual", "available_virtual", "available_extended_virtual")]


class ProcessIoCounters(C.Structure):
    _fields_ = [(name, C.c_ulonglong) for name in (
        "read_operations", "write_operations", "other_operations",
        "read_bytes", "write_bytes", "other_bytes")]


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
            "GlobalMemoryStatusEx": ([C.POINTER(GlobalMemoryStatus)], W.BOOL),
            "GetProcessIoCounters": ([W.HANDLE, C.POINTER(ProcessIoCounters)], W.BOOL),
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
        physical = GlobalMemoryStatus()
        physical.length = C.sizeof(physical)
        available = self.api.GlobalMemoryStatusEx(C.byref(physical))
        for field, source in (("system_total_physical_bytes", "total_physical"),
                              ("system_available_physical_bytes", "available_physical"),
                              ("system_memory_load_percent", "memory_load")):
            row[field] = getattr(physical, source) if available else None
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
                                  ("process_page_fault_count", "PageFaultCount"),
                                  ("peak_commit_bytes", "PeakPagefileUsage")):
                row[field] = getattr(memory, source) if available else None
            io = ProcessIoCounters()
            available = self.api.GetProcessIoCounters(self.handle, C.byref(io))
            for field in ("read_operations", "write_operations", "read_bytes", "write_bytes"):
                row["process_" + field] = getattr(io, field) if available else None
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
    resource_rows = [dict(row, resource_clock=int(row["monotonic_ns"])) for row in rows]
    result["memory_io"] = analyze_memory_io_window(resource_rows,
        (resource_rows[0], resource_rows[0], 0), (resource_rows[-1], resource_rows[-1], 0),
        resource_rows[0]["resource_clock"], resource_rows[-1]["resource_clock"], "resource_clock",
        include_end=True)
    return result


def analyze_memory_io_window(rows, first, last, begin, end, clock="qpc", include_end=False):
    """Keep sampled memory gauges separate from interpolated cumulative process counters."""
    def unsigned(value):
        if isinstance(value, bool) or value is None or str(value).strip() == "":
            raise ValueError("missing counter")
        number = int(value)
        if str(number) != str(value).strip() or number < 0:
            raise ValueError("invalid unsigned counter")
        return number

    gauges = {}
    selected = [row for row in rows if begin <= row[clock] and
                (row[clock] <= end if include_end else row[clock] < end)]
    for name in ("system_total_physical_bytes", "system_available_physical_bytes",
                 "system_memory_load_percent", "working_set_bytes", "private_bytes"):
        values, invalid = [], 0
        for row in selected:
            try:
                value = unsigned(row.get(name))
                if name == "system_memory_load_percent" and value > 100:
                    raise ValueError("memory load exceeds 100 percent")
                values.append(value)
            except (TypeError, ValueError, OverflowError):
                invalid += 1
        gauges[name] = dict(status="partial" if values and invalid else "measured" if values else "unavailable",
                            minimum=min(values, default=None), maximum=max(values, default=None),
                            samples=len(values), invalid_or_missing_samples=invalid)

    counters = {}
    brackets = [row for row in rows if first[0][clock] <= row[clock] <= last[1][clock]]
    for name in ("process_page_fault_count", "process_read_operations", "process_read_bytes",
                 "process_write_operations", "process_write_bytes"):
        try:
            values = [unsigned(row.get(name)) for row in brackets]
            if len(values) < 2:
                raise ValueError("fewer than two counter samples")
            if any(b < a for a, b in zip(values, values[1:])):
                raise ValueError("counter reset or wrap inside the window brackets")
            def at(boundary):
                before, after, fraction = boundary
                a, b = unsigned(before.get(name)), unsigned(after.get(name))
                return a + fraction * (b - a)
            counters[name] = dict(status="measured", delta=at(last) - at(first), samples=len(values))
        except (TypeError, ValueError, OverflowError) as error:
            counters[name] = dict(status="unavailable", delta=None, reason=str(error))
    return dict(gauges=gauges, counters=counters,
                scope="Memory gauges are sampled observations within the selected window. "
                      "Counter deltas interpolate the window boundaries. Page faults include all process "
                      "faults, not specifically hard faults. Process I/O is logical I/O and does not "
                      "establish physical storage traffic.")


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


def windows_pacing_values(row):
    mode, fps_limit = row["pace_mode"], int(row["fps_limit"])
    request_us = int(row["pace_sleep_requested_us"])
    elapsed_us = int(row["pace_wait_elapsed_us"])
    if (mode not in ("uncapped", "discovery", "no_wait", "sleep") or
            fps_limit < 0 or (fps_limit == 0) != (mode == "uncapped") or
            request_us < 0 or elapsed_us < 0 or (mode != "sleep" and (request_us or elapsed_us))):
        raise ValueError("inconsistent pacing receipt")
    return mode, fps_limit, request_us, elapsed_us


def summarize_windows_pacing(draws):
    if not draws or not {"fps_limit", "pace_mode", "pace_sleep_requested_us",
                         "pace_wait_elapsed_us"}.issubset(draws[0]):
        return dict(status="unavailable", reason="Windows draw pacing receipts are absent")
    modes, fps_limits = Counter(), Counter()
    requested, elapsed = [], []
    invalid = 0
    for row in draws:
        try:
            mode, fps_limit, request_us, elapsed_us = windows_pacing_values(row)
        except (TypeError, ValueError):
            invalid += 1
            continue
        modes[mode] += 1
        fps_limits[str(fps_limit)] += 1
        if mode == "sleep":
            requested.append(request_us / 1000)
            elapsed.append(elapsed_us / 1000)
    return dict(status="partial" if invalid else "complete", invalid_draws=invalid,
                mode_counts=dict(modes), fps_limit_counts=dict(fps_limits),
                sleep_requested_ms=summarize_values(requested), wait_elapsed_ms=summarize_values(elapsed),
                wait_over_requested_ms=summarize_values([actual - target for actual, target in zip(elapsed, requested)]),
                scope="Wall time around the FPS-cap wait. Thread CPU time is measured separately.")


def analyze_windows_stalls(draws, log):
    intervals, omitted = [], 0
    for current, following in zip(draws, draws[1:]):
        begin, end, next_begin = int(current["begin_us"]), int(current["end_us"]), int(following["begin_us"])
        interval = next_begin - begin
        if interval < WINDOWS_STALL_THRESHOLD_US:
            continue
        try:
            draw_id, next_id = int(current["draw_id"]), int(following["draw_id"])
        except (KeyError, TypeError, ValueError):
            omitted += 1
            continue
        if next_id != draw_id + 1 or end > next_begin:
            omitted += 1
            continue
        between_us = next_begin - end
        try:
            _, _, request_us, wait_us = windows_pacing_values(current)
            if wait_us > between_us:
                raise ValueError("pacing wait exceeds the gap between draws")
        except (TypeError, ValueError):
            wait_us = request_us = None
        intervals.append(dict(draw_id=draw_id, begin_us=begin, next_begin_us=next_begin,
                              interval_us=interval, draw_us=end - begin, between_draws_us=between_us,
                              pace_wait_us=wait_us, pace_requested_us=request_us,
                              other_between_draws_us=None if wait_us is None else between_us - wait_us,
                              trace_overlaps=[]))

    trace_seen = False
    if intervals:
        ends = [row["next_begin_us"] for row in intervals]
        with Path(log).open(encoding="utf-8-sig", errors="replace") as stream:
            for line in stream:
                if "shader_trace:" not in line:
                    continue
                trace_seen = True
                match = WINDOWS_STALL_TRACE.search(line)
                if not match or match[1] not in WINDOWS_STALL_SITES:
                    continue
                begin, end, duration = (int(match[field]) for field in (2, 3, 4))
                if end <= begin or duration != end - begin:
                    continue
                # An operation may span several draw intervals. Clip each overlap
                # independently, and keep the original clocks for trace replay.
                index = bisect_left(ends, begin + 1)
                while index < len(intervals) and intervals[index]["begin_us"] < end:
                    row = intervals[index]
                    overlap = min(end, row["next_begin_us"]) - max(begin, row["begin_us"])
                    row["trace_overlaps"].append(dict(site=match[1], begin_us=begin, end_us=end,
                                                      overlap_us=overlap))
                    index += 1
    return dict(threshold_us=WINDOWS_STALL_THRESHOLD_US, omitted_intervals=omitted,
                trace_observed=trace_seen if intervals else None, intervals=intervals,
                scope="Start-to-start guest draw intervals. Draw wall time includes waits. "
                      "Trace overlap is temporal and may include work on other threads. "
                      "Unlogged spans and desktop scheduling require additional evidence.")


def analyze_guest_frame_window(path, window, log=None):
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
    draws = sorted((row for row in samples if row["event"] == "draw"), key=lambda row: int(row["begin_us"]))
    draw_starts = [int(row["begin_us"]) for row in draws]
    swaps = sorted(int(row["end_us"]) for row in samples if row["event"] == "swap")
    pacing = summarize_windows_pacing(draws)
    result = dict(source_sha256=sha256(path), attempt=attempts.pop(), draw_count=len(draws),
                  clock_anchor=anchor, swap_count=len(swaps), windows_pacing=pacing,
                  draw_wall_ms=summarize_values([(int(row["end_us"]) - int(row["begin_us"])) / 1000
                                                 for row in draws]),
                  draw_interval_ms=summarize_values([(b - a) / 1000
                                                     for a, b in zip(draw_starts, draw_starts[1:])]),
                  swap_interval_ms=summarize_values([(b - a) / 1000 for a, b in zip(swaps, swaps[1:])]))
    if log is not None and pacing["status"] != "unavailable":
        result["windows_stalls"] = analyze_windows_stalls(draws, log)
    return result


def analyze_apple_display_window(path, window, anchor, platform="Apple"):
    fields = ("present_id", "guest_swap", "submit_steady_us", "result", "actual_present_ns")
    stage_fields = ("fence_wait_us", "acquire_us", "record_us", "overlay_us", "submit_us",
                    "queue_present_us")
    extent_fields = ("drawable_width", "drawable_height", "mailbox_width", "mailbox_height")
    paint_fields = stage_fields + extent_fields + ("overlays",)
    with Path(path).open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        has_host_paint = reader.fieldnames == list(fields + paint_fields)
        if not has_host_paint and reader.fieldnames != list(fields):
            raise ValueError(f"invalid {platform} display timing receipt header")
        rows = [tuple(int(row[field]) for field in reader.fieldnames) for row in reader]
    if not rows:
        return dict(status="unavailable", reason=f"no {platform} display timing receipts")

    prior_id, prior_submit = rows[0][0] - 1, 0
    for present_id, swap, submit_us, result, actual_ns, *paint in rows:
        if (present_id != prior_id + 1 or present_id < 1 or swap < 0 or submit_us <= 0 or
                submit_us < prior_submit or not -2**31 <= result < 2**31 or actual_ns < 0):
            raise ValueError(f"invalid sequence in {platform} display timing receipts")
        prior_id, prior_submit = present_id, submit_us
        if has_host_paint and (any(not 0 <= value < 2**32 for value in paint) or
                               paint[-1] not in (0, 1)):
            raise ValueError(f"invalid host paint metrics in {platform} display timing receipts")

    begin, end = [round(window[field] * 1e6) - anchor["unix_us"] + anchor["steady_us"]
                  for field in ("utc_begin", "utc_end")]
    if end <= begin:
        raise ValueError(f"{platform} display timing window must span at least one microsecond")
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
                  runtime_requirement=("Android surface timing requires valid driver display observations; "
                                       "Quest panel timing is independent of headset-wide display cadence."
                                       if platform == "Android" else
                                       "Display qualification requires a verified patched MoltenVK binary."),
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
    guest = analyze_guest_frame_window(guest_frames, window, log)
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


def summarize_draw_pass_attribution(receipts, submissions, draw_passes, invalid_frames):
    positions = defaultdict(lambda: dict(submission_ms=[], draw_ms=[], pass_counts=[],
                                         pass_positions_ms=defaultdict(list)))
    complete = 0
    for receipt in receipts:
        frame = receipt["frame"]
        draws = draw_passes.get(frame, {})
        if (receipt["gpu_ms"] is None or frame in invalid_frames or
                receipt["dropped_spans"].get("draw") or
                sum(len(passes) for passes in draws.values()) != receipt.get("draw_pass_starts")):
            continue
        complete += 1
        for position, (submission, duration) in enumerate(sorted(submissions[frame]["submission"].items()), 1):
            samples = positions[position]
            passes = draws.get(submission, {})
            samples["submission_ms"].append(duration / 1e6)
            samples["draw_ms"].append(sum(passes.values()) / 1e6)
            samples["pass_counts"].append(len(passes))
            for ordinal, span in enumerate(sorted(passes), 1):
                samples["pass_positions_ms"][ordinal].append(passes[span] / 1e6)
    return dict(status="complete" if complete == len(receipts) else "partial",
                complete_frames=complete, incomplete_frames=len(receipts) - complete,
                submission_positions={position: dict(
                    submission_ms=summarize_values(samples["submission_ms"]),
                    draw_ms=summarize_values(samples["draw_ms"]),
                    pass_counts=summarize_values(samples["pass_counts"]),
                    pass_positions_ms={ordinal: summarize_values(values) for ordinal, values in
                                       sorted(samples["pass_positions_ms"].items())})
                    for position, samples in sorted(positions.items())},
                scope="Ordinary render-pass intervals include pass load/store and synchronization. "
                      "Pass and submission positions are 1-based within each submission and frame, respectively.")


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
                for field in ("native_2x_attachments", "skip_known_zero_stencil_transfers", "draw_pass_timing"):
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
    draw_passes = defaultdict(lambda: defaultdict(dict))
    invalid_draw_frames = set()
    time_draw_passes = configuration.get("vulkan", {}).get("draw_pass_timing") == 1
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
            if backend == "vulkan" and scope == "draw" and time_draw_passes:
                passes = draw_passes[frame][submission]
                try:
                    span = gpu_timing_uint(fields, "span")
                    if span in passes:
                        raise ValueError("duplicate GPU draw-pass span")
                    passes[span] = duration
                except (KeyError, ValueError):
                    invalid_draw_frames.add(frame)
                    raise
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
        if backend == "vulkan" and time_draw_passes:
            report["draw_pass_attribution"] = summarize_draw_pass_attribution(
                report["frame_receipts"], spans[backend], draw_passes, invalid_draw_frames)
    pm4_summary = None
    if pm4:
        pm4_summary = dict(swaps=len(pm4), missing_swap_markers=max(pm4) - min(pm4) + 1 - len(pm4),
                           totals={field: sum(row[field] for row in pm4.values())
                                   for field in GPU_TIMING_PM4_COUNTERS},
                           swap_receipts=[row for _, row in sorted(pm4.items())])
    partial = malformed or any(skew > 50_000 for skew in maximum_clock_skew_us.values()) or any(
        report["incomplete_frames"] or report["missing_frame_markers"] or
        not report["marker_window_bracketed"] or any(report["dropped_spans"].values()) or
        report["attachment_work"]["rejected_batches"] or
        report.get("draw_pass_attribution", {}).get("incomplete_frames")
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


def analyze_windows_extent_window(log, window):
    """Carry changed-state receipts into the window without including superseded startup sizes."""
    backends = {name: [] for name in ("d3d12", "vulkan")}
    unplaced = Counter()
    try:
        lines = Path(log).read_text(encoding="utf-8-sig", errors="replace").splitlines()
    except OSError as error:
        return dict(status="unavailable", reason=str(error), backends={})
    for line in lines:
        match = re.search(r"\bswapdims (d3d12|vulkan):\s*(.*)", line)
        if not match:
            continue
        backend, text = match.groups()
        stamp = LOG_TIMESTAMP.search(line)
        try:
            utc = datetime.fromisoformat(stamp[0]).timestamp() if stamp else None
        except ValueError:
            utc = None
        if utc is None:
            unplaced[backend] += 1
            continue
        extent = None
        try:
            pairs = re.findall(r"(\w+)=(\S+)", text)
            fields = dict(pairs)
            if len(fields) != len(pairs):
                raise ValueError("duplicate extent field")
            extent = {}
            dimensions = ["guest_output", "packet", "packet_unscaled", "resolve_dest_scaled", "draw_scale"]
            if backend == "d3d12" or "display" in fields:
                dimensions.append("display")
            for name in dimensions:
                if not re.fullmatch(r"[1-9]\d*x[1-9]\d*", fields.get(name, "")):
                    raise ValueError("invalid extent dimension")
                extent[name] = [int(value) for value in fields[name].split("x")]
            if fields.get("source_is_scaled") not in ("true", "false"):
                raise ValueError("invalid scaled-source flag")
            extent["source_is_scaled"] = fields["source_is_scaled"] == "true"
        except (TypeError, ValueError):
            extent = None
        backends[backend].append(dict(utc=utc, extent=extent))
    results = {}
    for backend, events in backends.items():
        events.sort(key=lambda event: event["utc"])
        before = [event for event in events if event["utc"] <= window["utc_begin"]]
        selected = before[-1:] + [event for event in events
            if window["utc_begin"] < event["utc"] < window["utc_end"]]
        extents = []
        for event in selected:
            if event["extent"] is not None and event["extent"] not in extents:
                extents.append(event["extent"])
        invalid = sum(event["extent"] is None for event in selected) + unplaced[backend]
        covered = bool(before and before[-1]["extent"] is not None)
        status = "unavailable" if invalid or not covered else "changed" if len(extents) > 1 else "stable"
        results[backend] = dict(status=status, covers_window_start=covered, extents=extents,
            receipts=selected, invalid_or_unplaced_receipts=invalid)
    available = [value for value in results.values() if value["status"] != "unavailable"]
    return dict(status="measured" if available else "unavailable", backends=results,
        scope="Guest output, swap packet, resolve source and draw scale are renderer receipts. "
              "The latest receipt carries forward until a change is logged. The display field is "
              "logical metadata; physical client extent and display cadence are unmeasured here.")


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
            guest = analyze_guest_frame_window(guest_frames, window, log)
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
    result["memory_io"] = analyze_memory_io_window(samples, first, last,
                                                   window["qpc_begin"], window["qpc_end"])
    result["windows_extents"] = analyze_windows_extent_window(log, window)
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


def windows_render_schedule(blocks, window, fps_limit):
    begin, end = window
    if blocks < 1:
        raise ValueError("the renderer comparison needs at least one block")
    if not (math.isfinite(begin) and math.isfinite(end) and 0 <= begin < end):
        raise ValueError("song window requires increasing nonnegative seconds")
    arms = {name: dict(cache_id=name, arguments=[f"--gpu.driver={backend}",
                f"--gpu.{backend}.render_target_path={path}"])
            for name, (backend, path, _) in WINDOWS_RENDER_ARMS.items()}
    order = list(arms)
    runs = []
    for block in range(blocks):
        for offset in range(len(order)):
            arm = order[(block + offset) % len(order)]
            runs.append(dict(name=f"block{block + 1:02d}-{arm}", arm=arm, block=block + 1))
    return dict(schema=1, song_window_seconds=[begin, end], cache_state="warm", arms=arms, runs=runs,
                common_arguments=[f"--blitz.gpu.fps_limit={fps_limit}",
                                  "--blitz.diagnostics.probe_framerate=true",
                                  "--blitz.diagnostics.probe_frame_timing=true"])


def windows_renderer_receipt(log, arm):
    """Check the actual selected Windows adapter and render path after manual capture."""
    expected_backend, _, accepted_paths = WINDOWS_RENDER_ARMS[arm]
    backends, paths, adapters, backing = set(), set(), set(), set()
    with Path(log).open(encoding="utf-8-sig", errors="replace") as stream:
        for line in stream:
            if match := WINDOWS_RENDER_BACKEND.search(line):
                backends.add(match[1])
            if match := WINDOWS_RENDER_PATH.search(line):
                paths.add((match[1], match[2], match[3] == "1"))
            if match := WINDOWS_ADAPTER_LOGS[expected_backend].search(line):
                adapters.add((match[1], int(match[2], 16), int(match[3], 16)))
            if (match := WINDOWS_MSAA_2X_BACKING.search(line)) and match[1] == expected_backend:
                backing.add((match[2], *map(int, match.groups()[2:])))

    observed_backend = next(iter(backends)) if len(backends) == 1 else None
    path = next(iter(paths)) if len(paths) == 1 else None
    adapter = next(iter(adapters)) if len(adapters) == 1 else None
    missing, conflicts = [], []
    if not backends:
        missing.append("selected backend receipt is absent")
    elif backends != {expected_backend}:
        conflicts.append("selected backend differs from the planned arm")
    if not paths:
        missing.append("actual render path receipt is absent")
    elif not path or path[0] != expected_backend or path[1] not in accepted_paths:
        conflicts.append("actual render path differs from the planned arm or changed during the log")
    if not adapters:
        missing.append("selected adapter receipt is absent")
    elif not adapter:
        conflicts.append("more than one adapter was logged for the planned backend")
    result = dict(arm=arm, status="mismatch" if conflicts else "unverified" if missing else "verified",
                  backend=observed_backend, render_path=path[1] if path else None,
                  native_2x_attachments=path[2] if path else None,
                  adapter=dict(name=adapter[0], vendor_id=f"0x{adapter[1]:04x}",
                               device_id=f"0x{adapter[2]:04x}") if adapter else None,
                  issues=conflicts + missing)
    if backing:
        allocations = [dict(attachment=attachment, host_samples=samples, width=width, height=height,
                            format=format_id, allocation_bytes=size)
                       for attachment, samples, width, height, format_id, size in sorted(backing)]
        expected_samples = (2 if path[2] else 4) if path and path[1] in ("rtv", "fbo") else None
        status = "unverified"
        if expected_samples is not None:
            if any(item["host_samples"] != expected_samples for item in allocations):
                status = "mismatch"
            elif {item["attachment"] for item in allocations} == {"color", "depth_stencil"}:
                status = "native" if expected_samples == 2 else "emulated"
        result["guest_2x_backing"] = dict(status=status, allocations=allocations)
    return result


def android_adb(explicit):
    if explicit:
        return str(explicit)
    installed = shutil.which("adb")
    if installed:
        return installed
    executable = "adb.exe" if sys.platform == "win32" else "adb"
    sdk_roots = [os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")]
    if os.environ.get("LOCALAPPDATA"):
        sdk_roots.append(str(Path(os.environ["LOCALAPPDATA"]) / "Android/Sdk"))
    for root in filter(None, sdk_roots):
        candidate = Path(root) / "platform-tools" / executable
        if candidate.is_file():
            return str(candidate)
    raise ValueError("adb is unavailable; pass --adb or configure the Android SDK")


def android_collect(args):
    """Read existing Android logs and OS diagnostics without launching a title."""
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+", args.package):
        raise ValueError("invalid package name")
    adb = android_adb(args.adb)
    devices = subprocess.run([adb, "devices", "-l"], capture_output=True, text=True, check=True,
                             timeout=15)
    online = [line.split()[0] for line in devices.stdout.splitlines()
              if len(line.split()) >= 2 and line.split()[1] == "device"]
    if args.serial:
        if args.serial not in online:
            raise ValueError(f"requested device {args.serial} is unavailable")
        serial = args.serial
    elif len(online) == 1:
        serial = online[0]
    else:
        raise ValueError("select one online adb device with --serial")
    output = args.output
    output.mkdir(parents=True)
    (output / "adb-devices.txt").write_text(devices.stdout, encoding="utf-8")
    metadata = dict(schema=1, collected_begin_utc=utc_now(), package=args.package, serial=serial,
                    label=args.label, song_id=args.song_id, cache_state=args.cache_state,
                    captures={}, limitations=["All OS snapshots describe collection time, not past gameplay.",
                                               "No app launch, cache reset, settings change or input is performed."])

    def read(name, *command):
        start = utc_now()
        try:
            result = subprocess.run([adb, "-s", serial, *command], capture_output=True, timeout=45)
        except subprocess.TimeoutExpired:
            metadata["captures"][name] = dict(status="timeout", begin_utc=start, end_utc=utc_now())
            return None
        receipt = dict(status="collected" if result.returncode == 0 else "unavailable",
                       returncode=result.returncode, begin_utc=start, end_utc=utc_now())
        metadata["captures"][name] = receipt
        if result.returncode:
            receipt["error"] = (result.stderr or result.stdout).decode("utf-8", errors="replace").strip()
            return None
        path = output / name
        path.write_bytes(result.stdout)
        receipt.update(bytes=path.stat().st_size, sha256=sha256(path))
        return result.stdout

    def private(name, path=None):
        # A non-PTY shell retains the remote command's exit status. exec-out
        # can report success when cat emitted a missing-file error instead.
        return read(name, "shell", "-T", "run-as", args.package, "cat",
                    "files/user/Diagnostics/" + (path or name))

    def identities(name):
        return read(name, "shell", "run-as", args.package, "ls", "-i", "files/user/Diagnostics")

    before_pid = read("pid-before.txt", "shell", "pidof", args.package)
    receipts = ("session-info.txt", "previous-session-info.txt")
    before = {name: private(name) for name in receipts}
    before_identities = identities("diagnostics-before.txt")
    for name in ("game.1.log", "game.log", "previous.1.log", "previous.log", "guest-frame-timing.csv",
                 "android-display-timing.csv"):
        private(name)
    after_identities = identities("diagnostics-after.txt")
    after = {name: private("after-" + name, name) for name in receipts}
    after_pid = read("pid-after.txt", "shell", "pidof", args.package)
    for prefix, name in (("current", receipts[0]), ("previous", receipts[1])):
        same = before[name] is not None and before[name] == after[name]
        metadata[prefix + "_session_receipt_stable"] = same
    metadata["app_observed_running"] = bool((before_pid or b"").strip() or (after_pid or b"").strip())
    if metadata["app_observed_running"]:
        metadata["limitations"].append("App process existed during collection; logs may append or rotate. "
                                        "Collect after a clean game exit for final frame receipts.")
    for prefix, files, name in (("current", ("game.1.log", "game.log"), "current.log"),
                                ("previous", ("previous.1.log", "previous.log"), "previous-combined.log")):
        # Logs are rolled in pairs. Check inode identities to detect a rotation while copying.
        def part_identities(listing):
            return [line for line in (listing or b"").splitlines()
                    if any(line.split()[-1:] == [filename.encode()] for filename in files)]

        unchanged = (before_identities is not None and after_identities is not None and
                     sorted(part_identities(before_identities)) == sorted(part_identities(after_identities)))
        parts = [output / filename for filename in files if (output / filename).is_file()]
        if metadata[prefix + "_session_receipt_stable"] and unchanged and parts:
            combined = output / name
            with combined.open("wb") as stream:
                for path in parts:
                    data = path.read_bytes()
                    stream.write(data)
                    if data and not data.endswith(b"\n"):
                        stream.write(b"\n")
            metadata[prefix + "_log"] = dict(filename=name, parts=[path.name for path in parts],
                                             sha256=sha256(combined))
        elif parts:
            metadata["limitations"].append(f"{prefix} session receipt or log identities changed while collecting; "
                                            "raw parts retained without combining them.")
    read("package.txt", "shell", "dumpsys", "package", args.package)
    paths = read("apk-paths.txt", "shell", "pm", "path", args.package)
    for index, line in enumerate((paths or b"").decode("utf-8", errors="replace").splitlines()):
        if line.startswith("package:") and re.fullmatch(r"/[A-Za-z0-9/_.=+~-]+\.apk", line[8:]):
            read(f"apk-{index}-sha256.txt", "shell", "sha256sum", line[8:])
    for prop in ("ro.product.model", "ro.product.cpu.abilist", "ro.soc.model", "ro.build.version.release",
                 "ro.build.version.sdk", "ro.build.fingerprint"):
        read(prop + ".txt", "shell", "getprop", prop)
    read("page-size.txt", "shell", "getconf", "PAGE_SIZE")
    read("vk.json", "shell", "cmd", "gpu", "vkjson")
    read("thermalservice.txt", "shell", "dumpsys", "thermalservice")
    if args.logcat_lines:
        read("logcat.txt", "logcat", "-d", "-t", str(args.logcat_lines), "-v", "threadtime")
    metadata["collected_end_utc"] = utc_now()
    write_json(output / "android-capture.json", metadata)
    if "current_log" not in metadata and "previous_log" not in metadata:
        raise ValueError("no stable session log was collected; check run-as access or app restart. "
                         "Partial evidence is in the capture directory.")


def duration_statistics(values, budget_ms):
    result = summarize_values(values)
    result.update(mean=sum(values) / len(values) if values else None,
                  over_budget=sum(value > budget_ms for value in values), budget_ms=budget_ms)
    return result


def android_sampled_gpu_statistics(log, intervals, budget_ms):
    """Summarize complete sampled submissions without implying full frame coverage."""
    markers, submissions, invalid = {}, defaultdict(dict), set()
    scoped_spans = defaultdict(lambda: defaultdict(dict))
    scoped_span_ids = defaultdict(dict)
    scoped_drops = defaultdict(Counter)
    invalid_scopes = set()
    sample_interval = None
    sample_scopes = None
    malformed = 0
    for line in Path(log).read_text(encoding="utf-8-sig", errors="replace").splitlines():
        tag = re.search(r"\b(gpu_timing_sample_frame|gpu_timing_config|gpu_timing_dropped|gpu_timing):", line)
        if not tag:
            continue
        fields = dict(re.findall(r"(\w+)=([^\s]+)", line[tag.end():]))
        if fields.get("backend") != "vulkan":
            continue
        try:
            if tag[1] == "gpu_timing_config":
                if "sample_interval" in fields:
                    sample_interval = gpu_timing_uint(fields, "sample_interval")
                if "sample_scopes" in fields:
                    sample_scopes = fields["sample_scopes"] == "true"
                continue
            frame = gpu_timing_uint(fields, "frame")
            if tag[1] == "gpu_timing_sample_frame":
                first, last, host = (gpu_timing_uint(fields, key) for key in
                                     ("first_submission", "last_submission", "host_us"))
                if frame in markers or last < first:
                    invalid.add(frame)
                counters = {name: gpu_timing_uint(fields, name)
                            for name in (*DRAW_PASS_COUNTERS, *DRAW_PASS_EXIT_COUNTERS,
                                         *DRAW_PASS_PIXEL_COUNTERS, *DRAW_PASS_STORE_COUNTERS)
                            if name in fields}
                if (all(name in counters for name in DRAW_PASS_PIXEL_COUNTERS) and
                        counters["draw_pass_render_pixels"] > counters["draw_pass_full_pixels"]):
                    invalid.add(frame)
                for kind in ("color", "depth_stencil"):
                    names = (f"draw_pass_store_none_{kind}", f"draw_pass_store_{kind}_eligible",
                             f"draw_pass_store_{kind}_total")
                    if all(name in counters for name in names) and not (
                            counters[names[0]] <= counters[names[1]] <= counters[names[2]]):
                        invalid.add(frame)
                markers[frame] = dict(first=first, last=last, host=host, counters=counters)
            elif fields.get("scope") == "submission":
                submission = gpu_timing_uint(fields, "submission")
                if tag[1] == "gpu_timing_dropped" or submission in submissions[frame]:
                    invalid.add(frame)
                else:
                    submissions[frame][submission] = gpu_timing_uint(fields, "duration_ns")
            elif fields.get("scope") in GPU_TIMING_SCOPES:
                scope = fields["scope"]
                submission = gpu_timing_uint(fields, "submission")
                if tag[1] == "gpu_timing_dropped":
                    scoped_drops[frame][scope] += gpu_timing_uint(fields, "count")
                else:
                    span = (submission, gpu_timing_uint(fields, "span"))
                    samples = scoped_spans[frame][scope]
                    prior_scope = scoped_span_ids[frame].get(span)
                    if prior_scope is not None:
                        invalid_scopes.add((frame, prior_scope))
                        invalid_scopes.add((frame, scope))
                    else:
                        scoped_span_ids[frame][span] = scope
                        samples[span] = gpu_timing_uint(fields, "duration_ns")
        except (KeyError, ValueError):
            malformed += 1
    windows = []
    for interval in intervals:
        selected = {frame: marker for frame, marker in markers.items()
                    if interval["begin_us"] <= marker["host"] < interval["end_us"]}
        durations, area_fractions = [], []
        positions, pass_counters = defaultdict(list), defaultdict(list)
        submission_counts = Counter()
        scope_totals, scope_counts = defaultdict(list), defaultdict(list)
        scope_incomplete, scope_dropped_spans = Counter(), Counter()
        draw_pass_positions = defaultdict(list)
        for frame, marker in selected.items():
            first, last = marker["first"], marker["last"]
            samples = submissions[frame]
            if (frame not in invalid and len(samples) == last - first + 1 and
                    all(first <= submission <= last for submission in samples)):
                durations.append(sum(samples.values()) / 1e6)
                submission_counts[len(samples)] += 1
                for submission, duration_ns in samples.items():
                    positions[submission - first + 1].append(duration_ns / 1e6)
                for name, value in marker["counters"].items():
                    pass_counters[name].append(value)
                full_pixels = marker["counters"].get("draw_pass_full_pixels", 0)
                render_pixels = marker["counters"].get("draw_pass_render_pixels")
                if full_pixels and render_pixels is not None:
                    area_fractions.append(render_pixels / full_pixels)
                if sample_scopes or frame in scoped_spans or frame in scoped_drops:
                    for scope in GPU_TIMING_SCOPES:
                        if scope == "submission":
                            continue
                        scoped = scoped_spans[frame][scope]
                        drops = scoped_drops[frame][scope]
                        scope_dropped_spans[scope] += drops
                        if (drops or (frame, scope) in invalid_scopes or
                                any(not first <= submission <= last for submission, _ in scoped)):
                            scope_incomplete[scope] += 1
                            continue
                        scope_totals[scope].append(sum(scoped.values()) / 1e6)
                        scope_counts[scope].append(len(scoped))
                        if scope == "draw":
                            for position, duration_ns in enumerate(
                                    (scoped[key] for key in sorted(scoped)), 1):
                                draw_pass_positions[position].append(duration_ns / 1e6)
        if selected:
            windows.append(dict(interval=interval, sampled_frames=len(selected),
                                incomplete_frames=len(selected) - len(durations),
                                submission_sum_ms=duration_statistics(durations, budget_ms),
                                submission_counts=dict(sorted(submission_counts.items())),
                                submission_position_ms={position: summarize_values(values)
                                                        for position, values in sorted(positions.items())},
                                draw_pass_counters={name: summarize_values(values)
                                                    for name, values in sorted(pass_counters.items())},
                                draw_pass_render_area_fraction=summarize_values(area_fractions),
                                draw_pass_position_ms={position: summarize_values(values)
                                                       for position, values in sorted(draw_pass_positions.items())},
                                scope_sum_ms={scope: dict(duration_ms=duration_statistics(scope_totals[scope], budget_ms),
                                                        span_counts=summarize_values(scope_counts[scope]),
                                                        incomplete_frames=scope_incomplete[scope],
                                                        dropped_spans=scope_dropped_spans[scope])
                                              for scope in GPU_TIMING_SCOPES if scope != "submission" and
                                              (scope in scope_totals or scope in scope_incomplete)}))
    return dict(status="sampled" if markers else "unavailable", sample_interval=sample_interval,
                sample_scopes=sample_scopes, malformed_records=malformed, windows=windows,
                scope="Sampled GPU submission duration sums; phase assigned by frame-end clock. "
                      "Gaps between submissions and unsampled frames are excluded. "
                      "Inclusive draw, attachment, resolve and present scopes may overlap; "
                      "interpret each scope independently.")


def android_targeted_draw_statistics(log, intervals):
    """Join bounded draw-pass workload receipts to sampled GPU group queries."""
    frame_markers, passes, pipelines, groups = {}, {}, defaultdict(dict), defaultdict(dict)
    group_timings, draw_timings, group_drops = {}, {}, Counter()
    configuration = {}
    invalid_passes, invalid_groups, invalid_draw_timings = set(), set(), set()
    malformed = 0
    pass_fields = ("width", "height", "draws", "indexed_draws", "host_elements", "scissor_pixels",
                   "groups", "pipelines", "unavailable_draws", "overflow_draws", "transfer_reuses",
                   "timed_groups", "timed_draws", "dropped_groups", "group_first", "group_limit")
    workload_fields = ("draws", "indexed_draws", "host_elements", "scissor_pixels", "unsigned_draws",
                       "slot0_unsigned_draws", "unclassified_sign_draws", "slot0_sign_observed_draws")
    variant_fields = ("android_unsigned_eligible_draws", "android_unsigned_used_draws")
    vertex_variant_fields = ("android_unsigned_vertex_eligible_draws", "android_unsigned_vertex_used_draws",
                             "android_unsigned_vertex_eligible_elements", "android_unsigned_vertex_used_elements")

    def read_variant_counts(fields, receipt):
        if any(name in fields for name in variant_fields):
            eligible, used = (gpu_timing_uint(fields, name) for name in variant_fields)
            if not used <= eligible <= receipt["draws"]:
                raise ValueError("invalid unsigned variant draw counts")
            receipt.update(zip(variant_fields, (eligible, used)))
        if any(name in fields for name in vertex_variant_fields):
            eligible, used, eligible_elements, used_elements = (
                gpu_timing_uint(fields, name) for name in vertex_variant_fields)
            if (not used <= eligible <= receipt["draws"] or
                    not used_elements <= eligible_elements <= receipt["host_elements"]):
                raise ValueError("invalid unsigned vertex variant workload")
            receipt.update(zip(vertex_variant_fields, (eligible, used, eligible_elements, used_elements)))

    for line in Path(log).read_text(encoding="utf-8-sig", errors="replace").splitlines():
        tag = re.search(r"\b(gpu_timing_draw_config|gpu_timing_draw_pass|gpu_timing_draw_pipeline|"
                        r"gpu_timing_draw_group|gpu_timing_sample_frame|gpu_timing_dropped|gpu_timing):", line)
        if not tag:
            continue
        fields = dict(re.findall(r"(\w+)=([^\s]+)", line[tag.end():]))
        if fields.get("backend") != "vulkan":
            continue
        try:
            if tag[1] == "gpu_timing_draw_config":
                configuration.update(fields)
                continue
            frame = gpu_timing_uint(fields, "frame")
            if tag[1] == "gpu_timing_sample_frame":
                frame_markers[frame] = (gpu_timing_uint(fields, "host_us"),
                                        gpu_timing_uint(fields, "first_submission"),
                                        gpu_timing_uint(fields, "last_submission"))
                continue
            if tag[1] in ("gpu_timing", "gpu_timing_dropped"):
                scope = fields.get("scope")
                if scope not in ("draw", "draw_group"):
                    continue
                submission = gpu_timing_uint(fields, "submission")
                if tag[1] == "gpu_timing_dropped":
                    if scope == "draw_group":
                        group_drops[frame] += gpu_timing_uint(fields, "count")
                else:
                    key = frame, submission, gpu_timing_uint(fields, "span")
                    times = group_timings if scope == "draw_group" else draw_timings
                    invalid_times = invalid_groups if scope == "draw_group" else invalid_draw_timings
                    if key in times:
                        invalid_times.add(key)
                    else:
                        times[key] = gpu_timing_uint(fields, "duration_ns") / 1e6
                continue
            key = tuple(gpu_timing_uint(fields, name) for name in ("frame", "submission", "pass", "draw_span"))
            if tag[1] == "gpu_timing_draw_pass":
                if key in passes:
                    invalid_passes.add(key)
                receipt = {name: gpu_timing_uint(fields, name) for name in pass_fields}
                read_variant_counts(fields, receipt)
                passes[key] = receipt
                continue
            identity = tuple(fields[name].upper() for name in ("pipeline", "vs", "ps"))
            if not all(re.fullmatch(r"[0-9A-F]{16}", value) for value in identity):
                raise ValueError("invalid shader identity")
            workload = {name: gpu_timing_uint(fields, name) for name in workload_fields}
            read_variant_counts(fields, workload)
            workload.update(pipeline_ready=fields.get("pipeline_ready") in ("true", "1"),
                            ps_texture_mask=gpu_timing_uint(fields, "ps_texture_mask"),
                            slot0_signs_or=gpu_timing_uint(fields, "slot0_signs_or"))
            if "ps_static_register_bound" in fields:
                workload["ps_static_register_bound"] = gpu_timing_uint(fields, "ps_static_register_bound")
            if "ps_has_dynamic_gpr" in fields:
                workload["ps_has_dynamic_gpr"] = fields["ps_has_dynamic_gpr"] in ("true", "1")
            if tag[1] == "gpu_timing_draw_pipeline":
                if identity in pipelines[key]:
                    invalid_passes.add(key)
                pipelines[key][identity] = workload
            else:
                group = gpu_timing_uint(fields, "group")
                span = gpu_timing_uint(fields, "span")
                if group in groups[key]:
                    invalid_passes.add(key)
                groups[key][group] = (identity, span, workload)
        except (KeyError, ValueError):
            malformed += 1
    windows = []
    for interval in intervals:
        metrics, workloads, timings = defaultdict(list), defaultdict(list), defaultdict(list)
        group_workloads = defaultdict(list)
        group_positions = defaultdict(list)
        pass_durations, timed_group_sums, timed_draw_fractions = [], [], []
        matched_groups = dropped_groups = pass_frames = 0
        incomplete_workload_receipts = 0
        for key, receipt in passes.items():
            frame, submission, _, draw_span = key
            marker = frame_markers.get(frame)
            if (key in invalid_passes or not marker or not marker[1] <= submission <= marker[2] or
                    not interval["begin_us"] <= marker[0] < interval["end_us"]):
                continue
            pass_frames += 1
            dropped_groups += group_drops[frame]
            parent_query = frame, submission, draw_span
            if parent_query in draw_timings and parent_query not in invalid_draw_timings:
                pass_durations.append(draw_timings[parent_query])
            for name, value in receipt.items():
                metrics[name].append(value)
            if (len(pipelines[key]) != receipt["pipelines"] or
                    sum(row["draws"] for row in pipelines[key].values()) + receipt["overflow_draws"] != receipt["draws"]):
                incomplete_workload_receipts += 1
                continue
            for identity, workload in pipelines[key].items():
                workloads[identity].append(workload)
            timed_ms = 0.0
            timed_draws = 0
            for ordinal, (identity, span, workload) in groups[key].items():
                query = frame, submission, span
                if query in group_timings and query not in invalid_groups and workload["pipeline_ready"]:
                    matched_groups += 1
                    timings[identity].append(group_timings[query])
                    group_workloads[identity].append(workload)
                    group_positions[ordinal, identity].append((group_timings[query], workload["draws"]))
                    timed_ms += group_timings[query]
                    timed_draws += workload["draws"]
            if timed_draws and receipt["draws"]:
                timed_group_sums.append(timed_ms)
                timed_draw_fractions.append(timed_draws / receipt["draws"])
        if pass_frames:
            recipes = []
            for identity in sorted(set(workloads) | set(timings)):
                rows = workloads[identity]
                metadata = rows or group_workloads[identity]
                recipes.append(dict(pipeline=identity[0], vs=identity[1], ps=identity[2],
                                    observed_passes=len(rows),
                                    pipeline_ready=all(row["pipeline_ready"] for row in metadata),
                                    ps_static_register_bounds=sorted({row["ps_static_register_bound"] for row in metadata
                                                                      if "ps_static_register_bound" in row}),
                                    ps_has_dynamic_gpr=sorted({row["ps_has_dynamic_gpr"] for row in metadata
                                                               if "ps_has_dynamic_gpr" in row}),
                                    ps_texture_masks=sorted({row["ps_texture_mask"] for row in metadata}),
                                    slot0_signs_or=sorted({row["slot0_signs_or"] for row in metadata}),
                                    workload={name: summarize_values([row[name] for row in rows if name in row])
                                              for name in workload_fields + variant_fields + vertex_variant_fields},
                                    timed_group_workload={name: summarize_values([row[name] for row in group_workloads[identity]
                                                                                  if name in row])
                                                          for name in workload_fields + variant_fields + vertex_variant_fields},
                                    gpu_group_ms=summarize_values(timings[identity])))
            recipes.sort(key=lambda item: (item["gpu_group_ms"]["maximum"] or 0,
                                           item["workload"]["draws"]["median"] or 0), reverse=True)
            windows.append(dict(interval=interval, pass_frames=pass_frames,
                                pass_workload={name: summarize_values(values) for name, values in metrics.items()},
                                selected_pass_duration_ms=summarize_values(pass_durations),
                                timed_group_subset_sum_ms=summarize_values(timed_group_sums),
                                timed_draw_fraction=summarize_values(timed_draw_fractions),
                                incomplete_workload_receipts=incomplete_workload_receipts,
                                matched_group_timings=matched_groups, dropped_group_spans=dropped_groups,
                                timed_group_positions=[dict(group=ordinal, pipeline=identity[0], vs=identity[1],
                                                            ps=identity[2], duration_ms=summarize_values([row[0] for row in rows]),
                                                            draws=summarize_values([row[1] for row in rows]))
                                                       for (ordinal, identity), rows in sorted(group_positions.items())],
                                pipelines=recipes))
    return dict(status="sampled" if passes else "unavailable", configuration=configuration,
                malformed_records=malformed, invalid_pass_receipts=len(invalid_passes), windows=windows,
                scope="Targeted sampled draw-pass workload and available contiguous group timings. "
                      "Group timings may cover only a subset of draws and are nested inside the pass.")


def android_multimesh_statistics(log, intervals):
    """Keep sampled multimesh register and CPU upload-prefix evidence by active phase."""
    config = {}
    markers = {}
    passes = set()
    summaries = defaultdict(dict)
    details = defaultdict(lambda: defaultdict(dict))
    invalid = set()
    malformed = 0
    counts = ("shader_draw", "guest_primitive", "host_primitive", "guest_elements",
              "host_elements", "host_vs_type", "index_buffer_type", "f94_size_words",
              "f94_endian", "f95_size_words", "f95_endian", "prefix_requested_words",
              "prefix_words", "pages", "valid_pages", "gpu_owned_pages", "cpu_snapshot_pages",
              "prefix_distinct", "prefix_min", "prefix_max", "lru16_hits", "lru32_hits")
    raw_registers = ("vgt_draw", "vgt_offset", "vgt_min", "vgt_max", "vs_const",
                     "c86x", "c254y", "c254z", "f94_dword0", "f94_dword1",
                     "f95_dword0", "f95_dword1")
    flags = ("indexed", "pipeline_ready", "memexport", "occlusion", "host_reset",
             "mesh_prefix_bound")
    for line in Path(log).read_text(encoding="utf-8-sig", errors="replace").splitlines():
        tag = re.search(r"\b(gpu_timing_multimesh(?:_config|_summary)?|"
                        r"gpu_timing_sample_frame|gpu_timing_draw_pass):", line)
        if not tag:
            continue
        fields = dict(re.findall(r"(\w+)=([^\s]+)", line[tag.end():]))
        if fields.get("backend") != "vulkan":
            continue
        try:
            if tag[1] == "gpu_timing_multimesh_config":
                config = {name: gpu_timing_uint(fields, name) for name in
                          ("pass", "prefix_words", "receipts_per_shader", "shader_count")}
                if "vertex_input_stats" in fields:
                    if gpu_timing_uint(fields, "vertex_input_stats") != 1:
                        raise ValueError("invalid native vertex input schema")
                    config["vertex_input_stats"] = 1
                continue
            frame = gpu_timing_uint(fields, "frame")
            if tag[1] == "gpu_timing_sample_frame":
                markers[frame] = tuple(gpu_timing_uint(fields, name) for name in
                                       ("host_us", "first_submission", "last_submission"))
                continue
            key = tuple(gpu_timing_uint(fields, name) for name in
                        ("frame", "submission", "pass", "draw_span"))
            if tag[1] == "gpu_timing_draw_pass":
                passes.add(key)
                continue
            shader = fields["vs"].upper()
            if not re.fullmatch(r"[0-9A-F]{16}", shader):
                raise ValueError("invalid multimesh shader hash")
            if tag[1] == "gpu_timing_multimesh_summary":
                row = {name: gpu_timing_uint(fields, name) for name in
                       ("draws", "host_elements", "receipts")}
                native_fields = ("native_eligible_draws", "native_used_draws",
                                 "native_used_host_elements", "native_mesh_indices")
                if any(name in fields for name in native_fields):
                    row.update({name: gpu_timing_uint(fields, name) for name in native_fields})
                    if not (row["native_used_draws"] <= row["native_eligible_draws"] <= row["draws"] and
                            row["native_mesh_indices"] <= row["native_used_host_elements"] <= row["host_elements"] and
                            bool(row["native_used_draws"]) == bool(row["native_mesh_indices"]) ==
                            bool(row["native_used_host_elements"])):
                        raise ValueError("invalid native multimesh workload receipt")
                input_fields = ("native_vertex_input_eligible_draws", "native_vertex_input_used_draws",
                                "native_vertex_input_used_host_elements")
                if config.get("vertex_input_stats") or any(name in fields for name in input_fields):
                    row.update({name: gpu_timing_uint(fields, name) for name in input_fields})
                    if not (row["native_vertex_input_used_draws"] <= row["native_vertex_input_eligible_draws"] <=
                            row["native_eligible_draws"] and row["native_vertex_input_used_draws"] <=
                            row["native_used_draws"] and row["native_vertex_input_used_host_elements"] <=
                            row["native_used_host_elements"] and bool(row["native_vertex_input_used_draws"]) ==
                            bool(row["native_vertex_input_used_host_elements"])):
                        raise ValueError("invalid native vertex input workload receipt")
                if shader in summaries[key] or row["receipts"] > row["draws"]:
                    invalid.add(key)
                summaries[key][shader] = row
                continue
            row = {name: gpu_timing_uint(fields, name) for name in counts}
            extra_registers = ("c253x", "c255y", "c255w")
            present_registers = raw_registers
            if config.get("shader_count", 0) >= 6 or any(name in fields for name in extra_registers):
                present_registers += extra_registers
            for name in present_registers:
                if not re.fullmatch(r"[0-9a-fA-F]{8}", fields[name]):
                    raise ValueError("invalid multimesh register bits")
                row[name] = fields[name].upper()
            for name in flags:
                if fields[name] not in ("true", "false"):
                    raise ValueError("invalid multimesh boolean")
                row[name] = fields[name] == "true"
            if "vs_texture_mask" in fields:
                row["vs_texture_mask"] = gpu_timing_uint(fields, "vs_texture_mask")
                if fields["vs_unsigned_2d_eligible"] not in ("true", "false"):
                    raise ValueError("invalid multimesh vertex texture eligibility")
                row["vs_unsigned_2d_eligible"] = fields["vs_unsigned_2d_eligible"] == "true"
            row["prefix_status"] = fields["prefix_status"]
            words = row["prefix_words"]
            if (not row["shader_draw"] or words > row["prefix_requested_words"] or
                    not row["prefix_distinct"] <= words or
                    max(row["lru16_hits"], row["lru32_hits"]) > words or
                    max(row["valid_pages"], row["gpu_owned_pages"], row["cpu_snapshot_pages"]) > row["pages"] or
                    (row["prefix_status"] == "complete" and
                     (not words or words != row["prefix_requested_words"] or
                      row["gpu_owned_pages"] or row["cpu_snapshot_pages"] != row["pages"] or
                      row["valid_pages"] != row["pages"])) or
                    (row["prefix_status"] != "complete" and words)):
                raise ValueError("invalid multimesh prefix receipt")
            if row["shader_draw"] in details[key][shader]:
                invalid.add(key)
            details[key][shader][row["shader_draw"]] = row
        except (KeyError, ValueError):
            malformed += 1
    windows = []
    if config:
        for interval in intervals:
            aggregate = defaultdict(lambda: dict(draws=0, host_elements=0, receipts=0))
            observations = []
            complete = incomplete = 0
            for key in sorted(passes):
                frame, submission, ordinal, span = key
                marker = markers.get(frame)
                if (ordinal != config["pass"] or not marker or
                        not marker[1] <= submission <= marker[2] or
                        not interval["begin_us"] <= marker[0] < interval["end_us"]):
                    continue
                rows = summaries[key]
                if (key in invalid or len(rows) != config["shader_count"] or
                        any(shader not in rows for shader in details[key]) or
                        any(row["receipts"] != len(details[key][shader]) or
                            row["receipts"] > config["receipts_per_shader"] or
                            any(draw > row["draws"] or
                                item["prefix_requested_words"] > config["prefix_words"]
                                for draw, item in details[key][shader].items())
                            for shader, row in rows.items())):
                    incomplete += 1
                    continue
                complete += 1
                for shader, row in rows.items():
                    for name, count in row.items():
                        aggregate[shader][name] = aggregate[shader].get(name, 0) + count
                    observations.extend(dict(frame=frame, submission=submission, draw_pass=ordinal,
                                             draw_span=span, vs=shader, **item)
                                        for item in details[key][shader].values())
            if complete or incomplete:
                windows.append(dict(interval=interval, complete_passes=complete,
                                    incomplete_passes=incomplete, shader_totals=dict(aggregate),
                                    prefix_status_counts=dict(Counter(row["prefix_status"] for row in observations)),
                                    receipts=observations))
    return dict(status="sampled" if config else "unavailable", configuration=config,
                malformed_records=malformed, windows=windows,
                scope="CPU upload snapshot prefixes; modeled index reuse does not prove actual consumed "
                      "ranges or GPU vertex-cache behavior.")


def android_indexed_vertex_statistics(log, intervals):
    """Join bounded full DMA-index receipts with the selected pass and phase."""
    config, markers, passes = {}, {}, set()
    summaries, details = defaultdict(dict), defaultdict(lambda: defaultdict(dict))
    invalid, malformed = set(), 0
    integers = ("shader_draw", "vgt_source", "guest_primitive", "host_primitive",
                "guest_elements", "host_elements", "host_vs_type", "index_buffer_type",
                "index_base", "index_length", "guest_index_format", "host_index_format",
                "guest_endian", "host_endian", "closing_index", "f95_addr_words",
                "f95_size_words", "f95_endian", "stride_words", "last_dword", "snapshot_bytes",
                "pages", "valid_pages", "gpu_owned_pages", "cpu_snapshot_pages", "indices",
                "raw_min", "raw_max", "effective_min", "effective_max", "changed_indices",
                "vs_texture_mask")
    flags = ("indexed", "pipeline_ready", "memexport", "occlusion", "shader_index_dma",
             "vgt_reset_enabled", "host_reset", "raw_identity", "fits_uint16", "vertex_bounds",
             "identity_eligible", "uint16_normalized_eligible", "vs_unsigned_2d_eligible")
    registers = ("vgt_draw", "vgt_dma_size", "vgt_offset", "vgt_min", "vgt_max",
                 "vgt_reset_index", "vs_const", "f95_dword0", "f95_dword1")
    for line in Path(log).read_text(encoding="utf-8-sig", errors="replace").splitlines():
        tag = re.search(r"\b(gpu_timing_indexed_vertex(?:_config|_summary)?|"
                        r"gpu_timing_sample_frame|gpu_timing_draw_pass):", line)
        if not tag:
            continue
        fields = dict(re.findall(r"(\w+)=([^\s]+)", line[tag.end():]))
        if fields.get("backend") != "vulkan":
            continue
        try:
            kind = tag[1]
            if kind == "gpu_timing_indexed_vertex_config":
                config = {name: gpu_timing_uint(fields, name) for name in
                          ("pass", "max_snapshot_bytes", "receipts_per_shader", "shader_count")}
                continue
            frame = gpu_timing_uint(fields, "frame")
            if kind == "gpu_timing_sample_frame":
                markers[frame] = tuple(gpu_timing_uint(fields, name) for name in
                                       ("host_us", "first_submission", "last_submission"))
                continue
            key = tuple(gpu_timing_uint(fields, name) for name in
                        ("frame", "submission", "pass", "draw_span"))
            if kind == "gpu_timing_draw_pass":
                passes.add(key)
                continue
            shader = fields["vs"].upper()
            if not re.fullmatch(r"[0-9A-F]{16}", shader):
                raise ValueError("invalid indexed vertex shader hash")
            if kind == "gpu_timing_indexed_vertex_summary":
                row = {name: gpu_timing_uint(fields, name) for name in
                       ("draws", "host_elements", "receipts", "receipt_elements")}
                if (shader in summaries[key] or row["receipts"] > row["draws"] or
                        row["receipt_elements"] > row["host_elements"]):
                    invalid.add(key)
                summaries[key][shader] = row
                continue
            row = {name: gpu_timing_uint(fields, name) for name in integers}
            for name in registers + ("raw_dword_mask",):
                if not re.fullmatch(r"[0-9a-fA-F]{3}" if name == "raw_dword_mask" else
                                    r"[0-9a-fA-F]{8}", fields[name]):
                    raise ValueError("invalid indexed vertex register or layout bits")
                row[name] = fields[name].upper()
            for name in flags:
                if fields[name] not in ("true", "false"):
                    raise ValueError("invalid indexed vertex boolean")
                row[name] = fields[name] == "true"
            row.update(snapshot_status=fields["snapshot_status"], reason=fields["reason"])
            count = row["indices"]
            if (not row["shader_draw"] or row["changed_indices"] > count or
                    max(row["valid_pages"], row["gpu_owned_pages"], row["cpu_snapshot_pages"]) > row["pages"] or
                    (row["snapshot_status"] == "complete" and
                     (not count or row["snapshot_bytes"] != row["index_length"] or
                      count != row["host_elements"] or row["gpu_owned_pages"] or
                      row["valid_pages"] != row["pages"] or row["cpu_snapshot_pages"] != row["pages"])) or
                    (row["snapshot_status"] != "complete" and (count or row["snapshot_bytes"])) or
                    row["raw_identity"] != bool(count and not row["changed_indices"]) or
                    row["fits_uint16"] != bool(count and row["effective_max"] <= 65535) or
                    row["identity_eligible"] != (row["raw_identity"] and row["vertex_bounds"]) or
                    row["uint16_normalized_eligible"] != (row["fits_uint16"] and row["vertex_bounds"])):
                raise ValueError("inconsistent indexed vertex receipt")
            if row["shader_draw"] in details[key][shader]:
                invalid.add(key)
            details[key][shader][row["shader_draw"]] = row
        except (KeyError, ValueError):
            malformed += 1
    windows = []
    if config:
        for interval in intervals:
            aggregate = defaultdict(Counter)
            observations = []
            complete = incomplete = 0
            for key in sorted(passes):
                frame, submission, ordinal, span = key
                marker = markers.get(frame)
                if (ordinal != config["pass"] or not marker or
                        not marker[1] <= submission <= marker[2] or
                        not interval["begin_us"] <= marker[0] < interval["end_us"]):
                    continue
                rows = summaries[key]
                if (key in invalid or len(rows) != config["shader_count"] or
                        set(details[key]) - set(rows) or any(
                            row["receipts"] != len(details[key][shader]) or
                            row["receipts"] > config["receipts_per_shader"] or
                            row["receipt_elements"] != sum(item["host_elements"] for item in
                                                           details[key][shader].values()) or
                            any(draw > row["draws"] or item["snapshot_bytes"] > config["max_snapshot_bytes"]
                                for draw, item in details[key][shader].items())
                            for shader, row in rows.items())):
                    incomplete += 1
                    continue
                complete += 1
                for shader, row in rows.items():
                    aggregate[shader].update(row)
                    observations.extend(dict(frame=frame, submission=submission, draw_pass=ordinal,
                                             draw_span=span, vs=shader, **item)
                                        for item in details[key][shader].values())
            if complete or incomplete:
                windows.append(dict(interval=interval, complete_passes=complete,
                                    incomplete_passes=incomplete,
                                    shader_totals={shader: dict(row) for shader, row in aggregate.items()},
                                    reason_counts=dict(Counter(row["reason"] for row in observations)),
                                    receipts=observations))
    return dict(status="sampled" if config else "unavailable", configuration=config,
                malformed_records=malformed, windows=windows,
                scope="Full retained CPU DMA-index snapshots for bounded receipts only; raw or "
                      "normalized eligibility describes the observed draws.")


def android_trace_statistics(log, budget_ms):
    """Use cumulative snapshots for full event counts and exact sites for logged samples."""
    sites = defaultdict(list)
    failed = Counter()
    counters, phases, power, configuration, damaged = {}, [], [], {}, []
    audio, native_cache, present_queues, display_receipts, write_watches = [], [], [], [], []
    for number, line in enumerate(Path(log).read_text(encoding="utf-8-sig", errors="replace").splitlines(), 1):
        if "android_power:" in line:
            power.append(dict(re.findall(r"(\w+)=([^\s]+)", line)))
        if "vulkan_present_queue:" in line:
            present_queues.append(dict(re.findall(r"(\w+)=([^\s]+)", line)))
        if "shared_memory_write_watches:" in line:
            write_watches.append(dict(re.findall(r"(\w+)=([^\s]+)", line)))
        if "android_display_timing: wrote " in line:
            display_receipts.append(line)
        if ("native pipeline cache" in line.lower() or "shader storage preload" in line.lower() or
                "vulkan_native_cache_open:" in line or "vulkan_preparation_" in line or
                "vulkan_android_optional_warmup:" in line or "vulkan_android_pipeline_worker_priority:" in line):
            native_cache.append(line)
        if ("android_audio_worker_priority:" in line or
                re.search(r"Audio (?:starvation|queue totals|device largest callback gap|queue overflow)", line)):
            audio.append(line)
        if "shader_trace:" not in line:
            continue
        try:
            fields = dict(re.findall(r'(\w+)=("(?:\\.|[^"\\])*"|[^\s]+)', line))
            fields = {key: json.loads(value) if value.startswith('"') else value
                      for key, value in fields.items()}
            if "summary snapshot=" in line:
                count, total = int(fields["count"]), int(fields["total_us"])
                key = fields["phase"], fields["event"]
                receipt = dict(phase=key[0], event=key[1], snapshot=int(fields["snapshot"]),
                               reason=fields["reason"], count=count, total_ms=total / 1000,
                               mean_ms=total / count / 1000 if count else None, max_ms=int(fields["max_us"]) / 1000,
                               failed=int(fields["failed"]), ge50=int(fields["ge50"]), ge100=int(fields["ge100"]),
                               ge250=int(fields["ge250"]), suppressed=int(fields["suppressed"]))
                if key in counters and receipt["snapshot"] < counters[key]["snapshot"]:
                    raise ValueError("cumulative snapshot regressed")
                counters[key] = receipt
            elif "shader_trace: event=" in line:
                begin, end, duration = (int(fields[key]) for key in ("begin_us", "end_us", "duration_us"))
                if begin < 0 or end < begin or end - begin != duration:
                    raise ValueError("invalid event interval")
                key = fields["phase"], fields["event"], fields["site"]
                sites[key].append(duration / 1000)
                failed[key] += fields["success"] == "false"
            elif "shader_trace: phase=" in line:
                phases.append(dict(phase=fields["phase"], previous=fields["previous"], t_us=int(fields["t_us"])))
            elif "shader_trace: config " in line:
                configuration.update(fields)
        except (KeyError, ValueError) as error:
            damaged.append(dict(line=number, reason=str(error)))
    intervals = [dict(phase=before["phase"], begin_us=before["t_us"], end_us=after["t_us"],
                      duration_ms=(after["t_us"] - before["t_us"]) / 1000)
                 for before, after in zip(phases, phases[1:])
                 if after["previous"] == before["phase"] and after["t_us"] > before["t_us"]]
    for row in power:
        seconds = numeric(row.get("sample_s"))
        host_us = numeric(row.get("host_us"))
        if row.get("continuous") != "true" or not seconds or host_us is None:
            continue
        for interval in intervals:
            if interval["begin_us"] <= host_us - seconds * 1e6 and host_us <= interval["end_us"]:
                row["window_phase"] = interval["phase"]
                break
        cpu = numeric(row.get("guest_thread_cpu_ms"))
        if cpu is not None and cpu >= 0:
            row["guest_thread_cpu_percent"] = cpu / (seconds * 10)
    details = [dict(phase=phase, event=event, site=site, failed=failed[(phase, event, site)],
                    duration_ms=duration_statistics(samples, budget_ms))
               for (phase, event, site), samples in sorted(sites.items())]
    return dict(source_sha256=sha256(log), phase_transitions=phases, completed_phase_intervals=intervals,
                configuration=configuration, last_counter_snapshots=list(counters.values()), logged_sites=details,
                power_samples=power, damaged_lines=damaged, native_cache_records=native_cache, audio_records=audio,
                present_queues=present_queues, display_receipts=display_receipts,
                write_watch_samples=write_watches,
                sampled_gpu=android_sampled_gpu_statistics(log, intervals, budget_ms),
                targeted_draw=android_targeted_draw_statistics(log, intervals),
                multimesh=android_multimesh_statistics(log, intervals),
                indexed_vertex=android_indexed_vertex_statistics(log, intervals),
                capture_complete=bool(counters and all(row["reason"] == "title_stopping" for row in counters.values())),
                limitations=["Logged individual spans can be thresholded at 50 ms and capped; their percentiles "
                             "describe only recorded events. Missing sites do not prove zero cost.",
                             "Event summaries are cumulative across all attempts in a session; never sum snapshots.",
                             "CPU spans can overlap or nest; no sum represents native GPU time or display cadence.",
                             "Power samples may mark discontinuous windows."])


def android_analyze(capture, session, budget_ms, song_window=None):
    metadata = json.loads((capture / "android-capture.json").read_text(encoding="utf-8"))
    receipt = metadata.get(session + "_log")
    if not receipt or not metadata.get(session + "_session_receipt_stable"):
        raise ValueError("requested capture has no stable session log")
    log = capture / receipt["filename"]
    if sha256(log) != receipt["sha256"]:
        raise ValueError("combined log changed after collection")
    trace = android_trace_statistics(log, budget_ms)
    report = dict(schema=1, session=session, capture=metadata, cpu_trace=trace,
                  guest_frames=dict(status="unmeasured"), display=dict(status="unmeasured",
                  reason="successful UI presents and guest swaps are not physical display observations"))
    frame_path = capture / "guest-frame-timing.csv"
    if session != "current" or not frame_path.is_file():
        if song_window:
            raise ValueError("matched song window requires current-session frame timing data")
        report["guest_frames"]["reason"] = "no frame receipt for requested session"
        return report
    try:
        if sha256(frame_path) != metadata["captures"][frame_path.name]["sha256"]:
            raise ValueError("frame receipt changed after collection")
        rows, anchor = read_guest_frame_capture(frame_path)
        session_info = dict(line.split("=", 1) for line in
                            (capture / "session-info.txt").read_text(encoding="utf-8-sig").splitlines() if "=" in line)
        if anchor["unix_us"] < int(session_info["started_unix_ms"]) * 1000:
            raise ValueError("frame receipt predates the collected session")
        segments = defaultdict(list)
        previous_attempt = None
        segment = 0
        for row in rows:
            if (row["begin_route"] == row["end_route"] == "active_song" and
                    row["begin_attempt"] == row["end_attempt"] and int(row["begin_attempt"]) > 0):
                attempt = int(row["begin_attempt"])
                if previous_attempt != attempt:
                    segment += 1
                segments[attempt, segment].append(row)
                previous_attempt = attempt
            else:
                # Pausing can retain the same song attempt. Never count the
                # paused duration as an active frame interval on resume.
                previous_attempt = None
        results = []
        for (attempt, segment), samples in sorted(segments.items()):
            draw_starts = sorted(int(row["begin_us"]) for row in samples if row["event"] == "draw")
            swaps = sorted(int(row["end_us"]) for row in samples if row["event"] == "swap")
            intervals = [(b - a) / 1000 for a, b in zip(swaps, swaps[1:])]
            draw_intervals = [(b - a) / 1000 for a, b in zip(draw_starts, draw_starts[1:])]
            results.append(dict(attempt=attempt, segment=segment,
                                draw_interval_ms=duration_statistics(draw_intervals, budget_ms),
                                swap_interval_ms=duration_statistics(intervals, budget_ms),
                                draw_count=len(draw_starts), swap_count=len(swaps),
                                swap_fps=1000 * len(intervals) / sum(intervals) if sum(intervals) else None))
        report["guest_frames"] = dict(status="sampled", clock_anchor=anchor, results=results,
                                      overwritten_records=int(rows[0]["event_id"]) - 1,
                                      scope="Consecutive recorded active-song segments within each attempt; "
                                            "excludes cross-route spans and pause gaps.")
        active = [row for row in trace["completed_phase_intervals"] if row["phase"] == "active_song"]
        offset = anchor["unix_us"] - anchor["steady_us"]
        display_path = capture / "android-display-timing.csv"
        if display_path.is_file() and trace["display_receipts"]:
            if sha256(display_path) != metadata["captures"][display_path.name]["sha256"]:
                raise ValueError("Android display timing receipt changed after collection")
            windows = []
            for interval in active:
                window = {"utc_begin": (interval["begin_us"] + offset) / 1e6,
                          "utc_end": (interval["end_us"] + offset) / 1e6}
                windows.append(dict(interval=interval, timing=analyze_apple_display_window(
                    display_path, window, anchor, "Android")))
            report["display"] = dict(status="sampled", windows=windows)
        if song_window:
            report["matched_song"] = analyze_guest_song(log, frame_path, *song_window, gpu_timing=True)
        else:
            # Native query records can be joined using the same steady-clock anchor as the guest CSV.
            report["gpu_timing"] = []
            for interval in active:
                window = {"utc_begin": (interval["begin_us"] + offset) / 1e6,
                          "utc_end": (interval["end_us"] + offset) / 1e6}
                report["gpu_timing"].append(dict(interval=interval, timing=analyze_gpu_timing_window(
                    log, window, report["guest_frames"])))
    except (KeyError, OSError, ValueError) as error:
        if song_window:
            raise ValueError(f"matched song window could not be established: {error}") from error
        report["guest_frame_or_gpu_timing_error"] = str(error)
    return report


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
    android_capture = commands.add_parser("android-collect", help="collect existing Android session evidence via adb")
    android_capture.add_argument("--adb", type=Path)
    android_capture.add_argument("--serial")
    android_capture.add_argument("--package", default="org.rbblitz.android.dev")
    android_capture.add_argument("--label", help="matched run identifier")
    android_capture.add_argument("--song-id", help="operator-observed song identity")
    android_capture.add_argument("--cache-state", choices=("cold", "warm"))
    android_capture.add_argument("--logcat-lines", type=int, default=4000)
    android_capture.add_argument("--output", type=Path, required=True)
    android_report = commands.add_parser("android-analyze", help="analyze an Android capture without device access")
    android_report.add_argument("--capture", type=Path, required=True)
    android_report.add_argument("--session", choices=("current", "previous"), default="current")
    android_report.add_argument("--budget-ms", type=float, default=1000 / 60)
    android_report.add_argument("--window", type=float, nargs=2, metavar=("BEGIN", "END"),
                                help="matched song-clock seconds (requires probe_framerate and frame timing)")
    android_report.add_argument("--output", type=Path, required=True)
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
    song.add_argument("--windows-render-arm", choices=WINDOWS_RENDER_ARMS,
                      help="validate the selected Windows backend, render path and adapter in the game log")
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
    render_plan = commands.add_parser("windows-render-schedule",
                                      help="write an inert, rotating three-arm Windows renderer comparison")
    render_plan.add_argument("--blocks", type=int, default=3)
    render_plan.add_argument("--window", type=float, nargs=2, metavar=("BEGIN", "END"), default=(15, 30))
    render_plan.add_argument("--fps-limit", type=int, choices=(30, 60, 120), default=60)
    render_plan.add_argument("--output", type=Path, required=True)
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
    elif args.command == "android-collect":
        if not 0 <= args.logcat_lines <= 20000:
            parser.error("logcat-lines must be between 0 and 20000")
        android_collect(args)
    elif args.command == "android-analyze":
        if not math.isfinite(args.budget_ms) or args.budget_ms <= 0:
            parser.error("budget-ms must be finite and positive")
        if args.window and args.session != "current":
            parser.error("matched song windows require the current session's frame receipt")
        write_json(args.output, android_analyze(args.capture, args.session, args.budget_ms, args.window))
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
    elif args.command == "windows-render-schedule":
        try:
            result = windows_render_schedule(args.blocks, args.window, args.fps_limit)
        except ValueError as error:
            parser.error(str(error))
        write_json(args.output, result)
    elif args.command == "song":
        result = analyze_song(args.capture, args.log, *args.window, swapchain=args.swapchain,
                              guest_frames=args.guest_frames, gpu_timing=args.gpu_timing,
                              full_song_checkpoints=args.full_song_checkpoints)
        if args.windows_render_arm:
            result["windows_renderer"] = windows_renderer_receipt(args.log, args.windows_render_arm)
        write_json(args.output, result)
        if args.windows_render_arm and result["windows_renderer"]["status"] != "verified":
            raise SystemExit(2)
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
