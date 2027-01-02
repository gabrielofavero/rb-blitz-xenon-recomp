# SPDX-License-Identifier: GPL-2.0-only
"""Opt-in Retail performance qualification on an inactive Windows desktop."""

import argparse
import hashlib
import ctypes as ct
from ctypes import wintypes as wt
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

from acceptance_song_versions import A, DOWN, BUILD, DIAGNOSTICS, ROOT, Run, write_request


ARMS = {
    "d3d12-auto": ("d3d12", ""),
    "d3d12-rtv": ("d3d12", "rtv"),
    "vulkan-fbo": ("vulkan", "fbo"),
}
RESULTS = r"(?:results_breakdown|career_results)_screen/[^/]+/[^/]*/stable"
LOADING = r"loading_screen/[^/]+/[^/]*/stable"
LOADOUT = r"powerup_select_screen/powerup_select_panel/powerup_select\.lst/stable"
PAUSE = r"game_screen/pause_panel/[^/]+/stable"
PERFORMANCE = DIAGNOSTICS / "matched_performance.py"


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def preparation_background_coverage(path):
    """Measure the purple backdrop above the skyline and to the right of the logo."""
    from PIL import Image

    with Image.open(path) as frame:
        width, height = frame.size
        region = frame.crop((3 * width // 4, height // 6, 9 * width // 10, height // 3)).convert("RGB")
        pixels = region.load()
        colored = 0
        for y in range(region.height):
            for x in range(region.width):
                pixel = pixels[x, y]
                colored += max(pixel) >= 32 and max(pixel) - min(pixel) >= 18
        return colored / (region.width * region.height)


def selected_song_crop(path):
    """Locate the wide yellow selected row, excluding other titles and stars."""
    from PIL import Image

    with Image.open(path) as picture:
        image = picture.convert("RGB")
    width, height = image.size
    pixels = image.load()
    columns = range(width // 10, width // 2, max(1, width // 480))
    bands = []
    for y in range(height // 5, 4 * height // 5):
        yellow = sum(r > 200 and g > 170 and b < 100 and r - g < 75
                     for r, g, b in (pixels[x, y] for x in columns))
        if yellow / len(columns) < .70:
            continue
        # Dark song-title glyphs can interrupt the yellow row for their height.
        if not bands or y > bands[-1][-1] + max(3, height // 40):
            bands.append([])
        bands[-1].append(y)
    bands = [band for band in bands
             if height // 40 <= band[-1] - band[0] <= height // 10]
    if len(bands) != 1:
        raise ValueError(f"Expected one yellow selected song row, found {len(bands)}")
    top = max(0, bands[0][0] - max(2, height // 270))
    bottom = min(height, bands[0][-1] + max(3, height // 270))
    left, right = width // 10, 7 * width // 16
    return left, top, right - left, bottom - top


def runtime_identity():
    modules = {}
    for path in sorted(BUILD.glob("*.dll")):
        with path.open("rb") as stream:
            modules[path.name] = hashlib.file_digest(stream, "sha256").hexdigest()
    return modules


class PerformanceRun(Run):
    def __init__(self, scratch, evidence, args):
        super().__init__(scratch, evidence)
        self.args = args
        self.sampler = None
        self.command = []
        self.rendering_pid = None

    def start(self):
        profile = self.scratch / "profile"
        profile.mkdir()
        width = self.args.height * 16 // 9
        extent = f"{width}x{self.args.height}"
        render_mode = "off" if self.args.fixed_resolution else "performance"
        (profile / "launcher.toml").write_text("schema_version = 1\n", encoding="utf-8")
        (profile / "settings.toml").write_text(
            f"schema_version = 1\n[graphics]\nmobile_render_scale_mode = '{render_mode}'\n"
            f"interface_resolution = '{extent}'\ngameplay_resolution = '{extent}'\n"
            "[provenance]\n'graphics.interface_resolution' = 'manual'\n"
            "'graphics.gameplay_resolution' = 'manual'\n"
            "'graphics.mobile_render_scale_mode' = 'manual'\n", encoding="utf-8")
        (self.scratch / "empty-dlc").mkdir()
        cache = self.args.cache_root or (profile / "cache")
        backend, attachment = ARMS[self.args.arm]
        options = {
            "game_data_root": ROOT / "game",
            "launcher_profile": profile / "launcher.toml",
            "user_data_root": profile,
            "cache_root": cache,
            "dlc_root": self.scratch / "empty-dlc",
            "dlc_library": self.scratch / "empty-dlc",
            "log_file": self.log,
            "gpu.driver": backend,
            f"gpu.{backend}.render_target_path": attachment,
            "ultimate_mode": 0,
            "window_width": 1920,
            "window_height": 1080,
            "fullscreen": "false",
            "blitz.gpu.fps_limit": 60,
            "gpu.vsync": "true",
            "gpu.anisotropic_override": -1,
            "gpu.xenos.native_2x_msaa": "true" if self.args.native_2x else "false",
            "gpu.xenos.swap_post_effect": "fxaa",
            "audio_mute": "true",
            "input_backend": "none",
            "enhancements_skip_offline_dialog": "true",
            "shader_compile_trace": "true",
            "probe_framerate": "true",
            "blitz.diagnostics.probe_frame_timing": "true",
            "log_level": "info",
            "log_flush_interval": 1,
            "log_max_file_size_mb": 256,
        }
        if self.args.gpu_timing:
            options["gpu.xenos.gpu_timing"] = "true"
        if self.args.vulkan_draw_pass_timing:
            options["gpu.vulkan.windows_time_draw_passes"] = "true"
        if self.args.isolated_presentation_queue is not None:
            options["gpu.d3d12.isolate_presentation_queue"] = str(
                self.args.isolated_presentation_queue).lower()
        self.command = [str(BUILD / "rb_blitz.exe"),
                        *(f"--{key}={value}" for key, value in options.items()),
                        "--no_mouse_ui_nav", *self.args.game_arg]
        command = [sys.executable, str(DIAGNOSTICS / "run_background_windows.py"),
                   "--control-dir", str(self.control), "--working-directory", str(BUILD),
                   "--timeout", str(self.args.timeout), "--", *self.command]
        env = dict(os.environ, RBBLITZ_SHADER_RUN="1", RBBLITZ_PROBE_PAD_FILE=str(self.pad),
                   RBBLITZ_PROBE_CAPTURE_FILE=str(self.capture_file))
        # Retain the real audio device and callbacks. Mute only this title's mix.
        env.pop("SDL_AUDIODRIVER", None)
        with (self.scratch / "launcher.log").open("w", encoding="utf-8") as log:
            self.process = subprocess.Popen(command, env=env, stdout=log, stderr=subprocess.STDOUT,
                                            creationflags=subprocess.CREATE_NO_WINDOW)

    def attach(self):
        def rendering_pid():
            pids = re.findall(r"crash_diagnostics: pid=(\d+) fatal native exceptions", self.read_log())
            return int(pids[-1]) if pids else None

        pid = self.until(rendering_pid, "rendering child PID", 30)
        self.rendering_pid = pid
        command = [sys.executable, str(PERFORMANCE), "capture", "--pid", str(pid),
                   "--gpu-engines", "--duration", str(self.args.timeout + 20),
                   "--output", str(self.evidence / "capture")]
        with (self.evidence / "sampler.log").open("w", encoding="utf-8") as log:
            self.sampler = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT,
                                            creationflags=subprocess.CREATE_NO_WINDOW)
        self.until(lambda: (self.evidence / "capture/process.csv").exists(), "process sampler", 20)

    def phase(self):
        phases = re.findall(r"shader_trace: phase=(\S+)", self.read_log())
        return phases[-1] if phases else ""

    def checkpoint(self, name):
        text = self.capture(name)
        with (self.evidence / "client-extents.jsonl").open("a", encoding="utf-8") as stream:
            stream.write(json.dumps(dict(checkpoint=name, **self.client_extents())) + "\n")
        print(f"{name}: {self.context()}", flush=True)
        return text

    def check_preparation_background(self):
        self.until(lambda: "owns generation" in self.read_log(),
                   "graphics preparation generation on a cold cache", 160)
        self.checkpoint("graphics-preparation")
        coverage = preparation_background_coverage(self.evidence / "graphics-preparation.png")
        if coverage < 0.70:
            raise RuntimeError(f"Graphics preparation backdrop is missing on the right ({coverage:.1%} coverage)")
        return coverage

    def client_extents(self):
        """Read the test windows on their own desktop without activating them."""
        user = ct.WinDLL("user32", use_last_error=True)
        callback_type = ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        signatures = {
            "OpenDesktopW": ([wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD], wt.HANDLE),
            "CloseDesktop": ([wt.HANDLE], wt.BOOL),
            "EnumDesktopWindows": ([wt.HANDLE, callback_type, wt.LPARAM], wt.BOOL),
            "GetWindowThreadProcessId": ([wt.HWND, ct.POINTER(wt.DWORD)], wt.DWORD),
            "GetClientRect": ([wt.HWND, ct.POINTER(wt.RECT)], wt.BOOL),
            "IsWindowVisible": ([wt.HWND], wt.BOOL),
        }
        for method, (arguments, result) in signatures.items():
            function = getattr(user, method)
            function.argtypes, function.restype = arguments, result
        receipt = json.loads((self.control / "background.json").read_text(encoding="utf-8"))
        desktop = user.OpenDesktopW(receipt["desktop"], 0, False, 0x0041)
        if not desktop:
            return dict(status="unavailable", windows=[], error=ct.get_last_error())
        windows = []

        @callback_type
        def observe(window, _):
            owner = wt.DWORD()
            user.GetWindowThreadProcessId(window, ct.byref(owner))
            if owner.value in (self.rendering_pid, receipt["pid"]):
                rectangle = wt.RECT()
                if user.GetClientRect(window, ct.byref(rectangle)):
                    width, height = rectangle.right - rectangle.left, rectangle.bottom - rectangle.top
                    # SDL helper windows are typically 50x50. The title window
                    # can remain hidden on an inactive desktop.
                    if width > 100 and height > 100:
                        windows.append(dict(width=width, height=height, pid=owner.value,
                                            visible=bool(user.IsWindowVisible(window))))
            return True

        set_dpi = getattr(user, "SetThreadDpiAwarenessContext", None)
        previous_dpi = None
        if set_dpi:
            set_dpi.argtypes, set_dpi.restype = [wt.HANDLE], wt.HANDLE
            previous_dpi = set_dpi(ct.c_void_p(-4))  # PER_MONITOR_AWARE_V2, this observer thread only.
        try:
            success = user.EnumDesktopWindows(desktop, observe, 0)
            largest = sorted(windows, key=lambda item: item["width"] * item["height"], reverse=True)[:1]
            return dict(status="measured" if success and largest else "unavailable", windows=largest,
                        units="physical_pixels" if previous_dpi else "client_coordinate_units")
        finally:
            if previous_dpi:
                set_dpi(previous_dpi)
            user.CloseDesktop(desktop)

    def verify_isolation(self):
        receipt = json.loads((self.control / "background.json").read_text(encoding="utf-8"))
        if (receipt["input_desktop_before"] != receipt["input_desktop_after_launch"] or
                receipt["desktop"] == receipt["input_desktop_after_launch"]):
            raise RuntimeError("The test did not remain on an inactive desktop")

    def select_song(self):
        needle = re.compile(r"\s*".join(re.escape(word) for word in self.args.song.upper().split()))
        expected = " ".join(re.findall(r"[A-Z0-9]+", self.args.song.upper()))
        for _ in range(30):
            text = self.selected_song_text()
            if " ".join(re.findall(r"[A-Z0-9]+", text)) == expected:
                print(f"Selected song row: {text.strip()}", flush=True)
                self.tap(A)
                break
            self.tap(DOWN)
        else:
            raise RuntimeError(f"Could not find {self.args.song!r} in the Retail library")
        self.screen(f"{LOADING}|{LOADOUT}", 90)
        if re.fullmatch(LOADOUT, self.context()):
            text = self.checkpoint("loadout")
            if not needle.search(text):
                raise RuntimeError("The loadout does not confirm the selected song")
            for _ in range(3):
                self.tap(0x0008)
            self.tap(A)
            self.screen(LOADING, 90)
        self.until(lambda: "BEGIN" in self.capture("loading", retain=False), "Begin Song", 75)
        self.checkpoint("loading")
        self.tap(A)
        self.until(lambda: self.phase() == "active_song", "active gameplay", 45)
        self.checkpoint("active-gameplay")

    def selected_song_text(self):
        self.capture_serial += 1
        write_request(self.capture_file, f"{self.capture_serial}\n")
        frame = self.scratch / f"frame-{self.capture_serial}.png"
        self.until(frame.is_file, "selected song guest capture", 20)
        output = self.evidence / "selected-song.png"
        shutil.copyfile(frame, output)
        frame.unlink()
        crop = selected_song_crop(output)
        command = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                   str(DIAGNOSTICS / "ocr_image.ps1"), "-Path", str(output),
                   "-Crop", ",".join(map(str, crop)), "-GrayscaleScale", "2"]
        text = subprocess.check_output(command, encoding="utf-8", errors="replace", timeout=25).upper()
        (self.evidence / "selected-song.txt").write_text(text, encoding="utf-8")
        write_json(self.evidence / "selected-song-row.json", dict(crop=crop, text=text,
                   expected=self.args.song, context=self.context()))
        return text

    def wait_song_window(self):
        def reached():
            records = re.findall(r"framerate_probe:[^\r\n]*song_clock_samples=(\d+) "
                                 r"song_clock_raw=([^\s]+)", self.read_log())
            if records:
                count, clock = records[-1]
                return int(count) > 0 and float(clock) >= self.args.seconds * 1000
            return False

        self.until(reached, f"song clock {self.args.seconds:g} seconds", self.args.timeout)
        self.checkpoint("steady-gameplay")

    def finish_song(self):
        if self.args.pause_resume:
            self.tap(0x0010)
            self.screen(PAUSE)
            self.checkpoint("pause")
            self.tap(0x0010)
            self.until(lambda: self.phase() == "active_song", "resumed song", 20)
            self.checkpoint("resumed-gameplay")
        self.screen(RESULTS, self.args.timeout)
        text = self.checkpoint("results")
        needle = re.compile(r"\s*".join(re.escape(word) for word in self.args.song.upper().split()))
        if not needle.search(text):
            raise RuntimeError("Results does not confirm the selected song")

    def stop(self):
        try:
            # The bounded launcher's PID may be the crash-monitor parent. Ask
            # the rendering child to flush its frame capture before the job is
            # closed, using only that child's windows on the inactive desktop.
            if self.process and self.process.poll() is None and self.rendering_pid:
                self.request_renderer_close()
                try:
                    self.process.wait(timeout=12)
                except subprocess.TimeoutExpired:
                    pass
        finally:
            try:
                super().stop()
            finally:
                if self.sampler:
                    try:
                        self.sampler.wait(timeout=12)
                    except subprocess.TimeoutExpired:
                        self.sampler.terminate()
                        self.sampler.wait(timeout=5)

    def request_renderer_close(self):
        user = ct.WinDLL("user32", use_last_error=True)
        callback_type = ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        signatures = {
            "OpenDesktopW": ([wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD], wt.HANDLE),
            "CloseDesktop": ([wt.HANDLE], wt.BOOL),
            "EnumDesktopWindows": ([wt.HANDLE, callback_type, wt.LPARAM], wt.BOOL),
            "GetWindowThreadProcessId": ([wt.HWND, ct.POINTER(wt.DWORD)], wt.DWORD),
            "PostMessageW": ([wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM], wt.BOOL),
            "GetClassNameW": ([wt.HWND, wt.LPWSTR, ct.c_int], ct.c_int),
        }
        for method, (arguments, result) in signatures.items():
            function = getattr(user, method)
            function.argtypes, function.restype = arguments, result
        receipt_path = self.control / "background.json"
        if not receipt_path.is_file():
            return
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
        desktop = user.OpenDesktopW(receipt["desktop"], 0, False, 0x0041)
        if not desktop:
            return

        @callback_type
        def request_close(window, _):
            owner = wt.DWORD()
            user.GetWindowThreadProcessId(window, ct.byref(owner))
            if owner.value in (self.rendering_pid, receipt["pid"]):
                window_class = ct.create_unicode_buffer(256)
                user.GetClassNameW(window, window_class, len(window_class))
                if window_class.value == "RbBlitzPersistentWindow":
                    user.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE
            return True

        try:
            user.EnumDesktopWindows(desktop, request_close, 0)
        finally:
            user.CloseDesktop(desktop)

    def shutdown_receipt(self):
        log = self.read_log()
        desktop_file = self.evidence / "desktop.json"
        desktop = json.loads(desktop_file.read_text(encoding="utf-8")) if desktop_file.is_file() else {}
        return dict(normal_shutdown=bool(re.search(r"Title (?:shutdown completed|terminated)", log)),
                    guest_frames_flushed=(self.evidence / "guest-frame-timing.csv").is_file(),
                    launcher_exit_code=desktop.get("exit_code"), launcher_result=desktop.get("result"))

    def retain(self):
        for source, name in ((self.log, "game.log"),
                             (self.scratch / "launcher.log", "launcher.log"),
                             (self.scratch / "profile/Diagnostics/guest-frame-timing.csv", "guest-frame-timing.csv")):
            if source.is_file():
                shutil.copyfile(source, self.evidence / name)

    def analyze(self):
        if not (self.evidence / "guest-frame-timing.csv").is_file():
            raise RuntimeError("The game did not flush guest-frame-timing.csv at shutdown")
        command = [sys.executable, str(PERFORMANCE), "song", "--log", str(self.evidence / "game.log"),
                   "--capture", str(self.evidence / "capture"), "--window", "15", "30",
                   "--guest-frames", str(self.evidence / "guest-frame-timing.csv"),
                   "--windows-render-arm", self.args.arm, "--output", str(self.evidence / "performance.json")]
        if self.args.gpu_timing:
            command.append("--gpu-timing")
        with (self.evidence / "analysis.log").open("w", encoding="utf-8") as log:
            subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=45, check=True)
        report = json.loads((self.evidence / "performance.json").read_text(encoding="utf-8"))
        renderer = report.get("windows_renderer", {})
        if renderer.get("status") != "verified":
            raise RuntimeError("The selected renderer, adapter and attachment path were not verified")
        if not report.get("guest_frames") or report["guest_frames"].get("draw_count", 0) <= 0:
            raise RuntimeError("The timed window has no recorded guest draw receipts")
        if self.args.fixed_resolution:
            backend = ARMS[self.args.arm][0]
            extents = report.get("windows_extents", {}).get("backends", {}).get(backend, {})
            expected = [self.args.height * 16 // 9, self.args.height]
            if extents.get("status") != "stable" or not extents.get("extents") or any(
                    item.get("guest_output") != expected or item.get("resolve_dest_scaled") != expected
                    for item in extents["extents"]):
                raise RuntimeError("The timed window did not retain the requested fixed render extent")
        quality = report.get("capture_quality", {})
        if not isinstance(quality.get("acceptance_issues"), list):
            raise RuntimeError("The performance report has no capture integrity receipt")
        # This route does not attach ETW. Missing physical display observations
        # remain explicit while all process-sampling integrity checks still apply.
        issues = [issue for issue in quality["acceptance_issues"] if issue != "PresentMon was not enabled"]
        receipt = dict(process_capture_complete=not issues,
                       display_capture_complete=bool(quality.get("raw_capture_complete")),
                       raw_capture_quality=quality,
                       guest_2x_backing=renderer.get("guest_2x_backing", {"status": "unverified"}))
        if issues:
            raise RuntimeError("Incomplete process capture: " + "; ".join(issues))
        if receipt["guest_2x_backing"]["status"] == "mismatch":
            raise RuntimeError("The allocated guest 2x attachments disagree with the startup backing receipt")
        if self.args.vulkan_draw_pass_timing:
            timing = report["gpu_timing"].get("backends", {}).get("vulkan", {})
            attribution = timing.get("draw_pass_attribution", {})
            first = attribution.get("submission_positions", {}).get("1", {})
            if not first.get("pass_counts", {}).get("maximum"):
                raise RuntimeError("The timed window has no complete first-submission draw-pass receipts")
            receipt["vulkan_draw_pass_attribution"] = dict(
                status=attribution["status"], complete_frames=attribution["complete_frames"],
                incomplete_frames=attribution["incomplete_frames"])
        return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--name", required=True, help="new evidence directory name")
    parser.add_argument("--arm", choices=ARMS, default="d3d12-auto")
    parser.add_argument("--native-2x", action="store_true",
                        help="request native backing for guest 2x targets while keeping FXAA matched")
    parser.add_argument("--height", type=int, choices=(720, 1080), default=1080,
                        help="selected internal ceiling; Performance adaptive resolution remains available")
    parser.add_argument("--fixed-resolution", action="store_true",
                        help="disable adaptation in the isolated profile and verify the selected render extent")
    parser.add_argument("--seconds", type=float, default=45)
    parser.add_argument("--timeout", type=int, default=600, help="hard bound for the complete game process")
    parser.add_argument("--full-song", action="store_true")
    parser.add_argument("--pause-resume", action="store_true", help="exercise Pause/Resume after the timed window")
    parser.add_argument("--smoke-only", action="store_true", help="verify isolation, input and guest capture through the library")
    parser.add_argument("--verify-preparation-background", action="store_true",
                        help="check the right-side graphics preparation backdrop with a fresh shader cache")
    parser.add_argument("--gpu-timing", action="store_true")
    parser.add_argument("--vulkan-draw-pass-timing", action="store_true",
                        help="enable Vulkan draw-pass and submission timestamps in a gameplay capture")
    parser.add_argument("--isolated-presentation-queue", action=argparse.BooleanOptionalAction,
                        help="select and verify the D3D12 presentation queue topology")
    parser.add_argument("--song", default="ONE WEEK")
    parser.add_argument("--cache-root", type=Path, help="explicit isolated cache retained for a subsequent warm run")
    parser.add_argument("--game-arg", action="append", default=[], help="extra game argument; use --game-arg=--setting=value")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This runner requires Windows")
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}", args.name):
        parser.error("name must be a short alphanumeric slug")
    if not 31 <= args.seconds <= 420 or not 60 <= args.timeout <= 1800:
        parser.error("seconds must be 31..420 and timeout 60..1800")
    if args.pause_resume and not args.full_song:
        parser.error("--pause-resume requires --full-song")
    if args.isolated_presentation_queue is not None and ARMS[args.arm][0] != "d3d12":
        parser.error("--isolated-presentation-queue requires a D3D12 renderer arm")
    if args.vulkan_draw_pass_timing:
        if args.arm != "vulkan-fbo" or args.smoke_only:
            parser.error("--vulkan-draw-pass-timing requires a Vulkan FBO gameplay capture")
        args.gpu_timing = True
    scratch_root = ROOT / "out/_scratch"
    scratch_root.mkdir(parents=True, exist_ok=True)
    if args.cache_root:
        args.cache_root = args.cache_root.resolve()
        if not args.cache_root.is_relative_to(scratch_root.resolve()):
            parser.error("cache-root must be an isolated path under out/_scratch")
        args.cache_root.mkdir(parents=True, exist_ok=True)
    evidence = ROOT / "out/diagnostics/windows-integrated-performance" / args.name
    evidence.mkdir(parents=True, exist_ok=False)
    manifest = dict(schema=1, arm=args.arm, song=args.song, seconds=args.seconds,
                    runtime_modules_sha256=runtime_identity(),
                    selected_height=args.height, adaptive_mode="off" if args.fixed_resolution else "performance",
                    fixed_resolution=args.fixed_resolution, fps_limit=60,
                    vsync=True, filtering="native", post_effect="fxaa",
                    native_2x_requested=args.native_2x, full_song=args.full_song,
                    pause_resume=args.pause_resume, smoke_only=args.smoke_only,
                    gpu_timing_requested=args.gpu_timing,
                    vulkan_draw_pass_timing_requested=args.vulkan_draw_pass_timing,
                    cache_root=str(args.cache_root) if args.cache_root else None,
                    limitations=["Inactive desktop, below-normal process priority; active desktop workload remains present.",
                                 "Title mix muted; audible continuity and audio/video sync are unverified.",
                                 "Win32 client extents use client coordinate units and may be DPI-virtualized.",
                                 "Guest cadence is separate from physical display timing, which is unmeasured."])
    status = 1
    with tempfile.TemporaryDirectory(prefix="windows-uma-", dir=scratch_root) as temporary:
        run = PerformanceRun(Path(temporary), evidence, args)
        try:
            run.start()
            manifest["command"] = run.command
            run.attach()
            if args.verify_preparation_background:
                def check_preparation():
                    manifest["preparation_background_coverage"] = run.check_preparation_background()

                run.enter_library(menu_timeout=270, during_loading=check_preparation)
            else:
                run.enter_library()
            run.verify_isolation()
            if args.isolated_presentation_queue is not None:
                queue_receipts = re.findall(
                    r"D3D12 presentation queue: requested=(true|false) isolated=(true|false)",
                    run.read_log())
                expected = str(args.isolated_presentation_queue).lower()
                if not queue_receipts or any(pair != (expected, expected) for pair in queue_receipts):
                    raise RuntimeError("The D3D12 presentation queue topology did not match")
                manifest["d3d12_isolated_presentation_queue"] = args.isolated_presentation_queue
            run.checkpoint("library")
            if not args.smoke_only:
                run.select_song()
                run.wait_song_window()
                if args.full_song:
                    run.finish_song()
            status = 0
        except Exception as error:
            manifest["failure"] = f"{type(error).__name__}: {error}"
            manifest["last_context"] = run.context()
            manifest["log_tail"] = run.read_log().splitlines()[-30:]
            print(manifest["failure"], file=sys.stderr, flush=True)
        finally:
            try:
                run.stop()
            except Exception as error:
                manifest["stop_failure"] = f"{type(error).__name__}: {error}"
                status = 1
            finally:
                try:
                    run.retain()
                except OSError as error:
                    manifest["evidence_failure"] = str(error)
                    status = 1
            manifest["sampler_exit"] = run.sampler.returncode if run.sampler else None
            if manifest["sampler_exit"] != 0:
                manifest["capture_failure"] = "The process sampler did not finish successfully"
                status = 1
            try:
                manifest["shutdown"] = run.shutdown_receipt()
                if not manifest["shutdown"]["normal_shutdown"]:
                    manifest["shutdown_failure"] = "No normal title shutdown receipt"
                    status = 1
                if manifest["shutdown"]["launcher_exit_code"] != 0:
                    manifest["shutdown_failure"] = "The bounded game launcher did not exit successfully"
                    status = 1
            except (OSError, ValueError) as error:
                manifest["shutdown_failure"] = str(error)
                status = 1
        if status == 0 and not args.smoke_only:
            try:
                manifest["capture_integrity"] = run.analyze()
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
                manifest["analysis_failure"] = str(error)
                status = 1
        manifest["status"] = "passed" if status == 0 else "failed"
        write_json(evidence / "run.json", manifest)
    print(f"{manifest['status']}: {evidence}", flush=True)
    return status


if __name__ == "__main__":
    raise SystemExit(main())
